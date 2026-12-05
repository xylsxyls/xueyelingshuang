#include "NetProxyDeadlineFixture.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include <cstdio>
#include <cstring>
#include <stdexcept>

#define NetSenderServiceProxy NetProxyDeadlineSubject
#define NetInterface NetProxyDeadlineClock
#include "../../NetSender/NetSender/src/NetSenderServiceProxy.cpp"
#undef NetInterface
#undef NetSenderServiceProxy

uint64_t NetProxyDeadlineClock::m_now = 0;
NetProxyDeadlineAccess::Type NetProxyDeadlineAccess::m_member = nullptr;
template class NetProxyDeadlineRegistration<&NetProxyDeadlineSubject::m_state>;

uint64_t NetProxyDeadlineClock::monotonicMilliseconds()
{
    return m_now;
}

/** 实际正文池增长时推进单调时钟，不伪造接纳成功或复制内容
@param [in] origin 请求进入时刻，分别取零与1000
@param [in] elapsed 准备后耗时，99/100/101对应固定100毫秒预算边界
@return 截止没有延长、正文正确且到期记录不会成为可发送子请求
*/
static bool ProxyDeadlineScenario(uint64_t origin, uint32_t elapsed)
{
    NetProxyDeadlineClock::m_now = origin;
    uint32_t growth = 0;
    NetBufferPoolConfig bodies;
    for (size_t index = 0; index < sizeof(bodies.m_classes) / sizeof(bodies.m_classes[0]); ++index)
    {
        bodies.m_classes[index].initialCapacity = 0;
        /** 在实际正文槽增长之后模拟准备阶段耗时
        @param [in] slots 本次增长槽数，只用于确认实际增长
        @param [in] bytes 本次申请字节数，只用于确认实际增长
        */
        // slots/bytes 为实际新增槽数及字节数；两者非零时记录增长并设定测试时钟，无返回值。
        bodies.m_classes[index].m_onGrowth = [&growth, origin, elapsed](size_t slots, uint64_t bytes)
        {
            if (slots != 0 && bytes != 0)
            {
                ++growth;
                NetProxyDeadlineClock::m_now = origin + elapsed;
            }
        };
    }
    NetSenderLocalInbox inbox;
    NetSenderService service(inbox);
    NetProxyDeadlineSubject proxy(service);
    LockFreeHashMapPoolConfig records;
    records.initialCapacity = 1;
    records.maximumCapacity = 1;
    records.lookupCacheCapacity = 0;
    if (proxy.configurePools(bodies, records) != NI_OK || NetProxyDeadlineAccess::m_member == nullptr)
    {
        return false;
    }
    uint8_t body[4096];
    std::memset(body, 0x45, sizeof(body));
    uint8_t encoded[4112] = {};
    uint32_t required = 0;
    if (NetInterfaceRpc::encode(NI_REQUEST, 100, 0, body, sizeof(body),
        encoded, sizeof(encoded), required) != NI_OK)
    {
        return false;
    }
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_REQUEST;
    frame.m_requestId = 7;
    frame.m_productId = 101;
    frame.m_messageType = 700;
    frame.m_payload = encoded;
    frame.m_payloadSize = required;
    NetInterfaceOrigin source = {};
    source.m_endpoint = 41;
    source.m_platform = 1;
    source.m_device[0] = 7;
    if (!proxy.accept(frame, source) || !proxy.valid() || growth == 0)
    {
        return false;
    }
    NetSenderServiceProxyState& state = *(proxy.*NetProxyDeadlineAccess::m_member);
    if (state.m_first == UINT32_MAX)
    {
        return false;
    }
    const uint32_t index = state.m_first;
    const NetSenderProxyCall& call = state.call(index);
    const uint64_t actual = call.m_deadline;
    bool passed = actual == origin + 100 && call.m_size == sizeof(body) &&
        call.m_wire.data() != nullptr && std::memcmp(call.m_wire.data() + 16, body, sizeof(body)) == 0 &&
        call.m_child == 0 && call.m_phase == NET_SERVICE_PROXY_QUEUED;
    if (elapsed >= 100)
    {
        NetInterfaceFrame output = {};
        passed = !state.prepare(index, origin + elapsed, output) && passed;
        passed = state.m_first == UINT32_MAX && state.m_records->statistics().occupied == 0 && passed;
    }
    std::printf("PROXY_FIXED_DEADLINE origin=%llu elapsed=%u expected=%llu actual=%llu growth=%u %s\n",
        static_cast<unsigned long long>(origin), elapsed, static_cast<unsigned long long>(origin + 100),
        static_cast<unsigned long long>(actual), growth, passed ? "PASS" : "FAIL");
    return passed;
}

/** 接近单调时钟上界时核对请求与取消宽限采用饱和期限
@param [in] stage 0请求期限，1实际取消帧，2等待中自然到期
@return 上界前不误回收取消，上界处唯一回收，且绝不回绕到小数值
*/
static bool ProxyDeadlineSaturation(uint32_t stage)
{
    NetProxyDeadlineClock::m_now = UINT64_MAX - (stage == 0 ? 50 : 200);
    NetSenderLocalInbox inbox;
    NetSenderService service(inbox);
    NetProxyDeadlineSubject proxy(service);
    if (proxy.configureCancelTimeout(200) != NI_OK) { return false; }
    uint8_t bytes[16] = {};
    uint32_t size = 0;
    if (NetInterfaceRpc::encode(NI_REQUEST, 100, 0, nullptr, 0, bytes, sizeof(bytes), size) != NI_OK) { return false; }
    NetInterfaceFrame input = {};
    input.m_kind = NI_REQUEST; input.m_requestId = 7; input.m_productId = 101; input.m_messageType = 700;
    input.m_payload = bytes; input.m_payloadSize = size;
    NetInterfaceOrigin origin = {};
    origin.m_endpoint = 41; origin.m_platform = 1; origin.m_device[0] = 7;
    if (!proxy.accept(input, origin) || !proxy.valid() || NetProxyDeadlineAccess::m_member == nullptr) { return false; }
    NetSenderServiceProxyState& state = *(proxy.*NetProxyDeadlineAccess::m_member);
    const uint32_t index = state.m_first;
    if (index == UINT32_MAX) { return false; }
    NetSenderProxyCall& call = state.call(index);
    bool passed = call.m_deadline == (stage == 0 ? UINT64_MAX : UINT64_MAX - 100);
    if (stage != 0)
    {
        // 白盒只建立已成功发送的等待前置条件，取消和到期均执行正式状态转换。
        call.m_child = 8; call.m_phase = NET_SERVICE_PROXY_WAITING;
        NetProxyDeadlineClock::m_now = UINT64_MAX - 100;
        if (stage == 1)
        {
            input.m_kind = NI_CANCEL; input.m_payload = nullptr; input.m_payloadSize = 0;
            passed = proxy.accept(input, origin) && proxy.valid() && passed;
        }
        NetInterfaceFrame output = {};
        const bool pending = state.prepare(index, UINT64_MAX - 1, output);
        passed = pending && output.m_kind == NI_CANCEL && output.m_requestId == 8 &&
            state.m_first == index && passed;
        if (state.m_first == index)
        {
            passed = state.call(index).m_cancelUntil == UINT64_MAX && passed;
            passed = !state.prepare(index, UINT64_MAX, output) && state.m_first == UINT32_MAX &&
                state.m_records->statistics().occupied == 0 && passed;
        }
    }
    std::printf("PROXY_SATURATED_DEADLINE stage=%u %s\n", stage, passed ? "PASS" : "FAIL");
    return passed;
}

/** 在普通时刻独立核对配置的取消宽限，避免饱和运算掩盖忽略配置
@param [in] origin 受控单调毫秒起点，取0或1000
@param [in] explicitCancel true交付实际取消帧，false由根请求自然到期
@param [in] defaultControl true重新设置默认5000毫秒，仍按200毫秒预期判断，必须返回false
@return 非默认宽限恰好生效且截止唯一回收时true
*/
static bool ProxyConfiguredCancelDeadline(uint64_t origin, bool explicitCancel, bool defaultControl)
{
    NetProxyDeadlineClock::m_now = origin;
    NetSenderLocalInbox inbox;
    NetSenderService service(inbox);
    NetProxyDeadlineSubject proxy(service);
    if (proxy.configureCancelTimeout(200) != NI_OK ||
        (defaultControl && proxy.configureCancelTimeout(5000) != NI_OK)) { return false; }
    uint8_t bytes[16] = {};
    uint32_t size = 0;
    if (NetInterfaceRpc::encode(NI_REQUEST, 100, 0, nullptr, 0, bytes, sizeof(bytes), size) != NI_OK) { return false; }
    NetInterfaceFrame input = {};
    input.m_kind = NI_REQUEST; input.m_requestId = 7; input.m_productId = 101; input.m_messageType = 700;
    input.m_payload = bytes; input.m_payloadSize = size;
    NetInterfaceOrigin source = {};
    source.m_endpoint = 41; source.m_platform = 1; source.m_device[0] = 7;
    if (!proxy.accept(input, source) || !proxy.valid() || NetProxyDeadlineAccess::m_member == nullptr) { return false; }
    NetSenderServiceProxyState& state = *(proxy.*NetProxyDeadlineAccess::m_member);
    const uint32_t index = state.m_first;
    if (index == UINT32_MAX || state.call(index).m_deadline != origin + 100) { return false; }
    // 仅建立子请求已交付的前置条件，实际取消、准备及到期回收均执行生产函数。
    state.call(index).m_child = 8;
    state.call(index).m_phase = NET_SERVICE_PROXY_WAITING;
    if (explicitCancel)
    {
        NetProxyDeadlineClock::m_now = origin + 20;
        input.m_kind = NI_CANCEL; input.m_payload = nullptr; input.m_payloadSize = 0;
        if (!proxy.accept(input, source) || !proxy.valid()) { return false; }
    }
    const uint64_t deadline = origin + (explicitCancel ? 20 : 100) + 200;
    NetInterfaceFrame output = {};
    if (!state.prepare(index, deadline - 1, output) || state.m_first != index ||
        output.m_kind != NI_CANCEL || output.m_requestId != 8 || output.m_productId != 101 ||
        output.m_messageType != 700 || state.call(index).m_phase != NET_SERVICE_PROXY_CANCEL ||
        state.call(index).m_cancelUntil != deadline) { return false; }
    return !state.prepare(index, deadline, output) && state.m_first == UINT32_MAX &&
        state.m_records->statistics().occupied == 0;
}

void NetProxyDeadlineTest::run()
{
    uint32_t failures = 0;
    for (uint32_t start = 0; start != 2; ++start)
    {
        for (uint32_t elapsed = 99; elapsed <= 101; ++elapsed)
        {
            if (!ProxyDeadlineScenario(start == 0 ? 0 : 1000, elapsed))
            {
                ++failures;
            }
        }
    }
    for (uint32_t stage = 0; stage < 3; ++stage)
    {
        if (!ProxyDeadlineSaturation(stage)) { ++failures; }
    }
    for (uint32_t start = 0; start < 2; ++start)
    {
        for (uint32_t kind = 0; kind < 2; ++kind)
        {
            const uint64_t origin = start == 0 ? 0 : 1000;
            const bool passed = ProxyConfiguredCancelDeadline(origin, kind != 0, false) &&
                !ProxyConfiguredCancelDeadline(origin, kind != 0, true);
            std::printf("PROXY_CONFIGURED_CANCEL origin=%llu explicit=%u %s\n",
                static_cast<unsigned long long>(origin), kind, passed ? "PASS" : "FAIL");
            if (!passed) { ++failures; }
        }
    }
    if (failures != 0)
    {
        throw std::runtime_error("proxy request preparation extended the fixed deadline");
    }
}
#endif