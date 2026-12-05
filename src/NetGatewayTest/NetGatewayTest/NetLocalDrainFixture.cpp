#include "NetLocalDrainFixture.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "CSystem/CSystemAPI.h"
#define NetSenderIpcChannel NetLocalDrainIpc
#define NetSenderLocal NetDrainLocal
#define NetSenderLocalInbox NetDrainLocalInbox
#define NetSenderLocalListener NetDrainLocalListener
#define NetSenderLocalPolicy NetDrainLocalPolicy
#define NetSenderLocalChunk NetDrainLocalChunk
#define NetSenderLocalInboxCall NetDrainLocalInboxCall
#define NetSenderLocalInboxLane NetDrainLocalInboxLane
#define NetSenderLocalInboxState NetDrainLocalInboxState
#define NetSenderLocalInput NetDrainLocalInput
#define NetSenderLocalPeer NetDrainLocalPeer
#define NetSenderLocalRouteHash NetDrainLocalRouteHash
#define NetSenderLocalRouteKey NetDrainLocalRouteKey
#define NetSenderLocalState NetDrainLocalState
#define NetInterface NetLocalDrainClock
#include "../../NetSender/NetSender/src/NetSenderLocalState.cpp"
#include "../../NetSender/NetSender/src/NetSenderLocal.cpp"
#undef NetInterface
#undef NetSenderLocalState
#undef NetSenderLocalRouteKey
#undef NetSenderLocalRouteHash
#undef NetSenderLocalPeer
#undef NetSenderLocalInput
#undef NetSenderLocalInboxState
#undef NetSenderLocalInboxLane
#undef NetSenderLocalInboxCall
#undef NetSenderLocalChunk
#undef NetSenderLocalPolicy
#undef NetSenderLocalListener
#undef NetSenderLocalInbox
#undef NetSenderLocal
#undef NetSenderIpcChannel

bool NetLocalDrainIpc::m_enabled = false;
uint32_t NetLocalDrainIpc::m_advance = 0;
uint32_t NetLocalDrainIpc::m_writes[3] = {};
int32_t NetLocalDrainIpc::trySend(const uint8_t* data, uint32_t size, int32_t type)
{
    if (!m_enabled) { return NetSenderIpcChannel::trySend(data, size, type); }
    NetSenderLocalPacketView packet = {};
    if (NetSenderLocalPacket::parse(data, size, packet) != NI_OK) { return NET_SENDER_IPC_INVALID; }
    if (packet.m_kind == NET_LOCAL_DATA || packet.m_kind == NET_LOCAL_OPEN)
    {
        const uint32_t id = packet.m_source[0];
        if (id < 1 || id > 2) { return NET_SENDER_IPC_INVALID; }
        ++m_writes[id];
        NetLocalDrainClock::m_now += m_advance;
        m_advance = 0;
    }
    return NET_SENDER_IPC_ACCEPTED;
}
int32_t NetLocalDrainIpc::flushNotifications()
{
    return m_enabled ? NET_SENDER_IPC_ACCEPTED : NetSenderIpcChannel::flushNotifications();
}

uint64_t NetLocalDrainClock::m_now = 0;
uint64_t NetLocalDrainClock::monotonicMilliseconds()
{
    return m_now;
}
#endif