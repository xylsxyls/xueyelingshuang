#include "NetGatewayNodeConfig.h"
#include "NetGatewayNodeRecordPool.h"
#include "NetGatewayNodeState.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstring>

std::string NetGatewaySeeds::canonicalAddress(const std::string& address)
{
    if (address.find(':') == std::string::npos)
    {
        return NetInterfaceDirectory::address(address) ? address : "";
    }
    NetClientDiscoveryPoint point = {};
    point.m_structSize = sizeof(point);
    point.m_version = 1;
    point.m_port = 1;
    if (address.size() >= sizeof(point.m_address) || address.find('\0') != std::string::npos)
    {
        return "";
    }
    std::memcpy(point.m_address, address.data(), address.size());
    uint8_t key[16] = {};
    if (!NetClientDiscovery::addressKey(point, key))
    {
        return "";
    }
    const uint8_t mappedPrefix[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 255};
    if (std::memcmp(key, mappedPrefix, sizeof(mappedPrefix)) == 0)
    {
        return CStringManager::Format("%d.%d.%d.%d", key[12], key[13], key[14], key[15]);
    }
    const char digits[] = "0123456789abcdef";
    std::string text;
    text.reserve(39);
    for (size_t index = 0; index < sizeof(key); ++index)
    {
        if (index != 0 && index % 2 == 0)
        {
            text += ':';
        }
        text += digits[key[index] >> 4];
        text += digits[key[index] & 15];
    }
    return text;
}

bool NetGatewaySeeds::insert(const std::string& address, uint32_t port)
{
    if (port == 0 || port > 65535)
    {
        return false;
    }
    const std::string normalized = canonicalAddress(address);
    if (normalized.empty())
    {
        return false;
    }
    m_endpoints.emplace(normalized, port);
    return true;
}

const std::set<std::pair<std::string, uint32_t>>& NetGatewaySeeds::endpoints() const
{
    return m_endpoints;
}

NetGatewayReceiveConfig::NetGatewayReceiveConfig() :
m_blockBytes(16452),
m_blocks(64),
m_expandThreshold(0),
m_expandCount(64),
m_idleSeconds(600),
m_maxExpansions(-1)
{

}

NetGatewayNodePolicy::NetGatewayNodePolicy() :
m_controlFramesPerPeer(32),
m_recordsPerDirection(8),
m_recordsPerPoll(256),
m_dialsPerPoll(1),
m_controlStallMs(5000),
m_recordStallMs(5000),
m_openTimeoutMs(5000),
m_closeDrainMs(5000),
m_discoveryIntervalMs(2000),
m_discoveryTimeoutMs(5000),
m_snapshotRefreshMs(2000),
m_snapshotCoalesceMs(100),
m_snapshotLifetimeMs(7000),
m_memberLifetimeMs(300000),
m_cacheRefreshMs(30000),
m_cacheCoalesceMs(1000),
m_cacheRetryMs(1000),
m_retryInitialMs(250),
m_retryMaxMs(10000)
{

}

NetGatewayLegacyConfig::NetGatewayLegacyConfig() :
m_handshakeTimeoutMs(10000),
m_localHandshakeMs(-1),
m_serviceAuthMs(5000),
m_localPeers(64)
{

}

NetGatewayHostPoolOverride::NetGatewayHostPoolOverride() :
m_enabled(false)
{

}

NetServerResourceConfig::NetServerResourceConfig() :
m_leaseWaitMs(10000),
m_lifecyclePollMs(10),
m_executionWaitMs(100),
m_idlePollMs(2),
m_shutdownPollMs(1)
{

}

bool NetGatewayReceiveConfig::valid() const
{
    const int64_t total = static_cast<int64_t>(m_blocks) + static_cast<int64_t>(m_expandCount) * m_maxExpansions;
    return m_blockBytes >= 16452 && m_blockBytes < INT32_MAX && m_blocks > 0 && m_blocks <= 0xffffff &&
        m_expandThreshold >= 0 && m_expandCount >= 0 && m_idleSeconds >= 0 && m_maxExpansions >= -1 &&
        ((m_expandCount == 0) == (m_maxExpansions == 0)) && (m_maxExpansions == -1 || total <= 0xffffff);
}

bool NetGatewayReceiveConfig::start() const
{
    return valid() && NetSenderDesktopBackend::processWork().initReceive(m_blockBytes, m_blocks, m_expandThreshold, m_expandCount,
        m_idleSeconds, m_maxExpansions);
}

bool NetServerResourceConfig::valid() const
{
    if (m_leaseWaitMs > 30000 || m_lifecyclePollMs == 0 || m_executionWaitMs == 0 || m_idlePollMs == 0 || m_shutdownPollMs == 0 ||
        m_legacy.m_serviceAuthMs == 0)
    {
        return false;
    }
    NetPeerConfig transports;
    transports.m_direct = m_legacy.m_direct;
    transports.m_service = m_node.m_listener;
    transports.m_discovery.m_transport = m_node.m_outbound;
    NetInterfaceTlsOptions tls = {};
    return m_receive.valid() && m_node.m_policy.valid() && m_node.m_localPeers != 0 && m_legacy.m_localPeers != 0 &&
        tls.setHandshakeTimeout(m_node.m_listenHandshakeMs) && tls.setHandshakeTimeout(m_node.m_dialHandshakeMs) &&
        (m_node.m_localHandshakeMs == -1 || tls.setHandshakeTimeout(static_cast<uint32_t>(m_node.m_localHandshakeMs))) &&
        (m_legacy.m_localHandshakeMs == -1 || tls.setHandshakeTimeout(static_cast<uint32_t>(m_legacy.m_localHandshakeMs))) &&
        tls.setHandshakeTimeout(m_legacy.m_handshakeTimeoutMs) && transports.valid();
}

/** 依据控制记录实际槽大小设置默认存储，允许初始化前覆盖
@return 初始128槽，最大约8MiB实际记录存储
*/
static LockFreeHashMapPoolConfig GatewayControlRecords()
{
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 128;
    config.maximumCapacity = 8388608 / sizeof(LockFreeHashMapPoolSlot<NetObjectPoolItem<NetGatewayNodeControl>>);
    config.directoryCapacity = 128;
    config.lookupCacheCapacity = 0;
    return config;
}

/** 默认路由对象池，内含两方向队列状态，记录数量不再作为第二层接纳门槛
@return 预热128槽、最大约8MiB的物理池配置
*/
static LockFreeHashMapPoolConfig GatewayRouteRecords()
{
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 128;
    config.maximumCapacity = 8388608 / sizeof(LockFreeHashMapPoolSlot<NetObjectPoolItem<NetGatewayNodeRoute>>);
    config.directoryCapacity = 128;
    config.lookupCacheCapacity = 0;
    return config;
}

bool NetGatewayNodePolicy::valid() const
{
    return m_controlFramesPerPeer != 0 && m_recordsPerDirection != 0 && m_recordsPerPoll != 0 &&
        m_dialsPerPoll != 0 && m_controlStallMs != 0 && m_recordStallMs != 0 && m_openTimeoutMs != 0 &&
        m_closeDrainMs != 0 && m_discoveryIntervalMs != 0 && m_discoveryTimeoutMs != 0 &&
        m_snapshotRefreshMs != 0 && m_snapshotLifetimeMs != 0 && m_memberLifetimeMs != 0 &&
        m_cacheRefreshMs != 0 && m_cacheRetryMs != 0 && m_retryInitialMs != 0 && m_retryMaxMs >= m_retryInitialMs;
}

NetGatewayNodeConfig::NetGatewayNodeConfig() :
m_routes(GatewayRouteRecords()),
m_controls(GatewayControlRecords()),
m_records(NetGatewayNodeRecordPool::defaultRecords()),
m_listenHandshakeMs(5000),
m_localHandshakeMs(-1),
m_dialHandshakeMs(5000),
m_cacheWriteMs(2000),
m_localPeers(64)
{
    m_candidates.initialCapacity = 2;
    m_candidates.maximumCapacity = 4096;
    m_members = m_candidates;
    m_retiredBoots = m_candidates;
    m_outboundRecords = m_candidates;
}

bool NetGatewayNodeConfig::validPools(size_t seeds) const
{
    return NetObjectPool<NetGatewayNodeRoute>::validConfig(m_routes) &&
        NetObjectPool<NetGatewayNodeControl>::validConfig(m_controls) &&
        NetObjectPool<NetGatewayNodeRecord>::validConfig(m_records) &&
        NetObjectPool<NetGatewayNodeCandidate>::validConfig(m_candidates, seeds) &&
        NetObjectPool<NetGatewayNodeMember>::validConfig(m_members) &&
        NetObjectPool<NetGatewayNodeConnection>::validConfig(m_outboundRecords) &&
        NetObjectPool<uint64_t>::validConfig(m_retiredBoots) &&
        m_controlBytes.validPools() && m_recordBytes.validPools() &&
        m_listener.validPools() && m_outbound.validPools();
}