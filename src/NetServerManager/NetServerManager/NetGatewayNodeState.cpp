#include "NetGatewayNodeState.h"
#include "NetSender/NetSenderAPI.h"

NetGatewayNodeService::NetGatewayNodeService() :
m_instance(0),
m_product(0),
m_capacity(0),
m_window(65536),
m_weight(0),
m_active(0)
{

}

NetGatewayNodeMember::NetGatewayNodeMember() :
m_seen(0),
m_verified(false),
m_revision(0)
{

}

NetGatewayNodeCandidate::NetGatewayNodeCandidate(uint32_t initialDelayMs) :
m_matchedPeer(0),
m_retryAt(0),
m_delay(initialDelayMs),
m_seed(false)
{

}

NetGatewayNodeRoute::NetGatewayNodeRoute() :
m_client(0),
m_clientChannel(0),
m_service(0),
m_serviceChannel(0),
m_product(0),
m_instance(0),
m_remoteRequest(0),
m_boot(0),
m_deadline(0),
m_loadRevision(0),
m_original(),
m_pending(false),
m_clientOpening(false),
m_serviceOpening(false),
m_forwardBlocked(0),
m_reverseBlocked(0),
m_reverseFirst(false),
m_closeSender(0),
m_closeStarted(0),
m_closeReason(NI_OK)
{

}

NetGatewayNodeConnection::NetGatewayNodeConnection(NetLinkTransportListener& owner, const NetLinkTransportConfig& config,
    uint64_t id, const std::string& address, uint32_t port) :
m_address(address),
m_port(port),
m_closed(false),
m_owner(&owner),
m_transport(config),
m_id(id),
m_peer(0)
{

}

NetGatewayNodeConnection::~NetGatewayNodeConnection()
{
    shutdown();
}

int32_t NetGatewayNodeConnection::connect(const char* address, const NetInterfaceLinkOptions& options)
{
    return m_transport.connect(address, m_port, options, this, m_peer);
}

bool NetGatewayNodeConnection::poll()
{
    return m_transport.poll();
}

int32_t NetGatewayNodeConnection::sendControl(const NetInterfaceFrame& frame)
{
    return m_transport.sendControl(m_peer, frame);
}

int32_t NetGatewayNodeConnection::sendRecord(const NetInterfaceTunnelRecord& record)
{
    return m_transport.sendRecord(m_peer, record);
}

int32_t NetGatewayNodeConnection::outputState() const
{
    return m_transport.outputState(m_peer);
}

void NetGatewayNodeConnection::close(int32_t reason)
{
    m_transport.close(m_peer, reason);
}

void NetGatewayNodeConnection::shutdown()
{
    m_transport.shutdown();
}

void NetGatewayNodeConnection::onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity)
{
    // 缓存中的节点名只是提示；删除identity.dat后允许同地址的新CA有效NODE身份重新加入。
    // 本次身份仍由Link验证精确证书名和新挑战持有证明，随后快照必须匹配这个新身份。
    if (peer != m_peer || identity.m_role != NI_LINK_NODE || identity.m_name == nullptr)
    {
        close(NI_PROTOCOL_ERROR);
        return;
    }
    m_owner->onLinkReady(m_id, identity);
}

bool NetGatewayNodeConnection::onLinkControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    return peer != m_peer ? true : m_owner->onLinkControl(m_id, frame);
}

bool NetGatewayNodeConnection::onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    return peer != m_peer ? true : m_owner->onLinkRecord(m_id, record);
}

void NetGatewayNodeConnection::onLinkClosed(uint64_t peer, int32_t reason)
{
    if (peer != m_peer)
    {
        return;
    }
    m_closed = true;
    m_owner->onLinkClosed(m_id, reason);
}

NetGatewayNodeControl::NetGatewayNodeControl() :
m_frame(),
m_openRoute(0)
{

}

NetGatewayNodeControl::~NetGatewayNodeControl()
{
    NetInterface::wipe(m_payload.data(), m_frame.m_payloadSize);
}

NetGatewayNodePeer::NetGatewayNodePeer() :
m_role(0),
m_request(0),
m_highestChannel(0),
m_outRequest(0),
m_outChannel(0),
m_discoverRequest(0),
m_discoverQueued(false),
m_discoverySent(false),
m_discoverAt(0),
m_snapshotReceived(0),
m_snapshotRevision(0),
m_snapshotSent(0),
m_discoveryFirst(false),
m_knownBoot(0),
m_revisionFloor(0),
m_controlBlocked(false),
m_blockedSince(0),
m_product(0),
m_capacity(0),
m_window(65536),
m_weight(1),
m_active(0),
m_serviceReady(false),
m_closing(false)
{

}

NetGatewayNodeListener::NetGatewayNodeListener(NetLinkTransportListener& owner, NetSenderLink& local) :
m_owner(&owner),
m_local(&local),
m_public(nullptr)
{

}

NetGatewayNodeListener::NetGatewayNodeListener(NetLinkTransportListener& owner, NetLinkTransport& transport) :
m_owner(&owner),
m_local(nullptr),
m_public(&transport)
{

}

uint64_t NetGatewayNodeListener::scopedPeer(uint64_t peer) const
{
    if (peer == 0 || peer >= kGatewayOutboundPeer)
    {
        return 0;
    }
    return m_local ? peer | kGatewayLocalPeer : peer;
}

void NetGatewayNodeListener::onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity)
{
    const uint64_t scoped = scopedPeer(peer);
    if (scoped == 0)
    {
        if (m_local)
        {
            m_local->close(peer, NI_LIMIT_EXCEEDED);
        }
        else
        {
            m_public->close(peer, NI_LIMIT_EXCEEDED);
        }
        return;
    }
    m_owner->onLinkReady(scoped, identity);
}

bool NetGatewayNodeListener::onLinkControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    const uint64_t scoped = scopedPeer(peer);
    return scoped == 0 || m_owner->onLinkControl(scoped, frame);
}

bool NetGatewayNodeListener::onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    const uint64_t scoped = scopedPeer(peer);
    return scoped == 0 || m_owner->onLinkRecord(scoped, record);
}

void NetGatewayNodeListener::onLinkClosed(uint64_t peer, int32_t reason)
{
    const uint64_t scoped = scopedPeer(peer);
    if (scoped != 0)
    {
        m_owner->onLinkClosed(scoped, reason);
    }
}