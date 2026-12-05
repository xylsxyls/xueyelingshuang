#include "NetLinkTransportState.h"
#include "NetPeerMacro.h"
#include "NetTransportEntropy.h"

/** 原生管理连接统一单调时间
@return 单调毫秒
*/
static uint64_t LinkTransportNow()
{
    return NetInterface::monotonicMilliseconds();
}

NetLinkTransportPeer::NetLinkTransportPeer(const NetInterfaceLinkOptions& options, const NetInterfaceLinkPools& pools) : m_link(options, pools), m_handshakeDeadline(0), m_connected(false),
    m_announced(false), m_closing(false), m_closed(false), m_controlBlockedSince(UINT64_MAX),
    m_recordBlockedSince(UINT64_MAX), m_reason(0)
{

}

NetLinkTransportState::NetLinkTransportState(const NetLinkTransportConfig& config) :
m_raw(config.m_host, config.m_relay), m_linkPools(config.m_link), m_stepBudget(config.m_stepBudget),
m_backpressureMs(config.m_backpressureMs), m_listener(nullptr), m_options(), m_peerPool(new NetObjectPool<NetLinkTransportPeer>(config.m_peers)), m_started(false), m_stopping(false),
    m_polling(false)
{

}

NetLinkTransportState::~NetLinkTransportState()
{
    if (!m_privateKey.empty())
    {
        NetInterface::wipe(m_privateKey.data(), static_cast<uint32_t>(m_privateKey.size()));
    }
}

int32_t NetLinkTransportState::configure(const NetInterfaceLinkOptions& options, NetLinkTransportListener* listener)
{
    if (m_stepBudget == 0 || m_backpressureMs == 0 || m_started || m_stopping || listener == nullptr) { return NI_INVALID_ARGUMENT; }
    // 构造期池参数或分配失败必须在启动宿主前返回，不能发布不可接入的监听。
    if (m_peerPool->status() != NI_OK) { return m_peerPool->status(); }
    m_options = options;
    if (m_options.m_tls.entropy == nullptr)
    {
        m_options.m_tls.entropy = NetTransportEntropy;
        m_options.m_tls.entropyContext = nullptr;
    }
    try
    {
        NetInterfaceLink validation(m_options, m_linkPools);
        if (validation.status() < 0) { return validation.status(); }
        if (options.m_name != nullptr)
        {
            m_name = options.m_name;
            m_options.m_name = m_name.c_str();
        }
        if (options.m_tls.certificateSize != 0 && options.m_role == NI_LINK_NODE)
        {
            m_certificate.assign(options.m_tls.certificate, options.m_tls.certificate + options.m_tls.certificateSize);
            m_options.m_tls.certificate = m_certificate.data();
        }
        else
        {
            m_options.m_tls.certificate = nullptr;
            m_options.m_tls.certificateSize = 0;
        }
        if (options.m_claimsSize != 0)
        {
            m_claims.assign(options.m_claims, options.m_claims + options.m_claimsSize);
            m_options.m_claims = m_claims.data();
        }
        // 私钥最后复制，之后只提交无分配字段；后续配置分配失败不会遗留密钥副本。
        if (options.m_tls.privateKeySize != 0 && options.m_role != NI_LINK_CLIENT)
        {
            m_privateKey.assign(options.m_tls.privateKey, options.m_tls.privateKey + options.m_tls.privateKeySize);
            m_options.m_tls.privateKey = m_privateKey.data();
        }
        m_started = true;
        m_listener = listener;
        return NI_OK;
    }
    catch (...)
    {
        if (!m_privateKey.empty())
        {
            NetInterface::wipe(m_privateKey.data(), static_cast<uint32_t>(m_privateKey.size()));
            m_privateKey.clear();
        }
        m_options = NetInterfaceLinkOptions();
        return NI_NO_MEMORY;
    }
}

void NetLinkTransportState::close(uint64_t id, int32_t reason)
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

void NetLinkTransportState::onRelayConnected(uint64_t id)
{
    if (m_stopping) { m_raw.close(id); return; }
    try
    {
        auto found = m_peers.find(id);
        if (found == m_peers.end())
        {
            NetObjectReference<NetLinkTransportPeer> peer;
            const int32_t allocated = m_peerPool->create(peer, m_options, m_linkPools);
            if (allocated != NI_OK) { m_raw.close(id, allocated); return; }
            found = m_peers.insert(std::make_pair(id, std::move(peer))).first;
        }
        found->second->m_connected = true;
        if (found->second->m_link.status() < 0) { close(id, found->second->m_link.status()); }
    }
    catch (...) { m_raw.close(id, NI_NO_MEMORY); }
}

bool NetLinkTransportState::onRelayRecord(uint64_t id, const NetInterfaceTunnelRecord& record)
{
    auto found = m_peers.find(id);
    if (m_stopping || found == m_peers.end() || found->second->m_closing) { return true; }
    const int32_t accepted = found->second->m_link.accept(record);
    if (accepted == NI_LIMIT_EXCEEDED) { return false; }
    if (accepted != NI_OK) { close(id, accepted); }
    return true;
}

void NetLinkTransportState::onRelayClosed(uint64_t id, int32_t reason)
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
}

void NetLinkTransportState::collectClosed()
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

bool NetLinkTransportState::advanceDrain(uint64_t id, NetLinkTransportPeer& peer)
{
    if (!peer.m_closed) { return true; }
    // 使用Link原有固定排空期限；正常连接不增加时钟读取或协议推进。
    const int32_t result = peer.m_link.drainInput(LinkTransportNow());
    if (result >= 0) { return true; }
    close(id, result);
    return false;
}

void NetLinkTransportState::pump(uint64_t id, NetLinkTransportPeer& peer)
{
    // 拨号失败时宿主可以只报告关闭。让协议处理 EOF，再由 collectClosed 交付终态。
    if (peer.m_closing || (!peer.m_connected && !peer.m_closed) || m_stopping)
    {
        return;
    }
    const uint64_t now = LinkTransportNow();
    if (!peer.m_announced && peer.m_handshakeDeadline == 0)
    {
        const uint64_t timeout = m_options.m_tls.effectiveHandshakeTimeout();
        peer.m_handshakeDeadline = now > UINT64_MAX - timeout ? UINT64_MAX : now + timeout;
    }
    const int32_t progressed = peer.m_closed ? peer.m_link.drainInput(now) : peer.m_link.progress(now);
    if (progressed < 0) { close(id, progressed); return; }
    // 认证末步的验签/签发耗时仍属于首次推进确定的总预算。
    if (!peer.m_announced && LinkTransportNow() >= peer.m_handshakeDeadline)
    {
        close(id, NI_TIMEOUT);
        return;
    }
    if (progressed == NI_READY && !peer.m_announced)
    {
        if (!advanceDrain(id, peer)) { return; }
        NetInterfaceLinkPeer identity = {};
        if (peer.m_link.peerInfo(identity) != NI_READY) { close(id, NI_INVALID_STATE); return; }
        peer.m_announced = true;
        m_listener->onLinkReady(id, identity);
    }
    for (uint32_t step = 0; step < m_stepBudget && !peer.m_closing && !m_stopping; ++step)
    {
        if (!advanceDrain(id, peer)) { return; }
        NetInterfaceFrame frame = {};
        const int32_t ready = peer.m_link.peekControl(frame);
        if (ready < 0) { close(id, ready); return; }
        if (ready != NI_READY) { break; }
        // 首次拒绝才启动计时；后续重试在调用监听者前结算同一队首期限。
        if (peer.m_controlBlockedSince != UINT64_MAX &&
            backpressureExpired(LinkTransportNow(), peer.m_controlBlockedSince))
        {
            close(id, NI_TIMEOUT);
            return;
        }
        if (!m_listener->onLinkControl(id, frame))
        {
            if (backpressureExpired(LinkTransportNow(), peer.m_controlBlockedSince)) { close(id, NI_TIMEOUT); return; }
            break;
        }
        if (peer.m_link.consumeControl() != NI_OK) { close(id, NI_INVALID_STATE); return; }
        peer.m_controlBlockedSince = UINT64_MAX;
        const int32_t advanced = peer.m_closed ? peer.m_link.drainInput(LinkTransportNow()) : peer.m_link.progress(now);
        if (advanced < 0) { close(id, advanced); return; }
    }
    NetInterfaceFrame deferred = {};
    const int32_t controlPending = peer.m_link.peekControl(deferred);
    if (controlPending < 0) { close(id, controlPending); return; }
    // Channel ownership control must be consumed before its opaque data, even
    // when the control loop stopped because its per-poll budget was exhausted.
    for (uint32_t step = 0; step < m_stepBudget && controlPending != NI_READY && !peer.m_closing && !m_stopping; ++step)
    {
        if (!advanceDrain(id, peer)) { return; }
        NetInterfaceTunnelRecord record = {};
        const int32_t ready = peer.m_link.peekRecord(record);
        if (ready < 0) { close(id, ready); return; }
        if (ready != NI_READY) { break; }
        // 首次拒绝才启动计时；后续重试在调用监听者前结算同一队首期限。
        if (peer.m_recordBlockedSince != UINT64_MAX &&
            backpressureExpired(LinkTransportNow(), peer.m_recordBlockedSince))
        {
            close(id, NI_TIMEOUT);
            return;
        }
        if (!m_listener->onLinkRecord(id, record))
        {
            if (backpressureExpired(LinkTransportNow(), peer.m_recordBlockedSince)) { close(id, NI_TIMEOUT); return; }
            break;
        }
        if (peer.m_link.consumeRecord() != NI_OK) { close(id, NI_INVALID_STATE); return; }
        peer.m_recordBlockedSince = UINT64_MAX;
    }
    for (uint32_t step = 0; step < m_stepBudget && !peer.m_closed && !peer.m_closing && !m_stopping; ++step)
    {
        NetInterfaceTunnelRecord record = {};
        const int32_t ready = peer.m_link.peekOutput(record);
        if (ready < 0) { close(id, ready); return; }
        if (ready != NI_READY) { break; }
        const int32_t sent = m_raw.send(id, record);
        // 中继收到 EOF 后可能仍在交付最后的入站记录，由其关闭通知启动管理层排空。
        if (sent == NI_LIMIT_EXCEEDED || (sent == NI_INVALID_STATE && m_raw.outputState(id) == NI_INVALID_STATE)) { break; }
        if (sent != NI_OK) { close(id, sent); return; }
        if (peer.m_link.consumeOutput() != NI_OK) { close(id, NI_INVALID_STATE); return; }
    }
}

bool NetLinkTransportState::backpressureExpired(uint64_t now, uint64_t& since) const
{
    if (since == UINT64_MAX) { since = now; }
    NetExecution::deadline(m_backpressureMs, now - since);
    return now - since >= m_backpressureMs;
}