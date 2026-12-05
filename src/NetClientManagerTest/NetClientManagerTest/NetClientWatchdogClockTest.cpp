#include "NetClientManagerTest.h"
#include "NetClientWatchdogClockTest.h"
#ifdef _WIN32
#include <cstdio>
#include <stdexcept>
#include <windows.h>

// 当前串行用例独占；仅边界替身操作，不写生产监督者的任何成员
static ClientSupervisorClockState g_supervisorClock;

ClientSupervisorClockState::ClientSupervisorClockState() :
m_clock(0), m_stopAt(UINT64_MAX), m_busyUntil(0), m_longChild(0), m_launchFailures(0),
m_abnormalChildren(0), m_normalCode(0), m_fault(0), m_faultHits(0), m_created(0),
m_monitor(0), m_exited(false), m_exitAt(0), m_exitCode(0), m_shutdowns(0),
m_finished(0), m_closes(0), m_sleeps(0), m_invalid(false), m_runtime()
{
    m_runtime.m_epoch = 1;
}

uint64_t ClientSupervisorClockSystem::monotonicMilliseconds() { return g_supervisorClock.m_clock; }
uint32_t ClientSupervisorClockSystem::currentProcessPid() { return 11; }

bool ClientSupervisorClockSystem::processIdentity(uint32_t pid, uint64_t& birth)
{
    ClientSupervisorClockState& s = g_supervisorClock;
    if (pid != 11 && s.m_created == 1 && (s.m_fault == 16 || s.m_fault == 18))
    {
        ++s.m_faultHits;
        return false;
    }
    if (pid != 11 && s.m_fault == 2 && s.m_faultHits++ == 0) { return false; }
    if (pid != 11 && pid != 100 + s.m_created) { s.m_invalid = true; return false; }
    birth = static_cast<uint64_t>(pid) * 10;
    return true;
}

uint32_t ClientSupervisorClockSystem::startChildProcess(const std::string& program,
    const std::vector<std::string>& arguments, uint32_t& pid, uint64_t& monitor)
{
    ClientSupervisorClockState& s = g_supervisorClock;
    s.m_starts.push_back(s.m_clock);
    if (s.m_monitor || program.empty() || arguments.size() < 4 ||
        arguments[0] != "--guard-pid=11" || arguments[1] != "--guard-birth=110" ||
        arguments[2] != "--launch=" + std::to_string(s.m_runtime.m_launch))
    {
        s.m_invalid = true;
    }
    if (!s.m_replay.empty() && (arguments.size() != s.m_replay.size() + 3 ||
        std::vector<std::string>(arguments.begin() + 3, arguments.end()) != s.m_replay))
    {
        s.m_invalid = true;
    }
    pid = 0; monitor = 0;
    if (s.m_starts.size() <= s.m_launchFailures) { return ERROR_NOT_ENOUGH_MEMORY; }
    if (s.m_fault == 1 && s.m_faultHits++ == 0) { return ERROR_ACCESS_DENIED; }
    ++s.m_created;
    pid = 100 + s.m_created;
    monitor = static_cast<uint64_t>(pid) + 1000;
    s.m_monitor = monitor;
    s.m_exited = false;
    s.m_exitAt = s.m_clock + (s.m_created == s.m_longChild ? 60000 : 0);
    s.m_exitCode = s.m_created <= s.m_abnormalChildren ? 1 : s.m_normalCode;
    if ((s.m_fault >= 2 && s.m_fault <= 6) || s.m_fault == 13)
    {
        s.m_exitAt = s.m_clock + 20;
        s.m_exitCode = 2;
    }
    return 0;
}

int32_t ClientSupervisorClockSystem::pollProcessMonitor(uint64_t monitor, int32_t& code)
{
    ClientSupervisorClockState& s = g_supervisorClock;
    if (!monitor || monitor != s.m_monitor) { s.m_invalid = true; return -1; }
    if (s.m_fault == 4 && s.m_faultHits < 3) { ++s.m_faultHits; return -1; }
    if (s.m_clock < s.m_exitAt) { return 0; }
    s.m_exited = true;
    code = s.m_exitCode;
    return 1;
}

void ClientSupervisorClockSystem::closeProcessMonitor(uint64_t& monitor)
{
    ClientSupervisorClockState& s = g_supervisorClock;
    if (!monitor) { return; }
    if (monitor != s.m_monitor || !s.m_exited) { s.m_invalid = true; return; }
    if (s.m_fault == 6 && s.m_faultHits++ == 0) { return; }
    ++s.m_closes;
    s.m_monitor = 0;
    monitor = 0;
}

void ClientSupervisorClockSystem::Sleep(long long milliseconds)
{
    ClientSupervisorClockState& s = g_supervisorClock;
    ++s.m_sleeps;
    if (s.m_created != 0 && s.m_exited && s.m_monitor == 0 && s.m_exitCode == 1 &&
        (s.m_runtime.m_phase != 1 || s.m_runtime.m_managerPid != 0 || s.m_runtime.m_flags != 1))
    {
        s.m_invalid = true;
    }
    if (milliseconds <= 0 || milliseconds > 10 || s.m_clock > 200000)
    {
        s.m_invalid = true;
        s.m_stopAt = s.m_clock;
        s.m_exitAt = s.m_clock;
    }
    s.m_clock += milliseconds > 0 ? static_cast<uint64_t>(milliseconds) : 1;
}

int32_t ClientSupervisorClockControl::open(bool create)
{
    if (create) { g_supervisorClock.m_invalid = true; }
    if (g_supervisorClock.m_fault == 8) { ++g_supervisorClock.m_faultHits; return NI_NO_MEMORY; }
    return NI_OK;
}
int32_t ClientSupervisorClockControl::reconcile()
{
    if (g_supervisorClock.m_fault == 11) { ++g_supervisorClock.m_faultHits; return NI_INVALID_STATE; }
    return NI_OK;
}
int32_t ClientSupervisorClockControl::claim(bool replace, uint64_t epoch)
{
    ClientSupervisorClockState& s = g_supervisorClock;
    if (epoch != 1) { s.m_invalid = true; return NI_CANCELLED; }
    if (s.m_clock < s.m_busyUntil)
    {
        s.m_runtime.m_guardPid = 99;
        s.m_runtime.m_guardBirth = 990;
        s.m_runtime.m_phase = 1;
        return NI_READY;
    }
    if (s.m_fault == 14)
    {
        if (!replace) { s.m_invalid = true; }
        s.m_runtime.m_guardPid = 99;
        s.m_runtime.m_guardBirth = 990;
        s.m_runtime.m_phase = 3;
        return NI_OK;
    }
    s.m_runtime.m_guardPid = 11;
    s.m_runtime.m_guardBirth = 110;
    s.m_runtime.m_launch = 1;
    s.m_runtime.m_phase = 1;
    s.m_runtime.m_flags = 1;
    return NI_OK;
}
int32_t ClientSupervisorClockControl::claim(bool replace, uint64_t epoch, uint32_t commandPid,
    uint64_t commandBirth, uint64_t startRevision)
{
    (void)startRevision;
    return commandPid == 0 && commandBirth == 0 ? claim(replace, epoch) : claim(replace, epoch, commandPid, commandBirth);
}

int32_t ClientSupervisorClockControl::claim(bool replace, uint64_t epoch, uint32_t commandPid, uint64_t commandBirth)
{
    (void)replace;
    (void)epoch;
    (void)commandPid;
    (void)commandBirth;
    g_supervisorClock.m_invalid = true;
    return NI_INVALID_STATE;
}

int32_t ClientSupervisorClockControl::query(NetSenderGatewayRuntime& runtime)
{
    ClientSupervisorClockState& s = g_supervisorClock;
    if ((s.m_fault == 10 || s.m_fault == 14) && s.m_faultHits++ == 0) { return NI_INVALID_STATE; }
    if (s.m_fault == 15 && s.m_faultHits++ == 0)
    {
        s.m_runtime.m_phase = 3;
        s.m_runtime.m_flags |= 16;
    }
    runtime = s.m_runtime;
    return NI_OK;
}
int32_t ClientSupervisorClockControl::configure(const char* const* arguments, uint32_t count)
{
    if (!arguments || count == 0) { g_supervisorClock.m_invalid = true; }
    if (g_supervisorClock.m_fault == 9) { ++g_supervisorClock.m_faultHits; return NI_NO_MEMORY; }
    return NI_OK;
}
int32_t ClientSupervisorClockControl::grant(uint32_t pid, uint64_t birth, uint64_t launch)
{
    ClientSupervisorClockState& s = g_supervisorClock;
    if (pid != 100 + s.m_created || birth != static_cast<uint64_t>(pid) * 10 || launch != s.m_runtime.m_launch)
    {
        s.m_invalid = true;
        return NI_INVALID_ARGUMENT;
    }
    if (s.m_created == 1 && (s.m_fault == 17 || s.m_fault == 19))
    {
        ++s.m_faultHits;
        return NI_INVALID_STATE;
    }
    if (s.m_fault == 3) { ++s.m_faultHits; return NI_NO_MEMORY; }
    if (s.m_fault == 13) { ++s.m_faultHits; return NI_CANCELLED; }
    s.m_runtime.m_managerPid = pid;
    s.m_runtime.m_managerBirth = birth;
    s.m_runtime.m_phase = 2;
    s.m_runtime.m_flags = 6;
    return NI_OK;
}
int32_t ClientSupervisorClockControl::restart(uint64_t launch)
{
    ClientSupervisorClockState& s = g_supervisorClock;
    if (s.m_monitor != 0 || launch != s.m_runtime.m_launch) { s.m_invalid = true; return NI_INVALID_STATE; }
    ++s.m_runtime.m_launch;
    s.m_runtime.m_managerPid = 0;
    s.m_runtime.m_managerBirth = 0;
    s.m_runtime.m_phase = 1;
    s.m_runtime.m_flags = 1;
    return NI_OK;
}
int32_t ClientSupervisorClockControl::shutdown(uint64_t failedLaunch)
{
    ClientSupervisorClockState& s = g_supervisorClock;
    if (failedLaunch != 0 && failedLaunch != s.m_runtime.m_launch) { s.m_invalid = true; }
    ++s.m_shutdowns;
    if (s.m_fault == 5 && s.m_faultHits < 3) { ++s.m_faultHits; return NI_INVALID_STATE; }
    s.m_runtime.m_phase = 3;
    s.m_runtime.m_flags |= 16;
    if (!s.m_exited && s.m_shutdowns == (s.m_fault == 5 ? 4U : 1U))
    {
        s.m_exitAt = s.m_clock + 5;
    }
    return NI_OK;
}
int32_t ClientSupervisorClockControl::finished()
{
    ClientSupervisorClockState& s = g_supervisorClock;
    ++s.m_finished;
    if (s.m_monitor != 0) { s.m_invalid = true; return NI_INVALID_STATE; }
    if (s.m_fault == 12) { ++s.m_faultHits; return NI_INVALID_STATE; }
    if (s.m_fault == 14)
    {
        if (s.m_runtime.m_guardPid != 99 || s.m_shutdowns != 0) { s.m_invalid = true; }
        return NI_OK;
    }
    s.m_runtime.m_guardPid = 0;
    s.m_runtime.m_phase = 0;
    return NI_OK;
}
bool ClientSupervisorClockLifetime::init(const std::function<void()>& stop)
{
    m_stop = stop;
    if (g_supervisorClock.m_fault == 7) { ++g_supervisorClock.m_faultHits; return false; }
    return true;
}
bool ClientSupervisorClockLifetime::poll()
{
    if (g_supervisorClock.m_clock < g_supervisorClock.m_stopAt) { return true; }
    if (m_stop)
    {
        std::function<void()> stop;
        stop.swap(m_stop);
        stop();
    }
    return false;
}
bool ClientSupervisorClockLifetime::failed() const { return false; }

// 所有类型预先声明，只在本翻译单元编译一份当前生产监督控制流
#define CSystem ClientSupervisorClockSystem
#define NetSenderGatewaySupervisor ClientSupervisorClockControl
#define NetClientGatewayLifetime ClientSupervisorClockLifetime
#define NetClientGatewaySupervisorProcess ClientSupervisorClockProcess
#include "../../NetClientManager/NetClientManager/NetClientGatewaySupervisorProcess.h"
#include "../../NetClientManager/NetClientManager/NetClientGatewaySupervisorProcess.cpp"
#undef NetClientGatewaySupervisorProcess
#undef NetClientGatewayLifetime
#undef NetSenderGatewaySupervisor
#undef CSystem

/** 通过实际run入口执行本轮边界场景，配置解析仍使用当前生产实现
@param [in] replace 是否覆盖等待
@param [in] mayClaim 可选的启动委托存活观察
@return 生产监督者的返回码
*/
static int ClientRunSupervisorClock(bool replace = false, const std::function<bool()>& mayClaim = std::function<bool()>())
{
    const std::atomic<bool> signal(false);
    ClientSupervisorClockProcess process;
    return process.run(CSystem::currentExecutablePathUtf8(),
        {"--protocol=3", "--address=127.0.0.1", "--port=1", "--cache-file=clock.cache"}, replace, 1, signal, 0, 0, mayClaim);
}

/** 独立校验正常资源归还，没有用退出时间代替监视成功
@param [in] result,expected 实际与预期退出码
@return 退出结果、监视归零和唯一归还均正确时true
*/
static bool ClientClockClean(int result, int expected)
{
    const ClientSupervisorClockState& s = g_supervisorClock;
    return result == expected && !s.m_invalid && s.m_monitor == 0 && s.m_closes == s.m_created;
}

int TestClientWatchdogClock()
{
#define CHECK_CLOCK(value) do { if (!(value)) { std::fprintf(stderr, "supervisor clock line %d: %s\n", __LINE__, #value); return 1; } } while (false)
    g_supervisorClock = ClientSupervisorClockState();
    CHECK_CLOCK(ClientClockClean(ClientRunSupervisorClock(), 0));
    CHECK_CLOCK(g_supervisorClock.m_starts == std::vector<uint64_t>(1, 0) && g_supervisorClock.m_finished == 1);
    // 委托在资格队列中结束时不得创建 Manager；实际拿到资格后委托退出不再影响存活的 Manager。
    g_supervisorClock = ClientSupervisorClockState();
    g_supervisorClock.m_busyUntil = 13;
    CHECK_CLOCK(ClientClockClean(ClientRunSupervisorClock(true, []() { return g_supervisorClock.m_clock < 3; }), 0));
    CHECK_CLOCK(g_supervisorClock.m_starts.empty() && g_supervisorClock.m_clock == 3);
    g_supervisorClock = ClientSupervisorClockState();
    uint32_t checks = 0;
    CHECK_CLOCK(ClientClockClean(ClientRunSupervisorClock(true, [&checks]() { return ++checks == 1; }), 0));
    CHECK_CLOCK(checks == 1 && g_supervisorClock.m_created == 1 && g_supervisorClock.m_shutdowns == 0);
    for (bool replace : {false, true})
    {
        g_supervisorClock = ClientSupervisorClockState();
        g_supervisorClock.m_busyUntil = 13;
        CHECK_CLOCK(ClientClockClean(ClientRunSupervisorClock(replace), 0));
        CHECK_CLOCK(g_supervisorClock.m_starts == (replace ? std::vector<uint64_t>(1, 13) : std::vector<uint64_t>()));
        CHECK_CLOCK(g_supervisorClock.m_sleeps == (replace ? 13U : 0U));
    }
    g_supervisorClock = ClientSupervisorClockState();
    g_supervisorClock.m_launchFailures = 7;
    CHECK_CLOCK(ClientClockClean(ClientRunSupervisorClock(), 0));
    const uint64_t capped[] = {0,1000,3000,7000,15000,31000,61000,91000};
    CHECK_CLOCK(g_supervisorClock.m_starts == std::vector<uint64_t>(capped, capped + 8));
    g_supervisorClock = ClientSupervisorClockState();
    g_supervisorClock.m_abnormalChildren = 2;
    g_supervisorClock.m_longChild = 2;
    CHECK_CLOCK(ClientClockClean(ClientRunSupervisorClock(), 0));
    const uint64_t reset[] = {0,1000,62000};
    CHECK_CLOCK(g_supervisorClock.m_starts == std::vector<uint64_t>(reset, reset + 3));
    for (uint64_t stop : {UINT64_C(0),UINT64_C(999),UINT64_C(1000),UINT64_C(1001),UINT64_C(2999),UINT64_C(3000)})
    {
        g_supervisorClock = ClientSupervisorClockState();
        g_supervisorClock.m_launchFailures = 7;
        g_supervisorClock.m_stopAt = stop;
        CHECK_CLOCK(ClientClockClean(ClientRunSupervisorClock(), 0));
        const size_t count = stop == 0 ? 0 : stop <= 1000 ? 1 : 2;
        CHECK_CLOCK(g_supervisorClock.m_starts.size() == count);
    }
    for (int32_t code : {0,2})
    {
        g_supervisorClock = ClientSupervisorClockState();
        g_supervisorClock.m_normalCode = code;
        CHECK_CLOCK(ClientClockClean(ClientRunSupervisorClock(), 0));
        CHECK_CLOCK(g_supervisorClock.m_starts.size() == 1 && g_supervisorClock.m_clock == 0);
    }
#undef CHECK_CLOCK
    return 0;
}

int TestClientSupervisorOwnership()
{
    bool passed = true;
    for (uint32_t fault = 1; fault <= 19; ++fault)
    {
        g_supervisorClock = ClientSupervisorClockState();
        g_supervisorClock.m_fault = fault;
        // 16/17在身份查询或授权前异常退出；18/19在相同位置正常退出0/2。
        if (fault == 16 || fault == 17) { g_supervisorClock.m_abnormalChildren = 1; }
        if (fault == 19) { g_supervisorClock.m_normalCode = 2; }
        if (fault == 5) { g_supervisorClock.m_stopAt = 1; }
        const int result = ClientRunSupervisorClock(fault == 14);
        const int expected = fault == 13 || fault >= 15 ? 0 : 1;
        const bool claimed = fault != 7 && fault != 8 && fault != 11;
        const bool ok = ClientClockClean(result, expected) && g_supervisorClock.m_faultHits != 0 &&
            g_supervisorClock.m_finished == (claimed ? 1U : 0U) &&
            (fault != 1 || (g_supervisorClock.m_starts.size() == 1 && g_supervisorClock.m_created == 0 &&
                g_supervisorClock.m_shutdowns == 0 && g_supervisorClock.m_clock == 0)) &&
            ((fault != 2 && fault != 3 && fault != 13) ||
                (g_supervisorClock.m_shutdowns == 1 && g_supervisorClock.m_clock == 5)) &&
            (fault != 5 || (g_supervisorClock.m_shutdowns >= 4 && g_supervisorClock.m_clock == 17)) &&
            (fault < 16 || (g_supervisorClock.m_faultHits == 1 && g_supervisorClock.m_shutdowns == 0 &&
                g_supervisorClock.m_starts == (fault <= 17 ? std::vector<uint64_t>{0, 1000} : std::vector<uint64_t>{0})));
        std::printf("SUPERVISOR_OWNERSHIP fault=%u result=%d expected=%d starts=%u created=%u closes=%u finished=%u hits=%u clock=%llu passed=%d\n",
            fault, result, expected, static_cast<uint32_t>(g_supervisorClock.m_starts.size()), g_supervisorClock.m_created,
            g_supervisorClock.m_closes, g_supervisorClock.m_finished, g_supervisorClock.m_faultHits,
            static_cast<unsigned long long>(g_supervisorClock.m_clock), ok ? 1 : 0);
        passed = ok && passed;
    }
    return passed ? 0 : 1;
}
int TestClientSupervisorReplay(const std::vector<std::string>& arguments)
{
    g_supervisorClock = ClientSupervisorClockState();
    g_supervisorClock.m_replay = arguments;
    g_supervisorClock.m_abnormalChildren = 2;
    const std::atomic<bool> signal(false);
    ClientSupervisorClockProcess process;
    const int result = process.run(CSystem::currentExecutablePathUtf8(), arguments, false, 1, signal);
    const uint64_t expected[] = {0, 1000, 3000};
    return ClientClockClean(result, 0) && g_supervisorClock.m_created == 3 &&
        g_supervisorClock.m_finished == 1 &&
        g_supervisorClock.m_starts == std::vector<uint64_t>(expected, expected + 3) ? 0 : 1;
}
#endif