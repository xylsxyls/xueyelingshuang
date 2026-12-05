#include "NetDispatchDeadlineTest.h"
#include "NetDispatchDeadlineFixture.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "../../NetInterface/NetInterface/src/NetInterface.h"
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include "NetServiceRegistrationHeapScope.h"
#define NetSenderSubmission NetDeadlineSubmission
#define NetSenderDispatch NetDeadlineDispatch
#include "../../NetInterface/NetInterface/src/NetSenderDispatch.cpp"
#undef NetSenderDispatch
#undef NetSenderSubmission

template class NetDispatchDeadlineBind<NetDispatchDeadlineStateTag, &NetSenderSubmission::m_state>;
template class NetDispatchDeadlineBind<NetDispatchDeadlineSessionTag, &NetSession::m_state>;
NetDispatchDeadlineCleanup::NetDispatchDeadlineCleanup(NetDeadlineDispatch& dispatch) : m_dispatch(dispatch)
{
}
NetDispatchDeadlineCleanup::~NetDispatchDeadlineCleanup()
{
    m_dispatch.shutdown();
}
uint64_t NetDeadlineSubmission::m_now = 0;
void NetDeadlineSubmission::advanceSynchronous(int32_t output)
{
    NetSenderSubmission::advanceSynchronous(output, m_now);
}

NetDispatchDeadlineWire::NetDispatchDeadlineWire(const NetInterfaceHandshakeOptions& options) :
m_handshake(options, NetSenderSubmission::now()), m_listener(nullptr), m_announced(false),
m_closing(false), m_pending(false), m_reason(0), m_accepted(0), m_drained(0), m_after(0)
{
}
int32_t NetDispatchDeadlineWire::connect(const char*, uint32_t, const NetInterfaceTlsOptions&,
    NetTransportListener* listener, uint64_t& peer)
{
    peer = 0;
    if (listener == nullptr || m_listener != nullptr) { return NI_INVALID_STATE; }
    m_listener = listener;
    peer = 1;
    return NI_OK;
}
bool NetDispatchDeadlineWire::poll()
{
    if (m_closing) { shutdown(); return false; }
    if (m_listener == nullptr) { return false; }
    if (!m_announced) { m_announced = true; m_listener->onReady(1); }
    NetInterfaceFrame frame = {};
    if (!m_closing && m_handshake.peekOutput(frame) == NI_READY && m_listener->onFrame(1, frame))
    {
        m_handshake.consumeOutput();
    }
    if (!m_closing && m_pending) { ++m_drained; m_pending = false; }
    return true;
}
int32_t NetDispatchDeadlineWire::send(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (peer != 1 || m_listener == nullptr || m_closing) { return NI_INVALID_STATE; }
    if (frame.m_kind == NI_REQUEST || frame.m_kind == NI_DATA)
    {
        if (m_pending) { return NI_LIMIT_EXCEEDED; }
        ++m_accepted;
        m_pending = true;
        NetDeadlineSubmission::m_now = m_after;
        return NI_OK;
    }
    if (frame.m_kind == NI_CANCEL) { return NI_OK; }
    const int32_t accepted = m_handshake.accept(frame, NetSenderSubmission::now());
    return accepted < 0 ? accepted : NI_OK;
}
void NetDispatchDeadlineWire::close(uint64_t peer, int32_t reason)
{
    if (peer == 1 && !m_closing) { m_closing = true; m_reason = reason; m_pending = false; }
}
void NetDispatchDeadlineWire::shutdown()
{
    m_closing = true;
    m_pending = false;
    NetTransportListener* listener = m_listener;
    m_listener = nullptr;
    if (listener != nullptr) { listener->onClosed(1, m_reason, 0); }
}
int32_t NetDispatchDeadlineWire::outputState(uint64_t peer) const
{
    if (peer != 1 || m_listener == nullptr || m_closing) { return NI_INVALID_STATE; }
    return m_pending ? NI_READY : NI_OK;
}
NetDispatchDeadlineEvents::NetDispatchDeadlineEvents() : m_ready(0), m_closed(0), m_bad(false)
{
}
void NetDispatchDeadlineEvents::onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk)
{
    ++m_ready;
    m_bad = m_bad || generation == 0 || requests == 0 || chunk == 0;
}
void NetDispatchDeadlineEvents::onSessionResult(uint64_t, uint64_t, uint32_t, uint32_t, uint32_t, const uint8_t*, uint32_t)
{
}
bool NetDispatchDeadlineEvents::onSessionFrame(uint64_t, const NetInterfaceFrame&)
{
    m_bad = true;
    return true;
}
void NetDispatchDeadlineEvents::onSessionClosed(uint64_t generation, int32_t, int32_t)
{
    ++m_closed;
    m_bad = m_bad || generation == 0;
}

/** 报告外层验证失败，不触发手动崩溃
@param [in] passed 必须满足的场景条件
@param [in] message 失败原因，抛出时复制进异常对象
*/
static void DispatchDeadlineRequire(bool passed, const char* message)
{
    if (!passed) { throw std::runtime_error(message); }
}
/** 为应用握手模拟提供确定性熵
@param [in] context 本测试不使用的回调上下文
@param [out] bytes 大小至少为 size 的有效输出缓冲区
@param [in] size 需要填写的字节数
@return NI_OK
*/
static int32_t DispatchDeadlineEntropy(void* context, uint8_t* bytes, uint32_t size)
{
    (void)context;
    std::memset(bytes, 0x31, size);
    return NI_OK;
}
/** 真正接纳后跨越票据截止，内部各推进入口都须先关闭再poll
@param [in] budget 1测试末尾推进，8测试控制屏障推进
@param [in] data true为DATA，false为SEND
@param [in] boundary 相对实际票据截止的偏移
@return 下游交付数、票据结果及关闭状态全部符合预期
*/
static bool DispatchDeadlineScenario(uint32_t budget, bool data, int boundary)
{
    NetInterfaceHandshakeOptions options = {};
    options.m_platform = 1;
    options.m_capabilities = 7;
    options.m_maxRequests = 8;
    options.m_maxChunk = 4096;
    options.m_timeoutMs = 5000;
    std::memset(options.m_nonce, 0x21, 16);
    std::memset(options.m_device, 0x22, 16);
    NetInterfaceHandshakeOptions server = options;
    server.m_server = 1; server.m_platform = 0;
    std::memset(server.m_device, 0, 16);
    std::memset(server.m_nonce, 0x23, 16);
    NetDispatchDeadlineWire wire(server);
    NetClientSession session;
    NetDeadlineDispatch dispatch(&session);
    NetDispatchDeadlineEvents events;
    NetDispatchDeadlineCleanup cleanup(dispatch);
    NetDeadlineSubmission::m_now = NetSenderSubmission::now();
    DispatchDeadlineRequire(dispatch.configurePollBudgets(budget, 1048576) == NI_OK &&
        session.bindChannel(&wire) == NI_OK && dispatch.prepare(&events) == NI_OK, "deadline dispatch prepare");
    NetInterfaceTlsOptions tls = {};
    tls.handshakeTimeoutMs = 5000;
    tls.entropy = DispatchDeadlineEntropy;
    DispatchDeadlineRequire(session.connect("memory", 1, tls, options, dispatch.listener()) == NI_OK &&
        dispatch.started(session.generation(), 0) == NI_OK, "deadline dispatch start");
    for (uint32_t step = 0; step < 16 && events.m_ready == 0; ++step) { dispatch.poll(); }
    DispatchDeadlineRequire(events.m_ready == 1 && !events.m_bad, "deadline actual handshake");
    NetDeadlineSubmission& queue = dispatch.submission();
    uint64_t ticket = 0, id = 0;
    const uint8_t body = 0x62;
    if (data)
    {
        NetInterfaceFrame frame = {};
        frame.m_kind = NI_DATA; frame.m_productId = 101; frame.m_requestId = 1;
        frame.m_payload = &body; frame.m_payloadSize = 1;
        DispatchDeadlineRequire(queue.dataSynchronous(frame, ticket) == NI_OK, "deadline data ticket");
    }
    else
    {
        DispatchDeadlineRequire(queue.begin(101, 7, 5000, id) == NI_OK, "deadline request reservation");
        dispatch.poll();
        DispatchDeadlineRequire(queue.sendSynchronous(id, &body, 1, ticket) == NI_OK, "deadline send ticket");
    }
    NetSenderSubmissionState* state = queue.*netDispatchDeadlineState(NetDispatchDeadlineStateTag());
    NetObjectReference<NetSenderSubmissionReceipt> receipt;
    DispatchDeadlineRequire(state->lookupReceipt(ticket, receipt) == NI_OK, "deadline actual receipt");
    wire.m_after = receipt->m_deadline + boundary;
    for (uint32_t step = 0; step < 8 && wire.m_accepted == 0; ++step) { dispatch.poll(); }
    const int32_t result = queue.synchronousResult(ticket, true);
    const bool expired = boundary >= 0;
    const bool passed = !events.m_bad && wire.m_accepted == 1 && wire.m_drained == (expired ? 0U : 1U) &&
        result == (expired ? NI_TIMEOUT : NI_OK) && (expired ? wire.m_closing : !wire.m_closing);
    std::printf("DISPATCH_DEADLINE budget=%u data=%u boundary=%d accepted=%u drained=%u result=%d %s\n",
        budget, data ? 1U : 0U, boundary, wire.m_accepted, wire.m_drained, result, passed ? "PASS" : "FAIL");
    dispatch.shutdown();
    return passed && dispatch.quiescent() && events.m_closed == 1;
}
void NetDispatchDeadlineTest::run()
{
    uint32_t failures = 0;
    for (uint32_t kind = 0; kind != 2; ++kind)
    {
        for (uint32_t data = 0; data != 2; ++data)
        {
            for (int boundary = -1; boundary <= 1; ++boundary)
            {
                if (!DispatchDeadlineScenario(kind == 0 ? 1 : 8, data != 0, boundary)) { ++failures; }
            }
        }
    }
    if (failures != 0) { throw std::runtime_error("synchronous suffix advanced after deadline"); }
}
void NetDispatchDeadlineTest::sessionPool()
{
#if defined(_WIN32) && defined(_DEBUG)
    uint32_t allocations = 0;
    {
        NetServiceRegistrationHeapScope count(-1);
        NetSession session;
        allocations = count.attempts();
    }
    bool observed = false;
    for (uint32_t budget = 0; budget < allocations; ++budget)
    {
        NetInterfaceHandshakeOptions options = {};
        options.m_platform = 1; options.m_capabilities = 7; options.m_maxRequests = 8;
        options.m_maxChunk = 4096; options.m_timeoutMs = 5000;
        std::memset(options.m_nonce, 0x21, 16); std::memset(options.m_device, 0x22, 16);
        NetInterfaceHandshakeOptions server = options;
        server.m_server = 1; server.m_platform = 0;
        std::memset(server.m_device, 0, 16);
        NetDispatchDeadlineEvents events;
        NetDispatchDeadlineWire wire(server);
        std::unique_ptr<NetSession> session;
        try
        {
            NetServiceRegistrationHeapScope fault(static_cast<int32_t>(budget), true);
            session.reset(new NetSession());
        }
        catch (const std::bad_alloc&) { continue; }
        NetSessionState* state = session.get()->*netDispatchDeadlineState(NetDispatchDeadlineSessionTag());
        const int32_t failed = state->m_records->status();
        if (failed == NI_OK) { continue; }
        observed = true;
        NetInterfaceTlsOptions tls = {};
        tls.handshakeTimeoutMs = 5000; tls.entropy = DispatchDeadlineEntropy;
        DispatchDeadlineRequire(session->bindChannel(&wire) == NI_OK, "failed pool test bind");
        const int32_t result = session->connect("memory", 1, tls, options, &events);
        const bool rejected = result == failed && session->generation() == 0 && wire.m_listener == nullptr &&
            events.m_ready == 0 && events.m_closed == 0;
        std::printf("SESSION_DEFAULT_POOL budget=%u allocations=%u pool=%d connect=%d rejected=%u\n",
            budget, allocations, failed, result, rejected ? 1U : 0U);
        DispatchDeadlineRequire(rejected, "default request pool failure published live session");
        LockFreeHashMapPoolConfig pool;
        pool.initialCapacity = 1; pool.maximumCapacity = 2;
        DispatchDeadlineRequire(session->configureRequestPool(pool) == NI_OK &&
            session->connect("memory", 1, tls, options, &events) == NI_OK && session->generation() == 1,
            "failed default pool could not recover by preconnect configuration");
        session->shutdown();
        break;
    }
    DispatchDeadlineRequire(observed, "default request pool failure was not reached");
#else
    throw std::runtime_error("NOT_EXECUTED: request pool CRT fault injection requires Windows Debug");
#endif
}
#endif