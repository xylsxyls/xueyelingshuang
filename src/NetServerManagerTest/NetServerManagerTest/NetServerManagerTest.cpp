#include "NetServerLeaseTest.h"
#include "NetServerManagerTest.h"
#include "NetServerConfigurationTest.h"
#include "NetServerStopTest.h"
#include "NetGatewayNodeWireTest.h"
#include "CSystem/CSystemAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#ifdef _WIN32
#include <windows.h>
#else
#include "../../NetServerManager/NetServerManager/NetServerManager.h"
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include <string>
#include <vector>
#include "PlatformTest/PlatformTestAPI.h"
#include <cstdio>
#include <cstring>
#include <stdexcept>

#define CHECK_TEST(expr) do { if (!(expr)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); return 1; } } while (false)

/** 调用同目录的管理进程，分别传递参数并限制单次运行时间
@param [in] arguments 命令行选项
@param [out] output 标准输出和错误输出
@param [in] isolated 为 true 时只启动同目录的隔离测试宿主
@return 进程退出码，启动或超时错误为1
*/
static int Run(const std::vector<std::string>& arguments, std::string& output, bool isolated = false)
{
    std::string program = CSystem::currentExecutablePathUtf8();
    program.erase(program.find_last_of("/\\") + 1);
    program += isolated ? "NetServerLifetimeHost" : "NetServerManager1.2";
#ifdef _WIN32
    program += ".exe";
#endif
    std::vector<std::string> command(1, program);
    command.insert(command.end(), arguments.begin(), arguments.end());
    const int code = PlatformTest::runDesktopProcess(command, 30, output);
    std::printf("%s", output.c_str());
    return code;
}

#ifndef _WIN32
/** 在独立测试进程内核对启动输出是否保留信号状态
@param [in] mode 正常帮助、帮助标准输出断管、双输出断管或参数错误时标准错误断管
@param [in] preexisting 预先屏蔽并投递 SIGPIPE
@return 退出码、信号动作、屏蔽位和挂起状态均符合预期时返回 0
*/
static int StartupSignalChild(const std::string& mode, bool preexisting)
{
    const bool invalid = mode == "bad-option";
    const bool broken = mode == "closed" || mode == "both-closed";
    struct sigaction action = {};
    action.sa_handler = SIG_DFL;
    sigset_t mask;
    CHECK_TEST(sigemptyset(&action.sa_mask) == 0 && sigaction(SIGPIPE, &action, nullptr) == 0 &&
        sigemptyset(&mask) == 0 && sigaddset(&mask, SIGUSR1) == 0);
    if (preexisting)
    {
        CHECK_TEST(sigaddset(&mask, SIGPIPE) == 0);
    }
    CHECK_TEST(pthread_sigmask(SIG_SETMASK, &mask, nullptr) == 0);
    if (preexisting)
    {
        CHECK_TEST(pthread_kill(pthread_self(), SIGPIPE) == 0);
    }
    if (broken || invalid)
    {
        int pipeEnds[2];
        CHECK_TEST(pipe(pipeEnds) == 0 && close(pipeEnds[0]) == 0);
        if (broken)
        {
            CHECK_TEST(dup2(pipeEnds[1], STDOUT_FILENO) == STDOUT_FILENO);
        }
        if (invalid || mode == "both-closed")
        {
            CHECK_TEST(dup2(pipeEnds[1], STDERR_FILENO) == STDERR_FILENO);
        }
        CHECK_TEST(close(pipeEnds[1]) == 0);
    }
    NetServerManager& manager = NetServerManager::instance();
    const int result = manager.init({invalid ? "--port=-1" : "--help"});
    const int expected = invalid ? 2 : (broken ? 1 : 0);
    CHECK_TEST(result == expected && manager.uninit());
    sigset_t pending;
    CHECK_TEST(sigaction(SIGPIPE, nullptr, &action) == 0 && action.sa_handler == SIG_DFL &&
        pthread_sigmask(SIG_SETMASK, nullptr, &mask) == 0 && sigismember(&mask, SIGUSR1) == 1 &&
        sigismember(&mask, SIGPIPE) == (preexisting ? 1 : 0) && sigpending(&pending) == 0 &&
        sigismember(&pending, SIGPIPE) == (preexisting ? 1 : 0));
    return 0;
}
#endif

/** 验证真正执行的程序公开了预期的命令行配置
@return 全部通过为0
*/
static int Help()
{
    std::string output;
    CHECK_TEST(Run({"--help"}, output) == 0 && output.find("NetServerManager") != std::string::npos &&
        output.find("--protocol=3") != std::string::npos && output.find("--identity-directory") != std::string::npos &&
        output.find("--seeds=") != std::string::npos);
#ifndef _WIN32
    for (const char* pipeState : { "open", "closed", "both-closed" })
    {
        for (const char* signalState : { "clear", "pending" })
        {
            CHECK_TEST(PlatformTest::runDesktopProcess({CSystem::currentExecutablePathUtf8(), "--startup-signal-child",
                pipeState, signalState}, 30, output) == 0);
            if (std::strcmp(pipeState, "both-closed") != 0)
            {
                CHECK_TEST(output.find(std::strcmp(pipeState, "closed") == 0 ? "Cannot write gateway help" : "--protocol=3") !=
                    std::string::npos);
            }
        }
    }
#endif
    return 0;
}

/** 检查参数验证不会误入服务启动路径
@return 全部通过为0
*/
static int Reject()
{
    std::string text;
#ifndef _WIN32
    for (const char* signalState : { "clear", "pending" })
    {
        CHECK_TEST(PlatformTest::runDesktopProcess({CSystem::currentExecutablePathUtf8(), "--startup-signal-child",
            "bad-option", signalState}, 30, text) == 0);
    }
#endif
    // 既有停止文件使合法种子也在获取租约前返回，两种写法按实际诊断区分。
    const std::string stopFile = "--stop-file=" + CSystem::currentExecutablePathUtf8();
    CHECK_TEST(Run({"--seeds=[::ffff:127.0.0.1]:5203", stopFile}, text) == 2 &&
        text.find("Invalid numeric seed list") != std::string::npos);
    CHECK_TEST(Run({"--seeds=[::ffff:7f00:1]:5203", stopFile}, text) == 2 &&
        text.find("Invalid or existing stop file") != std::string::npos);
    for (const char* listen : {"--listen=::", "--listen=0::0", "--listen=0:0:0:0:0:0:0:0",
        "--listen=0000:0000:0000:0000:0000:0000:0000:0000"})
    {
        CHECK_TEST(Run({listen, "--advertise=::1", stopFile}, text) == 2 &&
            text.find("Invalid or existing stop file") != std::string::npos);
    }
    CHECK_TEST(Run({"--protocol=2", "--listen=0:0::0000", stopFile}, text) == 2 &&
        text.find("Invalid or existing stop file") != std::string::npos);
    const NetServerRejectedCommand rejected[] = {
        {{"--legacy"}, "Legacy gateway mode has been removed"},
        {{"--certificate=unused"}, "Invalid identity configuration"},
        {{"--port=65536"}, "Invalid gateway configuration"},
        {{"--max-peers=0"}, "Invalid gateway configuration"},
        {{"--max-peers=257"}, "Invalid gateway configuration"},
        {{"--port=-1"}, "Invalid gateway configuration"},
        {{"--port=1x"}, "Invalid gateway configuration"},
        {{"--port=3", "--port=4"}, "Invalid gateway argument"},
        {{"--listen=bad-address"}, "Invalid gateway configuration"},
        {{"--listen=0::0::0"}, "Invalid gateway configuration"},
        {{"--listen=0:0:0:0:0:0:0"}, "Invalid gateway configuration"},
        {{"--listen=0:0:0:0:0:0:0:0:0"}, "Invalid gateway configuration"},
        {{"--listen=::ffff:0:0"}, "Invalid gateway configuration"},
        {{"--listen=255.255.255.255"}, "Invalid gateway configuration"},
        {{"--listen=0::0"}, "Invalid advertised address or protocol"},
        {{"--advertise=0.0.0.0"}, "Invalid advertised address or protocol"},
        {{"--advertise=0:0:0:0:0:0:0:0"}, "Invalid advertised address or protocol"},
        {{"--protocol=2", "--advertise=127.0.0.1"}, "Invalid advertised address or protocol"},
        {{"--seeds=127.0.0.1:0"}, "Invalid numeric seed list"},
        {{"--seeds=[0::0]:5203"}, "Invalid numeric seed list"},
        {{"--seeds=127.0.0.1:5203,"}, "Invalid numeric seed list"},
        {{"--seeds=,127.0.0.1:5203"}, "Invalid numeric seed list"},
        {{"--protocol=3", "--services=absent"}, "Invalid protocol configuration"},
        {{"--replace", "--replace"}, "Invalid gateway argument"}
    };
    for (const auto& command : rejected)
    {
        // 要求返回该参数自己的诊断。已存在的停止文件在租约和身份创建之前拦住误受理的参数。
        std::vector<std::string> arguments = command.m_arguments;
        arguments.push_back(stopFile);
        CHECK_TEST(Run(arguments, text) == 2 && text.find(command.m_diagnostic) != std::string::npos &&
            text.find("GATEWAY_READY") == std::string::npos && text.find("identity.dat") == std::string::npos);
    }
    return 0;
}

/** 验证 READY 中记录的内核分配端口和 PID，以及后续正常停止
@param [in] text 已退出的本次子进程的完整输出
@param [in] minimumMs 本代从就绪到撤销至少应经过的毫秒数
@return 端口和 PID 有效、READY 唯一且先于 STOPPED 时为 true
*/
static bool CompletedGateway(const std::string& text, unsigned minimumMs)
{
    const std::string marker("GATEWAY_READY port=");
    const size_t begin = text.find(marker);
    if (begin == std::string::npos || text.find(marker, begin + marker.size()) != std::string::npos)
    {
        return false;
    }
    unsigned port = 0, pid = 0;
    const std::string line = text.substr(begin + marker.size());
    const size_t end = line.find_first_of("\r\n");
    if (end == std::string::npos)
    {
        return false;
    }
    const std::string fields = line.substr(0, end);
    char extra = 0;
    const size_t observed = text.find("FIXTURE_PID=");
    const size_t timing = text.find("FIXTURE_READY_MS=", begin);
    unsigned childPid = 0, readyMs = 0;
    return observed < begin && timing != std::string::npos &&
        std::sscanf(text.c_str() + observed, "FIXTURE_PID=%u", &childPid) == 1 &&
        std::sscanf(text.c_str() + timing, "FIXTURE_READY_MS=%u", &readyMs) == 1 && readyMs >= minimumMs &&
        std::sscanf(fields.c_str(), "%u pid=%u%c", &port, &pid, &extra) == 2 && port > 0 && port <= 65535 &&
        pid > 0 && pid == childPid && text.find("GATEWAY_STOPPED", timing) != std::string::npos;
}

/** 比较启动诊断的叶名与宿主实际创建并回收的临时文件
@param [in] text 本轮隔离宿主的输出
@return 两项均给出同一个完整的随机叶名时返回 true
*/
static bool ReportedTemporaryIdentity(const std::string& text)
{
    const std::string prefix = "FIXTURE_OWNED_TEMPORARY=";
    size_t start = text.find(prefix);
    if (start == std::string::npos)
    {
        return false;
    }
    start += prefix.size();
    const std::string leaf = text.substr(start, text.find_first_of("\r\n", start) - start);
    const std::string stem = "identity.tmp.";
    if (leaf.size() != stem.size() + 32 || leaf.compare(0, stem.size(), stem) != 0 ||
        leaf.find_first_not_of("0123456789abcdef", stem.size()) != std::string::npos) { return false; }
    const std::string diagnostic = "Cannot remove gateway temporary identity file: " + leaf;
    const size_t message = text.find(diagnostic);
    return message != std::string::npos && text.find_first_of("\r\n", message) == message + diagnostic.size();
}

/** 对隔离宿主创建的整个身份文件计算 SHA256，读取完成后擦除临时内容
@param [in] path 本次用例独占目录中的身份文件
@param [out] digest 包括文件头、正文及末尾校验字段的 32 字节摘要
@return 打开、读取完整文件、计算摘要和关闭均成功时返回 true
*/
static bool ReadIdentityDigest(const std::string& path, uint8_t (&digest)[32])
{
    intptr_t file = CSystem::openFileHandle(path.c_str(), 1);
    if (file == -1)
    {
        return false;
    }
    uint8_t bytes[24576];
    uint64_t length = 0;
    uint32_t received = 0;
    const bool read = CSystem::fileHandleSize(file, &length) && length >= 48 && length <= sizeof(bytes) &&
        CSystem::readFileHandle(file, 0, bytes, static_cast<uint32_t>(length), &received) && received == length &&
        NetInterface::sha256(bytes, received, digest, sizeof(digest)) == NI_OK;
    NetInterface::wipe(bytes, sizeof(bytes));
    const bool closed = CSystem::closeFileHandle(&file);
    return read && closed;
}

/** 在工作目录内排他创建测试目录，只删除本次用例拥有的目录及已知文件
@param [in] fault 空指针选择正常身份生命周期，否则选择一个监督通知故障
@return 两次回环运行使用同一落盘身份，既有损坏文件保持原样；全部达成返回 0
*/
static int Lifetime(const char* fault)
{
    std::string text;
    if (Run({"--fixture-probe"}, text, true) != 0 || text.find("NET_SERVER_LIFETIME_FIXTURE_V1") == std::string::npos)
    {
        std::fputs("This test requires the adjacent NetServerLifetimeHost. From the repository configure "
            "cmake -S src/NetServerManagerTest/NetServerManagerTest -B <build-dir> -DSDK_ROOT=<matching-static-sdk> "
            "-DNET_SERVER_LIFETIME_FIXTURE=ON and build cmake --build <build-dir> --target NetServerManagerTest.\n", stderr);
        return 1;
    }
    const std::string token = CSystem::uuid(0);
    const std::string root = CSystem::canonicalPathUtf8(".", true, true);
    CHECK_TEST(!token.empty() && !root.empty());
    // UTF8“网关”覆盖程序参数、身份文件和清理操作的非 ASCII 路径。
    const std::string directory = CSystem::joinPath(root, "NetServerTest-\xe7\xbd\x91\xe5\x85\xb3-" + token);
    const std::wstring wide = CStringManager::Utf8ToUnicode(directory);
#ifdef _WIN32
    CHECK_TEST(CreateDirectoryW(wide.c_str(), nullptr) != 0);
#else
    CHECK_TEST(mkdir(directory.c_str(), 0700) == 0);
#endif
    const std::string identity = CSystem::joinPath(directory, "identity.dat");
    const std::string cache = CSystem::joinPath(directory, "nodes.cache");
    std::vector<std::string> args = {"--fixture-lease=" + token, "--protocol=3", "--listen=127.0.0.1", "--advertise=127.0.0.1",
        "--port=0", "--identity-directory=" + directory, "--run-for-ms=700"};
    bool passed = false;
    if (fault != nullptr)
    {
        args.back() = "--run-for-ms=1";
        args.insert(args.begin() + 1, std::string("--fixture-fault=") + fault);
        if (std::strcmp(fault, "host-isolation") == 0)
        {
            passed = Run(args, text, true) == 0 && CompletedGateway(text, 1) &&
                text.find("FIXTURE_HOSTS_ISOLATED") != std::string::npos;
        }
        else if (std::strcmp(fault, "worker-before-ready-v2") == 0 || std::strcmp(fault, "worker-before-ready-v3") == 0)
        {
            const std::string errorLine = "NetServerManager shutdown failed: lifecycle=ok task=" + std::to_string(NI_INVALID_STATE);
            passed = Run(args, text, true) == 0 && text.find("FIXTURE_FAILURE_CLEANUP_VERIFIED") != std::string::npos &&
                text.find("FIXTURE_FAILED_WORKER_UNPUBLISHED") != std::string::npos &&
                (text.find(errorLine + "\n") != std::string::npos || text.find(errorLine + "\r\n") != std::string::npos) &&
                text.find("GATEWAY_READY") == std::string::npos && text.find("GATEWAY_STOPPED") == std::string::npos;
        }
        else if (std::strcmp(fault, "stop-query") == 0)
        {
            const int code = Run(args, text, true);
            const size_t ready = text.find("GATEWAY_READY port=");
            passed = code == 0 && text.find("FIXTURE_FAILURE_CLEANUP_VERIFIED") != std::string::npos &&
                ready != std::string::npos && text.find("FIXTURE_READY_MS=", ready) != std::string::npos &&
                text.find("Cannot inspect gateway stop request") != std::string::npos && text.find("GATEWAY_STOPPED") == std::string::npos;
        }
        else if (std::strcmp(fault, "worker-signal") == 0)
        {
            passed = Run(args, text, true) == 0 && CompletedGateway(text, 0) &&
                text.find("FIXTURE_WORKER_SIGNALED") != std::string::npos;
        }
        else if (std::strcmp(fault, "early-signal") == 0 || std::strcmp(fault, "early-marker") == 0)
        {
            passed = Run(args, text, true) == 0 && text.find("FIXTURE_STOP_BEFORE_RUN") != std::string::npos &&
                text.find("GATEWAY_READY") == std::string::npos && text.find("GATEWAY_STOPPED") != std::string::npos;
            if (std::strcmp(fault, "early-marker") == 0)
            {
                const std::wstring marker = CStringManager::Utf8ToUnicode(CSystem::joinPath(directory, "stop"));
                passed = CSystem::deleteFile(marker) && passed;
            }
        }
        else if (std::string(fault).find("errors-reader") == 0)
        {
            passed = Run(args, text, true) == 0 && text.find("FIXTURE_FAILURE_CLEANUP_VERIFIED") != std::string::npos &&
                text.find("GATEWAY_STOPPED") == std::string::npos;
        }
        else
        {
            const char* diagnostic = std::string(fault).find("stopped-reader") == 0 ? "Cannot write gateway stop notification" :
                std::strcmp(fault, "revoke") == 0 ? "Cannot revoke gateway readiness" :
                "Cannot write gateway readiness";
            passed = Run(args, text, true) == 0 && text.find("FIXTURE_FAILURE_CLEANUP_VERIFIED") != std::string::npos &&
                text.find(diagnostic) != std::string::npos &&
                text.find("GATEWAY_STOPPED") == std::string::npos;
        }
    }
    else
    {
        uint64_t size = 0, stamp = 0, secondSize = 0, secondStamp = 0;
        uint8_t firstDigest[32] = {}, secondDigest[32] = {};
        const bool first = Run(args, text, true) == 0 && CompletedGateway(text, 700) &&
            text.find("FIXTURE_LISTENER_HANDSHAKES_VERIFIED") != std::string::npos &&
            CSystem::fileStampUtf8(identity, &size, &stamp) && size > 48 && ReadIdentityDigest(identity, firstDigest);
        args.back() = "--run-for-ms=1";
        std::vector<std::string> cleanup(args);
        cleanup.insert(cleanup.begin() + 1, "--fixture-identity-cleanup");
        const bool identityCleanup = first && Run(cleanup, text, true) == 0 &&
            text.find("FIXTURE_IDENTITY_CLEANUP_VERIFIED") != std::string::npos &&
            ReportedTemporaryIdentity(text);
        std::vector<std::string> preflight(args);
        preflight.insert(preflight.begin() + 1, "--fixture-resource-preflight");
        const bool resources = identityCleanup && Run(preflight, text, true) == 0 &&
            text.find("FIXTURE_RESOURCE_PREFLIGHT_VERIFIED") != std::string::npos;
        std::vector<std::string> custom(args);
        custom.insert(custom.begin() + 1, "--fixture-custom-files");
        const bool customBackend = resources && Run(custom, text, true) == 0 && CompletedGateway(text, 1) &&
            text.find("FIXTURE_CUSTOM_FILE_THREADS_VERIFIED") != std::string::npos;
        const bool second = customBackend && Run(args, text, true) == 0 && CompletedGateway(text, 1) &&
            CSystem::fileStampUtf8(identity, &secondSize, &secondStamp) && size == secondSize && stamp == secondStamp &&
            ReadIdentityDigest(identity, secondDigest) && std::memcmp(firstDigest, secondDigest, sizeof(firstDigest)) == 0;
        // 在用例自己的身份文件中改写魔数，比较被拒绝启动前后整个损坏文件的摘要。
        intptr_t handle = second ? CSystem::openFileHandle(identity.c_str(), 3) : -1;
        const uint8_t invalid[4] = {'B','A','D','!'};
        const bool written = handle != -1 && CSystem::writeFileHandle(handle, 0, invalid, sizeof(invalid));
        const bool closed = CSystem::closeFileHandle(&handle);
        const bool damaged = written && closed && ReadIdentityDigest(identity, firstDigest) &&
            std::memcmp(firstDigest, secondDigest, sizeof(firstDigest)) != 0;
        const bool rejected = damaged && Run(args, text, true) == 2 && text.find("identity.dat") != std::string::npos &&
            text.find("GATEWAY_READY") == std::string::npos;
        passed = rejected && ReadIdentityDigest(identity, secondDigest) &&
            std::memcmp(firstDigest, secondDigest, sizeof(firstDigest)) == 0;
    }
    const bool identityRemoved = !CSystem::plainFileUtf8(identity) || CSystem::deleteFile(CStringManager::Utf8ToUnicode(identity));
    const bool cacheRemoved = !CSystem::plainFileUtf8(cache) || CSystem::deleteFile(CStringManager::Utf8ToUnicode(cache));
#ifdef _WIN32
    const bool removed = RemoveDirectoryW(wide.c_str()) != 0;
#else
    const bool removed = rmdir(directory.c_str()) == 0;
#endif
    CHECK_TEST(passed && identityRemoved && cacheRemoved && removed);
    return 0;
}

/** 按稳定编号选择用例，返回库测试调度器的退出码
@param [in] argc 参数个数
@param [in] argv 命令行参数
@return 全部通过为0，断言失败为1，参数错误为2
*/
int main(int argc, char** argv)
try
{
#ifndef _WIN32
    if (argc == 4 && std::strcmp(argv[1], "--startup-signal-child") == 0)
    {
        return StartupSignalChild(argv[2], std::strcmp(argv[3], "pending") == 0);
    }
#endif
    if (argc == 2 && std::strcmp(argv[1], "--command-host-child") == 0)
    {
        return NetServerConfigurationTest::commandHostChild();
    }
    if (argc == 4 && std::strcmp(argv[1], "--local-auth-child") == 0 &&
        (std::strcmp(argv[3], "accept") == 0 || std::strcmp(argv[3], "expire") == 0))
    {
        return NetServerConfigurationTest::authClient(argv[2], std::strcmp(argv[3], "accept") == 0);
    }
    if (argc == 4 && std::strcmp(argv[1], "--server-stop-child") == 0)
    {
        return NetServerStopTest::child(std::strcmp(argv[2], "node") == 0, std::strcmp(argv[3], "unwind") == 0);
    }
    const LibraryTestCase cases[] = {
        {1, false, Help},
        {2, false, Reject},
        {3, true, []() { return Lifetime(nullptr); }},
        {4, false, NetServerConfigurationTest::resourceBounds},
        {5, false, []() { return NetGatewayNodeWireTest::discovery() ? 0 : 1; }},
        {6, false, []() { return NetServerConfigurationTest::serviceInput() ? 0 : 1; }},
        {7, false, []() { return NetServerConfigurationTest::signerFailure() ? 0 : 1; }},
        {8, false, []() { return NetServerConfigurationTest::pathAliases() ? 0 : 1; }},
        {9, true, []() { return NetServerConfigurationTest::authWindow() ? 0 : 1; }},
        {10, false, NetServerConfigurationTest::nodePools},
        {11, false, NetServerConfigurationTest::nodeLocal},
        {12, false, NetServerConfigurationTest::legacyRouter},
        {13, false, NetServerConfigurationTest::legacyLocal},
        {14, false, NetServerConfigurationTest::receiver},
        {15, false, NetServerConfigurationTest::configFreeze},
        {16, false, NetServerConfigurationTest::taskCopy},
        {17, false, []() { return NetGatewayNodeWireTest::normalClose() ? 0 : 1; }},
        {18, false, []() { return NetGatewayNodeWireTest::errorClose() ? 0 : 1; }},
        {19, false, []() { return NetGatewayNodeWireTest::pendingDeadline() ? 0 : 1; }},
        {20, false, []() { return NetGatewayNodeWireTest::drain(false, 0) ? 0 : 1; }},
        {21, false, []() { return NetGatewayNodeWireTest::drain(false, 1) && NetGatewayNodeWireTest::drain(false, 3) ? 0 : 1; }},
        {22, false, []() { return NetGatewayNodeWireTest::drain(false, 2) ? 0 : 1; }},
        {23, false, []() { return NetGatewayNodeWireTest::drain(true, 0) ? 0 : 1; }},
        {24, false, []() { return NetGatewayNodeWireTest::drain(true, 1) && NetGatewayNodeWireTest::drain(true, 3) ? 0 : 1; }},
        {25, false, []() { return NetGatewayNodeWireTest::drain(true, 2) ? 0 : 1; }},
        {26, false, []() { return NetGatewayNodeWireTest::directory() ? 0 : 1; }},
        {27, false, []() { return NetGatewayNodeWireTest::serviceCapacity() ? 0 : 1; }},
        {28, false, []() { return NetGatewayNodeWireTest::budgets() ? 0 : 1; }},
        {29, false, []() { return NetGatewayNodeWireTest::discoveryClock() ? 0 : 1; }},
        {30, false, []() { return NetGatewayNodeWireTest::listenerStop() ? 0 : 1; }},
        {31, false, []() { return NetGatewayNodeWireTest::membership() ? 0 : 1; }},
        {32, false, []() { return NetGatewayNodeWireTest::reservations() ? 0 : 1; }},
        {33, false, []() { return NetGatewayNodeWireTest::loadPrecision() ? 0 : 1; }},
        {34, false, []() { return NetGatewayNodeWireTest::openCapacity() ? 0 : 1; }},
        {35, true, []() { return Lifetime("revoke"); }},
        {36, true, []() { return Lifetime("ready-output"); }},
        /** 核对默认处理及三种宿主状态下的真实断管输出与完整收尾
        @return 原场景及所有新增阶段均通过时0
        */
        {37, true, []() {
            bool passed = Lifetime("closed-reader") == 0;
            for (const std::string& stage : {"closed-reader", "stopped-reader", "errors-reader"})
            {
#ifdef _WIN32
                const std::vector<std::string> modes = {"custom"};
#else
                const std::vector<std::string> modes = {"custom", "blocked", "pending", "default-pending"};
#endif
                for (const std::string& mode : modes)
                {
                    const int status = Lifetime((stage + "-" + mode).c_str());
                    passed = status == 0 && passed;
                }
            }
            return passed ? 0 : 1;
        }},
        {38, true, []() {
            const int early = Lifetime("early-signal");
            const int worker = Lifetime("worker-signal");
            return early == 0 && worker == 0 ? 0 : 1;
        }},
        {39, true, []() { return Lifetime("early-marker"); }},
        {40, true, []() { return Lifetime("host-isolation"); }},
        {41, true, []() { return Lifetime("stop-query"); }},
        {42, false, []() {
            std::string output;
            const int status = PlatformTest::runDesktopProcess({CSystem::currentExecutablePathUtf8(), "--command-host-child"}, 30, output);
            return status == 0 && output.find("Cannot acquire gateway process lease") != std::string::npos &&
                output.find("GATEWAY_READY") == std::string::npos ? 0 : 1;
        }},
        {43, true, []() {
            const int legacy = Lifetime("worker-before-ready-v2");
            const int node = Lifetime("worker-before-ready-v3");
            return legacy == 0 && node == 0 ? 0 : 1;
        }},
        {44, false, []() { return NetGatewayNodeWireTest::controlStall() ? 0 : 1; }},
        {45, false, []() { return NetGatewayNodeWireTest::recordStall() ? 0 : 1; }},
        {46, true, NetServerStopTest::run},
        {47, false, NetServerLeaseTest::qualification},
        {48, false, NetServerLeaseTest::generations},
        {49, false, NetServerLeaseTest::recovery},
        {50, false, NetServerLeaseTest::replacement},
        {51, false, NetServerLeaseTest::deadline},
        {52, false, NetServerLeaseTest::stopping},
        {53, false, NetServerLeaseTest::storage},
        {55, false, NetServerLeaseTest::lateReplacement},
        {56, false, NetServerLeaseTest::commitDeadline},
        {57, false, NetServerLeaseTest::missingStorage},
        {58, false, NetServerLeaseTest::callerPid}
    };
    return LibraryCaseSelection::run(argc, argv, cases);
}
catch (const std::exception& error)
{
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}