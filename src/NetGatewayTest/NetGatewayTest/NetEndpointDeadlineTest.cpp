#include "NetEndpointDeadlineTest.h"
#include "NetEndpointDeadlineFixture.h"
#include "NetManagedDeadlineTest.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "../../NetInterface/NetInterface/src/NetInterfaceFileGuard.h"
#include "../../NetInterface/NetInterface/src/NetExecution.h"
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <stdexcept>

uint64_t NetEndpointDeadlineClock::m_now = 0;
uint64_t NetEndpointDeadlineClock::m_afterSample = 0;
uint64_t NetEndpointDeadlineClock::monotonicMilliseconds()
{
    const uint64_t sampled = m_now;
    if (m_afterSample != 0)
    {
        m_now = m_afterSample;
        m_afterSample = 0;
    }
    return sampled;
}

uint64_t NetSessionDeadlineExecution::m_remaining = UINT64_MAX;
void NetSessionDeadlineExecution::deadline(uint64_t expiresMs, uint64_t nowMs)
{
    const uint64_t remaining = expiresMs > nowMs ? expiresMs - nowMs : 0;
    m_remaining = (std::min)(m_remaining, remaining);
    NetExecution::deadline(expiresMs, nowMs);
}

// 原样嵌入当前生产TU，仅改类型名与读取时钟；没有复制状态转换算法。
#define NetEndpointRouter NetDeadlineRouter
#define NetEndpointRouterState NetDeadlineRouterState
#define NetEndpointPeer NetDeadlineRouterPeer
#define NetEndpointServiceSink NetDeadlineRouterSink
#define NetEndpointFileRevocation NetDeadlineRouterRevocation
#define NetInterface NetEndpointDeadlineClock
#include "../../NetInterface/NetInterface/src/NetEndpointRouter.cpp"
#include "../../NetInterface/NetInterface/src/NetEndpointRouterState.cpp"
#undef NetInterface
#undef NetEndpointFileRevocation
#undef NetEndpointServiceSink
#undef NetEndpointPeer
#undef NetEndpointRouterState
#undef NetEndpointRouter

#define NetExecution NetSessionDeadlineExecution
#define NetSession NetBudgetSession
#define NetSessionState NetBudgetSessionState
#define NetSessionListener NetBudgetSessionListener
#define NetSessionCallbackScope NetBudgetSessionCallbackScope
#define NetSessionPending NetBudgetSessionPending
#define NetInterface NetEndpointDeadlineClock
#include "../../NetInterface/NetInterface/src/NetSession.cpp"
#include "../../NetInterface/NetInterface/src/NetSessionState.cpp"
#undef NetInterface
#undef NetSessionPending
#undef NetSessionCallbackScope
#undef NetSessionListener
#undef NetSessionState
#undef NetSession
#undef NetExecution


NetSessionBudgetWire::NetSessionBudgetWire(const NetInterfaceHandshakeOptions& options) :
m_handshake(options, NetEndpointDeadlineClock::m_now), m_listener(nullptr), m_announced(false),
m_requests(0), m_value(0), m_wire(0), m_delayStage(0), m_delayMs(0),
m_pings(0), m_pingId(0), m_replyPong(false)
{
}
int32_t NetSessionBudgetWire::connect(const char*, uint32_t, const NetInterfaceTlsOptions&,
    NetTransportListener* listener, uint64_t& peer)
{
    m_listener = listener;
    peer = 1;
    return NI_OK;
}
bool NetSessionBudgetWire::poll()
{
    if (m_listener == nullptr) { return false; }
    if (!m_announced) { m_announced = true; m_listener->onReady(1); }
    NetInterfaceFrame frame = {};
    if (m_handshake.peekOutput(frame) == NI_READY && m_listener->onFrame(1, frame))
    {
        m_handshake.consumeOutput();
    }
    if (m_replyPong && m_listener != nullptr)
    {
        NetInterfaceFrame pong = {};
        pong.m_kind = NI_PONG;
        pong.m_requestId = m_pingId;
        if (m_listener->onFrame(1, pong))
        {
            m_replyPong = false;
        }
    }
    return true;
}
int32_t NetSessionBudgetWire::send(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (peer != 1 || m_listener == nullptr) { return NI_INVALID_STATE; }
    if (frame.m_kind == NI_CANCEL) { return NI_OK; }
    if (frame.m_kind == NI_PING)
    {
        NetInterfaceFrame pong = {};
        if (NetInterfaceRpc::control(frame, pong) != NI_READY)
        {
            return NI_PROTOCOL_ERROR;
        }
        ++m_pings;
        m_pingId = frame.m_requestId;
        if (m_delayStage == 3)
        {
            NetEndpointDeadlineClock::m_now += m_delayMs;
        }
        return NI_OK;
    }
    if (frame.m_kind != NI_REQUEST)
    {
        const int32_t result = m_handshake.accept(frame, NetEndpointDeadlineClock::m_now);
        return result < 0 ? result : NI_OK;
    }
    NetInterfaceRpcView rpc = {};
    if (NetInterfaceRpc::parse(frame, rpc) != NI_OK || rpc.m_size != 4096) { return NI_PROTOCOL_ERROR; }
    for (uint32_t index = 0; index < rpc.m_size; ++index)
    {
        if (rpc.m_data[index] != 0x46) { return NI_PROTOCOL_ERROR; }
    }
    ++m_requests;
    m_value = rpc.m_value;
    m_wire = frame.m_requestId;
    return NI_OK;
}
void NetSessionBudgetWire::close(uint64_t peer, int32_t reason)
{
    if (peer != 1 || m_listener == nullptr) { return; }
    NetTransportListener* listener = m_listener;
    m_listener = nullptr;
    listener->onClosed(peer, reason, 0);
}
void NetSessionBudgetWire::shutdown()
{
    close(1, NI_OK);
}
int32_t NetSessionBudgetWire::configureCompression(uint64_t, const uint32_t*, uint32_t, bool)
{
    if (m_delayStage == 1) { NetEndpointDeadlineClock::m_now += m_delayMs; }
    return NI_OK;
}
int32_t NetSessionBudgetWire::configureCompact(uint64_t, bool)
{
    if (m_delayStage == 2) { NetEndpointDeadlineClock::m_now += m_delayMs; }
    return NI_OK;
}
bool NetSessionBudgetWire::reply()
{
    uint8_t body[16] = {};
    uint32_t required = 0;
    if (m_listener == nullptr || NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_SUCCESS, 0, nullptr, 0,
        body, sizeof(body), required) != NI_OK) { return false; }
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_RESPONSE; frame.m_productId = 7; frame.m_messageType = 0x7352;
    frame.m_requestId = m_wire; frame.m_payload = body; frame.m_payloadSize = required;
    return m_listener->onFrame(1, frame);
}
NetSessionBudgetEvents::NetSessionBudgetEvents() :
m_ready(0), m_closed(0), m_reason(NI_OK), m_bad(false)
{
    std::memset(m_results, 0, sizeof(m_results));
    std::memset(m_status, 0, sizeof(m_status));
}
void NetSessionBudgetEvents::onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk)
{
    ++m_ready;
    m_bad = m_bad || generation == 0 || requests == 0 || chunk == 0;
}
void NetSessionBudgetEvents::onSessionResult(uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
    uint32_t status, const uint8_t*, uint32_t size)
{
    if (generation == 0 || id == 0 || id > 4 || product != 7 || type != 0x7352 || size != 0)
    {
        m_bad = true;
        return;
    }
    ++m_results[id];
    m_bad = m_bad || m_results[id] != 1;
    m_status[id] = status;
}
bool NetSessionBudgetEvents::onSessionFrame(uint64_t, const NetInterfaceFrame&)
{
    m_bad = true;
    return true;
}
void NetSessionBudgetEvents::onSessionClosed(uint64_t generation, int32_t reason, int32_t)
{
    ++m_closed;
    m_reason = reason;
    m_bad = m_bad || generation == 0;
}

/** 预留两个请求后先发后者，覆盖发送准备与乱序映射回滚，不修改会话私有状态
@param [in] elapsed 本轮准备耗时；99、100、101分别在截止前、等值、之后
@return 真正运输预算、未发请求到期及后续同线路号回包都符合预期
*/
static bool SessionRequestBudgetScenario(uint32_t elapsed)
{
    NetEndpointDeadlineClock::m_now = 1000;
    NetEndpointDeadlineClock::m_afterSample = 0;
    NetInterfaceHandshakeOptions offered = {};
    offered.m_platform = 1; offered.m_capabilities = 1; offered.m_maxRequests = 4;
    offered.m_maxChunk = 4096; offered.m_timeoutMs = 5000;
    std::memset(offered.m_nonce, 0x31, 16); std::memset(offered.m_device, 0x32, 16);
    NetInterfaceHandshakeOptions server = offered;
    server.m_server = 1; server.m_platform = 0; std::memset(server.m_device, 0, 16);
    NetSessionBudgetEvents events;
    NetSessionBudgetWire wire(server);
    NetBudgetSession session;
    NetInterfaceTlsOptions tls = {};
    tls.handshakeTimeoutMs = 5000;
    // output为size字节测试随机数；context未使用，不用于安全身份。
    // 未命名 context 不使用；向 output 的 size 字节写入固定测试值，返回 NI_OK，不用于安全身份。
    tls.entropy = [](void*, uint8_t* output, uint32_t size) -> int32_t {
        std::memset(output, 0x33, size); return NI_OK; };
    if (session.bindChannel(&wire) != NI_OK || session.connect("memory", 1, tls, offered, &events) != NI_OK) { return false; }
    for (uint32_t step = 0; step < 16 && !session.ready(); ++step) { session.poll(); }
    if (!session.ready() || events.m_ready != 1 || events.m_bad) { return false; }
    uint8_t body[4096];
    std::memset(body, 0x46, sizeof(body));
    uint64_t first = 0, second = 0, third = 0;
    if (session.beginRequest(7, 0x7352, 100, first) != NI_OK ||
        session.beginRequest(7, 0x7352, 100, second) != NI_OK ||
        session.sendRequest(second, body, sizeof(body)) != NI_OK || session.cancel(second) != NI_OK ||
        first != 1 || second != 2) { return false; }
    NetEndpointDeadlineClock::m_afterSample = 1000 + elapsed;
    const int32_t sent = session.sendRequest(first, body, sizeof(body));
    const bool expired = elapsed >= 100;
    bool passed = sent == (expired ? NI_TIMEOUT : NI_OK) && wire.m_requests == (expired ? 1U : 2U) &&
        (expired || wire.m_value == 100 - elapsed);
    NetEndpointDeadlineClock::m_afterSample = 0;
    NetEndpointDeadlineClock::m_now = 1101;
    session.poll();
    passed = passed && events.m_results[first] == 1 && events.m_status[first] == NI_RPC_TIMEOUT &&
        events.m_results[second] == 1 && events.m_status[second] == NI_RPC_CANCELLED &&
        session.cancel(first) == NI_NOT_FOUND;
    // 未发请求的线路3暂存映射必须移除；已发请求使下一业务号升到4。
    const int32_t reserved = session.beginRequest(7, 0x7352, 100, third);
    const bool thirdValid = reserved == NI_OK && third == (expired ? 3U : 4U);
    const int32_t nextSent = thirdValid ? session.sendRequest(third, body, sizeof(body)) : NI_INVALID_STATE;
    const bool replied = nextSent == NI_OK && wire.reply();
    passed = passed && thirdValid && replied && events.m_results[third] == 1 &&
        events.m_status[third] == NI_RPC_SUCCESS && !events.m_bad;
    std::printf("SESSION_REQUEST_BUDGET elapsed=%u sent=%d accepted=%u %s\n",
        elapsed, sent, wire.m_requests, passed ? "PASS" : "FAIL");
    session.shutdown();
    return passed && events.m_closed == 1;
}

NetEndpointBudgetSink::NetEndpointBudgetSink() :
m_requests(0), m_responses(0), m_closed(0), m_value(0), m_deliveredAt(0)
{
}
int32_t NetEndpointBudgetSink::send(uint64_t endpoint, const NetInterfaceFrame& frame, const NetEndpointOrigin& origin)
{
    NetInterfaceRpcView rpc = {};
    if (endpoint == 0 || origin.m_endpoint == 0 || NetInterfaceRpc::parse(frame, rpc) != NI_OK)
    {
        return NI_PROTOCOL_ERROR;
    }
    m_deliveredAt = NetEndpointDeadlineClock::m_now;
    m_value = rpc.m_value;
    if (frame.m_kind == NI_REQUEST)
    {
        ++m_requests;
        if (rpc.m_size != 4096) { return NI_PROTOCOL_ERROR; }
        for (uint32_t index = 0; index < rpc.m_size; ++index)
        {
            if (rpc.m_data[index] != 0x46) { return NI_PROTOCOL_ERROR; }
        }
    }
    else if (frame.m_kind == NI_RESPONSE && rpc.m_size == 0) { ++m_responses; }
    else { return NI_PROTOCOL_ERROR; }
    return NI_OK;
}
void NetEndpointBudgetSink::close(uint64_t endpoint)
{
    (void)endpoint;
    ++m_closed;
}

/** 在路由入口取时后推进时间，验证下游只能获得原始预算的剩余部分
@param [in] elapsed 路由本轮的受控耗时，覆盖截止前、等值及截止后
@return 真正转发帧、来源终态和在途数都符合独立预期
*/
static bool EndpointRequestBudgetScenario(uint32_t elapsed)
{
    NetEndpointDeadlineClock::m_now = 1000;
    NetEndpointDeadlineClock::m_afterSample = 0;
    NetEndpointBudgetSink services, clients;
    NetDeadlineRouter router(&services, &clients);
    uint64_t service = 0, client = 0;
    NetEndpointOrigin origin = {};
    origin.m_endpoint = 77;
    origin.m_platform = 1;
    std::memset(origin.m_device, 0x45, sizeof(origin.m_device));
    const uint32_t negotiated[4] = {1, 1, 4, 65536};
    if (router.addService(7, false, 4, service) != NI_OK ||
        router.addClient(origin, negotiated, client) != NI_OK) { return false; }
    uint8_t body[4096];
    std::memset(body, 0x46, sizeof(body));
    uint8_t encoded[4112] = {};
    uint32_t required = 0;
    if (NetInterfaceRpc::encode(NI_REQUEST, 100, 0, body, sizeof(body), encoded, sizeof(encoded), required) != NI_OK)
    {
        return false;
    }
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_REQUEST;
    frame.m_productId = 7;
    frame.m_messageType = 0x7351;
    frame.m_requestId = 91;
    frame.m_payload = encoded;
    frame.m_payloadSize = required;
    NetEndpointDeadlineClock::m_afterSample = 1000 + elapsed;
    const int32_t received = router.receiveClient(client, frame);
    const bool expired = elapsed >= 100;
    const bool passed = received == NI_OK && services.m_closed == 0 && clients.m_closed == 0 &&
        (expired ? services.m_requests == 0 && clients.m_responses == 1 &&
                   clients.m_value == NI_RPC_TIMEOUT && router.pendingCount() == 0
                 : services.m_requests == 1 && services.m_value == 100 - elapsed &&
                   services.m_deliveredAt == 1000 + elapsed && clients.m_responses == 0 && router.pendingCount() == 1);
    std::printf("ENDPOINT_REQUEST_BUDGET elapsed=%u forwarded=%u budget=%u responses=%u pending=%u %s\n",
        elapsed, services.m_requests, services.m_value, clients.m_responses, router.pendingCount(), passed ? "PASS" : "FAIL");
    NetEndpointDeadlineClock::m_afterSample = 0;
    router.shutdown();
    return passed && router.pendingCount() == 0;
}

NetEndpointDeadlineWire::NetEndpointDeadlineWire() :
m_listener(nullptr), m_after(0), m_result(NI_OK), m_sends(0), m_pongs(0), m_pingAfter(0)
{
    std::memset(m_closed, 0, sizeof(m_closed));
    std::memset(m_pings, 0, sizeof(m_pings));
    std::memset(m_reasons, 0, sizeof(m_reasons));
}
int32_t NetEndpointDeadlineWire::connect(const char*, uint32_t, const NetInterfaceTlsOptions&,
    NetTransportListener*, uint64_t& peer)
{
    peer = 0;
    return NI_NOT_SUPPORTED;
}
int32_t NetEndpointDeadlineWire::listen(const char*, uint32_t, const NetInterfaceTlsOptions&,
    NetTransportListener* listener, uint32_t)
{
    m_listener = listener;
    return NI_OK;
}
bool NetEndpointDeadlineWire::poll()
{
    return true;
}
int32_t NetEndpointDeadlineWire::send(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (frame.m_kind == NI_PONG) { ++m_pongs; return NI_OK; }
    if (frame.m_kind == NI_PING && peer > 0 && peer < 3)
    {
        ++m_pings[peer];
        if (m_pingAfter != 0)
        {
            NetEndpointDeadlineClock::m_now = m_pingAfter;
            m_pingAfter = 0;
        }
        return NI_OK;
    }
    if (frame.m_kind != NI_HELLO_REPLY) { return NI_INVALID_STATE; }
    if (++m_sends == 1) { NetEndpointDeadlineClock::m_now = m_after; }
    return m_result;
}
void NetEndpointDeadlineWire::close(uint64_t peer, int32_t reason)
{
    if (peer > 0 && peer < 3)
    {
        ++m_closed[peer];
        m_reasons[peer] = reason;
    }
}
void NetEndpointDeadlineWire::shutdown()
{
    m_listener = nullptr;
}
uint32_t NetEndpointDeadlineWire::localPort() const
{
    return 1025;
}
uint32_t NetEndpointDeadlineWire::peerCount() const
{
    return 0;
}

/** 固定非零测试随机数，不用于身份或密码安全
@param [in,out] context 可空；非空时借用 uint32_t 耗时，推进测试时钟后清零
@param [out] bytes 借用输出
@param [in] size 输出长度
@return 0表示已填写
*/
static int32_t EndpointDeadlineEntropy(void* context, uint8_t* bytes, uint32_t size)
{
    std::memset(bytes, 0x37, size);
    if (context != nullptr)
    {
        uint32_t& elapsed = *static_cast<uint32_t*>(context);
        NetEndpointDeadlineClock::m_now += elapsed;
        elapsed = 0;
    }
    return 0;
}

/** 通过真实客户端HELLO和服务器回调建立两个待发应答，不改私有成功状态
@param [in] begin 场景开始时间
@param [in] boundary 应答返回相对固定截止时间的偏移
@param [in] result 宿主的接纳/背压/错误
@return 全部关闭、来源及调用计数符合预期
*/
static bool EndpointDeadlineScenario(uint64_t begin, int boundary, int32_t result)
{
    NetEndpointDeadlineClock::m_now = begin;
    NetEndpointDeadlineWire wire;
    NetDeadlineRouter router(nullptr);
    NetInterfaceTlsOptions tls = {};
    tls.server = 1;
    tls.entropy = &EndpointDeadlineEntropy;
    tls.handshakeTimeoutMs = 100;
    if (router.configureClientHandshake(1, 4, 1024, 100) != NI_OK ||
        router.bindTransport(&wire) != NI_OK || router.listen("127.0.0.1", 0, tls, 2) != NI_OK) { return false; }
    NetInterfaceHandshakeOptions options = {};
    options.m_platform = 1;
    options.m_capabilities = 1;
    options.m_maxRequests = 4;
    options.m_maxChunk = 1024;
    options.m_timeoutMs = 100;
    std::memset(options.m_nonce, 0x23, sizeof(options.m_nonce));
    std::memset(options.m_device, 0x45, sizeof(options.m_device));
    for (uint64_t peer = 1; peer <= 2; ++peer)
    {
        NetInterfaceHandshake client(options, begin);
        NetInterfaceFrame hello = {};
        if (client.peekOutput(hello) != NI_READY) { return false; }
        wire.m_listener->onReady(peer);
        if (!wire.m_listener->onFrame(peer, hello)) { return false; }
    }
    wire.m_after = begin + 100 + boundary;
    wire.m_result = result;
    NetEndpointDeadlineClock::m_now = begin + 99;
    if (!router.poll()) { return false; }
    const bool expired = boundary >= 0;
    const uint32_t closed = expired || (result != NI_OK && result != NI_LIMIT_EXCEEDED) ? 1 : 0;
    const int32_t reason = expired ? NI_TIMEOUT : result;
    const bool ready = !expired && result == NI_OK;
    if (ready)
    {
        NetInterfaceFrame ping = {};
        ping.m_kind = NI_PING;
        ping.m_requestId = 1;
        wire.m_listener->onFrame(1, ping);
        wire.m_listener->onFrame(2, ping);
    }
    const bool passed = wire.m_sends == (expired ? 1U : 2U) &&
        wire.m_closed[1] == closed && wire.m_closed[2] == closed &&
        (!closed || (wire.m_reasons[1] == reason && wire.m_reasons[2] == reason)) &&
        wire.m_pongs == (ready ? 2U : 0U);
    std::printf("ENDPOINT_DEADLINE begin=%llu boundary=%d result=%d sends=%u closed=%u/%u %s\n",
        static_cast<unsigned long long>(begin), boundary, result, wire.m_sends,
        wire.m_closed[1], wire.m_closed[2], passed ? "PASS" : "FAIL");
    return passed;
}
/** 通过真实随机入口或真实端点池增长观察，验证TLS就绪起点不被准备重置
@param [in] origin 0或非零同域起点
@param [in] elapsed 准备耗时99/100/101毫秒
@param [in] allocation true实际池扩容返回时推进，false熵回调返回时推进
@return 截止前仅一份应答；过期不发应答并唯一超时关闭
*/
static bool EndpointPreparationScenario(uint64_t origin, uint32_t elapsed, bool allocation)
{
    NetEndpointDeadlineClock::m_now = origin;
    NetEndpointDeadlineClock::m_afterSample = 0;
    NetEndpointDeadlineWire wire;
    NetDeadlineRouter router(nullptr);
    uint32_t delay = allocation ? 0 : elapsed;
    bool armed = false;
    uint32_t growths = 0;
    NetEndpointPools pools;
    pools.m_endpoints.initialCapacity = 1;
    pools.m_endpoints.maximumCapacity = -1;
    pools.m_endpoints.growFreeThreshold = 1000;
    // 未命名参数依次为增长槽数和字节数，本回调不使用；无返回值，仅在指定分配阶段首次增长时推进测试时钟。
    pools.m_endpoints.m_onGrowth = [&](size_t, uint64_t)
    {
        if (armed && allocation)
        {
            armed = false;
            ++growths;
            NetEndpointDeadlineClock::m_now += elapsed;
        }
    };
    NetInterfaceTlsOptions tls = {};
    tls.server = 1;
    tls.entropy = EndpointDeadlineEntropy;
    tls.entropyContext = &delay;
    if (router.configurePools(pools) != NI_OK || router.configureClientHandshake(1, 4, 1024, 100) != NI_OK ||
        router.bindTransport(&wire) != NI_OK || router.listen("127.0.0.1", 0, tls, 2) != NI_OK) { return false; }
    armed = true;
    wire.m_listener->onReady(1);
    armed = false;
    if (allocation && growths != 1) { return false; }
    NetInterfaceHandshakeOptions options = {};
    options.m_platform = 1; options.m_capabilities = 1; options.m_maxRequests = 4; options.m_maxChunk = 1024;
    options.m_timeoutMs = 100;
    std::memset(options.m_nonce, 0x23, sizeof(options.m_nonce));
    std::memset(options.m_device, 0x45, sizeof(options.m_device));
    NetInterfaceHandshake client(options, origin);
    NetInterfaceFrame hello = {};
    if (client.peekOutput(hello) != NI_READY) { return false; }
    if (wire.m_closed[1] == 0 && !wire.m_listener->onFrame(1, hello)) { return false; }
    wire.m_after = origin + elapsed;
    router.poll();
    const bool timely = elapsed < 100;
    const bool passed = wire.m_sends == (timely ? 1U : 0U) && wire.m_closed[1] == (timely ? 0U : 1U) &&
        (timely || wire.m_reasons[1] == NI_TIMEOUT);
    std::printf("ENDPOINT_PREPARATION origin=%llu elapsed=%u allocation=%u sends=%u closed=%u reason=%d %s\n",
        static_cast<unsigned long long>(origin), elapsed, allocation ? 1U : 0U, wire.m_sends,
        wire.m_closed[1], wire.m_reasons[1], passed ? "PASS" : "FAIL");
    router.shutdown();
    return passed;
}

/** 经真实应用握手后核对同轮心跳回调耗时及 PONG 起点
@param [in] pongBudget true 检查发送完成后的完整 PONG 宽限，false 检查后继连接接收截止
@param [in] boundary -1 截止前，0 等值，1 之后
@return 后继端点不沿用过期采样，首次 PONG 宽限不被发送耗时侵占
*/
static bool EndpointHeartbeatCallbacks(bool pongBudget, int boundary)
{
    NetEndpointDeadlineClock::m_now = 1000;
    NetEndpointDeadlineWire wire;
    NetDeadlineRouter router(nullptr);
    NetEndpointPools pools;
    pools.m_heartbeat.m_pingIntervalMs = 10;
    pools.m_heartbeat.m_pongTimeoutMs = 100;
    pools.m_heartbeat.m_receiveTimeoutMs = pongBudget ? 500 : 100;
    NetInterfaceTlsOptions tls = {};
    tls.server = 1;
    tls.entropy = EndpointDeadlineEntropy;
    if (router.configurePools(pools) != NI_OK || router.configureClientHandshake(1, 4, 1024, 100) != NI_OK ||
        router.bindTransport(&wire) != NI_OK || router.listen("127.0.0.1", 0, tls, 2) != NI_OK) { return false; }
    NetInterfaceHandshakeOptions options = {};
    options.m_platform = 1; options.m_capabilities = 1; options.m_maxRequests = 4;
    options.m_maxChunk = 1024; options.m_timeoutMs = 100;
    std::memset(options.m_nonce, 0x23, sizeof(options.m_nonce));
    std::memset(options.m_device, 0x45, sizeof(options.m_device));
    for (uint64_t peer = 1; peer <= 2; ++peer)
    {
        NetInterfaceHandshake client(options, 1000);
        NetInterfaceFrame hello = {};
        if (client.peekOutput(hello) != NI_READY) { return false; }
        wire.m_listener->onReady(peer);
        if (!wire.m_listener->onFrame(peer, hello)) { return false; }
    }
    wire.m_after = 1000;
    if (!router.poll() || wire.m_sends != 2 || wire.m_closed[1] || wire.m_closed[2]) { return false; }
    NetEndpointDeadlineClock::m_now = pongBudget ? 1010 : 1099;
    wire.m_pingAfter = pongBudget ? 1050 : 1100 + boundary;
    if (!router.poll()) { return false; }
    bool passed = false;
    if (pongBudget)
    {
        if (wire.m_pings[1] != 1 || wire.m_pings[2] != 1 || wire.m_closed[1] || wire.m_closed[2]) { return false; }
        NetEndpointDeadlineClock::m_now = 1150 + boundary;
        router.poll();
        passed = wire.m_closed[1] == (boundary < 0 ? 0U : 1U) &&
            wire.m_closed[2] == (boundary < 0 ? 0U : 1U) &&
            (boundary < 0 || (wire.m_reasons[1] == NI_TIMEOUT && wire.m_reasons[2] == NI_TIMEOUT));
    }
    else
    {
        passed = wire.m_pings[1] == 1 && wire.m_pings[2] == (boundary < 0 ? 1U : 0U) &&
            wire.m_closed[2] == (boundary < 0 ? 0U : 1U) &&
            (boundary < 0 || wire.m_reasons[2] == NI_TIMEOUT);
    }
    std::printf("ENDPOINT_HEARTBEAT_CALLBACK pong=%u boundary=%d pings=%u/%u closes=%u/%u %s\n",
        pongBudget ? 1U : 0U, boundary, wire.m_pings[1], wire.m_pings[2],
        wire.m_closed[1], wire.m_closed[2], passed ? "PASS" : "FAIL");
    router.shutdown();
    return passed;
}

/** 实际 HELLO_REPLY 接纳后在配置回调边界消耗固定握手预算
@param [in] origin 单调时钟起点，包含合法零值
@param [in] elapsed 压缩或紧凑格式配置耗时99/100/101毫秒
@param [in] stage 1压缩、2紧凑格式
@return 截止前唯一就绪；达到截止后唯一超时关闭且不发布就绪
*/
static bool SessionHandshakePreparation(uint64_t origin, uint32_t elapsed, uint32_t stage)
{
    NetEndpointDeadlineClock::m_now = origin;
    NetEndpointDeadlineClock::m_afterSample = 0;
    NetInterfaceHandshakeOptions offered = {};
    offered.m_platform = 1; offered.m_capabilities = 25; offered.m_maxRequests = 4;
    offered.m_maxChunk = 4096; offered.m_timeoutMs = 100;
    std::memset(offered.m_nonce, 0x31, 16); std::memset(offered.m_device, 0x32, 16);
    NetInterfaceHandshakeOptions server = offered;
    server.m_server = 1; server.m_platform = 0; std::memset(server.m_device, 0, 16);
    NetSessionBudgetEvents events;
    NetSessionBudgetWire wire(server);
    wire.m_delayStage = stage; wire.m_delayMs = elapsed;
    NetBudgetSession session;
    NetInterfaceTlsOptions tls = {};
    tls.handshakeTimeoutMs = 100;
    // 未命名 context 不使用；向 output 的 size 字节写入固定测试值，返回 NI_OK，不用于安全身份。
    tls.entropy = [](void*, uint8_t* output, uint32_t size) -> int32_t {
        std::memset(output, 0x33, size); return NI_OK; };
    if (session.bindChannel(&wire) != NI_OK ||
        session.connect("memory", 1, tls, offered, &events) != NI_OK) { return false; }
    for (uint32_t step = 0; step < 16 && !session.ready() && events.m_closed == 0; ++step) { session.poll(); }
    const bool timely = elapsed < 100;
    const bool passed = session.ready() == timely && events.m_ready == (timely ? 1U : 0U) &&
        events.m_closed == (timely ? 0U : 1U) && (timely || events.m_reason == NI_TIMEOUT) &&
        NetEndpointDeadlineClock::m_now == origin + elapsed && !events.m_bad;
    std::printf("SESSION_HANDSHAKE_PREPARE origin=%llu elapsed=%u stage=%u ready=%u closed=%u %s\n",
        static_cast<unsigned long long>(origin), elapsed, stage, events.m_ready, events.m_closed, passed ? "PASS" : "FAIL");
    session.shutdown();
    return passed && events.m_closed == 1;
}

/** 在真实会话握手后延迟PING接纳，独立检查PONG等待起点和原始接收截止
@param [in] origin 单调起点，覆盖零与非零
@param [in] boundary -1截止前、0整点、1截止后
@param [in] pong 是否让运输在随后poll交付匹配PONG
@param [in] receiveBudget true验证总接收截止，false验证交付后的完整PONG窗口
@return 时间边界、真实登记预算与唯一关闭原因均符合预期时true
*/
static bool SessionHeartbeatScenario(uint64_t origin, int boundary, bool pong, bool receiveBudget)
{
    NetEndpointDeadlineClock::m_now = origin;
    NetEndpointDeadlineClock::m_afterSample = 0;
    NetInterfaceHandshakeOptions offered = {};
    offered.m_platform = 1;
    offered.m_capabilities = 1;
    offered.m_maxRequests = 4;
    offered.m_maxChunk = 4096;
    offered.m_timeoutMs = 100;
    std::memset(offered.m_nonce, 0x31, sizeof(offered.m_nonce));
    std::memset(offered.m_device, 0x32, sizeof(offered.m_device));
    NetInterfaceHandshakeOptions server = offered;
    server.m_server = 1;
    server.m_platform = 0;
    std::memset(server.m_device, 0, sizeof(server.m_device));
    NetSessionBudgetEvents events;
    NetSessionBudgetWire wire(server);
    NetBudgetSession session;
    NetHeartbeatConfig heartbeat;
    heartbeat.m_pingIntervalMs = 1;
    heartbeat.m_pongTimeoutMs = 10;
    heartbeat.m_receiveTimeoutMs = receiveBudget ? 20 : 1000;
    NetInterfaceTlsOptions tls = {};
    tls.handshakeTimeoutMs = 100;
    // output借用至返回，填入size字节固定测试熵；context未使用，返回NI_OK
    tls.entropy = [](void* context, uint8_t* output, uint32_t size) -> int32_t {
        (void)context;
        std::memset(output, 0x33, size);
        return NI_OK;
    };
    if (session.configureHeartbeat(heartbeat) != NI_OK || session.bindChannel(&wire) != NI_OK ||
        session.connect("memory", 1, tls, offered, &events) != NI_OK)
    {
        return false;
    }
    for (uint32_t step = 0; step < 16 && !session.ready() && events.m_closed == 0; ++step)
    {
        session.poll();
    }
    if (!session.ready() || events.m_ready != 1 || events.m_bad)
    {
        return false;
    }
    wire.m_delayStage = 3;
    wire.m_delayMs = receiveBudget ? static_cast<uint32_t>(19 + boundary) : 20;
    NetEndpointDeadlineClock::m_now = origin + 1;
    NetSessionDeadlineExecution::m_remaining = UINT64_MAX;
    session.poll();
    const uint64_t delivered = origin + 1 + wire.m_delayMs;
    const uint64_t expectedWait = receiveBudget ? (boundary < 0 ? 1 : 0) : 10;
    bool passed = NetEndpointDeadlineClock::m_now == delivered && wire.m_pings == 1 &&
        NetSessionDeadlineExecution::m_remaining == expectedWait;
    if (receiveBudget)
    {
        session.poll();
        passed = passed && session.ready() == (boundary < 0) &&
            events.m_closed == (boundary < 0 ? 0U : 1U);
        NetEndpointDeadlineClock::m_now = origin + 21;
        session.poll();
        passed = passed && events.m_closed == 1 && events.m_reason == NI_TIMEOUT;
    }
    else
    {
        // 发送回调耗时大于PONG预算，返回后立即poll仍须保留完整的10毫秒窗口
        NetSessionDeadlineExecution::m_remaining = UINT64_MAX;
        session.poll();
        passed = passed && session.ready() && events.m_closed == 0 &&
            NetSessionDeadlineExecution::m_remaining == 10;
        NetEndpointDeadlineClock::m_now = delivered + static_cast<uint64_t>(10 + boundary);
        wire.m_replyPong = pong;
        session.poll();
        passed = passed && session.ready() == (boundary < 0) &&
            events.m_closed == (boundary < 0 ? 0U : 1U) && (boundary < 0 || events.m_reason == NI_TIMEOUT);
        if (!pong && boundary < 0)
        {
            NetEndpointDeadlineClock::m_now = delivered + 10;
            session.poll();
            passed = passed && events.m_closed == 1 && events.m_reason == NI_TIMEOUT;
        }
    }
    session.shutdown();
    passed = passed && events.m_closed == 1 && wire.m_pings == 1 && !events.m_bad;
    std::printf("SESSION_HEARTBEAT origin=%llu boundary=%d pong=%u receive=%u %s\n",
        static_cast<unsigned long long>(origin), boundary, pong ? 1U : 0U, receiveBudget ? 1U : 0U,
        passed ? "PASS" : "FAIL");
    return passed;
}

void NetEndpointDeadlineTest::run()
{
    uint32_t failures = 0;
    const int32_t results[] = {NI_OK, NI_LIMIT_EXCEEDED, NI_INVALID_STATE};
    for (uint32_t start = 0; start != 2; ++start)
    {
        for (int boundary = -1; boundary <= 1; ++boundary)
        {
            for (uint32_t i = 0; i != 3; ++i)
            {
                if (!EndpointDeadlineScenario(start == 0 ? 0 : 1000, boundary, results[i])) { ++failures; }
            }
        }
    }
    for (uint32_t elapsed = 99; elapsed <= 101; ++elapsed)
    {
        if (!EndpointRequestBudgetScenario(elapsed)) { ++failures; }
        if (!SessionRequestBudgetScenario(elapsed)) { ++failures; }
    }
    for (uint64_t origin : {UINT64_C(0), UINT64_C(1000)})
    {
        for (uint32_t elapsed = 99; elapsed <= 101; ++elapsed)
        {
            for (uint32_t stage = 1; stage <= 2; ++stage)
            {
                if (!SessionHandshakePreparation(origin, elapsed, stage)) { ++failures; }
            }
            for (bool allocation : {false, true})
            {
                if (!EndpointPreparationScenario(origin, elapsed, allocation)) { ++failures; }
            }
        }
    }
    for (uint32_t pong = 0; pong < 2; ++pong)
    {
        for (int boundary = -1; boundary <= 1; ++boundary)
        {
            if (!EndpointHeartbeatCallbacks(pong != 0, boundary)) { ++failures; }
        }
    }
    for (uint64_t origin : {UINT64_C(0), UINT64_C(1000)})
    {
        for (int boundary = -1; boundary <= 1; ++boundary)
        {
            for (bool pong : {false, true})
            {
                if (!SessionHeartbeatScenario(origin, boundary, pong, false))
                {
                    ++failures;
                }
            }
            if (!SessionHeartbeatScenario(origin, boundary, false, true))
            {
                ++failures;
            }
        }
    }
    NetManagedDeadlineTest::run();
    if (failures != 0) { throw std::runtime_error("endpoint deadline boundary failed"); }
    std::puts("ENDPOINT_DEADLINES_PASS handshake_scenarios=18 endpoints=36 request_budget_scenarios=6");
}
#endif