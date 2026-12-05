#include "NetSenderWaitingBoundaryTest.h"
#include <algorithm>
#include <cstdio>

// 本测试仅在单一执行者运行；每条运输另持有独立脚本，不使用全局最后连接代替实例归属。
static uint64_t g_waitingClock = 0;
static SenderWaitingScript* g_waitingInput = nullptr;
static uint32_t g_waitingProgress = 0;
static std::vector<uint64_t> g_waitingDeadlines;

/** 普通测试失败保留上下文，不终止进程
@param [in] value,description 独立预期及诊断
*/
static void WaitingCheck(bool value, const char* description)
{
    if (!value) { throw std::runtime_error(description); }
}

SenderWaitingScript::SenderWaitingScript() :
m_configAdvance(0), m_acquireAdvance(0), m_permitAdvance(0), m_connectAdvance(0), m_pollAdvance(0),
m_permitAt(UINT64_MAX), m_tlsAt(UINT64_MAX), m_permitResult(NI_OK), m_pid(31415),
m_configures(0), m_acquires(0), m_queries(0), m_connects(0), m_business(0), m_prepares(0)
{
}
uint64_t SenderWaitingClock::monotonicMilliseconds() { return g_waitingClock; }
void SenderWaitingExecution::progress()
{
    ++g_waitingProgress;
    NetExecution::progress();
}
void SenderWaitingExecution::deadline(uint64_t expires, uint64_t now)
{
    g_waitingDeadlines.push_back(expires > now ? expires - now : 0);
    NetExecution::deadline(expires, now);
}
SenderWaitingPermit::SenderWaitingPermit(SenderWaitingScript& script) : m_script(&script) {}
int32_t SenderWaitingPermit::ready(uint32_t& pid)
{
    ++m_script->m_queries;
    pid = 0;
    g_waitingClock += m_script->m_permitAdvance;
    if (m_script->m_permitResult != NI_OK) { return m_script->m_permitResult; }
    if (g_waitingClock < m_script->m_permitAt) { return NI_READY; }
    pid = m_script->m_pid;
    return NI_OK;
}
int32_t SenderWaitingLaunch::acquire(std::shared_ptr<SenderWaitingPermit>& permit)
{
    WaitingCheck(g_waitingInput != nullptr, "waiting acquire has no assigned script");
    ++g_waitingInput->m_acquires;
    g_waitingClock += g_waitingInput->m_acquireAdvance;
    permit.reset(new SenderWaitingPermit(*g_waitingInput));
    return NI_OK;
}
void SenderWaitingLaunch::advance() {}

SenderWaitingLocal::SenderWaitingLocal(NetSenderLocalInbox& inbox) :
NetSenderLocal(inbox), m_script(g_waitingInput), m_listener(nullptr),
m_connected(false), m_ready(false), m_closed(false), m_notified(false), m_polling(false), m_reason(NI_OK)
{
    WaitingCheck(m_script != nullptr, "waiting Local has no assigned script");
}
SenderWaitingLocal::~SenderWaitingLocal() { shutdown(); }
int32_t SenderWaitingLocal::prepareConnect(const NetInterfaceTlsOptions&, NetSenderLocalListener* listener)
{
    ++m_script->m_prepares;
    m_listener = listener;
    return NI_OK;
}
int32_t SenderWaitingLocal::connectPrepared(int32_t pid, uint64_t& peer)
{
    ++m_script->m_connects;
    g_waitingClock += m_script->m_connectAdvance;
    peer = 0;
    if (pid != static_cast<int32_t>(m_script->m_pid)) { return NI_INVALID_ARGUMENT; }
    m_connected = true;
    peer = 41;
    return NI_OK;
}
bool SenderWaitingLocal::poll()
{
    m_polling = true;
    g_waitingClock += m_script->m_pollAdvance;
    m_script->m_pollAdvance = 0;
    if (m_connected && !m_ready && !m_closed && g_waitingClock >= m_script->m_tlsAt)
    {
        m_ready = true;
        m_listener->onLocalReady(41, static_cast<int32_t>(m_script->m_pid));
    }
    m_polling = false;
    finish();
    return !m_closed;
}
bool SenderWaitingLocal::polling() const { return m_polling; }
void SenderWaitingLocal::close(uint64_t peer, int32_t reason)
{
    WaitingCheck(!m_connected || peer == 41, "waiting Local close physical identity");
    if (!m_closed) { m_closed = true; m_reason = reason; }
}
void SenderWaitingLocal::shutdown()
{
    close(41, NI_CANCELLED);
    if (!m_polling) { finish(); }
}
void SenderWaitingLocal::finish()
{
    if (m_connected && m_closed && !m_notified && m_listener)
    {
        m_notified = true;
        m_listener->onLocalClosed(41, m_reason);
    }
}
int32_t SenderWaitingLocal::send(uint64_t, const NetInterfaceFrame&) { ++m_script->m_business; return NI_OK; }
int32_t SenderWaitingLocal::configureCompression(uint64_t, const uint32_t*, uint32_t, bool)
{ ++m_script->m_business; return NI_OK; }
int32_t SenderWaitingLocal::configureCompact(uint64_t, bool) { ++m_script->m_business; return NI_OK; }
int32_t SenderWaitingLocal::outputState(uint64_t) const { ++m_script->m_business; return NI_OK; }

SenderWaitingLink::SenderWaitingLink(NetSenderLocalInbox& inbox) :
NetSenderLink(inbox), m_script(g_waitingInput), m_listener(nullptr),
m_connected(false), m_ready(false), m_closed(false), m_notified(false), m_polling(false), m_reason(NI_OK)
{
    WaitingCheck(m_script != nullptr, "waiting Link has no assigned script");
}
SenderWaitingLink::~SenderWaitingLink() { shutdown(); }
int32_t SenderWaitingLink::prepareConnect(const NetInterfaceLinkOptions&, NetLinkTransportListener* listener)
{
    ++m_script->m_prepares;
    m_listener = listener;
    return NI_OK;
}
int32_t SenderWaitingLink::connectPrepared(int32_t pid, uint64_t& peer)
{
    ++m_script->m_connects;
    g_waitingClock += m_script->m_connectAdvance;
    peer = 0;
    if (pid != static_cast<int32_t>(m_script->m_pid)) { return NI_INVALID_ARGUMENT; }
    m_connected = true;
    peer = 41;
    return NI_OK;
}
bool SenderWaitingLink::poll()
{
    m_polling = true;
    g_waitingClock += m_script->m_pollAdvance;
    m_script->m_pollAdvance = 0;
    if (m_connected && !m_ready && !m_closed && g_waitingClock >= m_script->m_tlsAt)
    {
        m_ready = true;
        NetInterfaceLinkPeer identity = {};
        m_listener->onLinkReady(41, identity);
    }
    m_polling = false;
    finish();
    return !m_closed;
}
void SenderWaitingLink::close(uint64_t peer, int32_t reason)
{
    WaitingCheck(!m_connected || peer == 41, "waiting Link close physical identity");
    if (!m_closed) { m_closed = true; m_reason = reason; }
}
void SenderWaitingLink::shutdown()
{
    close(41, NI_CANCELLED);
    if (!m_polling) { finish(); }
}
void SenderWaitingLink::finish()
{
    if (m_connected && m_closed && !m_notified && m_listener)
    {
        m_notified = true;
        m_listener->onLinkClosed(41, m_reason);
    }
}
int32_t SenderWaitingLink::sendControl(uint64_t, const NetInterfaceFrame&) { ++m_script->m_business; return NI_OK; }
int32_t SenderWaitingLink::sendRecord(uint64_t, const NetInterfaceTunnelRecord&) { ++m_script->m_business; return NI_OK; }
int32_t SenderWaitingLink::outputState(uint64_t) const { ++m_script->m_business; return NI_OK; }

// 只改系统依赖边界和本测试的类型名；所有截止、接纳、关闭和回调转发逻辑直接编译当前生产源码。
// 上方真实依赖遵循当前 SDK 的导入约定。以下三个改名类由本测试翻译单元实现。
#undef NetSenderAPI
#define NetSenderAPI
#define NetInterface SenderWaitingClock
#define NetExecution SenderWaitingExecution
#define NetSenderLocal SenderWaitingLocal
#define NetSenderLink SenderWaitingLink
#define NetSenderGatewayPermit SenderWaitingPermit
#define NetSenderGatewayLaunch SenderWaitingLaunch
#define NetSenderClientChannel SenderWaitingDirectAdapter
#define NetSenderGatewayTransport SenderWaitingServiceAdapter
#define NetSenderGatewayTransportFactory SenderWaitingServiceFactory
#include "NetSender/NetSenderClientChannel.cpp"
#include "NetSender/NetSenderGatewayTransport.cpp"
#undef NetSenderGatewayTransportFactory
#undef NetSenderGatewayTransport
#undef NetSenderClientChannel
#undef NetSenderGatewayLaunch
#undef NetSenderGatewayPermit
#undef NetSenderLink
#undef NetSenderLocal
#undef NetExecution
#undef NetInterface

SenderWaitingObserver::SenderWaitingObserver() : m_ready(0), m_closed(0), m_reason(NI_OK), m_bad(false) {}
void SenderWaitingObserver::onReady(uint64_t peer) { m_bad = peer != 1 || m_closed != 0 || ++m_ready != 1 || m_bad; }
bool SenderWaitingObserver::onFrame(uint64_t, const NetInterfaceFrame&) { m_bad = true; return true; }
void SenderWaitingObserver::onClosed(uint64_t peer, int32_t reason, int32_t detail)
{
    m_bad = peer != 1 || detail != 0 || ++m_closed != 1 || m_bad;
    m_reason = reason;
}
void SenderWaitingObserver::onLinkReady(uint64_t peer, const NetInterfaceLinkPeer&) { onReady(peer); }
bool SenderWaitingObserver::onLinkControl(uint64_t, const NetInterfaceFrame&) { m_bad = true; return true; }
bool SenderWaitingObserver::onLinkRecord(uint64_t, const NetInterfaceTunnelRecord&) { m_bad = true; return true; }
void SenderWaitingObserver::onLinkClosed(uint64_t peer, int32_t reason) { onClosed(peer, reason, 0); }

SenderWaitingCase::SenderWaitingCase(bool service) : m_peer(0)
{
    g_waitingInput = &m_script;
    NetSenderDesktopConfig config;
    config.m_context = &m_script;
    /** 模拟成功配置本身消耗时间，结果始终为OK
    @param [in,out] context 本实例脚本
    @param [in,out] local 真实配置签名，仅保持类型
    @return NI_OK
    */
    config.m_configureDirect = [](void* context, NetSenderLocal& local) -> int32_t {
        (void)local;
        SenderWaitingScript& script = *static_cast<SenderWaitingScript*>(context);
        ++script.m_configures;
        g_waitingClock += script.m_configAdvance;
        return NI_OK;
    };
    /** 管理运输使用相同时间输入、独立实际回调
    @param [in,out] context 本实例脚本
    @param [in,out] link 真实配置签名，仅保持类型
    @return NI_OK
    */
    config.m_configureService = [](void* context, NetSenderLink& link) -> int32_t {
        (void)link;
        SenderWaitingScript& script = *static_cast<SenderWaitingScript*>(context);
        ++script.m_configures;
        g_waitingClock += script.m_configAdvance;
        return NI_OK;
    };
    if (service) { m_service.reset(new SenderWaitingServiceAdapter(m_inbox, 0, config)); }
    else { m_direct.reset(new SenderWaitingDirectAdapter(m_inbox, 0, config)); }
}
SenderWaitingCase::~SenderWaitingCase()
{
    if (m_direct) { m_direct->shutdown(); m_direct.reset(); }
    if (m_service) { m_service->shutdown(); m_service.reset(); }
    if (g_waitingInput == &m_script) { g_waitingInput = nullptr; }
}
int32_t SenderWaitingCase::connect()
{
    g_waitingInput = &m_script;
    NetInterfaceTlsOptions tls = {};
    tls.handshakeTimeoutMs = 100;
    NetInterfaceLinkOptions options = {};
    options.m_tls = tls;
    m_peer = 91;
    return m_direct ? m_direct->connect("local", 1, tls, &m_observer, m_peer) :
        m_service->connect("local", 1, options, &m_observer, m_peer);
}
bool SenderWaitingCase::poll() { return m_direct ? m_direct->poll() : m_service->poll(); }
void SenderWaitingCase::cancel(int32_t reason)
{
    if (m_direct) { m_direct->close(m_peer, reason); }
    else { m_service->shutdown(); }
}
void SenderWaitingCase::rejectWhileWaiting()
{
    const uint64_t peer = m_peer;
    WaitingCheck(connect() == NI_INVALID_STATE && m_peer == 0 &&
        m_script.m_acquires == 1 && m_script.m_configures == 1, "waiting duplicate connect changed original admission");
    m_peer = peer;
    const NetInterfaceFrame frame = {};
    const NetInterfaceTunnelRecord record = {};
    if (m_direct)
    {
        WaitingCheck(m_direct->send(peer, frame) == NI_INVALID_STATE &&
            m_direct->configureCompression(peer, nullptr, 0, false) == NI_INVALID_STATE &&
            m_direct->configureCompact(peer, false) == NI_INVALID_STATE &&
            m_direct->outputState(peer) == NI_INVALID_STATE, "waiting direct business accepted");
    }
    else
    {
        WaitingCheck(m_service->sendControl(peer, frame) == NI_INVALID_STATE &&
            m_service->sendRecord(peer, record) == NI_INVALID_STATE &&
            m_service->outputState(peer) == NI_INVALID_STATE, "waiting service business accepted");
    }
    WaitingCheck(m_script.m_business == 0 && m_script.m_connects == 0 && !m_observer.m_bad,
        "waiting touched physical business");
}

/** 确认超时终态后，迟到许可和新一轮宿主执行者均无法复活旧连接
@param [in,out] test 已超时场景
@param [in] base 本轮起点
*/
static void WaitingTimeout(SenderWaitingCase& test, uint64_t base)
{
    WaitingCheck(!test.poll() && test.m_observer.m_closed == 1 &&
        test.m_observer.m_reason == NI_TIMEOUT && test.m_observer.m_ready == 0 && !test.m_observer.m_bad,
        "waiting expected unique timeout without ready");
    test.m_script.m_permitAt = 0;
    test.m_script.m_tlsAt = 0;
    g_waitingClock = base + 101;
    const uint32_t connects = test.m_script.m_connects;
    NetExecution execution;
    NetExecutionScope scope(execution);
    execution.begin();
    g_waitingDeadlines.clear();
    g_waitingProgress = 0;
    WaitingCheck(!test.poll() && test.m_script.m_connects == connects && test.m_observer.m_closed == 1 &&
        test.m_observer.m_ready == 0 && g_waitingProgress == 0 && g_waitingDeadlines.empty() &&
        execution.remainingWaitMs(60000) == 60000, "waiting terminal revived or retained wait deadline");
}

int SenderWaitingBoundaries()
{
    uint32_t scenarios = 0;
    for (bool service : {false, true})
    {
        for (uint64_t base : {UINT64_C(0), UINT64_C(1000)})
        {
            for (uint64_t elapsed : {UINT64_C(99), UINT64_C(100), UINT64_C(101)})
            {
                // STARTED不能延长原始总期限，100和101不允许创建物理通道。
                {
                    g_waitingClock = base;
                    SenderWaitingCase test(service);
                    WaitingCheck(test.connect() == NI_OK && test.m_peer == 1, "waiting initial admission");
                    test.rejectWhileWaiting();
                    g_waitingClock = base + elapsed;
                    test.m_script.m_permitAt = g_waitingClock;
                    if (elapsed == 99)
                    {
                        WaitingCheck(test.poll() && test.m_script.m_connects == 1 && test.m_observer.m_ready == 0,
                            "waiting before deadline did not connect once");
                        g_waitingClock = base + 100;
                    }
                    WaitingTimeout(test, base);
                    WaitingCheck(test.m_script.m_connects == (elapsed == 99 ? 1U : 0U), "waiting deadline physical connect count");
                    ++scenarios;
                }
                // 底层poll内部越过截止：ready回调必须重新检查当前时间。
                {
                    g_waitingClock = base;
                    SenderWaitingCase test(service);
                    test.m_script.m_permitAt = base;
                    WaitingCheck(test.connect() == NI_OK, "waiting ready-boundary admission");
                    g_waitingClock = base + 50;
                    WaitingCheck(test.poll() && test.m_script.m_connects == 1, "waiting ready-boundary physical connect");
                    test.m_script.m_pollAdvance = elapsed - 50;
                    test.m_script.m_tlsAt = base + elapsed;
                    if (elapsed == 99)
                    {
                        WaitingCheck(test.poll() && test.m_observer.m_ready == 1 && !test.m_observer.m_bad,
                            "waiting TLS ready before deadline");
                        g_waitingClock = base + 101;
                        WaitingCheck(test.poll() && test.m_observer.m_closed == 0, "waiting successful ready retained handshake deadline");
                        test.cancel(); test.poll();
                    }
                    else
                    {
                        WaitingTimeout(test, base);
                    }
                    ++scenarios;
                }
                // 返回OK的配置仍消耗原始期限；同步失败没有终态回调。
                {
                    g_waitingClock = base;
                    SenderWaitingCase test(service);
                    test.m_script.m_configAdvance = elapsed;
                    const int32_t result = test.connect();
                    WaitingCheck(result == (elapsed == 99 ? NI_OK : NI_TIMEOUT) &&
                        test.m_peer == (elapsed == 99 ? 1U : 0U) &&
                        test.m_script.m_acquires == (elapsed == 99 ? 1U : 0U) &&
                        test.m_script.m_connects == 0 && test.m_observer.m_ready == 0 && test.m_observer.m_closed == 0,
                        "waiting configuration time excluded from deadline");
                    if (elapsed == 99) { g_waitingClock = base + 100; WaitingTimeout(test, base); }
                    ++scenarios;
                }
            }
            // acquire、许可查询和物理创建各自可能在同步执行时越过截止。
            for (uint32_t boundary = 0; boundary < 3; ++boundary)
            {
                g_waitingClock = base;
                SenderWaitingCase test(service);
                if (boundary == 0) { test.m_script.m_acquireAdvance = 100; }
                const int32_t result = test.connect();
                if (boundary == 0)
                {
                    WaitingCheck(result == NI_TIMEOUT && test.m_peer == 0 && test.m_script.m_acquires == 1 &&
                        test.m_observer.m_closed == 0 && test.m_script.m_connects == 0,
                        "waiting acquisition time excluded from deadline");
                }
                else
                {
                    WaitingCheck(result == NI_OK, "waiting crossing admission");
                    g_waitingClock = base + 99;
                    test.m_script.m_permitAt = base;
                    if (boundary == 1) { test.m_script.m_permitAdvance = 1; }
                    else { test.m_script.m_connectAdvance = 1; }
                    WaitingTimeout(test, base);
                    WaitingCheck(test.m_script.m_connects == (boundary == 2 ? 1U : 0U), "waiting crossing connected after expiry");
                }
                ++scenarios;
            }
            // 纯等待提示至多1ms；取消后晚到的STARTED不会建立连接。
            {
                g_waitingClock = base;
                SenderWaitingCase test(service);
                WaitingCheck(test.connect() == NI_OK, "waiting cancel admission");
                NetExecution execution;
                NetExecutionScope scope(execution);
                execution.begin(); g_waitingDeadlines.clear(); g_waitingProgress = 0;
                WaitingCheck(test.poll() && g_waitingDeadlines.size() == 1 && g_waitingDeadlines[0] == 1 &&
                    g_waitingProgress == 0 && execution.remainingWaitMs(60000) <= 1, "waiting one millisecond hint");
                test.cancel(NI_CANCELLED);
                test.cancel(NI_TIMEOUT);
                WaitingCheck(!test.poll() && test.m_observer.m_closed == 1 && test.m_observer.m_reason == NI_CANCELLED,
                    "waiting first close reason changed");
                test.m_script.m_permitAt = 0; g_waitingClock = base + 101;
                WaitingCheck(!test.poll() && test.m_script.m_connects == 0 && test.m_observer.m_closed == 1 &&
                    test.m_observer.m_ready == 0 && !test.m_observer.m_bad, "waiting late STARTED revived cancellation");
                ++scenarios;
            }
            // 固定许可本身被取消后也不可借后来许可复活。
            {
                g_waitingClock = base;
                SenderWaitingCase test(service);
                WaitingCheck(test.connect() == NI_OK, "waiting revoked permit admission");
                test.m_script.m_permitResult = NI_CANCELLED;
                WaitingCheck(!test.poll() && test.m_observer.m_closed == 1 && test.m_observer.m_reason == NI_CANCELLED,
                    "waiting revoked permit was ignored");
                test.m_script.m_permitResult = NI_OK; test.m_script.m_permitAt = 0;
                WaitingCheck(!test.poll() && test.m_script.m_connects == 0 && test.m_observer.m_closed == 1,
                    "waiting revoked permit revived");
                ++scenarios;
            }
        }
    }
    // A先超时或被取消，B仍使用自己的150ms截止和许可。
    for (bool firstService : {false, true})
    {
        for (bool secondService : {false, true})
        {
            for (bool cancel : {false, true})
            {
                g_waitingClock = 0;
                SenderWaitingCase first(firstService);
                WaitingCheck(first.connect() == NI_OK, "waiting isolation A");
                g_waitingClock = 50;
                SenderWaitingCase second(secondService);
                second.m_script.m_pid = 31416;
                WaitingCheck(second.connect() == NI_OK, "waiting isolation B");
                if (cancel) { first.cancel(); }
                g_waitingClock = 100;
                WaitingCheck(!first.poll() && first.m_observer.m_reason == (cancel ? NI_CANCELLED : NI_TIMEOUT) &&
                    first.m_observer.m_closed == 1 && second.poll() && second.m_observer.m_closed == 0,
                    "waiting isolation terminal contaminated B");
                g_waitingClock = 149;
                second.m_script.m_permitAt = 149; second.m_script.m_tlsAt = 149;
                WaitingCheck(second.poll() && second.m_observer.m_ready == 1 &&
                    first.m_script.m_connects == 0 && second.m_script.m_connects == 1 &&
                    first.m_script.m_acquires == 1 && second.m_script.m_acquires == 1 &&
                    !first.m_observer.m_bad && !second.m_observer.m_bad, "waiting independent deadline or permit lost");
                second.cancel(); second.poll();
                ++scenarios;
            }
        }
    }
    std::printf("ADAPTER_WAIT_BOUNDARIES scenarios=%u direct=1 service=1 exact_clock=1 real_IPC=0\n", scenarios);
    return 0;
}