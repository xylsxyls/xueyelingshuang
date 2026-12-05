#include "NetManagedDeadlineTest.h"
#include "NetManagedDeadlineFixture.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "CSystem/CSystemAPI.h"
#include <cstdio>

uint64_t NetManagedDeadlineClock::m_now = 0;
uint64_t NetManagedDeadlineClock::m_afterSample = 0;
uint64_t NetManagedDeadlineClock::monotonicMilliseconds()
{
    const uint64_t result = m_now;
    if (m_afterSample != 0)
    {
        m_now = m_afterSample; m_afterSample = 0;
    }
    return result;
}

uint32_t NetManagedBudgetRpc::m_restoreMs = 0;
int32_t NetManagedBudgetRpc::encode(uint16_t kind, uint32_t value, uint64_t parent, const uint8_t* data, uint32_t size,
    uint8_t* output, uint32_t capacity, uint32_t& required)
{
    const int32_t result = NetInterfaceRpc::encode(kind, value, parent, data, size, output, capacity, required);
    if (result == NI_OK && kind == NI_REQUEST && parent == 13 && m_restoreMs != 0)
    {
        NetManagedDeadlineClock::m_now += m_restoreMs;
        m_restoreMs = 0;
    }
    return result;
}

#define NetInterfaceRpc NetManagedBudgetRpc
#define NetSenderServiceManaged NetBudgetManaged
#define NetSenderServiceManagedPeer NetBudgetManagedPeer
#define NetSenderServiceManagedSink NetBudgetManagedSink
#define NetInterfaceService NetManagedBudgetEnvelope
#define NetInterface NetManagedDeadlineClock
#define CSystem NetManagedDeadlineSystem
#include "../../NetSender/NetSender/src/NetSenderServiceManaged.cpp"
#undef NetInterfaceRpc
#undef CSystem
#undef NetInterface
#undef NetInterfaceService
#undef NetSenderServiceManagedSink
#undef NetSenderServiceManagedPeer
#undef NetSenderServiceManaged

uint64_t NetManagedDeadlineSystem::m_entropyAdvance = 0;
bool NetManagedDeadlineSystem::secureRandomBytes(uint8_t* output, uint32_t size)
{
    const bool result = CSystem::secureRandomBytes(output, size);
    if (result && m_entropyAdvance != 0)
    {
        NetManagedDeadlineClock::m_now += m_entropyAdvance;
        m_entropyAdvance = 0;
    }
    return result;
}
uint32_t NetManagedBudgetDelivery::m_hellos = 0;
uint32_t NetManagedBudgetDelivery::m_closes = 0;
int32_t NetManagedBudgetDelivery::m_reason = NI_OK;
uint32_t NetManagedBudgetDelivery::m_count = 0;
uint32_t NetManagedBudgetDelivery::m_remaining = 0;
bool NetManagedBudgetDelivery::m_bad = false;
uint64_t NetManagedBudgetEnvelope::m_afterWrap = 0;

int32_t NetManagedBudgetDelivery::accept(const NetInterfaceFrame& input, bool wrapped)
{
    ++m_count;
    NetInterfaceFrame frame = input;
    NetInterfaceOrigin origin = {};
    if (wrapped && (NetInterfaceService::unwrap(input, origin, frame) != NI_OK ||
        origin.m_endpoint != 41 || origin.m_platform != 1 || origin.m_device[0] != 7))
    {
        m_bad = true;
        return NI_PROTOCOL_ERROR;
    }
    NetInterfaceRpcView rpc = {};
    if (NetInterfaceRpc::parse(frame, rpc) != NI_OK || rpc.m_size != 4096 || rpc.m_parent != 13 ||
        frame.m_requestId != 5 || frame.m_productId != 101 || frame.m_messageType != 700)
    {
        m_bad = true;
        return NI_PROTOCOL_ERROR;
    }
    for (uint32_t index = 0; index < rpc.m_size; ++index)
    {
        if (rpc.m_data[index] != 0x46)
        {
            m_bad = true;
        }
    }
    m_remaining = rpc.m_value;
    return m_bad ? NI_PROTOCOL_ERROR : NI_OK;
}
int32_t NetManagedBudgetEnvelope::wrap(const NetInterfaceOrigin& origin, const uint8_t* data, uint32_t size,
    uint8_t* output, uint32_t capacity, uint32_t& required)
{
    const int32_t result = NetInterfaceService::wrap(origin, data, size, output, capacity, required);
    if (result == NI_OK && m_afterWrap != 0)
    {
        NetManagedDeadlineClock::m_now = m_afterWrap;
    }
    return result;
}
void NetManagedBudgetListenerProbe::onServiceReady(uint64_t) { NetManagedBudgetDelivery::m_bad = true; }
bool NetManagedBudgetListenerProbe::onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    if (origin.m_endpoint != 41 || origin.m_platform != 1 || origin.m_device[0] != 7)
    {
        NetManagedBudgetDelivery::m_bad = true;
    }
    NetManagedBudgetDelivery::accept(frame, false);
    return true;
}
void NetManagedBudgetListenerProbe::onServiceClosed(int32_t) { NetManagedBudgetDelivery::m_bad = true; }
NetManagedBudgetChannelProbe::NetManagedBudgetChannelProbe() : NetGatewayClientChannel(0), m_delayStage(0), m_delayMs(0) {}
int32_t NetManagedBudgetChannelProbe::connect(const char*, uint32_t, const NetInterfaceTlsOptions&,
    NetTransportListener*, uint64_t& peer) { peer = 0; return NI_NOT_SUPPORTED; }
bool NetManagedBudgetChannelProbe::poll() { return true; }
int32_t NetManagedBudgetChannelProbe::send(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (peer != 1)
    {
        NetManagedBudgetDelivery::m_bad = true; return NI_INVALID_STATE;
    }
    if (frame.m_kind == NI_HELLO)
    {
        ++NetManagedBudgetDelivery::m_hellos;
        return NI_OK;
    }
    return NetManagedBudgetDelivery::accept(frame, true);
}
void NetManagedBudgetChannelProbe::close(uint64_t peer, int32_t reason)
{
    NetManagedBudgetDelivery::m_bad = NetManagedBudgetDelivery::m_bad || peer != 1;
    ++NetManagedBudgetDelivery::m_closes;
    NetManagedBudgetDelivery::m_reason = reason;
}
int32_t NetManagedBudgetChannelProbe::configureCompression(uint64_t, const uint32_t*, uint32_t, bool)
{
    if (m_delayStage == 1) { NetManagedDeadlineClock::m_now += m_delayMs; }
    return NI_OK;
}
int32_t NetManagedBudgetChannelProbe::configureCompact(uint64_t, bool)
{
    if (m_delayStage == 2) { NetManagedDeadlineClock::m_now += m_delayMs; }
    return NI_OK;
}
void NetManagedBudgetChannelProbe::shutdown() {}

/** 验证生产组合在真实准备及NOI2封装之后交付原始期限，消费后归还所有队列额度
@param [in] direction 0业务回调、3内部依赖；均为真实路由可达的请求方向
@param [in] elapsed 准备或封装耗时，99/100/101分别为截止前/等于/超过
@param [in] afterWrap true仅在真实NOI2编码完成后推进时间，false在首次采样后推进
@return 回调次数、预算、正文、来源以及最终队列额度全部正确
*/
static bool ManagedRequestBudgetScenario(uint32_t direction, uint32_t elapsed, bool afterWrap)
{
    NetManagedDeadlineClock::m_now = 1000;
    NetManagedDeadlineClock::m_afterSample = 0;
    NetManagedBudgetEnvelope::m_afterWrap = 0;
    NetManagedBudgetDelivery::m_count = NetManagedBudgetDelivery::m_remaining = 0;
    NetManagedBudgetDelivery::m_bad = false;
    NetSenderLocalInbox inbox;
    NetManagedBudgetListenerProbe listener;
    NetBudgetManaged service(inbox);
    service.*netManagedBudgetMember(NetManagedBudgetListener()) = &listener;
    service.*netManagedBudgetMember(NetManagedBudgetProduct()) = 101;
    service.*netManagedBudgetMember(NetManagedBudgetEndpoint()) = 41;
    if (direction == 3)
    {
        (service.*netManagedBudgetMember(NetManagedBudgetChannel())).reset(new NetManagedBudgetChannelProbe());
    }
    NetSenderServiceQueue& queue = service.*netManagedBudgetMember(NetManagedBudgetQueue());
    std::vector<uint8_t> body(4096, 0x46), payload(4112);
    uint32_t required = 0;
    if (NetInterfaceRpc::encode(NI_REQUEST, 100, 13, body.data(), static_cast<uint32_t>(body.size()),
        payload.data(), static_cast<uint32_t>(payload.size()), required) != NI_OK)
    {
        return false;
    }
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_REQUEST; frame.m_requestId = 5; frame.m_productId = 101; frame.m_messageType = 700;
    frame.m_payload = payload.data(); frame.m_payloadSize = required;
    NetInterfaceOrigin origin = {};
    origin.m_endpoint = 41; origin.m_platform = 1; origin.m_device[0] = 7;
    const uint32_t lane = direction == 0 ? 0 : (direction == 3 ? 2 : 1);
    if (queue.push(lane, 41, frame, origin, 1000) != NI_OK)
    {
        return false;
    }
    queue.get(queue.first(lane))->m_channel = 7;
    if (afterWrap)
    {
        NetManagedBudgetEnvelope::m_afterWrap = 1000 + elapsed;
    }
    else
    {
        NetManagedDeadlineClock::m_afterSample = 1000 + elapsed;
    }
    (service.*netManagedBudgetMember(NetManagedBudgetPump()))(lane);
    const bool passed = !NetManagedBudgetDelivery::m_bad &&
        NetManagedBudgetDelivery::m_count == (elapsed < 100 ? 1U : 0U) &&
        (elapsed >= 100 || NetManagedBudgetDelivery::m_remaining == 100 - elapsed) &&
        queue.size() == 0 && queue.bytes() == 0;
    NetManagedBudgetEnvelope::m_afterWrap = NetManagedDeadlineClock::m_afterSample = 0;
    std::printf("MANAGED_REQUEST_BUDGET direction=%u elapsed=%u after_wrap=%u delivered=%u remaining=%u %s\n",
        direction, elapsed, afterWrap ? 1U : 0U, NetManagedBudgetDelivery::m_count,
        NetManagedBudgetDelivery::m_remaining, passed ? "PASS" : "FAIL");
    return passed;
}


/** 真实随机准备计入TLS就绪之后的原握手期限；不伪造TLS网络完成
@param [in] origin TLS就绪通知的协议时钟，覆盖0和非零epoch
@param [in] elapsed 真实随机函数返回前注入的准备耗时
@return 只有截止前输出HELLO，超时只有一次关闭且不发布端点
*/
static bool ManagedHandshakePreparation(uint64_t origin, uint32_t elapsed)
{
    NetManagedDeadlineClock::m_now = origin;
    NetManagedDeadlineClock::m_afterSample = 0;
    NetManagedDeadlineSystem::m_entropyAdvance = elapsed;
    NetManagedBudgetDelivery::m_bad = false;
    NetManagedBudgetDelivery::m_hellos = NetManagedBudgetDelivery::m_closes = 0;
    NetManagedBudgetDelivery::m_reason = NI_OK;
    NetSenderLocalInbox inbox;
    NetSenderServiceConfig config;
    config.m_dependencyHandshakeMs = 100;
    NetBudgetManaged service(inbox, config);
    service.*netManagedBudgetMember(NetManagedBudgetProduct()) = 101;
    service.*netManagedBudgetMember(NetManagedBudgetGeneration()) = 1;
    service.*netManagedBudgetMember(NetManagedBudgetLimit()) = 8;
    (service.*netManagedBudgetMember(NetManagedBudgetChannel())).reset(new NetManagedBudgetChannelProbe());
    (service.*netManagedBudgetMember(NetManagedBudgetReady()))(1);
    // 真正由外层轮询再次推进握手，而不是只检查人为写入的deadline字段。
    (service.*netManagedBudgetMember(NetManagedBudgetInternalPump()))();
    const bool timely = elapsed < 100;
    const bool passed = !NetManagedBudgetDelivery::m_bad &&
        NetManagedBudgetDelivery::m_hellos == (timely ? 1U : 0U) &&
        NetManagedBudgetDelivery::m_closes == (timely ? 0U : 1U) &&
        (timely || NetManagedBudgetDelivery::m_reason == NI_TIMEOUT) &&
        service.*netManagedBudgetMember(NetManagedBudgetEndpoint()) == 0;
    std::printf("MANAGED_HANDSHAKE origin=%llu elapsed=%u hello=%u closed=%u reason=%d %s\n",
        static_cast<unsigned long long>(origin), elapsed, NetManagedBudgetDelivery::m_hellos,
        NetManagedBudgetDelivery::m_closes, NetManagedBudgetDelivery::m_reason, passed ? "PASS" : "FAIL");
    NetManagedDeadlineSystem::m_entropyAdvance = 0;
    return passed;
}

/** 经过产品零的真实入站、路由和业务队列；分别耗尽入口或第二次改写的预算。
@param [in] stage 0 为未到期对照，1 为入口准备超时，2 为恢复父编号时超时
@return 原请求身份、回复状态和交付次数均正确时为 true
*/
static bool ManagedInboundParentBudget(uint32_t stage)
{
    NetSenderLocalInbox inbox;
    NetManagedBudgetListenerProbe listener;
    NetBudgetManaged service(inbox);
    service.*netManagedBudgetMember(NetManagedBudgetListener()) = &listener;
    NetEndpointRouter& router = service.*netManagedBudgetMember(NetManagedBudgetRouter());
    uint64_t& handler = service.*netManagedBudgetMember(NetManagedBudgetHandler());
    NetInterfaceOrigin origin = {};
    origin.m_endpoint = 41; origin.m_platform = 1; origin.m_device[0] = 7;
    const uint32_t negotiated[4] = {1, 1, 8, 4096};
    uint64_t endpoint = 0;
    if (router.addHandler(0, 8, handler) != NI_OK ||
        (service.*netManagedBudgetMember(NetManagedBudgetPeer()))(7, NI_LINK_SERVICE, origin, negotiated, endpoint) != NI_OK) { return false; }
    uint8_t request[17] = {}, wrapped[49] = {};
    const uint8_t byte = 0x46;
    uint32_t size = 0;
    if (NetInterfaceRpc::encode(NI_REQUEST, 1000, 13, &byte, 1, request, sizeof(request), size) != NI_OK ||
        NetInterfaceService::wrap(origin, request, size, wrapped, sizeof(wrapped), size) != NI_OK) { return false; }
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_REQUEST; frame.m_productId = 101; frame.m_requestId = 5; frame.m_messageType = 700;
    frame.m_payload = wrapped; frame.m_payloadSize = size;
    const uint64_t now = NetInterface::monotonicMilliseconds();
    if (stage == 1 && now < 1000) { return false; }
    NetManagedDeadlineClock::m_now = stage == 1 ? now - 1000 : now;
    NetManagedDeadlineClock::m_afterSample = 0;
    NetManagedBudgetRpc::m_restoreMs = stage == 2 ? 1000 : 0;
    NetManagedBudgetDelivery::m_count = 0;
    const bool accepted = (service.*netManagedBudgetMember(NetManagedBudgetInbound()))(7, NI_LINK_SERVICE, frame, origin);
    NetManagedBudgetRpc::m_restoreMs = 0;
    NetSenderServiceQueue& queue = service.*netManagedBudgetMember(NetManagedBudgetQueue());
    const uint32_t lane = stage == 1 ? 1 : 0;
    const NetSenderServiceManagedFrame* item = queue.get(queue.first(lane));
    if (!accepted || item == nullptr || queue.size() != 1) { return false; }
    NetInterfaceFrame queued = item->m_frame;
    queued.m_payload = item->m_bytes.data();
    NetInterfaceRpcView rpc = {};
    if (NetInterfaceRpc::parse(queued, rpc) != NI_OK) { return false; }
    if (stage == 1) { return queued.m_kind == NI_RESPONSE && queued.m_requestId == 5 && rpc.m_value == NI_RPC_TIMEOUT; }
    if (queued.m_kind != NI_REQUEST || rpc.m_parent != 13 || rpc.m_size != 1 || rpc.m_data[0] != byte) { return false; }
    if (stage == 0) { return rpc.m_value > 0 && rpc.m_value <= 1000; }
    (service.*netManagedBudgetMember(NetManagedBudgetPump()))(0);
    return queue.size() == 0 && NetManagedBudgetDelivery::m_count == 0;
}

/** 通过真实握手回复在发布内部路由前后分别耗尽原预算
@param [in] origin 固定时钟起点，包含零值
@param [in] elapsed 实际配置回调或池增长回调消耗毫秒
@param [in] stage 1压缩、2紧凑格式、3端点对象池增长
@return 到期不保留可用内部端点且只关闭一次
*/
static bool ManagedHandshakeReadyPreparation(uint64_t origin, uint32_t elapsed, uint32_t stage)
{
    NetManagedDeadlineClock::m_now = origin;
    NetManagedDeadlineClock::m_afterSample = 0;
    NetManagedDeadlineSystem::m_entropyAdvance = 0;
    NetManagedBudgetDelivery::m_bad = false;
    NetManagedBudgetDelivery::m_closes = NetManagedBudgetDelivery::m_hellos = 0;
    NetManagedBudgetDelivery::m_reason = NI_OK;
    NetSenderLocalInbox inbox;
    NetSenderServiceConfig config;
    config.m_dependencyHandshakeMs = 100;
    config.m_dependencyCapabilities = 25;
    NetBudgetManaged service(inbox, config);
    service.*netManagedBudgetMember(NetManagedBudgetProduct()) = 101;
    service.*netManagedBudgetMember(NetManagedBudgetGeneration()) = 1;
    service.*netManagedBudgetMember(NetManagedBudgetLimit()) = 8;
    NetManagedBudgetChannelProbe* channel = new NetManagedBudgetChannelProbe();
    channel->m_delayStage = stage; channel->m_delayMs = elapsed;
    (service.*netManagedBudgetMember(NetManagedBudgetChannel())).reset(channel);
    uint32_t growths = 0;
    bool armed = false;
    NetEndpointPools pools;
    pools.m_endpoints.initialCapacity = 1;
    pools.m_endpoints.maximumCapacity = -1;
    pools.m_endpoints.growFreeThreshold = 1000;
    // 未命名参数依次为增长槽数、字节数，本场景不使用；无返回值，指定阶段首次增长时推进测试时钟并记录次数。
    pools.m_endpoints.m_onGrowth = [&](size_t, uint64_t)
    {
        if (armed && stage == 3)
        {
            armed = false; ++growths;
            NetManagedDeadlineClock::m_now += elapsed;
        }
    };
    NetEndpointRouter& router = service.*netManagedBudgetMember(NetManagedBudgetRouter());
    if (router.configurePools(pools) != NI_OK) { return false; }
    (service.*netManagedBudgetMember(NetManagedBudgetReady()))(1);
    NetInterfaceHandshake* client = (service.*netManagedBudgetMember(NetManagedBudgetHandshake())).get();
    NetInterfaceHandshakeOptions options = {};
    options.m_server = 1; options.m_capabilities = 25; options.m_maxRequests = 8;
    options.m_maxChunk = config.m_dependencyChunk; options.m_timeoutMs = 100;
    std::memset(options.m_nonce, 0x55, sizeof(options.m_nonce));
    NetInterfaceHandshake server(options, origin);
    NetInterfaceFrame hello = {}, reply = {};
    if (client == nullptr || client->peekOutput(hello) != NI_READY ||
        server.accept(hello, origin) < 0 || client->consumeOutput() < 0 ||
        server.peekOutput(reply) != NI_READY) { return false; }
    armed = true;
    const bool accepted = (service.*netManagedBudgetMember(NetManagedBudgetFrame()))(1, reply);
    armed = false;
    const uint64_t endpoint = service.*netManagedBudgetMember(NetManagedBudgetEndpoint());
    const bool closing = service.*netManagedBudgetMember(NetManagedBudgetClosing());
    const bool timely = elapsed < 100;
    const bool passed = accepted && !NetManagedBudgetDelivery::m_bad &&
        (endpoint != 0) == timely && closing == !timely &&
        NetManagedBudgetDelivery::m_closes == (timely ? 0U : 1U) &&
        (timely || NetManagedBudgetDelivery::m_reason == NI_TIMEOUT) &&
        (stage != 3 || growths == 1) && NetManagedDeadlineClock::m_now == origin + elapsed;
    std::printf("MANAGED_HANDSHAKE_READY origin=%llu elapsed=%u stage=%u endpoint=%llu closed=%u %s\n",
        static_cast<unsigned long long>(origin), elapsed, stage, static_cast<unsigned long long>(endpoint),
        NetManagedBudgetDelivery::m_closes, passed ? "PASS" : "FAIL");
    return passed;
}

void NetManagedDeadlineTest::run()
{
    uint32_t failures = 0;
    for (uint32_t stage = 0; stage < 3; ++stage)
    {
        if (!ManagedInboundParentBudget(stage)) { std::printf("MANAGED_PARENT_BUDGET_FAILED stage=%u\n", stage); ++failures; }
    }
    for (uint32_t elapsed = 99; elapsed <= 101; ++elapsed)
    {
        if (!ManagedRequestBudgetScenario(0, elapsed, false))
        {
            ++failures;
        }
        if (!ManagedRequestBudgetScenario(3, elapsed, false))
        {
            ++failures;
        }
        if (!ManagedRequestBudgetScenario(3, elapsed, true))
        {
            ++failures;
        }
    }
    for (uint64_t origin : {UINT64_C(0), UINT64_C(1000)})
    {
        for (uint32_t elapsed = 99; elapsed <= 101; ++elapsed)
        {
            for (uint32_t stage = 1; stage <= 3; ++stage)
            {
                if (!ManagedHandshakeReadyPreparation(origin, elapsed, stage)) { ++failures; }
            }
            if (!ManagedHandshakePreparation(origin, elapsed))
            {
                ++failures;
            }
        }
    }
    if (failures != 0)
    {
        throw std::runtime_error("managed request or handshake original deadline failed");
    }
    std::puts("MANAGED_REQUEST_BUDGET_PASS reachable_lanes=2 boundary_scenarios=9");
}
#endif