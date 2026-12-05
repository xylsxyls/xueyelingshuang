#include "NetSenderMacro.h"
#include "NetSenderServiceManaged.h"
#include "CSystem/CSystemAPI.h"
#include <algorithm>
#include <cstring>

/** 服务端业务握手使用系统强随机
@param [in] context 忽略
@param [out] output 随机字节
@param [in] size 字节数
@return 0成功
*/
static int32_t ManagedServiceEntropy(void* context, uint8_t* output, uint32_t size)
{
    (void)context;
    return CSystem::secureRandomBytes(output, size) ? 0 : -1;
}

NetSenderServiceManagedPeer::NetSenderServiceManagedPeer() : m_origin(), m_channel(0), m_role(0)
{

}

NetSenderServiceManagedSink::NetSenderServiceManagedSink(NetSenderServiceManaged& owner, bool clients) :
    m_owner(&owner), m_clients(clients)
{

}

int32_t NetSenderServiceManagedSink::send(uint64_t endpoint, const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    return m_owner->enqueue(m_clients, endpoint, frame, origin);
}

void NetSenderServiceManagedSink::close(uint64_t endpoint)
{
    m_owner->closeEndpoint(m_clients, endpoint);
}

NetSenderServiceManaged::NetSenderServiceManaged(NetSenderLocalInbox& inbox, const NetSenderServiceConfig& config,
    const std::vector<uint32_t>& dependencyCompression) :
    m_services(*this, false), m_clients(*this, true), m_config(config), m_dependencyCompression(dependencyCompression), m_roundLeft(),
    m_router(&m_services, &m_clients), m_gateway(inbox), m_listener(nullptr), m_handler(0), m_internalEndpoint(0),
    m_generation(0), m_foreignParent(0), m_retryAt(0), m_internalReceive(0), m_pingAt(0), m_ping(0), m_waitingPong(false), m_retryDelay(config.m_retryInitialMs),
    m_product(0), m_limit(0), m_reason(0), m_started(false), m_stopping(false), m_closed(false), m_polling(false), m_internalClosing(false)
{

}

NetSenderServiceManaged::~NetSenderServiceManaged()
{
    shutdown();
    // 即使只完成部分登记，也必须在网关成员析构前停止路由；路由析构可能回调本对象。
    m_stopping = true;
    m_router.shutdown();
}

int32_t NetSenderServiceManaged::configureQueuePools(const NetBufferPoolConfig& bodies, const LockFreeHashMapPoolConfig& records)
{
    if (m_started || m_closed || m_stopping)
    {
        return NI_INVALID_STATE;
    }
    return m_queue.configurePools(bodies, records);
}

int32_t NetSenderServiceManaged::connect(int32_t pid, uint32_t product, NetInterfaceLinkServiceProof proof, void* context,
    NetSenderServiceListener* listener, uint32_t limit, uint32_t weight, uint32_t channels)
{
    if (m_started || m_closed || listener == nullptr || limit == 0) { return NI_INVALID_ARGUMENT; }
    if (m_queue.status() != NI_OK) { return m_queue.status(); }
    if (m_config.m_configureManaged)
    {
        try
        {
            const int32_t result = m_config.m_configureManaged(m_config.m_context, m_router, m_gateway);
            if (result != NI_OK)
            {
                return result < 0 ? result : NI_INVALID_STATE;
            }
        }
        catch (const std::bad_alloc&)
        {
            return NI_NO_MEMORY;
        }
        catch (...)
        {
            return NI_INVALID_STATE;
        }
    }
    const int32_t registered = m_router.addHandler(product, limit, m_handler);
    if (registered != NI_OK) { return registered; }
    m_product = product;
    m_limit = limit;
    m_started = true;
    const int32_t result = m_gateway.connect(pid, product, proof, context, this, limit, weight, channels);
    if (result != NI_OK)
    {
        m_started = false;
        m_closed = true;
        m_router.shutdown();
        return result;
    }
    m_listener = listener;
    return NI_OK;
}

void NetSenderServiceManaged::onGatewayServiceReady()
{
    if (m_generation != 0 || !CSystem::secureRandomBytes(reinterpret_cast<uint8_t*>(&m_generation), sizeof(m_generation)) ||
        m_generation == 0) { fail(NI_INVALID_STATE); return; }
    m_listener->onServiceReady(m_generation);
}

int32_t NetSenderServiceManaged::attach(uint64_t channel, uint32_t role, const NetInterfaceOrigin& origin, uint64_t& endpoint)
{
    endpoint = 0;
    const auto prior = m_roots.find(origin.m_endpoint);
    if (prior != m_roots.end())
    {
        const auto existing = m_peers.find(prior->second);
        if (existing == m_peers.end() || existing->second.m_channel != channel || existing->second.m_role != role ||
            existing->second.m_origin.m_platform != origin.m_platform ||
            std::memcmp(existing->second.m_origin.m_device, origin.m_device, sizeof(origin.m_device)) != 0)
        {
            return NI_PROTOCOL_ERROR;
        }
        endpoint = prior->second;
        return NI_OK;
    }
    uint32_t fields[4] = {};
    if (m_gateway.clientInfo(channel, fields) != NI_READY) { return NI_INVALID_STATE; }
    if (m_product == 0) { fields[0] = origin.m_platform; }
    return addPeer(channel, role, origin, fields, endpoint);
}

int32_t NetSenderServiceManaged::addPeer(uint64_t channel, uint32_t role, const NetInterfaceOrigin& origin,
    const uint32_t fields[4], uint64_t& endpoint)
{
    endpoint = 0;
    uint64_t created = 0;
    int32_t result = m_router.addClient(origin, fields, created);
    if (result != NI_OK)
    {
        return result;
    }
    NetSenderServiceManagedPeer peer;
    peer.m_channel = channel;
    peer.m_role = role;
    peer.m_origin = origin;
    bool insertedPeer = false;
    try
    {
        insertedPeer = m_peers.insert(std::make_pair(created, peer)).second;
        if (!insertedPeer || !m_roots.insert(std::make_pair(origin.m_endpoint, created)).second)
        {
            result = NI_INVALID_STATE;
        }
    }
    catch (...)
    {
        result = NI_NO_MEMORY;
    }
    if (result != NI_OK)
    {
        if (insertedPeer)
        {
            m_peers.erase(created);
        }
        // 尚未公开的端点不再接收业务；关闭队列无分配，正常poll回收其路由资源。
        m_router.closeEndpoint(created, result);
        return result;
    }
    endpoint = created;
    return result;
}

void NetSenderServiceManaged::onGatewayClientReady(uint64_t channel, uint32_t role, const NetInterfaceOrigin& origin)
{
    if (m_product == 0)
    {
        if (role != NI_LINK_SERVICE) { m_gateway.close(channel, NI_PROTOCOL_ERROR); }
        return;
    }
    uint64_t endpoint = 0;
    const int32_t result = attach(channel, role, origin, endpoint);
    if (result != NI_OK) { m_gateway.close(channel, result); }
}

bool NetSenderServiceManaged::onGatewayClientFrame(uint64_t channel, uint32_t role, const NetInterfaceFrame& frame,
    const NetInterfaceOrigin& direct)
{
    const uint64_t receivedAt = m_product == 0 && frame.m_kind == NI_REQUEST ? NetInterface::monotonicMilliseconds() : UINT64_MAX;
    m_foreignParent = 0;
    NetInterfaceOrigin origin = direct;
    NetInterfaceFrame business = frame;
    NetSenderServiceQueueScratch storage;
    std::vector<uint8_t>& localRequest = storage.m_request;
    uint64_t endpoint = 0;
    if (m_product == 0)
    {
        if (role != NI_LINK_SERVICE || NetInterfaceService::unwrap(frame, origin, business) != NI_OK)
        {
            m_gateway.close(channel, NI_PROTOCOL_ERROR);
            return true;
        }
        if (business.m_kind == NI_EVENT && business.m_messageType == NET_INTERFACE_SERVICE_ROOT_CLOSED)
        {
            const auto root = m_roots.find(origin.m_endpoint);
            if (business.m_payloadSize != 0 || business.m_requestId != 0) { m_gateway.close(channel, NI_PROTOCOL_ERROR); return true; }
            if (root == m_roots.end()) { return true; }
            const uint64_t closed = root->second;
            const auto peer = m_peers.find(closed);
            if (peer == m_peers.end() || peer->second.m_channel != channel) { m_gateway.close(channel, NI_PROTOCOL_ERROR); return true; }
            m_roots.erase(root);
            m_peers.erase(peer);
            m_router.closeEndpoint(closed, NI_TRUNCATED);
            return true;
        }
        if (business.m_kind == NI_REQUEST)
        {
            NetInterfaceRpcView rpc = {};
            if (NetInterfaceRpc::parse(business, rpc) != NI_OK || rpc.m_parent == 0)
            {
                m_gateway.close(channel, NI_PROTOCOL_ERROR);
                return true;
            }
            m_foreignParent = rpc.m_parent;
            localRequest.resize(business.m_payloadSize);
            uint32_t required = 0;
            if (NetInterfaceRpc::encode(NI_REQUEST, rpc.m_value, 0, rpc.m_data, rpc.m_size, localRequest.data(),
                static_cast<uint32_t>(localRequest.size()), required) != NI_OK) { fail(NI_PROTOCOL_ERROR); return true; }
            business.m_payload = localRequest.data();
        }
        else if (m_roots.count(origin.m_endpoint) == 0) { return true; }
    }
    const int32_t attached = attach(channel, role, origin, endpoint);
    if (attached != NI_OK) { m_foreignParent = 0; m_gateway.close(channel, attached); return true; }
    const int32_t accepted = m_router.receiveClientAt(endpoint, business, receivedAt);
    m_foreignParent = 0;
    return accepted != NI_LIMIT_EXCEEDED || (business.m_kind != NI_DATA && business.m_kind != NI_DATA_ACK && business.m_kind != NI_EVENT);
}

void NetSenderServiceManaged::onGatewayClientClosed(uint64_t channel, int32_t reason)
{
    // 路由容量可增长；在回调前从两张索引摘除当前记录，下一次按键续查。
    auto found = m_peers.begin();
    while (found != m_peers.end())
    {
        if (found->second.m_channel != channel)
        {
            ++found;
            continue;
        }
        const uint64_t id = found->first;
        if (m_product != 0 && m_internalEndpoint != 0 && !m_internalClosing && !m_stopping)
        {
            NetInterfaceFrame close = {};
            close.m_kind = NI_EVENT;
            close.m_productId = m_product;
            close.m_messageType = NET_INTERFACE_SERVICE_ROOT_CLOSED;
            const int32_t inserted = push(2, m_internalEndpoint, close, found->second.m_origin);
            if (inserted != NI_OK)
            {
                stopInternal(inserted);
            }
        }
        m_roots.erase(found->second.m_origin.m_endpoint);
        m_peers.erase(found);
        m_router.closeEndpoint(id, reason);
        found = m_peers.upper_bound(id);
    }
}

void NetSenderServiceManaged::onGatewayServiceClosed(int32_t reason)
{
    if (m_closed) { return; }
    if (m_reason != 0) { reason = m_reason; }
    m_stopping = true;
    m_reason = reason;
    stopInternal(reason);
    m_router.shutdown();
    m_queue.clear();
    m_generation = 0;
    m_closed = true;
    if (m_listener != nullptr) { m_listener->onServiceClosed(reason); }
}

int32_t NetSenderServiceManaged::push(uint32_t lane, uint64_t endpoint,
    const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    return m_queue.push(lane, endpoint, frame, origin, NetInterface::monotonicMilliseconds());
}

int32_t NetSenderServiceManaged::enqueue(bool clients, uint64_t endpoint, const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    if (m_stopping || m_closed) { return NI_INVALID_STATE; }
    if (clients) { return push(1, endpoint, frame, origin); }
    if (endpoint == m_internalEndpoint && endpoint != 0) { return push(2, endpoint, frame, origin); }
    if (endpoint != m_handler) { return NI_NOT_FOUND; }
    if (m_product == 0 && frame.m_kind == NI_REQUEST && m_foreignParent != 0)
    {
        const uint64_t queuedAt = NetInterface::monotonicMilliseconds();
        NetInterfaceRpcView rpc = {};
        if (NetInterfaceRpc::parse(frame, rpc) != NI_OK)
        {
            return NI_PROTOCOL_ERROR;
        }
        NetSenderServiceQueueScratch storage;
        std::vector<uint8_t>& bytes = storage.m_request;
        bytes.resize(frame.m_payloadSize);
        uint32_t required = 0;
        if (NetInterfaceRpc::encode(NI_REQUEST, rpc.m_value, m_foreignParent, rpc.m_data, rpc.m_size, bytes.data(),
            static_cast<uint32_t>(bytes.size()), required) != NI_OK) { return NI_PROTOCOL_ERROR; }
        NetInterfaceFrame adjusted = frame;
        adjusted.m_payload = bytes.data();
        return m_queue.push(0, endpoint, adjusted, origin, queuedAt);
    }
    return push(0, endpoint, frame, origin);
}

void NetSenderServiceManaged::closeEndpoint(bool clients, uint64_t endpoint)
{
    if (m_stopping || m_closed) { return; }
    if (clients)
    {
        const auto found = m_peers.find(endpoint);
        if (found != m_peers.end()) { m_gateway.close(found->second.m_channel, NI_TRUNCATED); }
    }
    else if (endpoint == m_internalEndpoint) { stopInternal(NI_TRUNCATED); }
    else if (endpoint == m_handler) { fail(NI_PROTOCOL_ERROR); }
}

void NetSenderServiceManaged::onReady(uint64_t peer)
{
    const uint64_t started = NetInterface::monotonicMilliseconds();
    if (peer != 1 || m_internalHandshake) { stopInternal(NI_PROTOCOL_ERROR); return; }
    NetInterfaceHandshakeOptions options = {};
    options.m_platform = 1;
    options.m_capabilities = m_config.m_dependencyCapabilities;
    options.m_maxRequests = m_limit;
    options.m_maxChunk = m_config.m_dependencyChunk;
    options.m_timeoutMs = m_config.m_dependencyHandshakeMs;
    if (ManagedServiceEntropy(nullptr, options.m_nonce, sizeof(options.m_nonce)) != 0 ||
        ManagedServiceEntropy(nullptr, options.m_device, sizeof(options.m_device)) != 0) { stopInternal(NI_INVALID_STATE); return; }
    m_internalReceive = started;
    m_pingAt = m_internalReceive;
    m_ping = 0;
    m_waitingPong = false;
    m_internalHandshake.reset(new NetInterfaceHandshake(options, started));
    // TLS就绪之后的随机准备和分配均计入原期限，禁止超时后再输出HELLO。
    const int32_t status = m_internalHandshake->progress(NetInterface::monotonicMilliseconds());
    if (status < 0)
    {
        stopInternal(status);
    }
}

bool NetSenderServiceManaged::onFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (peer != 1 || m_internalClosing || !m_internalHandshake) { return true; }
    const uint64_t now = NetInterface::monotonicMilliseconds();
    if (dependencyExpired(now))
    {
        stopInternal(NI_TIMEOUT);
        return true;
    }
    const int32_t accepted = m_internalHandshake->accept(frame, now);
    if (accepted < 0) { stopInternal(accepted); return true; }
    if (accepted != NI_OK)
    {
        m_internalReceive = now;
    }
    if (accepted == NI_READY)
    {
        // 同一次 poll 可紧接 HELLO_REPLY 交付首个业务帧，须先发布协商格式和实际路由。
        uint32_t fields[4] = {};
        uint8_t nonce[16] = {}, device[16] = {};
        if (m_internalHandshake->peerInfo(fields, nonce, device) != NI_READY)
        {
            stopInternal(NI_PROTOCOL_ERROR);
            return true;
        }
        const uint64_t deadline = m_internalHandshake->deadlineMs();
        int32_t result = m_internalChannel->configureCompression(1, m_dependencyCompression.empty() ? nullptr : m_dependencyCompression.data(),
            static_cast<uint32_t>(m_dependencyCompression.size()), (fields[1] & 8) != 0);
        if (m_internalClosing || m_stopping || m_closed) { return true; }
        if (result == NI_OK && NetInterface::monotonicMilliseconds() >= deadline) { result = NI_TIMEOUT; }
        if (result == NI_OK)
        {
            if ((fields[1] & 16) != 0) { result = m_internalChannel->configureCompact(1, true); }
        }
        if (m_internalClosing || m_stopping || m_closed) { return true; }
        if (result == NI_OK && NetInterface::monotonicMilliseconds() >= deadline) { result = NI_TIMEOUT; }
        if (result == NI_OK)
        {
            result = m_router.addService(0, true, m_limit, m_internalEndpoint);
        }
        // 实际池增长也计入固定握手期限；关闭路径会撤下刚登记的内部端点。
        if (result == NI_OK && NetInterface::monotonicMilliseconds() >= deadline) { result = NI_TIMEOUT; }
        if (result != NI_OK)
        {
            stopInternal(result);
        }
        else
        {
            m_retryDelay = m_config.m_retryInitialMs;
        }
        return true;
    }
    if (accepted != NI_OK) { return true; }
    if (frame.m_kind == NI_PING || frame.m_kind == NI_PONG)
    {
        NetInterfaceFrame pong = {};
        const int32_t result = NetInterfaceRpc::control(frame, pong);
        if (result < 0 || (frame.m_kind == NI_PONG && (!m_waitingPong || frame.m_requestId != m_ping)))
        {
            stopInternal(NI_PROTOCOL_ERROR);
            return true;
        }
        if (frame.m_kind == NI_PONG)
        {
            m_internalReceive = now;
            m_waitingPong = false;
            m_pingAt = now;
            return true;
        }
        const int32_t sent = m_internalChannel->send(1, pong);
        if (sent == NI_LIMIT_EXCEEDED) { return false; }
        if (sent == NI_OK)
        {
            m_internalReceive = now;
        }
        else
        {
            stopInternal(sent);
        }
        return true;
    }
    if (m_internalEndpoint == 0) { stopInternal(NI_PROTOCOL_ERROR); return true; }
    NetInterfaceOrigin origin = {};
    NetInterfaceFrame business = {};
    if (NetInterfaceService::unwrap(frame, origin, business) != NI_OK)
    {
        stopInternal(NI_PROTOCOL_ERROR); return true;
    }
    if (business.m_kind == NI_EVENT && !(business.m_messageType == NI_FILE_CANCEL && business.m_payloadSize >= 4 &&
        std::memcmp(business.m_payload, "NFN2", 4) == 0))
    {
        NetInterfaceEventView view = {};
        if (NetInterfaceEvent::parse(business, view) != NI_OK ||
            (view.m_flags == 0 && (origin.m_endpoint == 0 || view.m_target != origin.m_endpoint)))
        {
            stopInternal(NI_PROTOCOL_ERROR);
            return true;
        }
    }
    const int32_t result = routeServiceFrame(m_internalEndpoint, business);
    if (result == NI_LIMIT_EXCEEDED && (business.m_kind == NI_EVENT || business.m_kind == NI_DATA || business.m_kind == NI_DATA_ACK)) { return false; }
    if (result < 0) { stopInternal(result); }
    else
    {
        m_internalReceive = now;
    }
    return true;
}

void NetSenderServiceManaged::onClosed(uint64_t peer, int32_t reason, int32_t detail)
{
    (void)peer;
    (void)detail;
    stopInternal(reason);
}

void NetSenderServiceManaged::stopInternal(int32_t reason)
{
    if (m_internalClosing) { return; }
    m_internalClosing = true;
    const uint64_t endpoint = m_internalEndpoint;
    m_internalEndpoint = 0;
    if (endpoint != 0) { m_router.closeEndpoint(endpoint, reason); }
    m_queue.clear(2);
    if (m_internalChannel) { m_internalChannel->close(1, reason); }
}

bool NetSenderServiceManaged::dependencyExpired(uint64_t now) const
{
    return now - m_internalReceive >= m_config.m_idleMs || (m_waitingPong && now - m_pingAt >= m_config.m_idleMs);
}

void NetSenderServiceManaged::pumpInternal()
{
    if (m_product == 0 || m_stopping || m_generation == 0) { return; }
    if (m_internalChannel && !m_internalClosing) { m_internalChannel->poll(); }
    const uint64_t now = NetInterface::monotonicMilliseconds();
    if (m_internalClosing)
    {
        if (m_internalChannel) { m_internalChannel->shutdown(); }
        m_internalHandshake.reset();
        m_internalChannel.reset();
        m_internalTransport.reset();
        m_internalClosing = false;
        m_retryAt = now > UINT64_MAX - m_retryDelay ? UINT64_MAX : now + m_retryDelay;
        m_retryDelay += (std::min)(m_retryDelay, m_config.m_retryMaximumMs - m_retryDelay);
    }
    if (!m_internalChannel && now < m_retryAt)
    {
        NetExecution::deadline(m_retryAt, now);
        return;
    }
    /** 标记本代内部通道关闭并通知执行者继续，下一轮释放通道和启动退避计时
    @param [in] reason 传给内部通道的关闭原因
    */
    const auto retire = [this](int32_t reason) { stopInternal(reason); NetExecution::progress(); };
    if (!m_internalChannel)
    {
        m_internalTransport.reset(new NetSenderServiceOutgoingTransport(m_gateway));
        m_internalChannel.reset(new NetGatewayClientChannel(0, m_internalTransport.get()));
        if (m_config.m_configureDependency)
        {
            int32_t result = NI_INVALID_STATE;
            try
            {
                result = m_config.m_configureDependency(m_config.m_context, *m_internalChannel);
            }
            catch (const std::bad_alloc&)
            {
                result = NI_NO_MEMORY;
            }
            catch (...)
            {
                result = NI_INVALID_STATE;
            }
            if (result != NI_OK)
            {
                retire(result < 0 ? result : NI_INVALID_STATE);
                return;
            }
        }
        NetInterfaceTlsOptions tls = {};
        tls.entropy = CSystem::secureRandomBytesCallback;
        tls.handshakeTimeoutMs = m_config.m_dependencyTlsMs;
        uint64_t peer = 0;
        const int32_t connected = m_internalChannel->connect("local", 1, tls, this, peer);
        if (connected != NI_OK)
        {
            retire(connected);
            return;
        }
    }
    if (m_internalClosing || !m_internalHandshake)
    {
        return;
    }
    const int32_t status = m_internalHandshake->progress(now);
    if (status < 0 || dependencyExpired(now))
    {
        retire(status < 0 ? status : NI_TIMEOUT);
        return;
    }
    NetInterfaceFrame hello = {};
    if (m_internalHandshake->peekOutput(hello) == NI_READY)
    {
        const int32_t sent = m_internalChannel->send(1, hello);
        if (sent == NI_OK) { m_internalHandshake->consumeOutput(); }
        else if (sent != NI_LIMIT_EXCEEDED)
        {
            retire(sent);
            return;
        }
    }
    if (m_internalEndpoint != 0 && !m_waitingPong && now - m_pingAt >= m_config.m_heartbeatMs)
    {
        NetInterfaceFrame ping = {};
        ping.m_kind = NI_PING;
        ping.m_requestId = m_ping + 1;
        if (ping.m_requestId == 0)
        {
            retire(NI_LIMIT_EXCEEDED);
            return;
        }
        const int32_t sent = m_internalChannel->send(1, ping);
        if (sent == NI_OK)
        {
            ++m_ping;
            m_pingAt = now;
            m_waitingPong = true;
        }
        else if (sent != NI_LIMIT_EXCEEDED)
        {
            retire(sent);
            return;
        }
    }
    const uint64_t at = NetInterface::monotonicMilliseconds();
    NetExecution::deadline(m_config.m_idleMs, at - m_internalReceive);
    if (m_waitingPong)
    {
        NetExecution::deadline(m_config.m_idleMs, at - m_pingAt);
    }
    else if (m_internalEndpoint != 0 && now - m_pingAt < m_config.m_heartbeatMs)
    {
        // 已到发送时刻但被下层拒收的 PING，等待容量变化或空闲超时。
        NetExecution::deadline(m_config.m_heartbeatMs, at - m_pingAt);
    }
}

uint64_t NetSenderServiceManaged::queueTarget(const NetSenderServiceManagedFrame& frame, uint32_t kind) const
{
    if (kind == 0) { return frame.m_origin.m_endpoint; }
    if (kind != 1) { return frame.m_endpoint; }
    if (frame.m_channel != 0) { return frame.m_channel; }
    const auto found = m_peers.find(frame.m_endpoint);
    return found == m_peers.end() ? 0 : found->second.m_channel;
}

void NetSenderServiceManaged::pumpQueue(uint32_t kind)
{
    const uint32_t queued = m_queue.size(kind);
    std::vector<uint64_t>& blocked = m_blockedTargets[kind];
    if (m_roundLeft[kind] == 0 || queued == 0)
    {
        blocked.clear();
        m_roundLeft[kind] = queued;
    }
    uint32_t budget = (std::min)(m_roundLeft[kind], m_config.m_queueBudget);
    while (m_queue.size(kind) != 0 && !m_stopping)
    {
        uint32_t selected = m_queue.first(kind);
        uint64_t earliestBlocked = 0;
        while (selected != UINT32_MAX)
        {
            const NetSenderServiceManagedFrame* candidate = m_queue.get(selected);
            if (candidate == nullptr)
            {
                fail(NI_INVALID_STATE);
                return;
            }
            const uint64_t target = queueTarget(*candidate, kind);
            if (std::find(blocked.begin(), blocked.end(), target) == blocked.end())
            {
                break;
            }
            if (candidate->m_deliveryDeadline != 0 && (!earliestBlocked || candidate->m_deliveryDeadline < earliestBlocked))
            {
                earliestBlocked = candidate->m_deliveryDeadline;
            }
            selected = candidate->m_next;
        }
        if (selected == UINT32_MAX)
        {
            m_roundLeft[kind] = 0;
            if (earliestBlocked)
            {
                NetExecution::deadline(earliestBlocked, NetInterface::monotonicMilliseconds());
            }
            else
            {
                // 拒收的前项已在本轮结束；同来源的后继可在下一轮开始时交付。
                NetExecution::progress();
            }
            break;
        }
        if (budget == 0)
        {
            // 确有可交付的来源；本轮只受预算限制，宿主无需等待新的运输事件。
            NetExecution::progress();
            break;
        }
        --budget;
        --m_roundLeft[kind];
        const uint64_t now = NetInterface::monotonicMilliseconds();
        NetSenderServiceManagedFrame* item = m_queue.borrow(selected);
        if (item == nullptr)
        {
            fail(NI_INVALID_STATE);
            return;
        }
        // 借用仍占用共享额度；回调重入填满、清理、失败或提前返回均不能释放其正文。
        NetSenderServiceQueueLoan loan(m_queue, selected);
        NetSenderServiceQueueScratch storage;
        NetInterfaceFrame frame = {};
        const int32_t available = item->view(now, frame, storage.m_request);
        if (available == NI_TIMEOUT) { continue; }
        if (available != NI_READY) { fail(available); return; }
        // 请求准备及NOI2封装均消耗原始预算；交付前只刷新16字节请求头，不再复制正文。
        /** 更新请求剩余期限并检查投递背压；非请求且未背压时不额外读钟
        @param [out] request 已准备的可写 16 字节 NRP2 头；非请求时不写入
        @return NI_OK 可交付，NI_TIMEOUT 请求过期，NI_LIMIT_EXCEEDED 投递期限已到，
        其余返回协议或编码错误
        */
        const auto prepare = [item, &frame](uint8_t* request) -> int32_t {
            if (frame.m_kind != NI_REQUEST && item->m_deliveryDeadline == 0) { return NI_OK; }
            const uint64_t at = NetInterface::monotonicMilliseconds();
            if (frame.m_kind == NI_REQUEST)
            {
                NetInterfaceFrame original = item->m_frame;
                original.m_payload = item->m_bytes.data();
                NetInterfaceRpcView rpc = {};
                if (NetInterfaceRpc::parse(original, rpc) != NI_OK || at < item->m_created)
                {
                    return NI_PROTOCOL_ERROR;
                }
                if (at - item->m_created >= rpc.m_value) { return NI_TIMEOUT; }
                uint32_t required = 0;
                const int32_t encoded = NetInterfaceRpc::encode(NI_REQUEST,
                    rpc.m_value - static_cast<uint32_t>(at - item->m_created), rpc.m_parent,
                    nullptr, 0, request, 16, required);
                if (encoded != NI_OK) { return encoded; }
            }
            return item->m_deliveryDeadline != 0 && at >= item->m_deliveryDeadline ? NI_LIMIT_EXCEEDED : NI_OK;
        };
        int32_t result = NI_OK;
        if (kind == 0)
        {
            result = prepare(storage.m_request.data());
            if (result == NI_TIMEOUT) { continue; }
            if (result != NI_OK && result != NI_LIMIT_EXCEEDED) { fail(result); return; }
            if (result == NI_OK)
            {
                result = m_listener->onServiceFrame(frame, item->m_origin) ? NI_OK : NI_LIMIT_EXCEEDED;
            }
            if (result == NI_LIMIT_EXCEEDED)
            {
                blocked.push_back(item->m_origin.m_endpoint);
            }
        }
        else if (kind == 1)
        {
            const auto found = m_peers.find(item->m_endpoint);
            if (item->m_channel == 0 && found == m_peers.end()) { continue; }
            const uint64_t channel = item->m_channel != 0 ? item->m_channel : found->second.m_channel;
            std::vector<uint8_t>& event = storage.m_event;
            if (m_product == 0 && item->m_channel == 0 && frame.m_kind == NI_EVENT &&
                !(frame.m_messageType == NI_FILE_CANCEL && frame.m_payloadSize >= 4 && std::memcmp(frame.m_payload, "NFN2", 4) == 0))
            {
                uint32_t required = 0;
                if (NetInterfaceEvent::encode(item->m_origin.m_endpoint, 0, frame.m_payload, frame.m_payloadSize,
                    nullptr, 0, required) != NI_BUFFER_TOO_SMALL) { fail(NI_PROTOCOL_ERROR); return; }
                event.resize(required);
                if (NetInterfaceEvent::encode(item->m_origin.m_endpoint, 0, frame.m_payload, frame.m_payloadSize,
                    event.data(), required, required) != NI_OK) { fail(NI_PROTOCOL_ERROR); return; }
                frame.m_payload = event.data();
                frame.m_payloadSize = required;
            }
            if (m_product != 0 && frame.m_productId == 0 && frame.m_kind == NI_EVENT) { frame.m_productId = m_product; }
            std::vector<uint8_t>& wrapped = storage.m_wrapped;
            if (m_product == 0)
            {
                uint32_t required = 0;
                wrapped.resize(frame.m_payloadSize + 32);
                result = NetInterfaceService::wrap(item->m_origin, frame.m_payload, frame.m_payloadSize, wrapped.data(),
                    static_cast<uint32_t>(wrapped.size()), required);
                if (result != NI_OK) { fail(result); return; }
                frame.m_payload = wrapped.data();
                frame.m_payloadSize = required;
            }
            result = prepare(m_product == 0 ? wrapped.data() + 32 : storage.m_request.data());
            if (result == NI_TIMEOUT) { continue; }
            if (result != NI_OK && result != NI_LIMIT_EXCEEDED) { fail(result); return; }
            if (result == NI_OK) { result = m_gateway.send(channel, frame); }
            if (result == NI_LIMIT_EXCEEDED)
            {
                blocked.push_back(channel);
            }
            if (result != NI_OK && result != NI_LIMIT_EXCEEDED) { m_gateway.close(channel, result); }
        }
        else
        {
            if (m_internalEndpoint == 0 || item->m_endpoint != m_internalEndpoint || !m_internalChannel) { continue; }
            std::vector<uint8_t>& wrapped = storage.m_wrapped;
            wrapped.resize(frame.m_payloadSize + 32);
            uint32_t required = 0;
            result = NetInterfaceService::wrap(item->m_origin, frame.m_payload, frame.m_payloadSize, wrapped.data(),
                static_cast<uint32_t>(wrapped.size()), required);
            if (result != NI_OK) { stopInternal(result); return; }
            frame.m_payload = wrapped.data();
            frame.m_payloadSize = required;
            result = prepare(wrapped.data() + 32);
            if (result == NI_TIMEOUT) { continue; }
            if (result != NI_OK && result != NI_LIMIT_EXCEEDED) { fail(result); return; }
            if (result == NI_OK) { result = m_internalChannel->send(1, frame); }
            if (result != NI_OK && result != NI_LIMIT_EXCEEDED) { stopInternal(result); }
        }
        if (m_stopping || m_closed) { return; }
        if (result == NI_LIMIT_EXCEEDED)
        {
            const uint64_t rejected = NetInterface::monotonicMilliseconds();
            if (item->m_deliveryDeadline == 0)
            {
                item->m_deliveryDeadline = rejected > UINT64_MAX - m_config.m_backpressureMs ? UINT64_MAX : rejected + m_config.m_backpressureMs;
            }
            if (rejected >= item->m_deliveryDeadline)
            {
                const uint64_t endpoint = item->m_endpoint;
                const bool routed = kind == 1 && item->m_channel == 0;
                const uint64_t channel = kind == 1 ? queueTarget(*item, kind) : 0;
                // 回调借用已结束；先归还原项额度，再产生它的BUSY或关闭结果。
                loan.release();
                if (kind == 2) { stopInternal(NI_TIMEOUT); }
                else if (kind == 1)
                {
                    // 路由的 close 回调没有原因参数；先让物理通道保存实际超时。
                    m_gateway.close(channel, NI_TIMEOUT);
                    if (routed)
                    {
                        m_router.closeEndpoint(endpoint, NI_TIMEOUT);
                    }
                }
                else if (frame.m_kind == NI_REQUEST)
                {
                    // No callback accepted this request, so report BUSY for it
                    // instead of tearing down every client of the service.
                    uint8_t bytes[16] = {};
                    uint32_t required = 0;
                    if (NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_BUSY, 0, nullptr, 0, bytes, sizeof(bytes), required) != NI_OK)
                    {
                        fail(NI_PROTOCOL_ERROR); return;
                    }
                    NetInterfaceFrame response = frame;
                    response.m_kind = NI_RESPONSE;
                    response.m_payload = bytes;
                    response.m_payloadSize = required;
                    const int32_t rejected = m_router.receiveService(m_handler, response);
                    if (rejected != NI_OK) { fail(rejected); return; }
                }
                else { fail(NI_TIMEOUT); }
            }
            else
            {
                NetExecution::deadline(item->m_deliveryDeadline, rejected);
                if (!loan.restore())
                {
                    fail(NI_INVALID_STATE);
                    return;
                }
                if (kind == 2) { break; }
            }
        }
    }
}

int32_t NetSenderServiceManaged::configureCompression(const uint32_t* types, uint32_t count)
{
    return m_gateway.configureCompression(types, count);
}

int32_t NetSenderServiceManaged::send(const NetInterfaceFrame& frame)
{
    if (frame.m_kind == NI_EVENT)
    {
        NetInterfaceEventView event = {};
        if (NetInterfaceEvent::parse(frame, event) == NI_OK && event.m_flags == 0 && m_roots.count(event.m_target) == 0)
        {
            // Public sends can report a missing target. Incoming delayed events
            // still use the router's harmless stale-event discard semantics.
            return NI_NOT_FOUND;
        }
    }
    if (endpoint() == 0) { return NI_INVALID_STATE; }
    const int32_t result = routeServiceFrame(m_handler, frame);
    if (result == NI_OK)
    {
        // 宿主可能已推进本服务，再从其他运输的回调提交。整次路由成功后通知执行者。
        NetExecution::progress();
    }
    return result;
}

int32_t NetSenderServiceManaged::routeServiceFrame(uint64_t source, const NetInterfaceFrame& frame)
{
    NetInterfaceEventView event = {};
    if (frame.m_kind != NI_EVENT || NetInterfaceEvent::parse(frame, event) != NI_OK || event.m_flags != 1)
    {
        return m_router.receiveService(source, frame);
    }
    // 唯一执行者一次接纳两端的取消通知和对应广播；本批只向队尾追加 EVENT。
    const uint32_t previous[3] = {m_queue.last(0), m_queue.last(1), m_queue.last(2)};
    int32_t result;
    try
    {
        /** 暂存整批两端取消通知及适用广播，由外层在失败时统一撤回新增队尾
        @param [in] batch 同步借用的完整撤销通知；正文在回调内复制到本地队列
        @return 全部接纳返回 NI_OK，任何投递失败原样返回；分配异常由外层捕获
        */
        result = m_router.revokeFileScope(source, frame, [&](const std::vector<NetEndpointFileRevocation>& batch) -> int32_t {
            for (const auto& item : batch)
            {
                NetInterfaceFrame cancel = {};
                cancel.m_kind = NI_EVENT;
                cancel.m_productId = item.m_product;
                cancel.m_messageType = NI_FILE_CANCEL;
                cancel.m_payload = item.m_payload;
                cancel.m_payloadSize = sizeof(item.m_payload);
                if (item.m_client)
                {
                    cancel.m_requestId = item.m_publicStream;
                    const int32_t sent = enqueue(true, item.m_client, cancel, item.m_origin);
                    if (sent != NI_OK)
                    {
                        return sent;
                    }
                }
                if (item.m_service)
                {
                    cancel.m_requestId = item.m_serviceStream;
                    const int32_t sent = enqueue(false, item.m_service, cancel, item.m_origin);
                    if (sent != NI_OK)
                    {
                        return sent;
                    }
                }
            }
            if (source == m_handler && m_product == 0)
            {
                std::set<uint64_t> channels;
                for (const auto& peer : m_peers)
                {
                    if (event.m_target == 0 || event.m_target == peer.second.m_origin.m_endpoint)
                    {
                        channels.insert(peer.second.m_channel);
                    }
                }
                for (uint64_t channel : channels)
                {
                    const int32_t sent = push(1, 0, frame, NetInterfaceOrigin());
                    if (sent != NI_OK)
                    {
                        return sent;
                    }
                    m_queue.get(m_queue.last(1))->m_channel = channel;
                }
            }
            return NI_OK;
        });
    }
    catch (const std::bad_alloc&)
    {
        result = NI_NO_MEMORY;
    }
    catch (...)
    {
        result = NI_INVALID_STATE;
    }
    if (result != NI_OK)
    {
        for (uint32_t lane = 0; lane < 3; ++lane)
        {
            while (m_queue.last(lane) != previous[lane])
            {
                m_queue.release(m_queue.last(lane));
            }
        }
    }
    return result;
}

void NetSenderServiceManaged::fail(int32_t reason)
{
    if (m_stopping || m_closed) { return; }
    m_stopping = true;
    m_reason = reason;
    m_gateway.shutdown();
}

bool NetSenderServiceManaged::poll()
{
    if (!m_started || m_closed) { return false; }
    if (m_polling) { return !m_stopping; }
    m_polling = true;
    try
    {
        m_gateway.poll();
        if (!m_stopping && !m_closed)
        {
            pumpInternal();
            m_router.poll();
            pumpQueue(0);
            pumpQueue(2);
            pumpQueue(1);
        }
    }
    catch (...) { fail(NI_NO_MEMORY); }
    m_polling = false;
    return !m_closed;
}

void NetSenderServiceManaged::shutdown()
{
    if (!m_started || m_closed) { return; }
    fail(0);
    if (!m_polling) { poll(); }
    if (m_internalChannel) { m_internalChannel->shutdown(); }
    m_internalHandshake.reset();
    m_internalChannel.reset();
    m_internalTransport.reset();
    m_router.shutdown();
}

uint64_t NetSenderServiceManaged::endpoint() const
{
    return !m_stopping && !m_closed ? m_generation : 0;
}