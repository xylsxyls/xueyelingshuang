#include "NetClientTestHost.h"
#include "NetClientTaskShutdownTest.h"
#include "NetClientSupervisorTest.h"
#include "NetClientWatchdogClockTest.h"
#include "NetClientSessionDrainCertificates.inl"
#include "../../NetClientManager/NetClientManager/NetClientManager.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <csignal>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#include <pthread.h>
#endif

// 只由实际Guard子进程分派一次；供系统参数边界转交原始完整许可，不伪造结果。
static std::vector<std::string> g_clientBridgeArguments;
// 仅用例14的主线程记录实际STARTED/STOPPED及中间请求的睡眠。
static bool g_clientTimedFixture = false;
static uint64_t g_clientReadyAt = 0;
static uint64_t g_clientStoppedAt = 0;
static long long g_clientLongestReadySleep = 0;

// 输出失败用例只在独立子进程启用；2表示在真实STARTED输出之后关闭读端。
static int g_clientOutputStage = -1;
// 实际STARTED已发布后才允许安排STOPPED输出失败。
static bool g_clientOutputReady = false;
// 保存stdout原描述符，恢复后才能输出测试结果。
static int g_clientOutputSaved = -1;
// 标记停止输出场景确实完成了管道替换。
static bool g_clientOutputClosed = false;

/** 用没有读端的真实管道替换当前输出流，保存原描述符供收尾恢复
@param [in,out] stream 当前子进程的stdout或stderr，已设置无缓冲
@param [out] saved 成功后保存原描述符；失败时保持-1
@return 管道替换及两端关闭都成功时true
*/
static bool ClientTestBreakOutput(FILE* stream, int& saved)
{
    int channels[2] = {-1, -1};
#ifdef _WIN32
    const int target = _fileno(stream);
    const int original = _dup(target);
    if (original < 0)
    {
        return false;
    }
    if (_pipe(channels, 4096, _O_BINARY) != 0)
    {
        _close(original); return false;
    }
    const bool copied = _dup2(channels[1], target) == 0;
    const bool readClosed = _close(channels[0]) == 0;
    const bool writeClosed = _close(channels[1]) == 0;
#else
    const int target = fileno(stream);
    const int original = dup(target);
    if (original < 0)
    {
        return false;
    }
    if (pipe(channels) != 0)
    {
        close(original); return false;
    }
    const bool copied = dup2(channels[1], target) == target;
    const bool readClosed = close(channels[0]) == 0;
    const bool writeClosed = close(channels[1]) == 0;
#endif
    saved = original;
    return copied && readClosed && writeClosed;
}

/** 恢复独立子进程的原输出，清除本次断管写入留下的流错误
@param [in,out] stream 被替换的输出流
@param [in,out] saved 保存的描述符，成功关闭后归零为-1
@return 恢复和关闭均成功时true，未替换时也返回true
*/
static bool ClientTestRestoreOutput(FILE* stream, int& saved)
{
    if (saved < 0)
    {
        return true;
    }
#ifdef _WIN32
    const bool restored = _dup2(saved, _fileno(stream)) == 0;
    const bool closed = _close(saved) == 0;
#else
    const int target = fileno(stream);
    const bool restored = dup2(saved, target) == target;
    const bool closed = close(saved) == 0;
#endif
    saved = -1;
    std::clearerr(stream);
    return restored && closed;
}

#ifndef _WIN32
// 仅由本线程同步交付的SIGPIPE处理器写入，不作为跨线程同步。
static volatile sig_atomic_t g_clientPipeSignals = 0;

/** 记录宿主原有SIGPIPE处理器被调用的次数，不终止进程
@param [in] signal 实际信号编号
*/
static void ClientTestPipeSignal(int signal)
{
    if (signal == SIGPIPE)
    {
        ++g_clientPipeSignals;
    }
}
#endif


std::vector<std::string> ClientTestManagerArguments(const std::vector<std::string>& configuration)
{
    const char* names[] = {"NET_CLIENT_FIXTURE_GUARD", "NET_CLIENT_FIXTURE_BIRTH", "NET_CLIENT_FIXTURE_LAUNCH"};
    const char* prefixes[] = {"--guard-pid=", "--guard-birth=", "--launch="};
    std::vector<std::string> result(configuration);
    for (size_t index = 0; index != 3; ++index)
    {
        const std::string value = CSystem::GetEnvironment(names[index]);
        uint64_t numeric = 0;
        if (!CStringManager::parseUnsigned64(value, numeric) || numeric == 0 ||
            (index == 0 && numeric > UINT32_MAX))
        {
            throw std::runtime_error("Manager fixture has no valid parent authorization");
        }
        result.push_back(std::string(prefixes[index]) + value);
    }
    return result;
}

bool ClientTestSystem::writeTextOutput(const char* text, FILE* stream,
    int (*writer)(const char*, FILE*), int (*flusher)(FILE*))
{
    if (text && std::strncmp(text, "CLIENT_GATEWAY_STARTED pid=", 27) == 0)
    {
        NetSenderGatewaySupervisor observer;
        NetSenderGatewayRuntime runtime = {};
        uint64_t birth = 0;
        const uint32_t self = CSystem::currentProcessPid();
        const bool published = CSystem::processIdentity(self, birth) && observer.open(false) == NI_OK &&
            observer.query(runtime) == NI_OK && runtime.m_phase == 2 &&
            runtime.m_managerPid == self && runtime.m_managerBirth == birth && (runtime.m_flags & 4) != 0;
        if (!published)
        {
            throw std::runtime_error("STARTED output preceded actual publication");
        }
        g_clientOutputReady = true;
        if (g_clientTimedFixture && g_clientReadyAt == 0)
        {
            g_clientReadyAt = NetInterface::monotonicMilliseconds();
        }
    }
    if (text && std::strcmp(text, "CLIENT_GATEWAY_STOPPED\n") == 0 && g_clientTimedFixture)
    {
        g_clientStoppedAt = NetInterface::monotonicMilliseconds();
    }
    return CSystem::writeTextOutput(text, stream, writer, flusher);
}

/** 父测试先授予真实PID和出生身份，再放行宿主执行原场景
@return 隔离目录及实际授权均已建立时true
*/
static bool ClientTestAcceptGrant()
{
    const std::string root = CSystem::GetEnvironment("NET_CLIENT_FIXTURE_ROOT");
    NetClientSupervisorTestSystem::m_root = CSystem::canonicalPathUtf8(root, false, true);
    if (root.empty() || NetClientSupervisorTestSystem::m_root.empty())
    {
        return false;
    }
    std::vector<uint64_t> gate;
    uint64_t expected = 0, released = 0;
    if (!CSystem::openSharedAtomicFile(CSystem::joinPath(root, "control.bin"), 8, gate, false))
    {
        return false;
    }
    bool ok = CSystem::compareExchangeSharedAtomicFile(gate, 1, expected, 1) == 1;
    const uint64_t begin = CSystem::monotonicMilliseconds();
    while (ok && released == 0 && CSystem::monotonicMilliseconds() - begin < 10000)
    {
        ok = CSystem::readSharedAtomicFile(gate, 2, released);
        if (released == 0)
        {
            CSystem::Sleep(1);
        }
    }
    const bool closed = CSystem::closeSharedAtomicFile(gate);
    return ok && closed && released == 1;
}

bool ClientTestSystem::commandArguments(int32_t argc, char** argv, std::vector<std::string>& options)
{
    if (!g_clientBridgeArguments.empty())
    {
        options = g_clientBridgeArguments;
        return true;
    }
    if (!CSystem::commandArguments(argc, argv, options) || options.empty())
    {
        return false;
    }
    const bool guard = options.front() == "--fixture-guard";
    if (!guard && options.front() != "--fixture-manager")
    {
        return false;
    }
    options.erase(options.begin());
    if (guard)
    {
        return true;
    }
    const bool signal = !options.empty() && options.front() == "--fixture-worker-signal";
    const bool timed = !options.empty() && options.front() == "--fixture-short-run";
    if (signal || timed || (!options.empty() && options.front() == "--fixture-hosts"))
    {
        options.erase(options.begin());
    }
    bool loopback = false, limited = false, cache = false;
    for (const std::string& option : options)
    {
        if (option == "--address=127.0.0.1")
        {
            loopback = true;
        }
        else if (option == "--run-for-ms=700" || option == "--run-for-ms=30000")
        {
            limited = true;
        }
        else if (option.compare(0, 13, "--cache-file=") == 0 && option.size() > 13)
        {
            cache = true;
        }
        else if (option != "--protocol=3" && option.compare(0, 7, "--port=") != 0 &&
            option.compare(0, 12, "--stop-file=") != 0 && option != "--seeds=127.0.0.1:1")
        {
            return false;
        }
    }
    if (!loopback || !limited || !cache)
    {
        return false;
    }
    if (signal || timed)
    {
        for (std::string& option : options)
        {
            if (option.compare(0, 13, "--run-for-ms=") == 0)
            {
                option = timed ? "--run-for-ms=5" : "--run-for-ms=0";
            }
        }
    }
    options = ClientTestManagerArguments(options);
    return true;
}

void ClientTestSystem::Sleep(long long milliseconds)
{
    if (g_clientOutputStage == 2 && g_clientOutputReady && !g_clientOutputClosed)
    {
        g_clientOutputClosed = ClientTestBreakOutput(stdout, g_clientOutputSaved);
        NetClientManager::instance().stop();
    }
    if (g_clientTimedFixture && g_clientReadyAt && !g_clientStoppedAt && milliseconds > g_clientLongestReadySleep)
    {
        g_clientLongestReadySleep = milliseconds;
    }
    CSystem::Sleep(milliseconds);
}

// 只在测试翻译单元替换系统边界，生产管理器和守护源码原样编译，随后撤销宏。
#define CSystem ClientTestSystem
#define main ClientFixtureGatewayMain
#include "../../NetClientManager/NetClientManager/NetClientGatewayConfiguration.cpp"
#include "../../NetClientManager/NetClientManager/NetClientManager.cpp"
#undef main
#ifdef _WIN32
// 将守护入口重命名供隔离测试分派，不生成第二个进程入口。
#define main ClientFixtureGuardMain
#include "../../NetClientManager/NetClientManager/NetClientGuardEntry.cpp"
#undef main
#endif
#undef CSystem

#ifdef _WIN32
int ClientTestSystem::guardPathReplay()
{
    const std::string original = CSystem::canonicalPathUtf8(".", false, true);
    const std::string token = CSystem::uuid(0);
    if (original.empty() || token.empty())
    {
        return 1;
    }
    const std::string root = CSystem::joinPath(original, "NetClient \xc3\x84 Guard-" + token);
    const std::wstring directory = CStringManager::Utf8ToUnicode(root);
    if (!CreateDirectoryW(directory.c_str(), nullptr))
    {
        return 1;
    }
    const std::string executable = CSystem::currentExecutablePathUtf8();
    const std::wstring exeDirectory = CStringManager::Utf8ToUnicode(CSystem::GetName(executable, 4));
    const std::vector<std::string> names = {"ca", "cert", "key", "device"};
    const std::vector<std::string> values = {
        reinterpret_cast<const char*>(kDrainAuthority), reinterpret_cast<const char*>(kDrainCertificate),
        reinterpret_cast<const char*>(kDrainPrivateKey), "00112233445566778899aabbccddeeff"};
    std::vector<std::wstring> owned;
    bool passed = true;
    for (size_t index = 0; index < names.size(); ++index)
    {
        const std::string path = CSystem::joinPath(root, names[index]);
        intptr_t file = CSystem::openFileHandle(path.c_str(), 2);
        if (file == -1)
        {
            passed = false;
            break;
        }
        owned.push_back(CStringManager::Utf8ToUnicode(path));
        const bool written = CSystem::writeFileHandle(file, 0, reinterpret_cast<const uint8_t*>(values[index].data()),
            static_cast<uint32_t>(values[index].size()));
        if (!CSystem::closeFileHandle(&file) || !written)
        {
            passed = false;
            break;
        }
    }
    const NetClientResourceConfig resources;
    for (const bool identity : {false, true})
    {
        if (!passed || !SetCurrentDirectoryW(directory.c_str()))
        {
            passed = false;
            break;
        }
        std::vector<std::string> cli = {identity ? "--protocol=2" : "--protocol=3", "--address=127.0.0.1",
            "--port=1", "--run-for-ms=700", "--stop-file=stop marker"};
        std::vector<std::string> expected(cli);
        expected.back() = "--stop-file=" + root + "/stop marker";
        if (identity)
        {
            cli.push_back("--hostname=localhost");
            expected.push_back(cli.back());
            const char* keys[] = {"--authority=", "--certificate=", "--private-key=", "--device-file="};
            for (size_t index = 0; index < names.size(); ++index)
            {
                cli.push_back(keys[index] + names[index]);
                expected.push_back(keys[index] + root + "/" + names[index]);
            }
        }
        else
        {
            cli.push_back("--seeds=127.0.0.1:1");
            expected.push_back(cli.back());
            cli.push_back("--cache-file=new/nodes.cache");
            expected.push_back("--cache-file=" + root + "/new/nodes.cache");
        }
        NetClientGatewayConfiguration initial(resources), restored(resources);
        std::string stop, restoredStop;
        passed = NetClientGatewayConfiguration::parseArguments(cli, initial, stop) && cli == expected && SetCurrentDirectoryW(exeDirectory.c_str()) &&
            NetClientGatewayConfiguration::parseArguments(cli, restored, restoredStop) && stop == restoredStop &&
            initial.m_cachePath == restored.m_cachePath && initial.m_certificate == restored.m_certificate &&
            initial.m_authority == restored.m_authority && initial.m_privateKey == restored.m_privateKey &&
            std::memcmp(initial.m_device, restored.m_device, sizeof(initial.m_device)) == 0;
        if (!passed)
        {
            break;
        }
        passed = TestClientSupervisorReplay(cli) == 0;
    }
    passed = SetCurrentDirectoryW(CStringManager::Utf8ToUnicode(original).c_str()) && passed;
    for (const auto &path : owned)
    {
        passed = CSystem::deleteFile(path) && passed;
    }
    passed = RemoveDirectoryW(directory.c_str()) && passed;
    if (passed)
    {
        std::puts("FIXTURE_CLIENT_GUARD_REPLAY");
    }
    return passed ? 0 : 1;
}
#endif

/** 在独立进程运行真实管理器，检查输出失败仍回收任务并保持宿主信号状态
@param [in] stage 0正常输出、1就绪断管、2停止断管、3标准输出和错误输出都断管
@param [in] signalMode POSIX为0自定义处理器、1屏蔽无挂起、2自定义处理器且屏蔽已有挂起、3默认动作且屏蔽已有挂起；Windows仅0
@param [in] cache 本批独占目录内的缓存路径
@return 真实输出阶段、退出码、资源回收及信号状态均符合独立预期时0
*/
static int ClientTestOutputLifecycle(int stage, int signalMode, const std::string& cache)
{
    if (stage < 0 || stage > 3 || signalMode < 0 || signalMode > 3)
    {
        return 2;
    }
    bool passed = !CSystem::writeTextOutput(nullptr, stdout) && !CSystem::writeTextOutput("unused", nullptr) &&
        !CSystem::writeTextOutput("", stdout, nullptr, &::fflush) &&
        !CSystem::writeTextOutput("", stdout, &::fputs, nullptr) &&
        std::setvbuf(stdout, nullptr, _IONBF, 0) == 0 &&
        std::setvbuf(stderr, nullptr, _IONBF, 0) == 0;
#ifndef _WIN32
    sigset_t pipes, previous, pending, current;
    struct sigaction action = {}, previousAction = {}, currentAction = {};
    action.sa_handler = signalMode == 3 ? SIG_DFL : ClientTestPipeSignal;
    if (sigemptyset(&action.sa_mask) != 0 || sigemptyset(&pipes) != 0 ||
        sigaddset(&pipes, SIGPIPE) != 0 || sigaction(SIGPIPE, &action, &previousAction) != 0)
    {
        return 1;
    }
    if (pthread_sigmask(signalMode ? SIG_BLOCK : SIG_UNBLOCK, &pipes, &previous) != 0)
    {
        sigaction(SIGPIPE, &previousAction, nullptr);
        return 1;
    }
    passed = passed && sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE) == 0;
    if (signalMode >= 2)
    {
        passed = passed && pthread_kill(pthread_self(), SIGPIPE) == 0;
    }
    passed = passed && sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE) == (signalMode >= 2 ? 1 : 0);
#else
    passed = passed && signalMode == 0;
#endif
    g_clientOutputStage = stage;
    NetClientManager& manager = NetClientManager::instance();
    NetClientResourceConfig resources;
    resources.m_pollMs = 1;
    const bool configured = manager.configure(resources) == NI_OK;
    const int initialized = passed && configured ? manager.init(ClientTestManagerArguments({"--protocol=3",
        "--address=127.0.0.1", "--port=1", "--seeds=127.0.0.1:1", "--cache-file=" + cache, "--run-for-ms=20"})) : 1;
    int errorSaved = -1;
    if (initialized == 0 && (stage == 1 || stage == 3))
    {
        g_clientOutputClosed = ClientTestBreakOutput(stdout, g_clientOutputSaved);
        passed = passed && g_clientOutputClosed;
    }
    if (initialized == 0 && stage == 3)
    {
        const bool closed = ClientTestBreakOutput(stderr, errorSaved);
        passed = passed && closed;
    }
    const int result = initialized == 0 && passed ? manager.run() : -1;
    const bool stopped = manager.uninit();
    const bool outputRestored = ClientTestRestoreOutput(stdout, g_clientOutputSaved);
    const bool errorRestored = ClientTestRestoreOutput(stderr, errorSaved);
    passed = passed && configured && initialized == 0 && result == (stage == 0 ? 0 : 1) && stopped &&
        outputRestored && errorRestored && (stage == 0 || g_clientOutputClosed) && g_clientOutputReady &&
        CTaskThreadManager::instance().count() == 0 &&
        !CSystem::isProcessLeaseReady("NetClientManagerFixture", CSystem::currentProcessPid()) &&
        NetSenderDesktopBackend::processWork().canStartExclusiveReceive();
#ifndef _WIN32
    const bool stateKept = pthread_sigmask(SIG_SETMASK, nullptr, &current) == 0 &&
        sigismember(&current, SIGPIPE) == (signalMode ? 1 : 0) && sigpending(&pending) == 0 &&
        sigismember(&pending, SIGPIPE) == (signalMode >= 2 ? 1 : 0) &&
        sigaction(SIGPIPE, nullptr, &currentAction) == 0 && currentAction.sa_handler == action.sa_handler &&
        g_clientPipeSignals == 0;
    // 仅在该测试线程已有挂起位时消费它，再恢复进入测试前的处理器和屏蔽字。
    bool drained = true;
    if (sigpending(&pending) != 0)
    {
        drained = false;
    }
    else if (sigismember(&pending, SIGPIPE) == 1)
    {
        int received = 0;
        drained = sigwait(&pipes, &received) == 0 && received == SIGPIPE;
    }
    const bool actionRestored = sigaction(SIGPIPE, &previousAction, nullptr) == 0;
    const bool maskRestored = pthread_sigmask(SIG_SETMASK, &previous, nullptr) == 0;
    passed = passed && stateKept && drained && actionRestored && maskRestored;
#endif
    std::printf("CLIENT_OUTPUT_%s stage=%d signal=%d result=%d\n",
        passed ? "OK" : "FAILED", stage, signalMode, result);
    return passed ? 0 : 1;
}

int RunNetClientBridgeHost(const std::vector<std::string>& arguments)
{
    g_clientBridgeArguments = arguments;
    char executable[] = "fixture";
    char manager[] = "--fixture-manager";
    char hosts[] = "--fixture-hosts";
    char* argv[] = {executable, manager, hosts, nullptr};
    const int result = RunNetClientTestHost(3, argv, false);
    g_clientBridgeArguments.clear();
    return result;
}

int RunNetClientTestHost(int argc, char** argv, bool guard)
{
    if (!guard && g_clientBridgeArguments.empty() && !ClientTestAcceptGrant())
    {
        return 2;
    }
    if (!guard && argc == 6 && std::strcmp(argv[2], "--fixture-owned-task-stop") == 0)
    {
        std::vector<std::string> values;
        if (!CSystem::commandArguments(argc, argv, values) || values.size() != 5 ||
            (values[2] != "finite" && values[2] != "loop") ||
            (values[3] != "run" && values[3] != "uninit") || values[4].empty())
        {
            return 2;
        }
        return RunNetClientOwnedTaskHost(values[2] == "loop", values[3] == "run", values[4]);
    }
    if (!guard && argc == 6 && std::strcmp(argv[2], "--fixture-output") == 0)
    {
        std::vector<std::string> command;
        if (!CSystem::commandArguments(argc, argv, command) || command.size() != 5 ||
            command[2].size() != 1 || command[2][0] < '0' || command[2][0] > '3' ||
            command[3].size() != 1 || command[3][0] < '0' || command[3][0] > '3')
        {
            return 2;
        }
        return ClientTestOutputLifecycle(command[2][0] - '0', command[3][0] - '0', command[4]);
    }
#ifdef _WIN32
    if (guard)
    {
        return ClientFixtureGuardMain(argc, argv);
    }
    if (argc == 5 && std::strcmp(argv[2], "--fixture-completed-reinit") == 0)
    {
        std::vector<std::string> command;
        if (!CSystem::commandArguments(argc, argv, command) || command.size() != 4 ||
            (command[3] != "1" && command[3] != "2"))
        {
            return 2;
        }
        NetClientManager& manager = NetClientManager::instance();
        const std::vector<std::string> settings = ClientTestManagerArguments({"--protocol=3", "--address=127.0.0.1",
            "--seeds=127.0.0.1:1", "--port=" + command[3], "--cache-file=" + command[2], "--run-for-ms=20"});
        const int initialized = manager.init(settings);
        const int result = initialized == 0 ? manager.run() : 1;
        const bool stopped = manager.uninit();
        bool passed = initialized == 0 && result == 0 && stopped && CTaskThreadManager::instance().count() == 0 &&
            NetSenderDesktopBackend::processWork().canStartExclusiveReceive();
        // 一个实际Manager进程只能使用同一STARTING许可一次；不能伪造进程死亡为自己生成新代。
        const int again = passed ? manager.init(settings) : 0;
        const bool cleaned = manager.uninit();
        passed = passed && again == 2 && cleaned && CTaskThreadManager::instance().count() == 0 &&
            NetSenderDesktopBackend::processWork().canStartExclusiveReceive();
        std::puts(passed ? "COMPLETED_MANAGER_REINIT_REJECTED" : "COMPLETED_MANAGER_REINIT_FAILED");
        return passed ? 0 : 1;
    }
    if (argc == 3 && std::strcmp(argv[2], "--fixture-path-replay") == 0)
    {
        return ClientTestSystem::guardPathReplay();
    }
#else
    if (guard)
    {
        return 2;
    }
#endif
    if (argc == 4 && std::strcmp(argv[2], "--fixture-task-reject") == 0)
    {
        std::vector<std::string> command;
        if (!CSystem::commandArguments(argc, argv, command) || command.size() != 3)
        {
            return 2;
        }
        NetClientResourceConfig config;
        std::shared_ptr<CTaskThreadConfig> thread(new CTaskThreadConfig());
        thread->m_taskMap.initialCapacity = 0;
        std::atomic<unsigned> refused(0);
        std::atomic<int32_t> registeredAtRefusal(0);
        std::atomic<unsigned> businessConfigured(0);
        /** 仅拒绝该执行者启动任务的物理记录增长，预检不调用此策略
        @param [in] context 实际分配提供的只读增长状态
        @return 0表示资源暂不可接纳，不抛出或伪造执行结果
        */
        thread->m_taskMap.growPolicy = [&refused, &registeredAtRefusal](const LockFreeHashMapGrowContext& context) -> size_t
        {
            (void)context;
            ++refused;
            registeredAtRefusal.store(CTaskThreadManager::instance().count());
            return 0;
        };
        config.m_executor = thread;
        /** 观察失败接纳路径是否错误执行了业务初始化
        @param [in,out] inbox,local 真实业务组件，本观察不修改
        @return NI_OK，不人为阻止业务初始化
        */
        config.m_relay.m_local.m_configure = [&businessConfigured](NetSenderLocalInbox& inbox, NetSenderLocal& local) -> int32_t
        {
            (void)inbox;
            (void)local;
            ++businessConfigured;
            return NI_OK;
        };
        NetClientManager& manager = NetClientManager::instance();
        const std::vector<std::string> settings = ClientTestManagerArguments({"--protocol=3", "--address=127.0.0.1",
            "--port=1", "--cache-file=" + command.back(), "--run-for-ms=20"});
        bool passed = thread->acceptsStartupTask() && manager.configure(config) == NI_OK;
        for (int32_t observation = -1; observation <= 0 && passed; ++observation)
        {
            NetClientSupervisorTestSystem::m_guardReads = 0;
            NetClientSupervisorTestSystem::m_guardObservation = observation;
            const int result = manager.init(settings);
            NetClientSupervisorTestSystem::m_guardObservation = 1;
            passed = manager.uninit() && result == (observation < 0 ? 1 : 2) &&
                NetClientSupervisorTestSystem::m_guardReads == 2 && CTaskThreadManager::instance().count() == 0;
        }
        const int failed = passed ? manager.init(settings) : 0;
        passed = passed && failed == 1 && refused.load() != 0 && registeredAtRefusal.load() == 1 && businessConfigured.load() == 0 &&
            CTaskThreadManager::instance().count() == 0 &&
            !CSystem::isProcessLeaseReady("NetClientManagerFixture", CSystem::currentProcessPid()) &&
            NetSenderDesktopBackend::processWork().canStartExclusiveReceive();
        const bool cleaned = manager.uninit();
        passed = cleaned && passed;
        const bool configured = manager.configure(NetClientResourceConfig()) == NI_OK;
        const int initialized = configured ? manager.init(settings) : 1;
        const int result = initialized == 0 ? manager.run() : 1;
        const bool stopped = manager.uninit();
        passed = passed && configured && initialized == 0 && result == 0 && stopped &&
            CTaskThreadManager::instance().count() == 0 &&
            !CSystem::isProcessLeaseReady("NetClientManagerFixture", CSystem::currentProcessPid());
        std::puts(passed ? "TASK_ADMISSION_ROLLBACK_OK" : "TASK_ADMISSION_ROLLBACK_FAILED");
        return passed ? 0 : 1;
    }
#ifdef _WIN32
    const uint32_t hostPid = static_cast<uint32_t>(GetCurrentProcessId());
#else
    const uint32_t hostPid = static_cast<uint32_t>(getpid());
#endif
    std::printf("FIXTURE_CLIENT_PID=%u\n", hostPid);
    if (argc >= 3 && std::strcmp(argv[2], "--fixture-worker-signal") == 0)
    {
        std::atomic<bool> delivered(false);
        NetClientResourceConfig config;
        /** 从真实工作线程提交停止信号，并记录信号已发出
        @param [in] inbox 同步借用的本机收件箱，本回调不操作
        @param [in] local 同步借用的本机运输，本回调不操作
        @return 信号成功提交时 NI_OK，否则 NI_INVALID_STATE
        */
        config.m_relay.m_local.m_configure = [&delivered](NetSenderLocalInbox& inbox, NetSenderLocal& local) -> int32_t
        {
            delivered.store(std::raise(SIGTERM) == 0);
            return delivered.load() ? NI_OK : NI_INVALID_STATE;
        };
        NetClientManager& manager = NetClientManager::instance();
        if (manager.configure(config) != NI_OK)
        {
            return 1;
        }
        const int status = ClientFixtureGatewayMain(argc, argv);
        const bool completed = delivered.load() && status == 0 &&
            CTaskThreadManager::instance().count() == 0 && manager.configure(NetClientResourceConfig()) == NI_OK;
        if (completed)
        {
            std::puts("FIXTURE_CLIENT_WORKER_SIGNALED");
        }
        return completed ? 0 : 1;
    }
    if (argc >= 3 && std::strcmp(argv[2], "--fixture-short-run") == 0)
    {
        g_clientTimedFixture = true;
        NetClientResourceConfig config;
        config.m_pollMs = 400;
        config.m_waitMs = 60000;
        NetClientManager& manager = NetClientManager::instance();
        if (manager.configure(config) != NI_OK)
        {
            return 1;
        }
        const int status = ClientFixtureGatewayMain(argc, argv);
        const bool completed = status == 0 && g_clientReadyAt != 0 &&
            g_clientStoppedAt >= g_clientReadyAt + 5 && g_clientLongestReadySleep <= 5;
        if (completed)
        {
            std::puts("FIXTURE_CLIENT_READY_DEADLINE");
        }
        return completed ? 0 : 1;
    }
    if (argc < 3 || std::strcmp(argv[2], "--fixture-hosts") != 0)
    {
        const int status = ClientFixtureGatewayMain(argc, argv);
        return status;
    }
    // 真实 IPC 连接为每次业务中继建 TCP；发现器在另一运输上自行发起探测。
    std::atomic<unsigned> probes(0), business(0);
    std::atomic<int> selected(0);
    std::atomic<unsigned> probePools(0), businessPools(0), wrongPool(0);
    NetClientResourceConfig config;
    config.m_leaseWaitMs = 37;
    config.m_relay.m_local.m_receiver.m_bytes = 17012;
    config.m_relay.m_local.m_receiver.m_initial = 80;
    config.m_relay.m_discoveryHostPools.m_enabled = true;
    config.m_relay.m_discoveryHostPools.m_pools.m_mail.initialCapacity = 0;
    /** 记录发现连接实际取用的邮箱增长模板，核对当前拨号位置
    @param [in] context 依赖提供的增长上下文，只借用且不修改
    @return 本次只增长一个物理槽
    */
    config.m_relay.m_discoveryHostPools.m_pools.m_mail.growPolicy = [&](const LockFreeHashMapGrowContext& context) -> size_t
    {
        if (selected.load() != 1)
        {
            ++wrongPool;
        }
        ++probePools;
        return 1;
    };
    config.m_relay.m_dialHostPools.m_enabled = true;
    config.m_relay.m_dialHostPools.m_pools.m_mail.initialCapacity = 0;
    /** 记录业务连接实际取用的邮箱增长模板，核对当前拨号位置
    @param [in] context 依赖提供的增长上下文，只借用且不修改
    @return 本次只增长一个物理槽
    */
    config.m_relay.m_dialHostPools.m_pools.m_mail.growPolicy = [&](const LockFreeHashMapGrowContext& context) -> size_t
    {
        if (selected.load() != 2)
        {
            ++wrongPool;
        }
        ++businessPools;
        return 1;
    };
    /** 在实际发现拨号前核对接收器配置并登记该位置回调次数
    @param [in] host 本次同步借用的真实宿主，不保存指针
    @return 宿主配置成功时 NI_OK，否则保留失败码
    */
    config.m_relay.m_configureDiscoveryHost = [&](void* host) -> int32_t
    {
        selected.store(1);
        ProcessWork& receiver = NetSenderDesktopBackend::processWork();
        if (receiver.receiveBufferCount() < 80 || receiver.receivePayloadCapacity() != 17000)
        {
            return NI_INVALID_STATE;
        }
        const int32_t status = LibuvTcp::hostConfigureReadBuffer(host, 16384);
        if (status == NI_OK)
        {
            ++probes;
        }
        return status;
    };
    /** 在实际业务拨号前配置宿主并登记该位置回调次数
    @param [in] host 本次同步借用的真实宿主，不保存指针
    @return 宿主配置成功时 NI_OK，否则保留失败码
    */
    config.m_relay.m_configureDialHost = [&](void* host) -> int32_t
    {
        selected.store(2);
        const int32_t status = LibuvTcp::hostConfigureReadBuffer(host, 32768);
        if (status == NI_OK)
        {
            ++business;
        }
        return status;
    };
    // 若透明中继意外调用协议 2 的回调，真实拨号会失败。
    /** 拒绝本场景不应使用的协议 2 拨号位置
    @param [in] host 本次同步借用的宿主，本回调不操作
    @return 始终返回 NI_INVALID_STATE
    */
    config.m_session.m_configureDialHost = [](void* host) -> int32_t
    {
        return NI_INVALID_STATE;
    };
    NetClientManager& manager = NetClientManager::instance();
    if (manager.configure(config) != NI_OK)
    {
        return 1;
    }
    const int status = ClientFixtureGatewayMain(argc, argv);
    const bool completed = status == 0 && probes.load() > 0 && business.load() > 0 &&
        probePools.load() > 0 && businessPools.load() > 0 && wrongPool.load() == 0;
    // 释放管理器中引用本栈计数器的配置。
    return manager.configure(NetClientResourceConfig()) == NI_OK && completed ? 0 : 1;
}

typedef NetObjectPool<NetClientGatewayPeer> ClientPeerPool;
typedef NetObjectPool<NetClientGatewayRequest> ClientRequestPool;
typedef NetObjectPool<NetClientGatewayFile> ClientFilePool;
typedef NetObjectPool<std::pair<uint32_t, uint32_t>> ClientCancelPool;
typedef NetObjectPool<uint32_t> ClientProductPool;
typedef NetObjectPool<std::pair<uint32_t, uint64_t>> ClientFileCancelPool;

template struct ClientTestPoolMember<ClientPeerPool, &NetClientGateway::m_peerPool>;
template struct ClientTestPoolMember<ClientRequestPool, &NetClientGateway::m_requestPool>;
template struct ClientTestPoolMember<ClientFilePool, &NetClientGateway::m_filePool>;
template struct ClientTestPoolMember<ClientCancelPool, &NetClientGateway::m_cancelPool>;
template struct ClientTestPoolMember<ClientProductPool, &NetClientGateway::m_productPool>;
template struct ClientTestPoolMember<ClientFileCancelPool, &NetClientGateway::m_fileCancelPool>;
template struct ClientTestPoolMember<NetBufferPool, &NetClientGateway::m_bodies>;

int TestClientSessionPools()
{
    NetClientSessionConfig config;
    LockFreeHashMapPoolConfig* pools[] = { &config.m_peers, &config.m_requests, &config.m_files,
        &config.m_cancels, &config.m_products, &config.m_fileCancels };
    for (size_t index = 0; index < sizeof(pools) / sizeof(pools[0]); ++index)
    {
        pools[index]->initialCapacity = index + 2;
        pools[index]->maximumCapacity = index + 2;
    }
    config.m_requestsPerPeer = 1;
    config.m_bodies.m_classes[0].initialCapacity = 1;
    config.m_bodies.m_classes[0].maximumCapacity = 1;
    NetClientGateway gateway(config);
    const NetInterfaceFileInfo info = {};
    if (!ClientCheckPool(gateway.*ClientPoolAccess<ClientPeerPool>::m_member, 2, UINT64_C(100)) ||
        !ClientCheckPool(gateway.*ClientPoolAccess<ClientRequestPool>::m_member, 3) ||
        !ClientCheckPool(gateway.*ClientPoolAccess<ClientFilePool>::m_member, 4, UINT64_C(7), 1u, info) ||
        !ClientCheckPool(gateway.*ClientPoolAccess<ClientCancelPool>::m_member, 5, 7u, 1u) ||
        !ClientCheckPool(gateway.*ClientPoolAccess<ClientProductPool>::m_member, 6, 7u) ||
        !ClientCheckPool(gateway.*ClientPoolAccess<ClientFileCancelPool>::m_member, 7, 7u, UINT64_C(1)))
    {
        return 1;
    }
    NetBufferPool& bodies = gateway.*ClientPoolAccess<NetBufferPool>::m_member;
    NetBufferLease small, retry, larger;
    if (bodies.allocate(64, small) != NI_OK || bodies.allocate(1, retry) != NI_LIMIT_EXCEEDED ||
        retry.data() != nullptr || bodies.allocate(65, larger) != NI_OK)
    {
        return 1;
    }
    small.reset();
    if (bodies.allocate(1, retry) != NI_OK)
    {
        return 1;
    }
    config.m_requests.initialCapacity = 1;
    config.m_requests.maximumCapacity = -1;
    NetClientGateway growing(config);
    ClientRequestPool& requests = growing.*ClientPoolAccess<ClientRequestPool>::m_member;
    NetObjectReference<NetClientGatewayRequest> first, second;
    return requests.create(first) == NI_OK && requests.create(second) == NI_OK ? 0 : 1;
}