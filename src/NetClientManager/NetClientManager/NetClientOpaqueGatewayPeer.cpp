#include "NetClientOpaqueGatewayPeer.h"
#include "NetClientOpaqueGateway.h"

NetClientOpaqueGatewayPeer::NetClientOpaqueGatewayPeer(NetClientOpaqueGateway& owner, uint64_t local, const NetClientRelayConfig& config) :
m_owner(&owner),
m_local(local),
m_remote(0),
m_transport(config.m_host, config.m_transport),
m_address(),
m_connected(false),
m_phase(NET_CLIENT_OPAQUE_ACTIVE),
m_reason(NI_OK),
m_drainSince(0)
{
    m_address.m_structSize = sizeof(m_address);
    m_address.m_version = 1;
}

NetClientOpaqueGatewayPeer::~NetClientOpaqueGatewayPeer()
{
    // 池归还可能发生在父映射 erase 内，析构收敛的回调不能再访问父映射。
    m_phase = NET_CLIENT_OPAQUE_CLOSED;
    m_transport.shutdown();
}

void NetClientOpaqueGatewayPeer::onRelayConnected(uint64_t peer)
{
    m_remote = peer;
    m_connected = true;
}

bool NetClientOpaqueGatewayPeer::onRelayRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    if (m_phase != NET_CLIENT_OPAQUE_ACTIVE || peer != m_remote)
    {
        return true;
    }
    const int32_t sent = m_owner->sendLocalRecord(m_local, record);
    if (sent == NI_LIMIT_EXCEEDED) { return false; }
    if (sent == NI_INVALID_STATE && m_owner->localOutputState(m_local) == NI_INVALID_STATE)
    {
        // 本机 END 已关闭发送方向，仍由本机 poll 交付 END 前的记录。
        return true;
    }
    if (sent != NI_OK)
    {
        m_phase = NET_CLIENT_OPAQUE_CLOSED;
        m_transport.close(peer, sent);
        m_owner->closeLocal(m_local, sent);
    }
    return true;
}

void NetClientOpaqueGatewayPeer::onRelayClosed(uint64_t peer, int32_t reason)
{
    if (m_phase == NET_CLIENT_OPAQUE_CLOSED || (peer != m_remote && m_remote != 0))
    {
        return;
    }
    m_connected = false;
    m_owner->remoteClosed(m_local, reason);
}