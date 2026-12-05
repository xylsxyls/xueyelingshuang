#include "NetSenderLinkState.h"
#include "NetSenderMacro.h"
#include "CSystem/CSystemAPI.h"

/** 空随机回调仅使用系统强随机，不退回普通伪随机
@param [in] context 忽略
@param [out] output 输出
@param [in] size 字节数
@return 0成功，否则失败
*/
static int32_t SenderLinkEntropy(void* context, uint8_t* output, uint32_t size)
{
    (void)context;
    return CSystem::secureRandomBytes(output, size) ? 0 : -1;
}

NetSenderLinkPeer::NetSenderLinkPeer(const NetInterfaceLinkOptions& options, const NetInterfaceLinkPools& pools) : m_link(options, pools), m_handshakeDeadline(0), m_connected(false),
    m_announced(false), m_closing(false), m_closed(false), m_pendingRecords(0), m_waitingClose(false), m_inputDeadline(0), m_reason(0)
{

}

/** 按实际连接记录槽大小设置默认存储，不限制每秒连接数
@return 初始化前可替换的真实池配置
*/
static LockFreeHashMapPoolConfig NetSenderLinkPeerPool()
{
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 128;
    config.maximumCapacity = 8388608 / sizeof(LockFreeHashMapPoolSlot<NetObjectPoolItem<NetSenderLinkPeer>>);
    config.directoryCapacity = 128;
    config.lookupCacheCapacity = 0;
    return config;
}

NetSenderLinkState::NetSenderLinkState(NetSenderLocalInbox& inbox) : m_raw(inbox),
    m_linkPools(new NetInterfaceLinkPools()), m_steps(64), m_backpressureMs(5000), m_listener(nullptr), m_options(),
    m_peerPool(new NetObjectPool<NetSenderLinkPeer>(NetSenderLinkPeerPool())), m_started(false), m_stopping(false), m_polling(false)
{

}

NetSenderLinkState::~NetSenderLinkState()
{
    wipePrivateKey();
}

void NetSenderLinkState::wipePrivateKey()
{
    m_options.m_tls.privateKey = nullptr;
    m_options.m_tls.privateKeySize = 0;
    if (!m_privateKey.empty())
    {
        NetInterface::wipe(m_privateKey.data(), static_cast<uint32_t>(m_privateKey.size()));
        m_privateKey.clear();
    }
}

int32_t NetSenderLinkState::configure(const NetInterfaceLinkOptions& options, NetLinkTransportListener* listener)
{
    if (m_started || m_stopping || listener == nullptr) { return NI_INVALID_ARGUMENT; }
    // 默认池也可能初始化失败；先返回原错误，不能发布一个永远无法接纳连接的监听。
    if (m_peerPool->status() != NI_OK) { return m_peerPool->status(); }
    m_started = true;
    m_options = options;
    if (m_options.m_tls.entropy == nullptr)
    {
        m_options.m_tls.entropy = SenderLinkEntropy;
        m_options.m_tls.entropyContext = nullptr;
    }
    try
    {
        NetInterfaceLink validation(m_options, *m_linkPools);
        if (validation.status() < 0)
        {
            m_options = NetInterfaceLinkOptions();
            m_started = false;
            return validation.status();
        }
        if (options.m_name != nullptr) { m_name = options.m_name; m_options.m_name = m_name.c_str(); }
        if (options.m_role == NI_LINK_NODE && options.m_tls.certificateSize != 0)
        {
            m_certificate.assign(options.m_tls.certificate, options.m_tls.certificate + options.m_tls.certificateSize);
            m_options.m_tls.certificate = m_certificate.data();
        }
        else { m_options.m_tls.certificate = nullptr; m_options.m_tls.certificateSize = 0; }
        if (options.m_role != NI_LINK_CLIENT && options.m_tls.privateKeySize != 0)
        {
            m_privateKey.assign(options.m_tls.privateKey, options.m_tls.privateKey + options.m_tls.privateKeySize);
            m_options.m_tls.privateKey = m_privateKey.data();
        }
        if (options.m_claimsSize != 0)
        {
            m_claims.assign(options.m_claims, options.m_claims + options.m_claimsSize);
            m_options.m_claims = m_claims.data();
        }
        m_listener = listener;
        return NI_OK;
    }
    catch (...)
    {
        wipePrivateKey();
        m_options = NetInterfaceLinkOptions();
        m_started = false;
        return NI_NO_MEMORY;
    }
}

int32_t NetSenderLinkState::connectPeer(int32_t pid, uint64_t& peer)
{
    try
    {
        const int32_t connected = m_raw.connectRaw(pid, m_options.m_tls.entropy, m_options.m_tls.entropyContext, this, peer);
        if (connected != NI_OK)
        {
            return connected;
        }
        NetObjectReference<NetSenderLinkPeer> entry;
        const int32_t allocated = m_peerPool->create(entry, m_options, *m_linkPools);
        if (allocated != NI_OK)
        {
            m_raw.close(peer, allocated);
            peer = 0;
            return allocated;
        }
        const int32_t status = entry->m_link.status();
        if (status < 0)
        {
            m_raw.close(peer, status);
            peer = 0;
            return status;
        }
        m_peers.insert(std::make_pair(peer, std::move(entry)));
        return NI_OK;
    }
    catch (...)
    {
        m_raw.close(peer, NI_NO_MEMORY);
        peer = 0;
        return NI_NO_MEMORY;
    }
}

void NetSenderLinkState::close(uint64_t id, int32_t reason)
{
    auto found = m_peers.find(id);
    if (found == m_peers.end() || found->second->m_closing) { return; }
    found->second->m_closing = true;
    if (!found->second->m_closed || found->second->m_reason == NI_OK)
    {
        found->second->m_reason = reason;
    }
    m_raw.close(id, reason);
}

void NetSenderLinkState::onRawLocalReady(uint64_t id, int32_t pid)
{
    (void)pid;
    if (m_stopping) { m_raw.close(id); return; }
    try
    {
        auto found = m_peers.find(id);
        if (found == m_peers.end())
        {
            NetObjectReference<NetSenderLinkPeer> peer;
            const int32_t allocated = m_peerPool->create(peer, m_options, *m_linkPools);
            if (allocated != NI_OK) { m_raw.close(id, allocated); return; }
            found = m_peers.insert(std::make_pair(id, std::move(peer))).first;
        }
        found->second->m_connected = true;
        if (found->second->m_link.status() < 0) { close(id, found->second->m_link.status()); }
    }
    catch (...) { m_raw.close(id, NI_NO_MEMORY); }
}

bool NetSenderLinkState::onRawLocalRecord(uint64_t id, const NetInterfaceTunnelRecord& record)
{
    auto found = m_peers.find(id);
    if (m_stopping || found == m_peers.end() || found->second->m_closing) { return true; }
    // 管理密文和业务记录在认证层分别暂存。先到的业务记录交付后才接收后续管理密文。
    if (record.m_kind == NI_TUNNEL_CONTROL)
    {
        NetInterfaceTunnelRecord previous = {};
        if (found->second->m_link.peekRecord(previous) == NI_READY)
        {
            return false;
        }
    }
    const int32_t accepted = found->second->m_link.accept(record);
    if (accepted == NI_LIMIT_EXCEEDED) { return false; }
    if (accepted != NI_OK) { close(id, accepted); }
    return true;
}

void NetSenderLinkState::onRawLocalClosed(uint64_t id, int32_t reason)
{
    auto found = m_peers.find(id);
    if (found == m_peers.end() || found->second->m_closed)
    {
        return;
    }
    found->second->m_closed = true;
    if (!found->second->m_closing)
    {
        found->second->m_reason = reason;
    }
    // 原始运输尚未就绪时没有可排空的输入，下次收集应直接交付终态。
    if (!found->second->m_connected)
    {
        found->second->m_closing = true;
    }
}

void NetSenderLinkState::collectClosed()
{
    for (auto entry = m_peers.begin(); entry != m_peers.end();)
    {
        if (!entry->second->m_closed || !entry->second->m_closing)
        {
            ++entry;
            continue;
        }
        const uint64_t id = entry->first;
        const int32_t reason = entry->second->m_reason;
        entry = m_peers.erase(entry);
        try
        {
            m_listener->onLinkClosed(id, reason);
        }
        catch (...)
        {
            // 已回收的代次只报告一次；继续收敛其他连接。
        }
    }
}

void NetSenderLinkState::pump(uint64_t id, NetSenderLinkPeer& peer)
{
    if (peer.m_closing || !peer.m_connected || m_stopping) { return; }
    if (peer.m_waitingClose && peer.m_pendingRecords == 0)
    {
        // 若调用方取消重试，空输出的下一轮仍会解除临时背压。
        peer.m_waitingClose = false;
        NetExecution::progress();
    }
    /** 以当前单调时刻推进捕获的连接，避免业务回调耗时延长心跳或排空期限
    @return 底层推进结果；首次就绪前跨越原握手截止时返回 NI_TIMEOUT
    */
    const auto advance = [this, &peer]() {
        const uint64_t now = NetInterface::monotonicMilliseconds();
        if (!peer.m_announced && peer.m_handshakeDeadline == 0)
        {
            const uint64_t timeout = m_options.m_tls.effectiveHandshakeTimeout();
            peer.m_handshakeDeadline = now > UINT64_MAX - timeout ? UINT64_MAX : now + timeout;
        }
        const int32_t result = peer.m_closed ? peer.m_link.drainInput(now) : peer.m_link.progress(now);
        // 验证和签发可能耗时；只在首次就绪前按原截止复核，不改变显式时钟协议。
        if (result >= 0 && !peer.m_announced && NetInterface::monotonicMilliseconds() >= peer.m_handshakeDeadline)
        {
            return static_cast<int32_t>(NI_TIMEOUT);
        }
        return result;
    };
    const int32_t progressed = advance();
    if (progressed < 0) { close(id, progressed); return; }
    if (progressed == NI_READY && !peer.m_announced)
    {
        NetInterfaceLinkPeer identity = {};
        if (peer.m_link.peerInfo(identity) != NI_READY) { close(id, NI_INVALID_STATE); return; }
        peer.m_announced = true;
        m_listener->onLinkReady(id, identity);
    }
    bool blocked = false;
    for (uint32_t step = 0; step < m_steps && !peer.m_closing && !m_stopping; ++step)
    {
        NetInterfaceFrame frame = {};
        const int32_t ready = peer.m_link.peekControl(frame);
        if (ready < 0) { close(id, ready); return; }
        if (ready != NI_READY) { break; }
        if (peer.m_inputDeadline && NetInterface::monotonicMilliseconds() >= peer.m_inputDeadline)
        {
            close(id, NI_TIMEOUT);
            return;
        }
        if (!m_listener->onLinkControl(id, frame)) { blocked = true; break; }
        if (peer.m_link.consumeControl() != NI_OK) { close(id, NI_INVALID_STATE); return; }
        peer.m_inputDeadline = 0;
        // 消费后继续推进TLS，检查同一密文批次里可能已有的下一条控制帧。
        const int32_t advanced = advance();
        if (advanced < 0) { close(id, advanced); return; }
    }
    // 内部心跳可能已耗尽解码预算；即使还看不到下一管理帧，也须先推进先到的密文。
    const bool pendingControl = blocked || peer.m_link.controlInputNeedsProgress();
    for (uint32_t step = 0; step < m_steps && !pendingControl && !peer.m_closing && !m_stopping; ++step)
    {
        NetInterfaceTunnelRecord record = {};
        const int32_t ready = peer.m_link.peekRecord(record);
        if (ready < 0) { close(id, ready); return; }
        if (ready != NI_READY) { break; }
        if (peer.m_inputDeadline && NetInterface::monotonicMilliseconds() >= peer.m_inputDeadline)
        {
            close(id, NI_TIMEOUT);
            return;
        }
        if (!m_listener->onLinkRecord(id, record)) { blocked = true; break; }
        if (peer.m_link.consumeRecord() != NI_OK) { close(id, NI_INVALID_STATE); return; }
        peer.m_inputDeadline = 0;
    }
    if (blocked)
    {
        const uint64_t rejected = NetInterface::monotonicMilliseconds();
        if (peer.m_inputDeadline == 0)
        {
            peer.m_inputDeadline = rejected > UINT64_MAX - m_backpressureMs ? UINT64_MAX : rejected + m_backpressureMs;
        }
        if (rejected >= peer.m_inputDeadline)
        {
            close(id, NI_TIMEOUT);
            return;
        }
        NetExecution::deadline(peer.m_inputDeadline, rejected);
    }
    for (uint32_t step = 0; step < m_steps && !peer.m_closed && !peer.m_closing && !m_stopping; ++step)
    {
        NetInterfaceTunnelRecord record = {};
        const int32_t ready = peer.m_link.peekOutput(record);
        if (ready < 0) { close(id, ready); return; }
        if (ready != NI_READY) { break; }
        const int32_t sent = m_raw.sendRecord(id, record);
        if (sent == NI_LIMIT_EXCEEDED) { break; }
        if (sent != NI_OK) { close(id, sent); return; }
        if (peer.m_link.consumeOutput() != NI_OK) { close(id, NI_INVALID_STATE); return; }
        if ((record.m_kind == NI_TUNNEL_BYTES || record.m_kind == NI_TUNNEL_CLOSE) && peer.m_pendingRecords != 0)
        {
            --peer.m_pendingRecords;
        }
    }
}