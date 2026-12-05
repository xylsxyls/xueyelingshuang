#include "NetServerTestOutput.h"
#include "NetServerFixtureIssue.h"
#include "NetServerListenerResourceTest.h"
#include "../../NetGatewayTest/NetGatewayTest/NetFileIoTest.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "../../NetServerManager/NetServerManager/NetGatewayAuthority.h"
#include "../../NetServerManager/NetServerManager/NetServerEnrollment.h"
#include "NetServerLifetimeHost.h"
#include "NetServerStopTest.h"
#include "NetGatewayNodeTestAccess.h"
#include "../../NetSender/NetSender/src/NetSenderServerLeaseContext.h"
#include "../../NetSenderTest/NetSenderTest/NetSenderTestTemp.h"
#include "FixtureAuthority.h"
#include <csignal>
#include <cstdio>
#include <cstring>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#include <sys/stat.h>
#include <pthread.h>
#endif

bool NetServerLifetimeSystem::m_observedLifecycleWait = false;
std::atomic<uint32_t> NetServerLifetimeSystem::m_lastPreciseWaitMs(UINT32_MAX);
std::atomic<uint32_t> NetServerLifetimeTcp::m_lastEventWaitMs(UINT32_MAX);
int32_t NetServerLifetimeSystem::m_readyThreads = 0;
uint32_t NetServerLifetimeSystem::m_lastReplacementWaitMs = UINT32_MAX;

// 生命周期线程独占本次用例的随机租约后缀。
static std::string g_fixtureLease;
// 本子进程排他创建的控制根，只有全部视图关闭后才删除。
static std::string g_fixtureRole;
// 累计真实租约释放结果，清理错误不能被后续成功掩盖。
static bool g_leaseClean = true;
// 只在实际释放非空隔离租约后记录，空状态的重复清理不计入证明。
static bool g_releasedLease = false;
// 只有实际发布一次 READY 后才打印对应的第一条撤销观测值。
static bool g_observing = false;
// 用例独占的子进程只在首次撤销已发布租约时模拟一次失败。
static bool g_failRevoke = false;
// 查询故障只作用于测试视图；真实隔离租约须能正常撤销并释放。
static bool g_failStopQuery = false;
// 在启动任务前选定故障，等待入口及清理入口在网络执行者上运行。
static bool g_failBeforeReady = false;
static std::atomic<bool> g_waitFailed(false), g_cleanupHeld(false), g_releaseCleanup(false), g_holdTimedOut(false);
// 用例在启动工作者前选定；监督线程在租约就绪时通知工作者给自身发送 SIGTERM。
static bool g_workerSignal = false;
static std::atomic<bool> g_signalPending(false);
// 工作者只在信号处理函数正常返回后记录成功。
static std::atomic<bool> g_workerSignaled(false);
// 生命周期线程在首次发布机会前后查询真实租约，等待工作者持有关闭操作。
static uint32_t g_heldQueries = 0;
static bool g_sawReadyLease = false;
// 单调时钟不受系统日期修改影响。
static uint64_t g_readyAt = 0;
// 三种断管阶段仅在独立输出测试子进程设置：1就绪、2停止、3双流失败。
static int g_outputStage = 0;
// STOPPED场景只在实际就绪后替换输出。
static bool g_outputClosed = false;
#ifndef _WIN32
// 宿主自定义处理器仅在交付SIGPIPE的本线程记录，不终止测试。
static volatile sig_atomic_t g_outputSignals = 0;

/** 记录宿主收到的断管信号，生产生命周期不得触发它
@param [in] signal 实际信号编号
*/
static void FixturePipeSignal(int signal)
{
    if (signal == SIGPIPE)
    {
        ++g_outputSignals;
    }
}
#endif


void NetServerFixtureFileBackend::stop()
{
    if (!m_stopped)
    {
        NetServerLifetimeSystem::m_lastPreciseWaitMs.store(UINT32_MAX);
        NetFileIoTestBackend::stop();
    }
}

bool NetServerFixtureFileBackend::done() const
{
    return m_stopped && NetServerLifetimeSystem::m_lastPreciseWaitMs.load() != UINT32_MAX;
}

void NetServerLifetimeSystem::Sleep(long long milliseconds)
{
    if (g_outputStage == 2 && g_readyAt != 0 && !g_outputClosed)
    {
        g_outputClosed = RedirectServerTestOutput(stdout, true);
    }
    if (milliseconds == 17)
    {
        m_observedLifecycleWait = true;
    }
    CSystem::Sleep(milliseconds);
}

void NetServerLifetimeSystem::sleepPrecise(uint32_t milliseconds)
{
    m_lastPreciseWaitMs.store(milliseconds);
    CSystem::sleepPrecise(milliseconds);
}

template struct NetNodeTestMember<NetServerHandshakeField<NetSenderServerLease, void*>, &NetSenderServerLease::m_context>;
template struct NetNodeTestMember<NetServerHandshakeField<NetSenderGatewaySnapshot, std::vector<uint64_t>>, &NetSenderGatewaySnapshot::m_state>;

std::string NetServerLifetimeSystem::sharedApplicationDataDirectory()
{
    return g_fixtureRole;
}

int32_t NetServerLifetimeLease::acquire(bool replace, uint32_t timeoutMs)
{
    bool existing = false;
    return acquire(replace, timeoutMs, existing);
}

int32_t NetServerLifetimeLease::acquire(bool replace, uint32_t timeoutMs, bool& existing)
{
    if (replace)
    {
        NetServerLifetimeSystem::m_lastReplacementWaitMs = timeoutMs;
    }
    return NetSenderServerLease::acquire(replace, timeoutMs, existing);
}

bool NetServerLifetimeLease::release()
{
    const NetSenderServerLeaseContext* context = static_cast<NetSenderServerLeaseContext*>(
        this->*netNodeTestMember(NetServerHandshakeField<NetSenderServerLease, void*>()));
    const bool owned = context != nullptr && context->m_claim != 0;
    const bool released = NetSenderServerLease::release();
    g_leaseClean = released && g_leaseClean;
    if (owned && released)
    {
        g_releasedLease = true;
    }
    return released;
}

bool NetServerLifetimeLease::setReady(bool ready)
{
    const auto now = NetInterface::monotonicMilliseconds();
    if (!ready && g_observing && g_failRevoke)
    {
        g_failRevoke = false;
        std::fputs("FIXTURE_REVOKE_FAILED\n", stderr);
        return false;
    }
    if (!NetSenderServerLease::setReady(ready))
    {
        return false;
    }
    if (ready)
    {
        NetServerLifetimeSystem::m_readyThreads = CTaskThreadManager::instance().count();
        g_readyAt = now;
        if (g_workerSignal)
        {
            g_signalPending.store(true);
        }
        g_observing = true;
    }
    else if (g_observing)
    {
        const uint64_t duration = now - g_readyAt;
        if (!g_outputStage)
        {
            std::printf("FIXTURE_READY_MS=%u\n", static_cast<unsigned>(duration));
        }
        g_observing = false;
    }
    return true;
}

/** 独立打开正式只读视图，观察本测试 PID 是否仍被发布为就绪
@return 正式查询找到当前 PID 时true，缺失或查询失败时false
*/
static bool FixtureLeaseReady()
{
    int32_t pid = 0;
    return NetSenderServerLease::findReady(static_cast<int32_t>(CSystem::currentProcessPid()), pid) == NI_OK &&
        pid == static_cast<int32_t>(CSystem::currentProcessPid());
}

bool NetServerLifetimeLease::stopRequested(bool& requested)
{
    if (g_cleanupHeld.load() && !g_releaseCleanup.load() && ++g_heldQueries == 2)
    {
        g_sawReadyLease = FixtureLeaseReady();
        g_releaseCleanup.store(true);
    }
    if (g_failStopQuery && g_observing)
    {
        NetSenderServerLeaseContext* context = static_cast<NetSenderServerLeaseContext*>(
            this->*netNodeTestMember(NetServerHandshakeField<NetSenderServerLease, void*>()));
        if (context == nullptr)
        {
            return false;
        }
        std::vector<uint64_t>& state = context->m_snapshot.*
            netNodeTestMember(NetServerHandshakeField<NetSenderGatewaySnapshot, std::vector<uint64_t>>());
        std::vector<uint64_t> saved;
        saved.swap(state);
        const bool queried = NetSenderServerLease::stopRequested(requested);
        saved.swap(state);
        return queried;
    }
    return NetSenderServerLease::stopRequested(requested);
}

int32_t NetServerLifetimeLease::stopState()
{
    bool requested = false;
    return NetSenderServerLease::stopRequested(requested) ? (requested ? 1 : 0) : -1;
}

int32_t NetServerLifetimeTcp::hostLoopWait(void* instance, uint64_t observed, uint32_t timeoutMs)
{
    m_lastEventWaitMs.store(timeoutMs);
    if (g_workerSignal && g_signalPending.exchange(false))
    {
        g_workerSignaled.store(std::raise(SIGTERM) == 0);
    }
    if (g_failBeforeReady && !g_waitFailed.exchange(true))
    {
        return -1;
    }
    return LibuvTcp::hostLoopWait(instance, observed, timeoutMs);
}

int32_t NetServerLifetimeTcp::hostShutdown(void* instance)
{
    if (g_waitFailed.load() && !g_cleanupHeld.exchange(true))
    {
        const uint64_t until = NetInterface::monotonicMilliseconds() + 5000;
        while (!g_releaseCleanup.load() && NetInterface::monotonicMilliseconds() < until)
        {
            CSystem::Sleep(1);
        }
        g_holdTimedOut.store(!g_releaseCleanup.load() || NetInterface::monotonicMilliseconds() >= until);
    }
    return LibuvTcp::hostShutdown(instance);
}

// 测试仅借用正式管理器的参数和生命周期实现；签发与测试槽均由本宿主提供。
#define CSystem NetServerLifetimeSystem
#include "../../NetSender/NetSender/src/NetSenderServerLease.cpp"
#define LibuvTcp NetServerLifetimeTcp
#define main LifetimeApplicationMain
#include "../../NetServerManager/NetServerManager/NetServerManager.cpp"
#undef main
#undef LibuvTcp
#include "../../NetServerManager/NetServerManager/NetGatewayTask.cpp"
#undef CSystem

NetServerFixtureSocketObserver::NetServerFixtureSocketObserver() :
m_connected(0)
{

}

void NetServerFixtureSocketObserver::onConnected(uint64_t peer)
{
    if (peer != 0)
    {
        ++m_connected;
    }
}

void NetServerFixtureSocketObserver::onData(uint64_t, const uint8_t*, uint32_t)
{

}

void NetServerFixtureSocketObserver::onWritable(uint64_t)
{

}

void NetServerFixtureSocketObserver::onClosed(uint64_t, int32_t, int32_t)
{

}

/** 创建一对回环字节宿主，检查两端都使用独立 NetWork 调度预算
@return 两端均已连接且读取的预算符合独立宿主配置时返回 true
*/
static bool FixtureIndependentSockets()
{
    NetServerFixtureSocketObserver observer;
    NetHostSocket listener, client;
    uint64_t peer = 0;
    if (listener.listen("127.0.0.1", 0, &observer, 2) != NI_OK || !listener.localPort() ||
        client.connect("127.0.0.1", listener.localPort(), &observer, peer) != NI_OK || !peer)
    {
        return false;
    }
    if (NetServerListenerResourceTest::bridgeBudget(listener) != 73 ||
        NetServerListenerResourceTest::bridgeBudget(client) != 73) { return false; }
    const auto until = NetInterface::monotonicMilliseconds() + 2000;
    while (observer.m_connected < 2 && NetInterface::monotonicMilliseconds() < until)
    {
        listener.poll();
        client.poll();
        CSystem::Sleep(1);
    }
    return observer.m_connected == 2 && NetInterface::monotonicMilliseconds() < until;
}

int32_t NetGatewayAuthority::issueLocalIdentity(const std::string& name, const std::string& request,
    NetInterfaceEntropyFunction entropy, void* context, std::string& certificate)
{
    if (name.size() != 37 || name.compare(0, 5, "node.") != 0 ||
        name.find_first_not_of("0123456789abcdef", 5) != std::string::npos)
    {
        return NI_INVALID_ARGUMENT;
    }
    return NetServerFixtureIssue::issue(name, request, entropy, context, certificate) ? NI_OK : NI_INVALID_STATE;
}

int32_t NetServerEnrollment::verify(const uint8_t*, uint32_t, const uint8_t*, uint32_t)
{
    return NI_NOT_SUPPORTED;
}

#ifndef _WIN32
/** 作为宿主的原有信号处理器，用于核对管理器收尾后恢复的函数地址
@param [in] signalNumber 系统交付的信号编号，本回调忽略
@param [in] info 系统传入的信号信息，本回调忽略
@param [in] context 系统传入的执行上下文，本回调忽略
*/
static void FixtureStopSignal(int signalNumber, siginfo_t* info, void* context)
{
    (void)signalNumber;
    (void)info;
    (void)context;
}

/** 在独立子进程中安装或核对两个不同的宿主信号动作
@param [in] install 为 true 时设置宿主初态，为 false 时检查管理器收尾后的状态
@return 两个处理器、标志和屏蔽集均符合预期时返回 true
*/
static bool FixtureStopSignals(bool install)
{
    for (int number : { SIGINT, SIGTERM })
    {
        const int masked = number == SIGINT ? SIGUSR1 : SIGUSR2;
        const int unmasked = number == SIGINT ? SIGUSR2 : SIGUSR1;
        const int flags = number == SIGINT ? SA_SIGINFO : SA_SIGINFO | SA_RESTART;
        struct sigaction action = {};
        if (install)
        {
            action.sa_sigaction = FixtureStopSignal;
            action.sa_flags = flags;
            if (sigemptyset(&action.sa_mask) != 0 || sigaddset(&action.sa_mask, masked) != 0 ||
                sigaction(number, &action, nullptr) != 0)
            {
                return false;
            }
        }
        else if (sigaction(number, nullptr, &action) != 0 || (action.sa_flags & (SA_SIGINFO | SA_RESTART)) != flags ||
            action.sa_sigaction != FixtureStopSignal || sigismember(&action.sa_mask, masked) != 1 ||
            sigismember(&action.sa_mask, unmasked) != 0)
        {
            return false;
        }
    }
    return true;
}
#endif

/** 只接受来自本轮用例的租约，在探针和运行时核对链接的测试根
@param [in] argc,argv 原生测试子进程参数，Windows 由 CSystem 读取宽命令行
@return 成功为 0，运行错误为 1，参数错误为 2
*/
/** 执行隔离生命周期子进程的正式用例
@param [in] argc,argv 本进程命令行，借用到返回
@return 用例退出码，清理由外层入口统一检查
*/
static int RunLifetimeFixture(int argc, char** argv)
try
{
    if (argc == 4 && std::strcmp(argv[1], "--server-stop-child") == 0)
    {
        return NetServerStopTest::child(std::strcmp(argv[2], "node") == 0, std::strcmp(argv[3], "unwind") == 0);
    }

    uint32_t rootSize = 0;
    const uint8_t* root = NetInterface::trustAuthority(&rootSize);
    if (root == nullptr || rootSize != sizeof(g_fixtureCA) || std::memcmp(root, g_fixtureCA, rootSize) != 0)
    {
        std::fputs("Isolated test CA does not match the host SDK\n", stderr);
        return 1;
    }
    std::vector<std::string> arguments;
    if (!CSystem::commandArguments(argc, argv, arguments))
    {
        return 2;
    }
    if (arguments.size() == 1 && arguments[0] == "--fixture-probe")
    {
        std::puts("NET_SERVER_LIFETIME_FIXTURE_V1");
        return 0;
    }
    const std::string prefix("--fixture-lease=");
    if (arguments.empty() || arguments.front().compare(0, prefix.size(), prefix) != 0)
    {
        return 2;
    }
    g_fixtureLease = arguments.front().substr(prefix.size());
    if (g_fixtureLease.empty() || g_fixtureLease.size() > 40 ||
        g_fixtureLease.find_first_not_of("0123456789abcdefABCDEF-") != std::string::npos)
    {
        return 2;
    }
    // 控制文件发布时还要追加 UUID，使用系统临时目录，避免深层构建目录占用路径长度。
    const std::string temporary = SenderTestTempDirectory();
    if (temporary.empty())
    {
        return 2;
    }
    const std::string control = CSystem::joinPath(temporary,
        "NetServerLease-" + g_fixtureLease + "-" + std::to_string(CSystem::currentProcessPid()));
#ifdef _WIN32
    const bool created = CreateDirectoryW(CStringManager::Utf8ToUnicode(control).c_str(), nullptr) != FALSE;
#else
    const bool created = mkdir(control.c_str(), 0700) == 0;
#endif
    if (!created)
    {
        return 2;
    }
    g_fixtureRole = control;
    arguments.erase(arguments.begin());
    if (arguments.size() == 1 && arguments[0] == "--fixture-pool-preflight")
    {
        if (!NetServerListenerResourceTest::poolReplacement() || !g_leaseClean)
        {
            return 1;
        }
        std::puts("FIXTURE_POOL_PREFLIGHT_VERIFIED");
        return 0;
    }
    const bool identityCleanup = !arguments.empty() && arguments.front() == "--fixture-identity-cleanup";
    const bool resourcePreflight = !arguments.empty() && arguments.front() == "--fixture-resource-preflight";
    const bool customFiles = !arguments.empty() && arguments.front() == "--fixture-custom-files";
    const bool earlySignal = !arguments.empty() && arguments.front() == "--fixture-fault=early-signal";
    const bool earlyMarker = !arguments.empty() && arguments.front() == "--fixture-fault=early-marker";
    const bool earlyStop = earlySignal || earlyMarker;
    g_workerSignal = !arguments.empty() && arguments.front() == "--fixture-fault=worker-signal";
    const bool hostIsolation = !arguments.empty() && arguments.front() == "--fixture-fault=host-isolation";
    const std::string outputFault = arguments.empty() ? std::string() : arguments.front();
    const size_t separator = outputFault.find("-reader-");
    const std::string stage = outputFault.substr(0, separator);
    const std::string mode = separator == std::string::npos ? std::string() : outputFault.substr(separator + 8);
    const int outputMode = mode == "default-pending" ? 3 : (mode == "pending" ? 2 : (mode == "blocked" ? 1 : 0));
    const bool customOutput = (outputMode || mode == "custom") &&
        (stage == "--fixture-fault=closed" || stage == "--fixture-fault=stopped" || stage == "--fixture-fault=errors");
    g_outputStage = !customOutput ? 0 : (stage == "--fixture-fault=stopped" ? 2 : (stage == "--fixture-fault=errors" ? 3 : 1));
    const bool brokenPipe = customOutput || outputFault == "--fixture-fault=closed-reader";
    const bool failOutput = brokenPipe || (!arguments.empty() && arguments.front() == "--fixture-fault=ready-output");
    const bool failLegacy = !arguments.empty() && arguments.front() == "--fixture-fault=worker-before-ready-v2";
    g_failBeforeReady = failLegacy || (!arguments.empty() && arguments.front() == "--fixture-fault=worker-before-ready-v3");
    g_failRevoke = !arguments.empty() && arguments.front() == "--fixture-fault=revoke";
    g_failStopQuery = !arguments.empty() && arguments.front() == "--fixture-fault=stop-query";
    const bool expectRunFailure = failOutput || g_failRevoke || g_failStopQuery || g_failBeforeReady;
    if (expectRunFailure || earlyStop || g_workerSignal || hostIsolation || resourcePreflight || customFiles || identityCleanup)
    {
        arguments.erase(arguments.begin());
    }
    // 宿主专用于本用例的回环模式，要求指定目录和时长，避免误用部署目录。
    const std::string directoryOption("--identity-directory=");
    if (arguments.size() != 6 || arguments[0] != "--protocol=3" || arguments[1] != "--listen=127.0.0.1" ||
        arguments[2] != "--advertise=127.0.0.1" || arguments[3] != "--port=0" ||
        arguments[4].compare(0, directoryOption.size(), directoryOption) != 0 || arguments[4].size() == directoryOption.size() ||
        (arguments[5] != "--run-for-ms=700" && arguments[5] != "--run-for-ms=1"))
    {
        return 2;
    }
#ifdef _WIN32
    const unsigned pid = static_cast<unsigned>(GetCurrentProcessId());
#else
    const unsigned pid = static_cast<unsigned>(getpid());
#endif
    if (g_workerSignal)
    {
        // 本模式只允许信号停止；父进程仍用统一的子进程超时回收失败用例。
        arguments[5] = "--run-for-ms=0";
    }
    if (identityCleanup)
    {
        if (!NetServerLifetimeSystem::verifyIdentityCleanup(arguments, arguments[4].substr(directoryOption.size())) || !g_leaseClean)
        {
            return 1;
        }
        std::puts("FIXTURE_IDENTITY_CLEANUP_VERIFIED");
        return 0;
    }
    if (resourcePreflight)
    {
        if (!NetServerListenerResourceTest::replacement(arguments[4].substr(directoryOption.size())) || !g_leaseClean)
        {
            return 1;
        }
        std::puts("FIXTURE_RESOURCE_PREFLIGHT_VERIFIED");
        return 0;
    }
    std::printf("FIXTURE_PID=%u\n", pid);
    if (customFiles)
    {
        // 该文件后端没有独立线程，缓存收尾须按所配间隔再次轮询。
        const auto factory = []() -> NetFileIoBackend*
        {
            return new NetServerFixtureFileBackend;
        };
        if (NetFileIo::configureBackend(factory) != NI_OK)
        {
            return 1;
        }
        NetServerResourceConfig config;
        config.m_shutdownPollMs = 7;
        config.m_idlePollMs = 13;
        config.m_executionWaitMs = 11;
        config.m_process.m_configureManager = true;
        config.m_process.m_manager.m_threadMap.nodes.setCapacity(3, 3);
        config.m_process.m_manager.m_threadMap.values.setCapacity(3, 3);
        const auto unused = std::make_shared<CTaskThreadConfig>();
        unused->m_maximumTasks = 0;
        config.m_filePools.m_thread = unused;
        config.m_filePools.m_hashChunkBytes = 0;
        NetServerManager& manager = NetServerManager::instance();
        const bool ran = manager.configure(config) == NI_OK && manager.init(arguments) == 0 && manager.run() == 0;
        if (!manager.uninit() || !ran || !g_leaseClean || NetWork::nativeFileIoConfigured() ||
            NetServerLifetimeSystem::m_readyThreads != 3 || NetFileIoTestBackend::m_destroyed != 1 ||
            NetServerLifetimeSystem::m_lastPreciseWaitMs.load() != config.m_shutdownPollMs ||
            !NetServerListenerResourceTest::waits(config))
        {
            return 1;
        }
        std::puts("FIXTURE_CUSTOM_FILE_THREADS_VERIFIED");
        return 0;
    }
    if (failOutput && g_outputStage != 2)
    {
        // 分别模拟标准输出不允许写入，以及真实写管道失去读端。
        if (!RedirectServerTestOutput(stdout, brokenPipe))
        {
            return 2;
        }
        g_outputClosed = customOutput;
    }
    NetServerManager& manager = NetServerManager::instance();
    std::atomic<bool> listening(false), dialing(false);
    const std::string marker = NetGatewayIdentity::dataPath(arguments[4].substr(directoryOption.size()), "stop");
    const bool checkHandshake = !failOutput && !g_failRevoke && arguments.back() == "--run-for-ms=700";
    const bool checkHosts = earlyStop || hostIsolation || checkHandshake;
    std::atomic<bool> nestedPassed(false);
    std::weak_ptr<std::atomic<bool>> savedCallbackState;
    if (checkHosts)
    {
        NetServerResourceConfig config;
        config.m_lifecyclePollMs = 17;
        config.m_hostPools.m_inputBudget = 19;
        if (hostIsolation)
        {
            NetWorkHostPools independent;
            independent.m_inputBudget = 73;
            if (NetWork::configureHostPools(independent) != NI_OK)
            {
                return 1;
            }
            config.m_listenHostPools.m_enabled = true;
            config.m_listenHostPools.m_pools.m_inputBudget = 23;
            config.m_dialHostPools.m_enabled = true;
            config.m_dialHostPools.m_pools.m_inputBudget = 37;
        }
        const auto entered = std::make_shared<std::atomic<bool>>(false);
        savedCallbackState = entered;
        config.m_configureListenHost = [&, entered](void* host) -> int32_t
        {
            if (NetServerListenerResourceTest::bridgeBudget(host) != (hostIsolation ? 23U : 19U))
            {
                return NI_INVALID_STATE;
            }
            if (hostIsolation)
            {
                if (entered->exchange(true))
                {
                    return NI_INVALID_STATE;
                }
                nestedPassed.store(FixtureIndependentSockets());
                if (!nestedPassed.load())
                {
                    return NI_INVALID_STATE;
                }
            }
            const int32_t status = LibuvTcp::hostConfigureReadBuffer(host, 16384);
            listening = status == NI_OK;
            return status;
        };
        config.m_configureDialHost = [&dialing, hostIsolation](void* host) -> int32_t
        {
            if (NetServerListenerResourceTest::bridgeBudget(host) != (hostIsolation ? 37U : 19U))
            {
                return NI_INVALID_STATE;
            }
            const int32_t status = LibuvTcp::hostConfigureReadBuffer(host, 32768);
            dialing = status == NI_OK;
            // 测试只需验证拨号宿主，在建立套接字之前返回。
            return status == NI_OK ? NI_CANCELLED : status;
        };
        if (manager.configure(config) != NI_OK)
        {
            return 1;
        }
        if (hostIsolation)
        {
            // 拒绝新模板后，由实际监听与拨号桥验证此前的回调和两个方向的预算。
            NetServerResourceConfig invalid;
            invalid.m_receive.m_blocks = 0;
            if (manager.configure(invalid) != NI_INVALID_ARGUMENT)
            {
                return 1;
            }
        }
        arguments.push_back("--seeds=127.0.0.1:1");
    }
    int savedError = -1;
    if (g_outputStage == 3)
    {
#ifdef _WIN32
        savedError = _dup(_fileno(stderr));
#else
        savedError = dup(fileno(stderr));
#endif
        if (savedError < 0 || !RedirectServerTestOutput(stderr, true))
        {
            return 2;
        }
    }
#ifndef _WIN32
    sigset_t outputPipes, previousMask, pending;
    struct sigaction original = {};
    if (customOutput)
    {
        struct sigaction custom = {};
        custom.sa_handler = outputMode == 3 ? SIG_DFL : FixturePipeSignal;
        if (sigemptyset(&custom.sa_mask) != 0 || sigemptyset(&outputPipes) != 0 ||
            sigaddset(&outputPipes, SIGPIPE) != 0 || sigaction(SIGPIPE, &custom, &original) != 0 ||
            pthread_sigmask(outputMode ? SIG_BLOCK : SIG_UNBLOCK, &outputPipes, &previousMask) != 0 ||
            sigpending(&pending) != 0 || sigismember(&pending, SIGPIPE) != 0 ||
            (outputMode >= 2 && pthread_kill(pthread_self(), SIGPIPE) != 0))
        {
            return 2;
        }
    }
    if (checkHosts && !FixtureStopSignals(true))
    {
        std::fputs("Cannot install the fixture stop signal actions\n", stderr);
        return 2;
    }
    if (brokenPipe && !customOutput)
    {
        struct sigaction normal = {};
        normal.sa_handler = SIG_DFL;
        if (sigemptyset(&normal.sa_mask) != 0 || sigaction(SIGPIPE, &normal, &original) != 0)
        {
            return 2;
        }
    }
#endif
    if (earlyMarker)
    {
        arguments.push_back("--stop-file=" + marker);
    }
    if (failLegacy)
    {
        arguments[0] = "--protocol=2";
        arguments.erase(arguments.begin() + 2);
    }
    int result = manager.init(arguments);
    if (g_failBeforeReady && result == 0)
    {
        const uint64_t until = NetInterface::monotonicMilliseconds() + 5000;
        while (!g_cleanupHeld.load() && NetInterface::monotonicMilliseconds() < until)
        {
            CSystem::Sleep(1);
        }
        if (!g_cleanupHeld.load() || NetInterface::monotonicMilliseconds() >= until)
        {
            result = 1;
        }
    }
    if (result == 0 && hostIsolation)
    {
        const auto until = NetInterface::monotonicMilliseconds() + 5000;
        while (!dialing.load() && NetInterface::monotonicMilliseconds() < until)
        {
            CSystem::Sleep(1);
        }
        if (!dialing.load() || NetInterface::monotonicMilliseconds() >= until ||
            !nestedPassed.load() || !FixtureIndependentSockets())
        {
            result = 1;
        }
    }
#ifndef _WIN32
    if (checkHosts && result == 0)
    {
        for (int number : { SIGINT, SIGTERM })
        {
            struct sigaction active = {};
            if (sigaction(number, nullptr, &active) != 0 || (active.sa_flags & SA_SIGINFO) != 0 ||
                active.sa_handler != GatewaySignal)
            {
                std::fputs("Manager did not install the stop signal handler\n", stderr);
                result = 1;
                break;
            }
        }
    }
#endif
    if (result == 0 && earlyStop)
    {
        // 主动连接回调发生在网络任务发布非零端口之后，保证两种停止来源确实与就绪竞争。
        const auto until = NetInterface::monotonicMilliseconds() + 5000;
        while (!dialing.load() && NetInterface::monotonicMilliseconds() < until)
        {
            CSystem::Sleep(1);
        }
        if (!dialing.load() || NetInterface::monotonicMilliseconds() >= until)
        {
            result = 1;
        }
        else if (earlyMarker)
        {
            FILE* file = CSystem::openPrivateBinaryOutputFile(CStringManager::Utf8ToUnicode(marker));
            result = file && CSystem::closeBinaryOutputFile(file) ? 0 : 1;
        }
        else
        {
            result = std::raise(SIGTERM) == 0 ? 0 : 1;
        }
        if (result == 0)
        {
            std::puts("FIXTURE_STOP_BEFORE_RUN");
        }
    }
    if (result == 0)
    {
        result = manager.run();
    }
    const bool released = manager.uninit();
    if (savedError >= 0)
    {
#ifdef _WIN32
        const bool restored = _dup2(savedError, _fileno(stderr)) == 0;
        const bool closed = _close(savedError) == 0;
#else
        const bool restored = dup2(savedError, fileno(stderr)) == fileno(stderr);
        const bool closed = close(savedError) == 0;
#endif
        std::clearerr(stderr);
        if (!restored || !closed)
        {
            return 2;
        }
    }
    if (customOutput && (!g_outputClosed || g_readyAt == 0))
    {
        return 2;
    }
#ifndef _WIN32
    if (customOutput)
    {
        sigset_t current;
        struct sigaction active = {};
        const bool kept = pthread_sigmask(SIG_SETMASK, nullptr, &current) == 0 &&
            sigismember(&current, SIGPIPE) == (outputMode ? 1 : 0) &&
            sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE) == (outputMode >= 2 ? 1 : 0) &&
            sigaction(SIGPIPE, nullptr, &active) == 0 && active.sa_handler == (outputMode == 3 ? SIG_DFL : FixturePipeSignal) && g_outputSignals == 0;
        bool drained = sigpending(&pending) == 0;
        if (drained && sigismember(&pending, SIGPIPE) == 1)
        {
            int signal = 0;
            drained = sigwait(&outputPipes, &signal) == 0 && signal == SIGPIPE;
        }
        const bool actionRestored = sigaction(SIGPIPE, &original, nullptr) == 0;
        const bool maskRestored = pthread_sigmask(SIG_SETMASK, &previousMask, nullptr) == 0;
        if (!kept || !drained || !actionRestored || !maskRestored)
        {
            return 2;
        }
    }
#endif
    if (g_failBeforeReady)
    {
        if (!released || !g_leaseClean || result != 1 || g_holdTimedOut.load() || g_heldQueries != 2 ||
            g_sawReadyLease || NetServerLifetimeSystem::m_readyThreads != 0) { return 2; }
        std::puts("FIXTURE_FAILED_WORKER_UNPUBLISHED");
    }
    if (g_workerSignal)
    {
        if (!g_workerSignaled.load() || !released || !g_releasedLease || result != 0 ||
            NetServerLifetimeSystem::m_readyThreads == 0 || CTaskThreadManager::instance().count() != 0)
        {
            return 1;
        }
        std::puts("FIXTURE_WORKER_SIGNALED");
    }
    if (checkHandshake && released && result == 0)
    {
        if (!NetServerLifetimeSystem::m_observedLifecycleWait)
        {
            std::fputs("Lifecycle wait was not observed\n", stderr);
            return 1;
        }
        if (!NetServerListenerResourceTest::run(arguments[4].substr(directoryOption.size())))
        {
            return 1;
        }
        std::puts("FIXTURE_LISTENER_HANDSHAKES_VERIFIED");
    }
    if (hostIsolation)
    {
        if (!released || result != 0 || savedCallbackState.expired() || !FixtureIndependentSockets() ||
            manager.configure(NetServerResourceConfig()) != NI_OK || !savedCallbackState.expired()) { return 1; }
        std::puts("FIXTURE_HOSTS_ISOLATED");
    }
#ifndef _WIN32
    if (checkHosts && !FixtureStopSignals(false))
    {
        std::fputs("Host SIGINT or SIGTERM action changed after shutdown\n", stderr);
        return 1;
    }
    if (brokenPipe && !customOutput)
    {
        struct sigaction after = {};
        if (sigaction(SIGPIPE, &original, &after) != 0 || after.sa_handler != SIG_DFL)
        {
            return 2;
        }
    }
#endif
    if (checkHosts && (!listening || !dialing))
    {
        std::fputs("Missing configured listener or dial host\n", stderr);
        return 1;
    }
    if (expectRunFailure)
    {
        if (result != 1 || !released || !g_releasedLease || !g_leaseClean || g_observing ||
            (!g_failBeforeReady && NetServerLifetimeSystem::m_readyThreads == 0) ||
            CTaskThreadManager::instance().count() != 0 ||
            FixtureLeaseReady())
        {
            return 2;
        }
        // 故障可能已关闭标准输出。宿主仅在核实管理器失败并完成回收后报告成功。
        return std::fputs("FIXTURE_FAILURE_CLEANUP_VERIFIED\n", stderr) >= 0 && std::fflush(stderr) == 0 ? 0 : 2;
    }
    return released && g_leaseClean ? result : 1;
}
catch (...)
{
    return 1;
}

/** 关闭所有正式视图后清理本子进程排他创建的文件和空目录
@return 所有本轮资源均已回收时true，未知内容或仍被占用时报错
*/
static bool CleanupLifetimeLease()
{
    if (g_fixtureRole.empty())
    {
        return true;
    }
    bool cleaned = true;
    for (const std::string& file : CSystem::findFilePath(g_fixtureRole, 3))
    {
        cleaned = CSystem::deleteFile(CStringManager::Utf8ToUnicode(file)) && cleaned;
    }
    std::string boot;
    if (!CSystem::systemBootIdentity(boot))
    {
        return false;
    }
    const std::string vendor = CSystem::joinPath(g_fixtureRole, "xueyelingshuang");
    const std::string role = CSystem::joinPath(vendor, "NetServerManager");
    for (const std::string& directory : {CSystem::joinPath(role, boot), role, vendor, g_fixtureRole})
    {
        const int32_t exists = CSystem::pathEntryStateUtf8(directory);
        if (exists == 0)
        {
            continue;
        }
#ifdef _WIN32
        cleaned = exists == 1 && RemoveDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str()) && cleaned;
#else
        cleaned = exists == 1 && rmdir(directory.c_str()) == 0 && cleaned;
#endif
    }
    return cleaned;
}

/** 执行正式生命周期用例并把回收失败计入退出码
@param [in] argc,argv 本进程命令行
@return 用例和资源回收全部成功时零，否则非零
*/
int main(int argc, char** argv)
{
    const int result = RunLifetimeFixture(argc, argv);
    const bool stopped = NetServerManager::instance().uninit();
    const bool cleaned = stopped && CleanupLifetimeLease();
    return cleaned ? result : 1;
}