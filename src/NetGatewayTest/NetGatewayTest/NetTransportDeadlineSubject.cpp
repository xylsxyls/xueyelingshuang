#include "NetTransportDeadlineFixture.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
uint64_t NetTransportDeadlineClock::m_now = 100000;

uint64_t NetTransportDeadlineClock::monotonicMilliseconds()
{
    return m_now;
}

// 只复制并重命名当前生产运输TU。依赖已预先包含，时钟替换不进入SDK或TLS实现。
#define NetTransport NetDeadlineDirect
#define NetTransportState NetDeadlineDirectState
#define NetTransportPeer NetDeadlineDirectPeer
#define NetRelayTransport NetDeadlineRelay
#define NetRelayTransportState NetDeadlineRelayState
#define NetRelayTransportPeer NetDeadlineRelayPeer
#define NetRelayTransportWrite NetDeadlineRelayWrite
#define NetRelayTransportListener NetDeadlineRelayListener
#define NetLinkTransport NetDeadlineLink
#define NetLinkTransportState NetDeadlineLinkState
#define NetLinkTransportPeer NetDeadlineLinkPeer
#define NetInterfaceConnection NetDeadlineTlsConnection
#define NetInterfaceLink NetDeadlineAuthLink
#define NetInterface NetTransportDeadlineClock
#include "../../NetPeer/NetPeer/src/NetTransport.cpp"
#include "../../NetPeer/NetPeer/src/NetTransportState.cpp"
#include "../../NetPeer/NetPeer/src/NetRelayTransport.cpp"
#include "../../NetPeer/NetPeer/src/NetRelayTransportState.cpp"
#include "../../NetPeer/NetPeer/src/NetLinkTransport.cpp"
#include "../../NetPeer/NetPeer/src/NetLinkTransportState.cpp"
#undef NetInterface
#undef NetInterfaceLink
#undef NetInterfaceConnection
#undef NetLinkTransportPeer
#undef NetLinkTransportState
#undef NetLinkTransport
#undef NetRelayTransportListener
#undef NetRelayTransportWrite
#undef NetRelayTransportPeer
#undef NetRelayTransportState
#undef NetRelayTransport
#undef NetTransportPeer
#undef NetTransportState
#undef NetTransport

#define NetSenderLocal NetDeadlineSenderRaw
#define NetSenderLink NetDeadlineSenderLink
#define NetSenderLinkState NetDeadlineSenderState
#define NetSenderLinkPeer NetDeadlineSenderPeer
#define NetInterfaceLink NetDeadlineAuthLink
#define NetInterface NetTransportDeadlineClock
#include "../../NetSender/NetSender/src/NetSenderLinkState.cpp"
#undef NetInterface
#undef NetInterfaceLink
#undef NetSenderLinkPeer
#undef NetSenderLinkState
#undef NetSenderLink
#undef NetSenderLocal
#endif