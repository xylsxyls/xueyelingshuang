#include "NetCloseDeadlineTest.h"
#include "NetCloseDeadlineFixture.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "ProtoMessageManager/ProtoMessageManagerAPI.h"
#include <cstdio>
#include <stdexcept>
uint64_t NetCloseClockHelper::m_now = 0;
uint64_t NetCloseClockHelper::serviceGatewayNow() { return m_now; }
NetCloseClockLink::NetCloseClockLink(NetSenderLocalInbox& inbox) :
NetSenderLink(inbox), m_blocked(true), m_attempts(0), m_accepted(0) {}
bool NetCloseClockLink::poll() { return true; }
int32_t NetCloseClockLink::sendControl(uint64_t, const NetInterfaceFrame& frame)
{
    if (frame.m_messageType != NI_GATEWAY_CHANNEL_CLOSE)
    {
        return NI_OK;
    }
    ++m_attempts;
    if (m_blocked)
    {
        return NI_LIMIT_EXCEEDED;
    }
    ++m_accepted;
    return NI_OK;
}
#define NetSenderLink NetCloseClockLink
#define NetSenderServiceGatewayHelper NetCloseClockHelper
#define NetSenderServiceGateway NetCloseClockServiceGateway
#define NetSenderServiceGatewayState NetCloseClockServiceGatewayState
#define NetSenderServiceGatewayClient NetCloseClockServiceGatewayClient
#define NetSenderServiceGatewayListener NetCloseClockServiceGatewayListener
#define NetSenderServiceGatewayConfig NetCloseClockServiceGatewayConfig
#define NetSenderServiceOutgoingTransport NetCloseClockServiceOutgoingTransport
#include "../../NetSender/NetSender/src/NetSenderServiceGateway.cpp"
#include "../../NetSender/NetSender/src/NetSenderServiceGatewayState.cpp"
#include "../../NetSender/NetSender/src/NetSenderServiceOutgoingTransport.cpp"
#undef NetSenderServiceOutgoingTransport
#undef NetSenderServiceGatewayConfig
#undef NetSenderServiceGatewayListener
#undef NetSenderServiceGatewayClient
#undef NetSenderServiceGatewayState
#undef NetSenderServiceGateway
#undef NetSenderServiceGatewayHelper
#undef NetSenderLink

template struct NetCloseClockMember<NetCloseClockStateTag, &NetCloseClockServiceGateway::m_state>;
NetCloseClockEvents::NetCloseClockEvents() :
m_ready(0), m_outgoingClosed(0), m_closed(0), m_reason(0), m_bad(false) {}
void NetCloseClockEvents::onLinkReady(uint64_t, const NetInterfaceLinkPeer&) { ++m_ready; }
bool NetCloseClockEvents::onLinkControl(uint64_t, const NetInterfaceFrame&) { m_bad = true; return true; }
bool NetCloseClockEvents::onLinkRecord(uint64_t, const NetInterfaceTunnelRecord&) { m_bad = true; return true; }
void NetCloseClockEvents::onLinkClosed(uint64_t, int32_t) { ++m_outgoingClosed; }
void NetCloseClockEvents::onGatewayServiceReady() { m_bad = true; }
void NetCloseClockEvents::onGatewayClientReady(uint64_t, uint32_t, const NetInterfaceOrigin&) { m_bad = true; }
bool NetCloseClockEvents::onGatewayClientFrame(uint64_t, uint32_t, const NetInterfaceFrame&, const NetInterfaceOrigin&)
{ m_bad = true; return true; }
void NetCloseClockEvents::onGatewayClientClosed(uint64_t, int32_t) { m_bad = true; }
void NetCloseClockEvents::onGatewayServiceClosed(int32_t reason) { ++m_closed; m_reason = reason; }

/** 真正调用出站公开适配器，再观察状态推进；仅初始认证完成态由白盒安排。
@param [in] origin 合法单调起点，零或1000
@param [in] elapsed 第一次拒收后的经过时间，99/100/101
@param [in] writable 下层是否恢复接纳
@return 原始关闭期限和唯一结束均符合预期
*/
static bool CloseDeadlineScenario(uint64_t origin, uint32_t elapsed, bool writable)
{
    NetCloseClockHelper::m_now = origin;
    NetSenderLocalInbox inbox;
    NetCloseClockEvents events;
    NetCloseClockServiceGateway gateway(inbox);
    NetCloseClockServiceGatewayState& state = *(gateway.*netCloseClockState(NetCloseClockStateTag()));
    state.m_phase = NET_SERVICE_READY;
    state.m_peer = 1;
    state.m_listener = &events;
    state.m_config.m_closeMs = 100;
    NetCloseClockServiceOutgoingTransport outgoing(gateway);
    NetInterfaceLinkOptions options = {};
    options.m_version = 3; options.m_role = NI_LINK_CLIENT;
    uint64_t peer = 0;
    bool passed = outgoing.connect("local", 1, options, &events, peer) == NI_OK && outgoing.poll() && events.m_ready == 1;
    ProtoMessage message;
    message.setKeyValue(NI_GATEWAY_CHANNEL, Variant(NetSenderServiceGatewayHelper::littleEndian(UINT64_C(1))));
    message.setKeyValue(NI_GATEWAY_TARGET_PRODUCT, Variant(NetSenderServiceGatewayHelper::littleEndian(UINT64_C(7))));
    std::string bytes;
    passed = message.toString(bytes) && passed;
    NetInterfaceFrame open = {};
    open.m_kind = NI_REQUEST; open.m_requestId = 1; open.m_messageType = NI_GATEWAY_OPEN;
    open.m_payload = reinterpret_cast<const uint8_t*>(bytes.data()); open.m_payloadSize = static_cast<uint32_t>(bytes.size());
    passed = outgoing.sendControl(peer, open) == NI_OK && passed;
    outgoing.shutdown();
    passed = state.m_outgoingClose == peer && events.m_outgoingClosed == 0 && passed;
    state.advance();
    passed = !state.closing() && state.m_outgoingCloseSince == origin && state.m_link.m_attempts == 1 && passed;
    NetCloseClockHelper::m_now = origin + elapsed;
    state.m_link.m_blocked = !writable;
    state.advance();
    const bool expired = elapsed >= 100;
    passed = passed && state.closing() == expired && state.m_link.m_accepted == (!expired && writable ? 1U : 0U) &&
        state.m_link.m_attempts == (expired ? 1U : 2U);
    NetCloseClockServiceOutgoingTransport retry(gateway);
    uint64_t next = 0;
    const int32_t connected = retry.connect("local", 1, options, &events, next);
    passed = passed && connected == (!expired && writable ? NI_OK : NI_INVALID_STATE);
    if (expired)
    {
        state.poll();
        state.poll();
        passed = passed && events.m_closed == 1 && events.m_reason == NI_LIMIT_EXCEEDED;
    }
    gateway.shutdown();
    passed = passed && events.m_closed == 1 && !events.m_bad;
    std::printf("SERVICE_CLOSE origin=%llu elapsed=%u writable=%u %s\n",
        static_cast<unsigned long long>(origin), elapsed, writable ? 1U : 0U, passed ? "PASS" : "FAIL");
    return passed;
}
void NetCloseDeadlineTest::run()
{
    bool passed = true;
    for (uint32_t origin = 0; origin < 2; ++origin)
    {
        for (uint32_t elapsed = 99; elapsed <= 101; ++elapsed)
        {
            for (uint32_t writable = 0; writable < 2; ++writable)
            {
                passed = CloseDeadlineScenario(origin * 1000, elapsed, writable != 0) && passed;
            }
        }
    }
    if (!passed)
    {
        throw std::runtime_error("service outgoing close deadline");
    }
}
#endif