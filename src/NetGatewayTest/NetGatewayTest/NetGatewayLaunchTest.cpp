#include "NetGatewayLaunchTest.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <algorithm>
#include <cstdio>
#include <stdexcept>

// 生产启动算法保持原样，仅替换系统和控制快照边界；不替换整个业务启动结果。
#define NetSenderGatewaySupervisor NetGatewayLaunchSupervisor
#define NetSenderGatewayLaunch NetGatewayLaunchSubject
#define NetSenderGatewayPendingProcess NetGatewayLaunchPending
#define NetSenderGatewayPermit NetGatewayLaunchPermit
#define CSystem NetGatewayLaunchSystem
#define CStringManager NetGatewayLaunchString
#include "../../NetSender/NetSender/src/NetSenderGatewayLaunch.cpp"
#undef CStringManager
#undef CSystem
#undef NetSenderGatewayPermit
#undef NetSenderGatewayPendingProcess
#undef NetSenderGatewayLaunch
#undef NetSenderGatewaySupervisor

// 每例独占的完整预设控制状态。
static NetSenderGatewayRuntime s_runtime = {};
// 预设查询错误，不把错误快照当成空状态。
static int32_t s_query = NI_OK;
// 模拟业务票据是否仍有效。
static bool s_bound = false;
// 两种部署位置是否存在。
static bool s_sibling = false, s_flat = false;
// 实际启动、路径查询、有效监视关闭和绑定调用计数。
static uint32_t s_starts = 0, s_paths = 0, s_closes = 0, s_binds = 0;
// 注入启动系统错误。
static uint32_t s_startError = 0;
#ifdef _WIN32
// 分别控制普通创建和脱离作业创建，并记录尝试顺序。
static uint32_t s_breakawayError = 0;
static std::vector<bool> s_breakawayAttempts;
#endif
// 注入子进程监视状态及退出码。
static int32_t s_monitorState = 0, s_exitCode = 0;
// 实际进程路径和参数副本。
static std::string s_executable;
static std::vector<std::string> s_arguments;

int32_t NetGatewayLaunchSupervisor::open(bool create) { (void)create; return NI_OK; }
int32_t NetGatewayLaunchSupervisor::reconcile() { return NI_OK; }
int32_t NetGatewayLaunchSupervisor::query(NetSenderGatewayRuntime& runtime)
{
    if (s_query == NI_OK) { runtime = s_runtime; }
    return s_query;
}
int32_t NetGatewayLaunchSupervisor::bind(uint32_t pid, uint64_t birth, const char* request, bool automatic,
    uint64_t epoch, uint64_t revision, uint64_t& ticket)
{
    (void)automatic;
    ++s_binds;
    if (pid != 123 || birth != 1123 || request == nullptr || !*request ||
        epoch != s_runtime.m_epoch || revision != s_runtime.m_revision) { return NI_INVALID_STATE; }
    s_bound = true; ticket = 71; return NI_OK;
}
int32_t NetGatewayLaunchSupervisor::prepareStart(uint32_t pid, uint64_t birth, const char* request, bool automatic,
    uint64_t epoch, uint64_t revision, bool replace, uint64_t& ticket, NetSenderGatewayRuntime& runtime)
{
    if (replace || s_runtime.m_guardPid == 0) { return NI_READY; }
    runtime = s_runtime;
    return bind(pid, birth, request, automatic, epoch, revision, ticket);
}
int32_t NetGatewayLaunchSupervisor::queryBound(uint32_t pid, uint64_t birth, uint64_t epoch, uint64_t ticket,
    NetSenderGatewayRuntime& runtime)
{
    if (!s_bound || pid != 123 || birth != 1123 || epoch != s_runtime.m_epoch || ticket != 71) { return NI_CANCELLED; }
    return query(runtime);
}
int32_t NetGatewayLaunchSupervisor::ticket(uint32_t pid, uint64_t birth, uint64_t& ticket)
{
    if (!s_bound || pid != 123 || birth != 1123) { return NI_NOT_FOUND; }
    ticket = 71; return NI_OK;
}
int32_t NetGatewayLaunchSupervisor::release(uint32_t pid, uint64_t birth, uint64_t ticket, bool stop)
{
    (void)pid; (void)birth; (void)ticket; (void)stop; s_bound = false; return NI_OK;
}
int32_t NetGatewayLaunchSupervisor::destroy() { s_bound = false; ++s_runtime.m_epoch; return NI_OK; }
int32_t NetGatewayLaunchSupervisor::alive(uint32_t pid, uint64_t birth)
{
    return pid != 0 && pid <= INT32_MAX && birth == 1000ULL + pid ? 1 : 0;
}

uint32_t NetGatewayLaunchSystem::currentProcessPid() { return 123; }
bool NetGatewayLaunchSystem::processIdentity(uint32_t pid, uint64_t& birth)
{
    if (pid == 0 || pid > INT32_MAX) { return false; }
    birth = 1000ULL + pid; return true;
}
std::string NetGatewayLaunchSystem::uuid(int32_t mode) { (void)mode; return "request"; }
std::string NetGatewayLaunchSystem::currentExecutablePathUtf8()
{
    ++s_paths;
#ifdef _WIN32
    return "/suite/Product/Product";
#else
    // POSIX业务文件名可以含字面反斜杠，Guard仍在Product部署目录查找。
    return "/suite/Product/client\\worker";
#endif
}
std::string NetGatewayLaunchSystem::parentDirectoryUtf8(const std::string& path)
{
    return CSystem::parentDirectoryUtf8(path);
}
std::wstring NetGatewayLaunchString::Utf8ToUnicode(const std::string& input)
{
    return std::wstring(input.begin(), input.end());
}
bool NetGatewayLaunchSystem::fileExists(const std::wstring& path)
{
#ifdef _WIN32
    const std::wstring name = L"NetClientManagerGuard1.2.exe";
#else
    const std::wstring name = L"NetClientManagerGuard1.2";
#endif
    return (s_sibling && path == L"/suite/Product/../NetClientManager/" + name) ||
        (s_flat && path == L"/suite/Product/" + name);
}
uint32_t NetGatewayLaunchSystem::startChildProcess(const std::string& executable, const std::vector<std::string>& arguments,
    uint32_t& pid, uint64_t& monitor, bool breakaway)
{
    uint32_t error = s_startError;
#ifdef _WIN32
    s_breakawayAttempts.push_back(breakaway);
    if (breakaway && s_breakawayError != 0) { error = s_breakawayError; }
#else
    (void)breakaway;
#endif
    ++s_starts; s_executable = executable; s_arguments = arguments;
    pid = error == 0 ? 99 : 0; monitor = error == 0 ? 900 : 0; return error;
}
int32_t NetGatewayLaunchSystem::pollProcessMonitor(uint64_t monitor, int32_t& code)
{
    code = s_exitCode; return monitor == 900 ? s_monitorState : -1;
}
void NetGatewayLaunchSystem::closeProcessMonitor(uint64_t& monitor)
{
    if (monitor != 0) { ++s_closes; monitor = 0; }
}

int NetGatewayLaunchTest::check()
{
    s_runtime = NetSenderGatewayRuntime(); s_runtime.m_epoch = 1; s_runtime.m_revision = 3;
    s_query = NI_OK; s_bound = false; s_sibling = false; s_flat = false;
    s_starts = 0; s_paths = 0; s_closes = 0; s_binds = 0; s_startError = 0;
    s_monitorState = 0; s_exitCode = 0;
    uint32_t assertions = 0, pid = 99;
#define LAUNCH_CHECK(condition) do { ++assertions; if (!(condition)) { std::printf("FAIL line %u: %s\n", static_cast<uint32_t>(__LINE__), #condition); return 1; } } while (false)
    LAUNCH_CHECK(NetGatewayLaunchSubject::ready(pid) == NI_NOT_FOUND && pid == 0);
    s_runtime.m_guardPid = 42; s_runtime.m_guardBirth = 1042;
    s_runtime.m_managerPid = 7; s_runtime.m_managerBirth = 1007; s_runtime.m_phase = 2; s_runtime.m_flags = 4;
    LAUNCH_CHECK(NetGatewayLaunchSubject::ready(pid) == NI_OK && pid == 7);
    s_runtime.m_managerBirth = 1008;
    LAUNCH_CHECK(NetGatewayLaunchSubject::ready(pid) == NI_NOT_FOUND && pid == 0);
    s_runtime.m_managerBirth = 1007; s_query = NI_INVALID_STATE;
    LAUNCH_CHECK(NetGatewayLaunchSubject::ready(pid) == NI_INVALID_STATE && pid == 0);
    s_query = NI_OK; s_runtime.m_flags = 0;
    LAUNCH_CHECK(NetGatewayLaunchSubject::ready(pid) == NI_NOT_FOUND && pid == 0 && s_starts == 0 && s_paths == 0);
    LAUNCH_CHECK(NetGatewayLaunchSubject::ensure(pid) == NI_OK && pid == 42 && s_starts == 0 && s_paths == 0);
    s_runtime.m_flags = 4;
    LAUNCH_CHECK(NetGatewayLaunchSubject::ensure(pid) == NI_OK && pid == 7 && s_starts == 0);
    std::shared_ptr<NetGatewayLaunchPermit> permit;
    LAUNCH_CHECK(NetGatewayLaunchSubject::acquire(permit) == NI_OK && permit && permit->ready(pid) == NI_OK && pid == 7);
    LAUNCH_CHECK(NetGatewayLaunchSubject::control(NET_SENDER_GATEWAY_DETACH) == NI_OK && permit->ready(pid) == NI_CANCELLED);
    permit.reset();
    s_runtime.m_guardPid = 0; s_runtime.m_managerPid = 0; s_runtime.m_flags = 0; s_runtime.m_phase = 0;
    const uint32_t binds = s_binds;
    LAUNCH_CHECK(NetGatewayLaunchSubject::ensure(pid) == NI_NOT_FOUND && pid == 0 && s_starts == 0 && s_binds == binds);
    s_sibling = true; s_flat = true;
    LAUNCH_CHECK(NetGatewayLaunchSubject::acquire(permit) == NI_OK && permit && s_starts == 1 && s_closes == 0);
    LAUNCH_CHECK(s_executable.find("/../NetClientManager/NetClientManagerGuard1.2") != std::string::npos &&
        s_arguments.size() == 2 && s_arguments[1] == "--epoch=1:123:1123:3:1:automatic");
#ifdef _WIN32
    LAUNCH_CHECK(s_arguments[0] == "--daemon");
#else
    LAUNCH_CHECK(s_arguments[0] == "--bootstrap");
#endif
    LAUNCH_CHECK(permit->ready(pid) == NI_READY && pid == 0 && NetGatewayLaunchSubject::poll() == NI_READY);
    LAUNCH_CHECK(NetGatewayLaunchSubject::ensure(pid) == NI_OK && pid == 0 && s_starts == 1);
    s_monitorState = 1;
    LAUNCH_CHECK(NetGatewayLaunchSubject::poll() == NI_OK && s_closes == 1 && permit->ready(pid) == NI_READY);
    permit.reset(); s_sibling = false; s_monitorState = 0;
    LAUNCH_CHECK(NetGatewayLaunchSubject::ensure(pid) == NI_OK && s_starts == 2 &&
        s_executable.find("/Product/NetClientManagerGuard1.2") != std::string::npos);
    s_monitorState = 1; s_exitCode = 2;
    LAUNCH_CHECK(NetGatewayLaunchSubject::poll() == NI_INVALID_STATE && s_closes == 2);
    s_exitCode = 0; s_startError = 2;
    s_bound = false;
    LAUNCH_CHECK(NetGatewayLaunchSubject::ensure(pid) == NI_INVALID_STATE && !s_bound && s_starts == 3);
    LAUNCH_CHECK(NetGatewayLaunchSubject::poll() == NI_INVALID_STATE && s_closes == 2);
    s_startError = 0; s_monitorState = 0;
    LAUNCH_CHECK(NetGatewayLaunchSubject::control(NET_SENDER_GATEWAY_REPLACE) == NI_OK && s_starts == 4 &&
        s_arguments.size() == 3 && s_arguments.back() == "--replace");
    s_monitorState = 1;
    LAUNCH_CHECK(NetGatewayLaunchSubject::poll() == NI_OK && s_closes == 3);
    LAUNCH_CHECK(NetGatewayLaunchSubject::control(NET_SENDER_GATEWAY_DESTROY) == NI_OK && s_starts == 4);
    LAUNCH_CHECK(NetGatewayLaunchSubject::control(static_cast<NetSenderGatewayControl>(99)) == NI_INVALID_ARGUMENT);
    s_monitorState = 0;
    LAUNCH_CHECK(NetGatewayLaunchSubject::control(NET_SENDER_GATEWAY_START) == NI_OK && s_starts == 5);
    LAUNCH_CHECK(NetGatewayLaunchSubject::control(NET_SENDER_GATEWAY_DETACH) == NI_OK && !s_bound);
    LAUNCH_CHECK(NetGatewayLaunchSubject::control(NET_SENDER_GATEWAY_START) == NI_OK && s_starts == 6);
    s_monitorState = 1;
    LAUNCH_CHECK(NetGatewayLaunchSubject::poll() == NI_OK && s_closes == 5);
#ifdef _WIN32
    // 文件找不到等其他错误不得重试；宿主拒绝脱离时只尝试一次普通创建。
    LAUNCH_CHECK(s_breakawayAttempts == std::vector<bool>(6, true));
    s_breakawayAttempts.clear();
    s_bound = false; s_breakawayError = ERROR_ACCESS_DENIED; s_startError = ERROR_ACCESS_DENIED;
    LAUNCH_CHECK(NetGatewayLaunchSubject::ensure(pid) == NI_INVALID_STATE && !s_bound);
    LAUNCH_CHECK(NetGatewayLaunchSubject::poll() == NI_INVALID_STATE && s_closes == 5);
    LAUNCH_CHECK(s_breakawayAttempts.size() == 2 && s_breakawayAttempts[0] && !s_breakawayAttempts[1]);
    s_breakawayAttempts.clear();
    s_startError = 0;
    const uint32_t bindsBeforeRetry = s_binds;
    LAUNCH_CHECK(NetGatewayLaunchSubject::ensure(pid) == NI_OK && s_bound && s_binds == bindsBeforeRetry + 1);
    LAUNCH_CHECK(s_breakawayAttempts.size() == 2 && s_breakawayAttempts[0] && !s_breakawayAttempts[1]);
    LAUNCH_CHECK(NetGatewayLaunchSubject::poll() == NI_OK && s_closes == 6);
    s_breakawayAttempts.clear(); s_breakawayError = 0;
#endif
    std::printf("Gateway launch policy assertions=%u PASS\n", assertions);
    return 0;
#undef LAUNCH_CHECK
}

void NetGatewayLaunchTest::run()
{
    if (check() != 0) { throw std::runtime_error("NetGatewayLaunchTest failed"); }
}