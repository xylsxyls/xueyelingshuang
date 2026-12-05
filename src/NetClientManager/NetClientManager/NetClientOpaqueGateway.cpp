#include "NetClientOpaqueGateway.h"
#include "CSystem/CSystemAPI.h"
#include "NetClientOpaqueGatewayPeer.h"

/** 本机公开代次使用系统强随机
@param [in] context 忽略
@param [out] output 输出字节
@param [in] size 字节数
@return 0成功，否则失败
*/
static int32_t OpaqueGatewayEntropy(void* context, uint8_t* output, uint32_t size)
{
    (void)context;
    return NetTransport::randomBytes(output, size) == NI_OK ? 0 : -1;
}

NetClientOpaqueGateway::NetClientOpaqueGateway(const NetClientRelayConfig& config, const NetWorkHostPools* common) :
m_config(config),
m_commonHostPools(common),
m_local(m_inbox),
m_discovery(config.m_discovery),
m_peerPool(new NetObjectPool<NetClientOpaqueGatewayPeer>(config.m_peers)),
m_receiving(false),
m_started(false),
m_stopping(false)
{

}

NetClientOpaqueGateway::~NetClientOpaqueGateway()
{
    shutdown();
    while (m_receiving)
    {
        // 回调仍借用收件箱时不能析构；只在退出路径等待临时登记额度恢复。
        CSystem::Sleep(1);
        shutdown();
    }
}

int32_t NetClientOpaqueGateway::configurePeerPool(const LockFreeHashMapPoolConfig& config)
{
    if (m_started || m_receiving || m_stopping) { return NI_INVALID_STATE; }
    try
    {
        std::unique_ptr<NetObjectPool<NetClientOpaqueGatewayPeer>> pool(new NetObjectPool<NetClientOpaqueGatewayPeer>(config));
        if (pool->status() != NI_OK) { return pool->status(); }
        m_peerPool.swap(pool);
        return NI_OK;
    }
    catch (...) { return NI_NO_MEMORY; }
}

int32_t NetClientOpaqueGateway::init(const std::vector<NetClientGatewayAddress>& addresses, const std::string& cachePath)
{
    if (m_started || m_stopping || addresses.empty()) { return NI_INVALID_ARGUMENT; }
    for (const NetClientGatewayAddress& address : addresses)
    {
        if (address.m_address.empty() || address.m_port == 0 || address.m_port > 65535) { return NI_INVALID_ARGUMENT; }
    }
    try
    {
        if (!NetSenderDesktopBackend::processWork().canStartExclusiveReceive())
        {
            return NI_INVALID_STATE;
        }
        if (m_peerPool->status() != NI_OK)
        {
            return m_peerPool->status();
        }
        if (m_config.m_local.m_configure)
        {
            const int32_t result = m_config.m_local.m_configure(m_inbox, m_local);
            if (result != NI_OK)
            {
                return result < 0 ? result : NI_INVALID_STATE;
            }
        }
        if (m_config.m_local.m_configure && !NetSenderDesktopBackend::processWork().canStartExclusiveReceive())
        {
            return NI_INVALID_STATE;
        }
        NetInterfaceTlsOptions tls = {};
        tls.handshakeTimeoutMs = m_config.m_discoveryTlsMs;
        const int32_t discovery = m_discovery.start(addresses, cachePath, tls);
        if (discovery != NI_OK)
        {
            shutdown();
            return discovery;
        }
        if (!NetSenderDesktopBackend::processWork().addProcessReceiveCallback(&m_inbox))
        {
            shutdown();
            return NI_NO_MEMORY;
        }
        // 从回调登记成功开始拥有清理责任；接收器构造失败也必须撤销借用。
        m_receiving = true;
        if (!m_config.m_local.startReceiver())
        {
            shutdown();
            return NI_INVALID_STATE;
        }
        // 透明路由与TLS路径遵守同一个接收容量及启动次序。
        const int32_t listening = m_local.listenRaw(OpaqueGatewayEntropy, nullptr, this, m_config.m_local.m_reserve);
        if (listening != NI_OK)
        {
            shutdown(); return listening;
        }
        m_started = true;
        return NI_OK;
    }
    catch (...) { shutdown(); return NI_NO_MEMORY; }
}

void NetClientOpaqueGateway::onRawLocalReady(uint64_t local, int32_t pid)
{
    (void)pid;
    if (m_stopping) { m_local.close(local, NI_LIMIT_EXCEEDED); return; }
    NetClientDiscoveryPoint address = {};
    address.m_structSize = sizeof(address);
    address.m_version = 1;
    if (!m_discovery.choose(address)) { m_local.close(local, NI_NOT_FOUND); return; }
    NetObjectReference<NetClientOpaqueGatewayPeer> peer;
    const int32_t created = m_peerPool->create(peer, *this, local, m_config);
    if (created != NI_OK) { m_local.close(local, created); return; }
    peer->m_address = address;
    uint64_t remote = 0;
    int32_t connected;
    {
        const NetClientHostPoolOverride& bridge = m_config.m_dialHostPools;
        NetClientDialOperation dial(m_config.m_configureDialHost, bridge.m_enabled ? &bridge.m_pools : m_commonHostPools);
        connected = dial.result(peer->m_transport.connect(address.m_address, address.m_port, peer.get(), remote));
    }
    if (connected != NI_OK)
    {
        m_discovery.failed(address);
        m_local.close(local, connected);
        return;
    }
    peer->m_remote = remote;
    m_peers.insert(std::make_pair(local, std::move(peer)));
}

bool NetClientOpaqueGateway::onRawLocalRecord(uint64_t local, const NetInterfaceTunnelRecord& record)
{
    auto found = m_peers.find(local);
    if (m_stopping || found == m_peers.end())
    {
        m_local.close(local, NI_INVALID_STATE);
        return true;
    }
    if (found->second->m_phase != NET_CLIENT_OPAQUE_ACTIVE)
    {
        return true;
    }
    if (!found->second->m_connected) { return false; }
    const int32_t sent = found->second->m_transport.send(found->second->m_remote, record);
    if (sent == NI_LIMIT_EXCEEDED) { return false; }
    if (sent == NI_INVALID_STATE && found->second->m_transport.outputState(found->second->m_remote) == NI_INVALID_STATE)
    {
        // TCP 已拒绝反向写，EOF 前接纳的 TCP 输入仍可能分多轮交给 IPC。
        return true;
    }
    if (sent != NI_OK)
    {
        found->second->m_phase = NET_CLIENT_OPAQUE_CLOSED;
        m_local.close(local, sent);
        found->second->m_transport.close(found->second->m_remote, sent);
    }
    return true;
}

void NetClientOpaqueGateway::onRawLocalClosed(uint64_t local, int32_t reason)
{
    auto found = m_peers.find(local);
    if (found == m_peers.end()) { return; }
    NetClientOpaqueGatewayPeer& peer = *found->second;
    if (peer.m_phase == NET_CLIENT_OPAQUE_ACTIVE && !m_stopping)
    {
        peer.m_phase = NET_CLIENT_OPAQUE_DRAIN_TCP;
        peer.m_reason = reason;
        peer.m_drainSince = NetInterface::monotonicMilliseconds();
        const uint64_t deadline = peer.m_drainSince > UINT64_MAX - m_config.m_drainMs ?
            UINT64_MAX : peer.m_drainSince + m_config.m_drainMs;
        const int32_t limited = peer.m_transport.limitOutput(peer.m_remote, deadline);
        if (limited != NI_OK)
        {
            peer.m_phase = NET_CLIENT_OPAQUE_CLOSED;
            peer.m_transport.close(peer.m_remote, limited);
        }
    }
    else
    {
        peer.m_phase = NET_CLIENT_OPAQUE_CLOSED;
    }
}

int32_t NetClientOpaqueGateway::sendLocalRecord(uint64_t local, const NetInterfaceTunnelRecord& record)
{
    return m_local.sendRecord(local, record);
}

int32_t NetClientOpaqueGateway::localOutputState(uint64_t local) const
{
    return m_local.outputState(local);
}

void NetClientOpaqueGateway::closeLocal(uint64_t local, int32_t reason)
{
    m_local.close(local, reason);
}

void NetClientOpaqueGateway::remoteClosed(uint64_t local, int32_t reason)
{
    const auto found = m_peers.find(local);
    // 本地正常关闭会同步收敛远端TCP；这不是入口故障，不能让后来的客户端误入冷却。
    if (found == m_peers.end())
    {
        return;
    }
    NetClientOpaqueGatewayPeer& peer = *found->second;
    if (peer.m_phase == NET_CLIENT_OPAQUE_ACTIVE && !m_stopping)
    {
        m_discovery.failed(peer.m_address);
        peer.m_phase = NET_CLIENT_OPAQUE_DRAIN_IPC;
        peer.m_reason = reason < 0 ? reason : NI_TRUNCATED;
        peer.m_drainSince = NetInterface::monotonicMilliseconds();
        const uint64_t deadline = peer.m_drainSince > UINT64_MAX - m_config.m_drainMs ?
            UINT64_MAX : peer.m_drainSince + m_config.m_drainMs;
        const int32_t limited = m_local.limitOutput(peer.m_local, deadline);
        if (limited != NI_OK)
        {
            peer.m_phase = NET_CLIENT_OPAQUE_CLOSED;
            m_local.close(peer.m_local, limited);
        }
    }
    else
    {
        peer.m_phase = NET_CLIENT_OPAQUE_CLOSED;
    }
}

void NetClientOpaqueGateway::drain(NetClientOpaqueGatewayPeer& peer)
{
    const bool tcp = peer.m_phase == NET_CLIENT_OPAQUE_DRAIN_TCP;
    if (!tcp && peer.m_phase != NET_CLIENT_OPAQUE_DRAIN_IPC)
    {
        return;
    }
    const int32_t output = tcp ? peer.m_transport.dialOutputState(peer.m_remote) :
        m_local.outputState(peer.m_local);
    const uint64_t timeout = m_config.m_drainMs;
    const uint64_t elapsed = NetInterface::monotonicMilliseconds() - peer.m_drainSince;
    if (output == NI_READY && elapsed < timeout)
    {
        NetExecution::deadline(timeout, elapsed);
        return;
    }
    const int32_t reason = elapsed >= timeout ? NI_TIMEOUT : output < 0 ? output : peer.m_reason;
    peer.m_phase = NET_CLIENT_OPAQUE_CLOSED;
    if (tcp)
    {
        peer.m_transport.close(peer.m_remote, reason);
    }
    else
    {
        m_local.close(peer.m_local, reason);
    }
}

bool NetClientOpaqueGateway::poll()
{
    if (m_stopping)
    {
        if (m_receiving)
        {
            shutdown();
        }
        m_discovery.poll();
        return m_receiving || !m_discovery.stopped();
    }
    if (!m_started)
    {
        return false;
    }
    {
        const NetClientHostPoolOverride& bridge = m_config.m_discoveryHostPools;
        NetClientDialOperation dial(m_config.m_configureDiscoveryHost, bridge.m_enabled ? &bridge.m_pools : m_commonHostPools);
        m_discovery.poll();
    }
    // 先结算旧的排空期限，不能让已到期队列在本轮 poll 中取得新的发送机会。
    for (auto& entry : m_peers)
    {
        drain(*entry.second);
    }
    if (!m_local.poll())
    {
        shutdown();
        return false;
    }
    for (auto entry = m_peers.begin(); entry != m_peers.end();)
    {
        // 本机推进及前一连接的处理可能跨过截止，逐个 TCP 推进前后重新结算。
        drain(*entry->second);
        if (entry->second->m_phase != NET_CLIENT_OPAQUE_CLOSED)
        {
            entry->second->m_transport.poll();
        }
        drain(*entry->second);
        if (entry->second->m_phase == NET_CLIENT_OPAQUE_CLOSED)
        {
            entry = m_peers.erase(entry);
        }
        else { ++entry; }
    }
    return true;
}

void NetClientOpaqueGateway::shutdown()
{
    if (!m_stopping)
    {
        m_stopping = true;
        m_discovery.shutdown();
        m_local.shutdown();
        for (auto& entry : m_peers)
        {
            entry.second->m_transport.shutdown();
        }
        m_peers.clear();
    }
    if (m_receiving)
    {
        m_receiving = !NetSenderDesktopBackend::processWork().uninitReceiveCallback(&m_inbox);
    }
}