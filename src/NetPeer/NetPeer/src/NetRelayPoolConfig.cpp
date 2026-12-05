#include "NetRelayPoolConfig.h"
#include "NetHostSocketState.h"
#include "NetLinkTransportState.h"
#include "NetRelayTransportState.h"
#include "NetTransportState.h"

NetHostPoolConfig::NetHostPoolConfig() :
m_eventBudget(2048)
{
    LockFreeHashMapPoolConfig& config = m_peers;
    config.initialCapacity = 128;
    config.maximumCapacity = 8388608 / sizeof(LockFreeHashMapPoolSlot<NetObjectPoolItem<NetHostSocketPeer>>);
    config.directoryCapacity = 128;
    config.lookupCacheCapacity = 0;
}

NetDirectTransportConfig::NetDirectTransportConfig() :
m_payloadLimit(NET_INTERFACE_DEFAULT_PAYLOAD_LIMIT),
m_frameBudget(64),
m_outputBudget(65536),
m_drainTimeoutMs(5000)
{
    LockFreeHashMapPoolConfig& config = m_peers;
    config.initialCapacity = 128;
    config.maximumCapacity = 8388608 / sizeof(LockFreeHashMapPoolSlot<NetObjectPoolItem<NetTransportPeer>>);
    config.directoryCapacity = 128;
    config.lookupCacheCapacity = 0;
}

NetLinkTransportConfig::NetLinkTransportConfig() :
m_stepBudget(64),
m_backpressureMs(5000)
{
    LockFreeHashMapPoolConfig& config = m_peers;
    config.initialCapacity = 128;
    config.maximumCapacity = 8388608 / sizeof(LockFreeHashMapPoolSlot<NetObjectPoolItem<NetLinkTransportPeer>>);
    config.directoryCapacity = 128;
    config.lookupCacheCapacity = 0;
}

NetRelayPoolConfig::NetRelayPoolConfig() :
m_stepBudget(64),
m_startupMs(5000),
m_backpressureMs(5000)
{
    m_dataRecords.initialCapacity = 128;
    m_dataRecords.maximumCapacity = 8388608 / sizeof(LockFreeHashMapPoolSlot<NetObjectPoolItem<NetRelayTransportWrite>>);
    m_dataRecords.directoryCapacity = 128;
    m_dataRecords.lookupCacheCapacity = 0;
    m_controlRecords = m_dataRecords;
}

bool NetRelayPoolConfig::valid() const
{
    // 构造和后续设置共用纯配置校验；非法物理池不能发布一个无法接入的监听。
    return m_stepBudget != 0 && m_startupMs != 0 && m_backpressureMs != 0 &&
        NetObjectPool<NetRelayTransportWrite>::validConfig(m_dataRecords) &&
        NetObjectPool<NetRelayTransportWrite>::validConfig(m_controlRecords) &&
        m_dataBytes.validPools() && m_controlBytes.validPools();
}

bool NetDirectTransportConfig::validPools() const
{
    return NetObjectPool<NetHostSocketPeer>::validConfig(m_host.m_peers) && m_host.m_input.validPools() &&
        NetObjectPool<NetTransportPeer>::validConfig(m_peers) && m_connection.validPools();
}

bool NetLinkTransportConfig::validPools() const
{
    return NetObjectPool<NetHostSocketPeer>::validConfig(m_host.m_peers) && m_host.m_input.validPools() &&
        NetObjectPool<NetLinkTransportPeer>::validConfig(m_peers) && m_link.validPools() &&
        NetObjectPool<NetRelayTransportWrite>::validConfig(m_relay.m_controlRecords) &&
        NetObjectPool<NetRelayTransportWrite>::validConfig(m_relay.m_dataRecords) &&
        m_relay.m_controlBytes.validPools() && m_relay.m_dataBytes.validPools();
}

/** 核对链路及其中继、控制TLS的独立预算
@param [in] config 一条路径的参数
@return 数值范围有效为true
*/
static bool ValidLinkConfig(const NetLinkTransportConfig& config)
{
    // 聚合配置在选定运输之前只校验数值；各实例的物理池在对应创建/validPools入口校验。
    return config.m_host.m_eventBudget && config.m_stepBudget && config.m_backpressureMs &&
        config.m_relay.m_stepBudget && config.m_relay.m_startupMs && config.m_relay.m_backpressureMs &&
        config.m_link.m_pingIntervalMs &&
        config.m_link.m_pongTimeoutMs && config.m_link.m_drainTimeoutMs && config.m_link.m_controlStepBudget &&
        config.m_link.m_controlConnection.validCodecSettings();
}

bool NetGatewayDiscoveryConfig::valid() const
{
    return m_retryMs && m_responseMs && m_refreshMs && ValidLinkConfig(m_transport);
}

bool NetPeerConfig::valid() const
{
    return m_direct.m_host.m_eventBudget && m_direct.m_outputBudget && m_direct.m_frameBudget && m_direct.m_drainTimeoutMs &&
        m_direct.m_payloadLimit && m_direct.m_payloadLimit <= NET_INTERFACE_DEFAULT_PAYLOAD_LIMIT &&
        m_direct.m_connection.validCodecSettings() && ValidLinkConfig(m_service) && m_discovery.valid();
}