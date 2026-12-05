#include "NetGatewayDeadlineTest.h"
#include "NetGatewayDeadlineFixture.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)

#include <cstdio>
#include <stdexcept>
#define NetInterfaceConnection NetGatewayDeadlineConnection
#define NetGatewayClientChannelState NetGatewayDeadlineState
#define NetInterface NetGatewayDeadlineClock
#include "../../NetInterface/NetInterface/src/NetGatewayClientChannelState.cpp"
#undef NetInterface
#undef NetGatewayClientChannelState
#undef NetInterfaceConnection

/** 只在测试外层报告失败，不触发进程崩溃
@param [in] passed 预期条件
@param [in] message 诊断文字
*/
static void GatewayDeadlineRequire(bool passed, const char* message)
{
    if (!passed)
    {
        throw std::runtime_error(message);
    }
}

uint64_t NetGatewayDeadlineClock::m_now = 1000;
uint64_t NetGatewayDeadlineClock::monotonicMilliseconds()
{
    return m_now;
}
NetGatewayDeadlineEvents::NetGatewayDeadlineEvents() :
m_ready(0), m_frames(0), m_bad(false), m_atReady(false), m_after(0), m_refuseFrame(0), m_acceptRefused(false)
{
}
void NetGatewayDeadlineEvents::onReady(uint64_t peer)
{
    m_bad = m_bad || peer != 1 || ++m_ready != 1;
    if (m_atReady)
    {
        NetGatewayDeadlineClock::m_now = m_after;
    }
}
bool NetGatewayDeadlineEvents::onFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    ++m_frames;
    m_bad = m_bad || peer != 1 || frame.m_kind != NI_REQUEST || frame.m_requestId != (m_refuseFrame == 0 ? m_frames : m_frames == 1 ? 1 : m_refuseFrame) ||
        frame.m_payloadSize != 1 || frame.m_payload == nullptr || frame.m_payload[0] != 0x52;
    if (!m_atReady && m_frames == 1)
    {
        NetGatewayDeadlineClock::m_now = m_after;
    }
    return m_refuseFrame == 0 || frame.m_requestId != m_refuseFrame || m_acceptRefused;
}
void NetGatewayDeadlineEvents::onClosed(uint64_t, int32_t, int32_t)
{
    m_bad = true;
}

/** 搬运实际TLS输出，保留未被接纳后缀
@param [in,out] source 真实发送连接
@param [in,out] destination 真实接收连接
*/
static void GatewayDeadlineTransfer(NetInterfaceConnection& source, NetInterfaceConnection& destination)
{
    const uint8_t* bytes = nullptr;
    uint32_t size = 0, consumed = 0;
    GatewayDeadlineRequire(source.peekOutput(bytes, size) >= 0 &&
        destination.feed(bytes, size, consumed) >= 0 && source.consumeOutput(consumed) >= 0, "deadline TLS transfer");
}

/** 真实TLS握手后输入两帧与EOF，外层终止时间固定为1000
@param [in] atReady 是否在就绪回调跨界
@param [in] boundary 排空回调或背压重试相对各自截止的偏移
@param [in] refusal 0排空场景，1前帧接纳耗时，2首次拒收回调耗时
@return 交付计数与固定期限收敛结果匹配
*/
static bool GatewayDeadlineScenario(bool atReady, int boundary, uint32_t refusal = 0)
{
    NetGatewayDeadlineClock::m_now = 1000;
    NetGatewayDeadlineEvents events;
    events.m_atReady = atReady;
    events.m_after = refusal == 0 ? static_cast<uint64_t>(1100 + boundary) : 1150;
    events.m_refuseFrame = refusal == 0 ? 0 : refusal == 1 ? 2 : 1;
    NetGatewayDeadlineState state(101, nullptr);
    state.m_listener = &events;
    state.m_phase = NET_GATEWAY_CLIENT_HANDSHAKING;
    state.m_options = netGatewayDeadlineTlsOptions(false, "localhost");
    state.m_startedAt = 1000;
    state.m_connection.reset(new NetGatewayDeadlineConnection(state.m_options));
    NetInterfaceConnection server(netGatewayDeadlineTlsOptions(true, nullptr));
    bool ready = false;
    for (uint32_t step = 0; step < 20000; ++step)
    {
        GatewayDeadlineRequire(state.m_connection->progress(1000) >= 0 && server.progress(1000) >= 0,
            "deadline TLS handshake");
        GatewayDeadlineTransfer(*state.m_connection, server);
        GatewayDeadlineTransfer(server, *state.m_connection);
        if (state.m_connection->status() == NET_INTERFACE_TLS_READY && server.status() == NET_INTERFACE_TLS_READY)
        {
            ready = true;
            break;
        }
    }
    GatewayDeadlineRequire(ready, "deadline TLS handshake step limit");
    const uint8_t body = 0x52;
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_REQUEST;
    frame.m_productId = 101;
    frame.m_messageType = 7;
    frame.m_payload = &body;
    frame.m_payloadSize = 1;
    for (uint64_t id = 1; id <= (refusal == 2 ? 1U : 2U); ++id)
    {
        frame.m_requestId = id;
        GatewayDeadlineRequire(server.send(frame) == NI_OK, "deadline two actual frames");
    }
    for (uint32_t step = 0; step < 20; ++step)
    {
        GatewayDeadlineRequire(server.progress(1000) >= 0, "deadline output progress");
        GatewayDeadlineTransfer(server, *state.m_connection);
        if (server.outputState() == NI_OK)
        {
            break;
        }
    }
    GatewayDeadlineRequire(server.outputState() == NI_OK, "deadline ciphertext remained unsent");
    state.m_timing.configure(0, 100);
    if (refusal != 0)
    {
        state.advanceInput(1000);
        const uint32_t offered = refusal == 1 ? 2 : 1;
        const bool original = !events.m_bad && events.m_ready == 1 && events.m_frames == offered &&
            state.m_phase == NET_GATEWAY_CLIENT_ACTIVE && state.m_blockedDeadline == 1250;
        NetGatewayDeadlineClock::m_now = static_cast<uint64_t>(1250 + boundary);
        events.m_acceptRefused = true;
        state.advanceInput(NetGatewayDeadlineClock::m_now);
        const bool passed = original && !events.m_bad && events.m_frames == offered + (boundary < 0 ? 1 : 0) &&
            (boundary < 0 ? state.m_phase == NET_GATEWAY_CLIENT_ACTIVE && state.m_blockedDeadline == 0 :
            state.m_phase == NET_GATEWAY_CLIENT_CLOSING && state.m_reason == NI_TIMEOUT);
        std::printf("GATEWAY_FIRST_REFUSAL kind=%u boundary=%d original=%u bad=%u ready=%u offers=%u phase=%d deadline=%llu reason=%d %s\n",
            refusal, boundary, original ? 1U : 0U, events.m_bad ? 1U : 0U, events.m_ready, events.m_frames,
            state.m_phase, static_cast<unsigned long long>(state.m_blockedDeadline), state.m_reason, passed ? "PASS" : "FAIL");
        return passed;
    }
    state.endInput(NI_OK, 1000);
    NetGatewayDeadlineClock::m_now = 1099;
    state.advanceInput(1099);
    const uint32_t expected = boundary < 0 ? 2 : atReady ? 0 : 1;
    const bool passed = !events.m_bad && events.m_ready == 1 && events.m_frames == expected &&
        state.m_phase == NET_GATEWAY_CLIENT_CLOSING && state.m_reason == NI_TRUNCATED;
    std::printf("GATEWAY_INPUT_DEADLINE readyCallback=%u boundary=%d frames=%u expected=%u reason=%d %s\n",
        atReady ? 1U : 0U, boundary, events.m_frames, expected, state.m_reason, passed ? "PASS" : "FAIL");
    return passed;
}

NetGatewayDeadlineConnection* NetGatewayDeadlineConnection::m_target = nullptr;
uint64_t NetGatewayDeadlineConnection::m_afterReady = 0;
NetGatewayDeadlineConnection::NetGatewayDeadlineConnection(const NetInterfaceTlsOptions& options) : NetInterfaceConnection(options) {}
int32_t NetGatewayDeadlineConnection::progress(uint64_t now)
{
    const int32_t result = NetInterfaceConnection::progress(now);
    if (result == NET_INTERFACE_TLS_READY && m_target == this)
    {
        NetGatewayDeadlineClock::m_now = m_afterReady;
        m_target = nullptr;
    }
    return result;
}

/** 实际 TLS 的最后一步完成时仍应满足较早的总启动或业务握手期限。
@param [in] origin 单调起点0或1000
@param [in] startup 是否由80ms总启动先到期；否则TLS的100ms先到期
@param [in] boundary -1、0、1为截止前、等值、之后
@return onReady和首次原因符合独立预期
*/
static bool GatewayHandshakeCompletion(uint64_t origin, bool startup, int boundary)
{
    NetGatewayDeadlineClock::m_now = origin;
    NetGatewayDeadlineEvents events;
    NetGatewayDeadlineState state(101, nullptr);
    state.m_listener = &events;
    state.m_phase = NET_GATEWAY_CLIENT_HANDSHAKING;
    state.m_options = netGatewayDeadlineTlsOptions(false, "localhost");
    state.m_options.handshakeTimeoutMs = 100;
    state.m_startedAt = origin;
    state.m_tlsDeadline = origin + 100;
    state.m_timing.configure(startup ? 80 : 120, 100);
    state.m_connection.reset(new NetGatewayDeadlineConnection(state.m_options));
    NetInterfaceConnection server(netGatewayDeadlineTlsOptions(true, nullptr));
    NetGatewayDeadlineConnection::m_target = state.m_connection.get();
    NetGatewayDeadlineConnection::m_afterReady = origin + (startup ? 80 : 100) + boundary;
    try
    {
        for (uint32_t step = 0; step < 512 && NetGatewayDeadlineConnection::m_target; ++step)
        {
            GatewayDeadlineRequire(server.progress(origin) >= 0, "gateway final TLS peer");
            GatewayDeadlineTransfer(server, *state.m_connection);
            state.advanceInput(origin);
            if (state.m_phase < NET_GATEWAY_CLIENT_CLOSING)
            {
                GatewayDeadlineTransfer(*state.m_connection, server);
            }
        }
        const bool expired = boundary >= 0;
        const bool passed = NetGatewayDeadlineConnection::m_target == nullptr && !events.m_bad &&
            events.m_ready == (expired ? 0U : 1U) && events.m_frames == 0 &&
            state.m_phase == (expired ? NET_GATEWAY_CLIENT_CLOSING : NET_GATEWAY_CLIENT_ACTIVE) &&
            (!expired || state.m_reason == (startup ? NI_TIMEOUT : NET_INTERFACE_TLS_TIMEOUT));
        NetGatewayDeadlineConnection::m_target = nullptr;
        std::printf("GATEWAY_TLS_COMPLETION origin=%llu startup=%u boundary=%d %s\n",
            static_cast<unsigned long long>(origin), startup ? 1U : 0U, boundary, passed ? "PASS" : "FAIL");
        return passed;
    }
    catch (...) { NetGatewayDeadlineConnection::m_target = nullptr; throw; }
}

void NetGatewayDeadlineTest::run()
{
    uint32_t failures = 0;
    for (uint32_t origin = 0; origin < 2; ++origin)
        for (uint32_t startup = 0; startup < 2; ++startup)
            for (int boundary = -1; boundary <= 1; ++boundary)
                if (!GatewayHandshakeCompletion(origin * 1000, startup != 0, boundary))
                {
                    ++failures;
                }
    for (uint32_t atReady = 0; atReady != 2; ++atReady)
    {
        for (int boundary = -1; boundary <= 1; ++boundary)
        {
            if (!GatewayDeadlineScenario(atReady != 0, boundary))
            {
                ++failures;
            }
        }
    }
    for (uint32_t refusal = 1; refusal <= 2; ++refusal)
    {
        for (int boundary = -1; boundary <= 1; ++boundary)
        {
            if (!GatewayDeadlineScenario(false, boundary, refusal))
            {
                ++failures;
            }
        }
    }
    if (failures != 0)
    {
        throw std::runtime_error("gateway input delivered after fixed drain deadline");
    }
}
#endif