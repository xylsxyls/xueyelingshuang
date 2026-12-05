#include "NetSenderServiceGatewayState.h"
#include "NetSenderServiceGatewayHelper.h"
#include "NetSenderMacro.h"
#include "CSystem/CSystemAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "NetSenderServiceOutgoingTransport.h"
#include "ProtoMessageManager/ProtoMessageManagerAPI.h"
#include <algorithm>
#include <cstring>

/** Use the reserved management budget so a slow user's data cannot block its close.
@param [in,out] link Authenticated service link
@param [in] peer Link generation
@param [in] channel Existing channel owned by this link
@param [in] reason Terminal reason
@param [in] since Monotonic start of this pending close
@param [in] timeoutMs Maximum time to submit the notification
@param [in] now Monotonic lower bound for this poll
@return NI_OK if sent, NI_NEED_MORE while blocked, NI_LIMIT_EXCEEDED on deadline, or the link error
*/
static int32_t ServiceGatewayClose(NetSenderLink& link, uint64_t peer, uint64_t channel, int32_t reason,
    uint64_t since, uint32_t timeoutMs, uint64_t now)
{
    /** 读取相对最初关闭起点的当前耗时
    @return 非负毫秒，轮首时间只作为当前时刻下界
    */
    const auto elapsed = [since, now]() {
        const uint64_t at = (std::max)(now, NetSenderServiceGatewayHelper::serviceGatewayNow());
        return at >= since ? at - since : 0;
    };
    if (elapsed() >= timeoutMs)
    {
        return NI_LIMIT_EXCEEDED;
    }
    ProtoMessage message;
    message.setKeyValue(NI_GATEWAY_CHANNEL, Variant(NetSenderServiceGatewayHelper::littleEndian(channel)));
    message.setKeyValue(NI_GATEWAY_REASON, Variant(NetSenderServiceGatewayHelper::littleEndian(reason)));
    std::string bytes;
    if (!message.toString(bytes)) { return NI_PROTOCOL_ERROR; }
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_EVENT;
    frame.m_messageType = NI_GATEWAY_CHANNEL_CLOSE;
    frame.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
    frame.m_payloadSize = static_cast<uint32_t>(bytes.size());
    if (elapsed() >= timeoutMs)
    {
        return NI_LIMIT_EXCEEDED;
    }
    const int32_t sent = link.sendControl(peer, frame);
    if (sent != NI_LIMIT_EXCEEDED)
    {
        return sent;
    }
    const uint64_t age = elapsed();
    if (age >= timeoutMs)
    {
        return NI_LIMIT_EXCEEDED;
    }
    NetExecution::deadline(timeoutMs, age);
    return NI_NEED_MORE;
}

NetSenderServiceGatewayClient::NetSenderServiceGatewayClient(const NetInterfaceTlsOptions& tls, uint32_t role) :
NetSenderServiceGatewayClient(tls, role, NetConnectionPoolConfig(), CEncodeDecodeTlsQueueLimits())
{

}

NetSenderServiceGatewayClient::NetSenderServiceGatewayClient(const NetInterfaceTlsOptions& tls, uint32_t role,
    const NetConnectionPoolConfig& pools, const CEncodeDecodeTlsQueueLimits& limits) :
m_connection(tls, NET_INTERFACE_DEFAULT_PAYLOAD_LIMIT + 32, pools, limits),
m_origin(),
m_lastReceive(NetSenderServiceGatewayHelper::serviceGatewayNow()),
m_blockedSince(0),
m_closeSince(0),
m_role(role),
m_reason(0),
m_ready(false),
m_draining(false),
m_closing(false),
m_notifyRemote(false),
m_blocked(false)
{

}

/** 客户端TLS会话记录使用实际池，默认约8MiB，不以业务请求数限制会话数
@return 启动前可覆盖的池配置
*/
static LockFreeHashMapPoolConfig ServiceGatewayClientPool()
{
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 128;
    config.maximumCapacity = 8388608 / sizeof(LockFreeHashMapPoolSlot<NetObjectPoolItem<NetSenderServiceGatewayClient>>);
    config.directoryCapacity = 128;
    config.lookupCacheCapacity = 0;
    return config;
}

NetSenderServiceGatewayState::NetSenderServiceGatewayState(NetSenderLocalInbox& inbox) :
m_link(inbox),
m_listener(nullptr),
m_connectionPools(new NetConnectionPoolConfig()),
m_clientPoolConfig(new LockFreeHashMapPoolConfig(ServiceGatewayClientPool())),
m_clientPool(new NetObjectPool<NetSenderServiceGatewayClient>(*m_clientPoolConfig)),
m_outgoing(nullptr),
m_highestOutgoing(0),
m_outgoingClose(0),
m_outgoingCloseSince(0),
m_peer(0),
m_highestClient(0),
m_product(0),
m_limit(0),
m_channels(static_cast<uint32_t>(m_clientPoolConfig->maximumCapacity)),
m_weight(0),
m_window(1048576),
m_reason(0),
m_phase(NET_SERVICE_IDLE),
m_registrationDeadline(0),
m_polling(false)
{

}

NetSenderServiceGatewayState::~NetSenderServiceGatewayState()
{
    wipePrivateKey();
}

void NetSenderServiceGatewayState::wipePrivateKey()
{
    if (!m_key.empty())
    {
        NetInterface::wipe(reinterpret_cast<uint8_t*>(&m_key[0]), static_cast<uint32_t>(m_key.size()));
        m_key.clear();
    }
}

bool NetSenderServiceGatewayState::close(uint64_t id, int32_t reason, bool remote)
{
    auto found = m_clients.find(id);
    if (found == m_clients.end() || found->second->m_closing)
    {
        return false;
    }
    found->second->m_closing = true;
    found->second->m_notifyRemote = remote && !found->second->m_draining;
    if (!found->second->m_draining || found->second->m_reason == NI_OK)
    {
        found->second->m_reason = found->second->m_draining && reason == NET_INTERFACE_TLS_TRUNCATED ? NI_TRUNCATED : reason;
    }
    found->second->m_closeSince = NetSenderServiceGatewayHelper::serviceGatewayNow();
    return true;
}

void NetSenderServiceGatewayState::endInput(uint64_t id, int32_t reason)
{
    const auto found = m_clients.find(id);
    if (found == m_clients.end() || found->second->m_closing || found->second->m_draining)
    {
        return;
    }
    if (reason > 0)
    {
        fail(NI_PROTOCOL_ERROR);
        return;
    }
    found->second->m_draining = true;
    found->second->m_reason = reason;
}

void NetSenderServiceGatewayState::fail(int32_t reason)
{
    if (m_phase == NET_SERVICE_CLOSING || m_phase == NET_SERVICE_CLOSED)
    {
        return;
    }
    if (m_reason == NI_OK)
    {
        m_reason = reason;
    }
    m_phase = NET_SERVICE_CLOSING;
    m_link.close(m_peer, reason);
    for (auto& item : m_clients) { close(item.first, reason, false); }
}

void NetSenderServiceGatewayState::pump(uint64_t id, NetSenderServiceGatewayClient& client, uint64_t now)
{
    if (client.m_closing || m_phase == NET_SERVICE_CLOSING || m_phase == NET_SERVICE_CLOSED)
    {
        return;
    }
    // 轮首时刻仅作下界；其他端点的业务回调、解码与发送入队均可能跨过当前端点的期限。
    /** 采集当前交付时刻
    @return 不早于轮首的单调毫秒
    */
    const auto deliveryTime = [now]() { return (std::max)(now, NetSenderServiceGatewayHelper::serviceGatewayNow()); };
    /** 计算当前队首首次被拒绝后的持续时间
    @param [in] at 当前单调毫秒
    @return 非负毫秒；早于起点时为零
    */
    const auto refusalElapsed = [&client](uint64_t at) { return at >= client.m_blockedSince ? at - client.m_blockedSince : 0; };
    /** 判断活动连接的空闲接收期限
    @param [in] at 当前单调毫秒
    @return 活动连接到期时 true，输入排空阶段不再使用空闲期限
    */
    const auto idleExpired = [&](uint64_t at) {
        return !client.m_draining && at >= client.m_lastReceive && at - client.m_lastReceive >= m_config.m_idleMs;
    };
    const uint64_t entered = deliveryTime();
    if ((client.m_blocked && refusalElapsed(entered) >= m_config.m_backpressureMs) || idleExpired(entered))
    {
        close(id, NI_TIMEOUT);
        return;
    }
    if (client.m_draining)
    {
        // 对端已结束；释放不能再交付的输出，避免 WANT_WRITE 阻止末帧解码。
        const uint8_t* bytes = nullptr;
        uint32_t size = 0;
        if (client.m_connection.peekOutput(bytes, size) >= 0 && size != 0)
        {
            client.m_connection.consumeOutput(size);
        }
    }
    if (!client.m_input.empty())
    {
        uint32_t consumed = 0;
        const int32_t fed = client.m_connection.feed(client.m_input.data(), static_cast<uint32_t>(client.m_input.size()), consumed);
        if (fed < 0) { close(id, fed); return; }
        client.m_input.erase(client.m_input.begin(), client.m_input.begin() + consumed);
    }
    if (client.m_draining && client.m_input.empty())
    {
        const int32_t ended = client.m_connection.finishInput();
        if (ended < 0)
        {
            close(id, ended);
            return;
        }
    }
    const int32_t progressed = client.m_connection.progress(deliveryTime());
    if (progressed < 0 || progressed == NET_INTERFACE_TLS_CLOSED) { close(id, progressed < 0 ? progressed : 0); return; }
    if (progressed == NET_INTERFACE_TLS_READY && !client.m_handshake)
    {
        const uint64_t started = deliveryTime();
        NetInterfaceHandshakeOptions options = {};
        options.m_server = 1;
        options.m_capabilities = m_config.m_capabilities;
        options.m_maxRequests = m_limit;
        options.m_maxChunk = m_config.m_chunk;
        options.m_timeoutMs = m_config.m_handshakeMs;
        if (NetSenderServiceGatewayHelper::serviceGatewayEntropy(nullptr, options.m_nonce, sizeof(options.m_nonce)) != 0) { close(id, NI_INVALID_STATE); return; }
        client.m_handshake.reset(new NetInterfaceHandshake(options, started));
    }
    if (client.m_handshake)
    {
        int32_t handshake = client.m_handshake->progress(deliveryTime());
        if (handshake < 0)
        {
            close(id, NI_TIMEOUT);
            return;
        }
        NetInterfaceFrame hello = {};
        if (client.m_handshake->peekOutput(hello) == NI_READY)
        {
            const int32_t sent = client.m_connection.send(hello);
            if (sent != NI_OK && sent != NI_LIMIT_EXCEEDED)
            {
                close(id, sent);
                return;
            }
            // 服务端 consumeOutput 会直接进入就绪；在提交回复之后、确认握手之前核对截止。
            const uint64_t submitted = deliveryTime();
            handshake = client.m_handshake->progress(submitted);
            if (handshake < 0 || idleExpired(submitted))
            {
                close(id, NI_TIMEOUT);
                return;
            }
            if (sent == NI_OK)
            {
                handshake = client.m_handshake->consumeOutput();
            }
        }
        if (!client.m_ready && handshake == NI_READY)
        {
            uint32_t fields[4] = {};
            uint8_t nonce[16] = {};
            if (client.m_handshake->peerInfo(fields, nonce, client.m_origin.m_device) != NI_READY ||
                NetSenderServiceGatewayHelper::serviceGatewayEntropy(nullptr, reinterpret_cast<uint8_t*>(&client.m_origin.m_endpoint), sizeof(uint64_t)) != 0 ||
                client.m_origin.m_endpoint == 0)
            {
                close(id, NI_INVALID_STATE);
                return;
            }
            client.m_origin.m_platform = fields[0];
            const int32_t configured = client.m_connection.configureCompression(m_compressionTypes.empty() ? nullptr : m_compressionTypes.data(),
                static_cast<uint32_t>(m_compressionTypes.size()), (fields[1] & 8) != 0);
            if (configured != NI_OK)
            {
                close(id, configured);
                return;
            }
            if ((fields[1] & 16) != 0) { client.m_connection.configureCompact(true); }
            const uint64_t prepared = deliveryTime();
            if (prepared >= client.m_handshake->deadlineMs() || idleExpired(prepared))
            {
                close(id, NI_TIMEOUT);
                return;
            }
            client.m_ready = true;
            m_listener->onGatewayClientReady(id, client.m_role, client.m_origin);
        }
        uint64_t decodedBytes = 0;
        for (uint32_t step = 0; step < m_config.m_readFrames && decodedBytes < m_config.m_readBytes && !client.m_closing; ++step)
        {
            const NetInterfaceFrame* borrowed = nullptr;
            const int32_t available = client.m_connection.peek(borrowed);
            if (available < 0) { close(id, available); return; }
            if (available != NI_READY) { break; }
            // 本轮唯一执行者持有帧至consume，直接借用元数据，不逐条构造和复制中转对象。
            const NetInterfaceFrame& frame = *borrowed;
            const uint64_t admitted = deliveryTime();
            if (idleExpired(admitted))
            {
                close(id, NI_TIMEOUT);
                return;
            }
            const int32_t accepted = client.m_handshake->accept(frame, admitted);
            if (accepted < 0) { close(id, accepted); return; }
            if (accepted != NI_OK)
            {
                client.m_connection.consume();
                break;
            }
            if (!client.m_ready) { close(id, NI_PROTOCOL_ERROR); return; }
            if (frame.m_kind == NI_PING || frame.m_kind == NI_PONG)
            {
                NetInterfaceFrame pong = {};
                const int32_t control = NetInterfaceRpc::control(frame, pong);
                if (control < 0) { close(id, control); return; }
                if (control == NI_READY && !client.m_draining)
                {
                    const int32_t sent = client.m_connection.send(pong);
                    if (sent == NI_LIMIT_EXCEEDED) { break; }
                    if (sent != NI_OK) { close(id, sent); return; }
                }
            }
            else
            {
                if (frame.m_productId == 0 || (m_product != 0 && frame.m_productId != m_product))
                {
                    close(id, NI_PROTOCOL_ERROR);
                    return;
                }
                if (client.m_blocked && refusalElapsed(deliveryTime()) >= m_config.m_backpressureMs)
                {
                    close(id, NI_TIMEOUT);
                    return;
                }
                const bool consumed = m_listener->onGatewayClientFrame(id, client.m_role, frame, client.m_origin);
                if (client.m_closing)
                {
                    return;
                }
                if (!consumed)
                {
                    const uint64_t rejected = deliveryTime();
                    if (!client.m_blocked)
                    {
                        client.m_blocked = true;
                        client.m_blockedSince = rejected;
                    }
                    const uint64_t elapsed = refusalElapsed(rejected);
                    if (elapsed >= m_config.m_backpressureMs)
                    {
                        close(id, NI_TIMEOUT);
                        return;
                    }
                    NetExecution::deadline(m_config.m_backpressureMs, elapsed);
                    break;
                }
                client.m_blocked = false;
            }
            decodedBytes += frame.m_payloadSize + 32;
            client.m_connection.consume();
            client.m_lastReceive = (std::max)(admitted, client.m_lastReceive);
            if (step + 1 < m_config.m_readFrames && decodedBytes < m_config.m_readBytes && !client.m_closing)
            {
                // 连续解析已接纳的TLS记录；达到本连接的帧数或字节预算后交还执行者，避免大包饥饿。
                const int32_t buffered = client.m_connection.decodeBuffered();
                const int32_t next = buffered == NI_NEED_MORE ? client.m_connection.progress(deliveryTime()) : buffered;
                if (next < 0 || next == NET_INTERFACE_TLS_CLOSED)
                {
                    close(id, next < 0 ? next : NI_OK);
                    return;
                }
            }
        }
    }
    if (!client.m_closing)
    {
        // 批内已认证明文不重复进入TLS；批结束仍推进新响应和控制帧，不能等待下一次输入。
        const int32_t next = client.m_connection.progress(deliveryTime());
        if (next < 0 || next == NET_INTERFACE_TLS_CLOSED)
        {
            close(id, next < 0 ? next : NI_OK);
            return;
        }
    }
    if (client.m_draining)
    {
        return;
    }
    if (client.m_input.empty() && client.m_credit.pending() != 0 && !client.m_closing && !closing())
    {
        const uint32_t amount = client.m_credit.pending();
        ProtoMessage message;
        message.setKeyValue(NI_GATEWAY_CHANNEL, Variant(NetSenderServiceGatewayHelper::littleEndian(id)));
        message.setKeyValue(NI_GATEWAY_CREDIT_BYTES, Variant(NetSenderServiceGatewayHelper::littleEndian(static_cast<int32_t>(amount))));
        std::string bytes;
        if (!message.toString(bytes)) { close(id, NI_PROTOCOL_ERROR); return; }
        NetInterfaceFrame credit = {};
        credit.m_kind = NI_EVENT;
        credit.m_messageType = NI_GATEWAY_CREDIT;
        credit.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
        credit.m_payloadSize = static_cast<uint32_t>(bytes.size());
        const int32_t sent = m_link.sendControl(m_peer, credit);
        if (sent == NI_OK) { client.m_credit.consume(amount); }
        else if (sent != NI_LIMIT_EXCEEDED) { fail(sent); return; }
    }
    for (uint32_t step = 0; step < m_config.m_writeRecords && !client.m_closing && !closing(); ++step)
    {
        const uint8_t* bytes = nullptr;
        uint32_t size = 0;
        const int32_t pending = client.m_connection.peekOutput(bytes, size);
        if (pending < 0) { close(id, pending); return; }
        if (size == 0 || client.m_credit.available() == 0) { break; }
        NetInterfaceTunnelRecord record = {};
        record.m_kind = NI_TUNNEL_BYTES;
        record.m_product = m_product;
        record.m_channel = id;
        record.m_data = bytes;
        record.m_size = (std::min)((std::min)(size, static_cast<uint32_t>(16384)), client.m_credit.available());
        const int32_t sent = m_link.sendRecord(m_peer, record);
        if (sent == NI_LIMIT_EXCEEDED) { break; }
        if (sent != NI_OK) { fail(sent); return; }
        if (client.m_credit.sent(record.m_size) != NI_OK) { close(id, NI_PROTOCOL_ERROR); return; }
        if (client.m_connection.consumeOutput(record.m_size) < 0) { close(id, NI_INVALID_STATE); return; }
    }
    if (!client.m_closing && !closing())
    {
        const uint64_t at = deliveryTime();
        NetExecution::deadline(m_config.m_idleMs, at >= client.m_lastReceive ? at - client.m_lastReceive : 0);
    }
}

bool NetSenderServiceGatewayState::closing() const
{
    return m_phase == NET_SERVICE_DRAINING || m_phase == NET_SERVICE_CLOSING || m_phase == NET_SERVICE_CLOSED;
}

bool NetSenderServiceGatewayState::poll()
{
    if (m_phase == NET_SERVICE_IDLE || m_phase == NET_SERVICE_CLOSED)
    {
        return false;
    }
    if (m_polling)
    {
        return !closing();
    }
    m_polling = true;
    try
    {
        advance();
    }
    catch (...)
    {
        fail(NI_NO_MEMORY);
    }
    // 关闭记录编码失败后也走本轮无分配回收，不能带着polling标志逃逸。
    collectClosed(NetSenderServiceGatewayHelper::serviceGatewayNow());
    if (closing() && m_clients.empty())
    {
        try
        {
            if (m_outgoing != nullptr)
            {
                m_outgoing->poll();
            }
        }
        catch (...)
        {
            // 出站运输在回调前已解除监听和拥有者借用，保留首次终止原因。
        }
        m_link.shutdown();
        wipePrivateKey();
        m_phase = NET_SERVICE_CLOSED;
        if (m_listener != nullptr)
        {
            try
            {
                m_listener->onGatewayServiceClosed(m_reason);
            }
            catch (...)
            {
                // 唯一终态已经提交，业务回调失败不复活代次或阻止poll退出。
            }
        }
    }
    m_polling = false;
    return m_phase != NET_SERVICE_CLOSED;
}

void NetSenderServiceGatewayState::advance()
{
    m_link.poll();
    // 接收回调会采集更新的活动时间；协议和期限推进必须使用回调结束后的时刻。
    const uint64_t now = NetSenderServiceGatewayHelper::serviceGatewayNow();
    if ((m_phase == NET_SERVICE_AUTHENTICATED || m_phase == NET_SERVICE_REGISTERING) && now >= m_registrationDeadline)
    {
        fail(NI_TIMEOUT);
        return;
    }
    if (m_phase == NET_SERVICE_AUTHENTICATED)
    {
        ProtoMessage ready;
        ready.setKeyValue(NI_GATEWAY_WINDOW, Variant(NetSenderServiceGatewayHelper::littleEndian(static_cast<int32_t>(m_window))));
        ready.setKeyValue(NI_GATEWAY_CAPACITY, Variant(NetSenderServiceGatewayHelper::littleEndian(static_cast<uint64_t>(m_channels))));
        ready.setKeyValue(NI_GATEWAY_WEIGHT, Variant(NetSenderServiceGatewayHelper::littleEndian(static_cast<int32_t>(m_weight))));
        std::string bytes;
        NetInterfaceFrame frame = {};
        frame.m_kind = NI_REQUEST;
        frame.m_requestId = 1;
        frame.m_messageType = NI_GATEWAY_SERVICE_READY;
        if (!ready.toString(bytes)) { fail(NI_PROTOCOL_ERROR); }
        else
        {
            frame.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
            frame.m_payloadSize = static_cast<uint32_t>(bytes.size());
            // 编码和分配属于同一登记期限；只在仍未到期时开始下层提交。
            if (NetSenderServiceGatewayHelper::serviceGatewayNow() >= m_registrationDeadline)
            {
                fail(NI_TIMEOUT);
                return;
            }
            const int32_t sent = m_link.sendControl(m_peer, frame);
            if (sent == NI_OK) { m_phase = NET_SERVICE_REGISTERING; }
            else if (sent != NI_LIMIT_EXCEEDED) { fail(sent); }
        }
    }
    if (m_phase == NET_SERVICE_AUTHENTICATED || m_phase == NET_SERVICE_REGISTERING)
    {
        // 发送登记遇到背压或已发出等待回复，都受最初认证完成时的截止约束。
        NetExecution::deadline(m_registrationDeadline, NetSenderServiceGatewayHelper::serviceGatewayNow());
    }
    if (m_outgoingClose != 0 && !closing())
    {
        const int32_t sent = ServiceGatewayClose(m_link, m_peer, m_outgoingClose, NI_TRUNCATED,
            m_outgoingCloseSince, m_config.m_closeMs, now);
        if (sent == NI_OK)
        {
            m_outgoingClose = m_outgoingCloseSince = 0;
        }
        else if (sent != NI_NEED_MORE)
        {
            fail(sent);
        }
    }
    for (auto& item : m_clients)
    {
        try { pump(item.first, *item.second, now); }
        catch (...) { close(item.first, NI_NO_MEMORY); }
    }
}

void NetSenderServiceGatewayState::collectClosed(uint64_t now)
{
    for (auto item = m_clients.begin(); item != m_clients.end();)
    {
        NetSenderServiceGatewayClient& client = *item->second;
        if (!client.m_closing) { ++item; continue; }
        if (client.m_notifyRemote && !closing())
        {
            int32_t sent = NI_NO_MEMORY;
            try
            {
                sent = ServiceGatewayClose(m_link, m_peer, item->first, client.m_reason, client.m_closeSince, m_config.m_closeMs, now);
            }
            catch (...)
            {
                fail(NI_NO_MEMORY);
            }
            if (sent == NI_NEED_MORE)
            {
                ++item;
                continue;
            }
            if (sent != NI_OK) { fail(sent); }
        }
        const uint64_t id = item->first;
        const int32_t reason = client.m_reason;
        item = m_clients.erase(item);
        try { m_listener->onGatewayClientClosed(id, reason); }
        catch (...) { fail(NI_INVALID_STATE); }
        if (closing())
        {
            // 回调可能刚关闭此前已经略过的活动客户端；本轮收敛后才能析构管理链接。
            item = m_clients.begin();
        }
    }
}