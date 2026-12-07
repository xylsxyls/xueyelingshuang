#include "NetClientSenderLaunchTest.h"
#include "NetClientControlAtomicTest.h"
#include "NetClientManagerTest.h"
#include "NetClientBridgeTest.h"
#include "NetClientSessionDrainTest.h"
#include "NetClientTestHost.h"
#include "NetClientStopTest.h"
#include "NetClientGuardOwnedTest.h"
#include "NetClientGuardUseTest.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <string>
#include <vector>
#include "PlatformTest/PlatformTestAPI.h"
#include <cstdio>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <thread>
#include "../../NetClientManager/NetClientManager/NetClientGatewayLifetime.h"
#include "ProcessWork/ProcessWorkAPI.h"
#include <memory>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#define CHECK_TEST(expr) do { if (!(expr)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); return 1; } } while (false)

/** 调用同目录的管理进程，分别传递参数并限制单次运行时间
@param [in] name 同目录的被测程序基名
@param [in] arguments 命令行选项
@param [out] output 标准输出和错误输出
@return 进程退出码，启动或超时错误为1
*/
static int Run(const char* name, const std::vector<std::string>& arguments, std::string& output)
{
    if (std::strcmp(name, "--fixture-manager") == 0)
    {
        const int code = NetClientControlAtomicTest::runManagerFixture(arguments, output);
        std::printf("%s", output.c_str());
        return code;
    }
    std::string program = CSystem::currentExecutablePathUtf8();
    program.erase(program.find_last_of("/\\") + 1);
    const bool fixture = std::strcmp(name, "--fixture-manager") == 0 || std::strcmp(name, "--fixture-guard") == 0;
    program += name;
#ifdef _WIN32
    program += ".exe";
#endif
    std::vector<std::string> command(1, fixture ? CSystem::currentExecutablePathUtf8() : program);
    if (fixture)
    {
        command.push_back(name);
    }
    command.insert(command.end(), arguments.begin(), arguments.end());
    const int code = PlatformTest::runDesktopProcess(command, 30, output);
    std::printf("%s", output.c_str());
    return code;
}

/** 在独立Manager宿主验证当前任务收到协作停止，关闭不再执行后续业务任务
@param [in] loop true模拟循环任务，false模拟有限任务
@return run和uninit两条真实关闭路径及独占文件清理均符合预期时0
*/
static int TaskShutdown(bool loop)
{
    const std::string token = CSystem::uuid(0);
    if (token.empty())
    {
        return 1;
    }
    const std::string directory = CSystem::joinPath(CSystem::canonicalPathUtf8(".", false, true),
        "NetClientTaskStop-" + token);
#ifdef _WIN32
    const std::wstring wide = CStringManager::Utf8ToUnicode(directory);
    if (!CreateDirectoryW(wide.c_str(), nullptr))
#else
    if (mkdir(directory.c_str(), 0700) != 0)
#endif
    {
        return 1;
    }
    bool passed = true;
    for (const std::string& mode : {std::string("run"), std::string("uninit")})
    {
        const std::string cache = CSystem::joinPath(directory, mode + ".cache");
        std::string output;
        const int code = Run("--fixture-manager",
            {"--fixture-owned-task-stop", loop ? "loop" : "finite", mode, cache}, output);
        const bool removed = !CSystem::DirOrFileExist(cache) || CSystem::deleteFile(cache.c_str());
        passed = code == 0 && removed && output.find("result=PASS") != std::string::npos &&
            output.find("result=FAIL") == std::string::npos && passed;
    }
#ifdef _WIN32
    const bool removed = RemoveDirectoryW(wide.c_str()) != FALSE;
#else
    const bool removed = rmdir(directory.c_str()) == 0;
#endif
    return removed && passed ? 0 : 1;
}

/** 核对 Guard 统一公共命令入口及不允许混用的生命周期命令
@return 帮助公开默认常驻、覆盖及使用登记释放/强制结束，非法组合在启动前拒绝时0
*/
static int GuardCommands()
{
    std::string output;
    CHECK_TEST(Run("NetClientManagerGuard1.2", {"--help"}, output) == 0 &&
        output.find("NetClientManagerGuard") != std::string::npos &&
        output.find("--replace") != std::string::npos &&
        output.find("--stop") != std::string::npos &&
        output.find("--destroy") != std::string::npos &&
        output.find("--detach") != std::string::npos &&
        output.find("--protocol=3") != std::string::npos);
    const std::vector<std::vector<std::string>> invalid = {
        {"--stop", "--replace"},
        {"--stop", "--destroy"},
        {"--stop", "--detach"},
        {"--destroy", "--detach"},
        {"--replace", "--replace"},
        {"--stop", "--stop"},
        {"--stop", "--protocol=3"},
        {"--help", "--stop"},
        {"--watch-parent=1"}
    };
    for (const std::vector<std::string>& arguments : invalid)
    {
        output.clear();
        CHECK_TEST(Run("NetClientManagerGuard1.2", arguments, output) == 2 &&
            output.find("CLIENT_GATEWAY_READY") == std::string::npos &&
            output.find("CLIENT_GATEWAY_STOPPED") == std::string::npos);
    }
    return 0;
}

/** 验证真正执行的程序公开了预期的命令行配置
@return 全部通过为0
*/
static int Help()
{
    std::string output;
    CHECK_TEST(Run("NetClientManager1.2", {"--help"}, output) == 0 && output.find("NetClientManager") != std::string::npos &&
        output.find("Guard-owned") != std::string::npos && output.find("--guard-birth") != std::string::npos &&
        output.find("--launch") != std::string::npos);
    CHECK_TEST(Run("NetClientManagerGuard1.2", {"--help"}, output) == 0 &&
        output.find("--protocol=3") != std::string::npos && output.find("--cache-file") != std::string::npos);
    return 0;
}

/** 检查参数验证不会误入服务启动路径
@return 全部通过为0
*/
static int Reject()
{
    std::string text;
    for (const std::vector<std::string>& arguments : std::vector<std::vector<std::string>>{
        {"--legacy"}, {"--protocol=3", "--port=0"}, {"--protocol=3", "--authority=unused"},
        {"--guard-pid=0", "--guard-birth=1", "--launch=1"}})
    {
        CHECK_TEST(Run("NetClientManager1.2", arguments, text) == 2 &&
            text.find("Missing or invalid Guard launch identity") != std::string::npos &&
            text.find("CLIENT_GATEWAY_STARTED") == std::string::npos);
    }
    for (const std::vector<std::string>& arguments : std::vector<std::vector<std::string>>{
        {"--legacy"}, {"--protocol=3", "--port=0"}, {"--protocol=3", "--authority=unused"},
        {"--protocol=9"}, {"--protocol=3", "--port=65536"}})
    {
        CHECK_TEST(Run("NetClientManagerGuard1.2", arguments, text) == 2 &&
            text.find("CLIENT_GATEWAY_BOUND") == std::string::npos);
    }
#ifndef _WIN32
    CHECK_TEST(Run("NetClientManagerGuard1.2", {"--install-autostart"}, text) == 2);
#endif
    return 0;
}

/** 只在回环地址短时运行本次进程，输出目录使用独占 UUID，完成后清理
@param [in] signal 工作线程在初始化时接收 SIGTERM 时为 true
@param [in] embedded 同一宿主连续运行两代并确认各自的守护退出
@param [in] timed 观察 5 毫秒运行时限和 400 毫秒监督等待时为 true
@param [in] admission 在独立宿主检查任务接纳失败回滚及同PID重试时true
@return 生命周期事件符合预期且清理完成为 0
*/
static int Lifetime(bool signal = false, bool timed = false, bool embedded = false, bool admission = false)
{
    const std::string root = CSystem::GetEnvironment("XUEYELINGSHUANG");
    const std::string token = CSystem::uuid(0);
    CHECK_TEST(!token.empty());
    const std::string directory = CSystem::joinPath(root.empty() ? "." : CSystem::joinPath(root, "src/temp"), "NetClientManagerTest-" + token);
#ifdef _WIN32
    const std::wstring wideDirectory = CStringManager::Utf8ToUnicode(directory);
    CHECK_TEST(!wideDirectory.empty() && CreateDirectoryW(wideDirectory.c_str(), nullptr));
#else
    CHECK_TEST(mkdir(directory.c_str(), 0700) == 0);
#endif
    const std::string cache = CSystem::joinPath(directory, "nodes.cache");
    std::string text;
    std::vector<std::string> args = {"--protocol=3", "--address=127.0.0.1", "--port=1",
        "--seeds=127.0.0.1:1", "--cache-file=" + cache, "--run-for-ms=700"};
    if (signal)
    {
        args.insert(args.begin(), "--fixture-worker-signal");
    }
    if (timed)
    {
        args.insert(args.begin(), "--fixture-short-run");
    }

    if (admission)
    {
        args = {"--fixture-task-reject", cache};
    }
    int code = 0;
    if (embedded)
    {
        for (const std::string& port : {std::string("1"), std::string("2")})
        {
            std::string generation;
            const int current = Run("--fixture-manager", {"--fixture-completed-reinit", cache, port}, generation);
            if (current != 0 || generation.find("COMPLETED_MANAGER_REINIT_REJECTED") == std::string::npos)
            {
                code = 1;
            }
            text += generation;
        }
        if (code == 0)
        {
            text += "EMBEDDED_GENERATIONS_OK";
        }
    }
    else
    {
        code = Run("--fixture-manager", args, text);
    }
    const size_t ready = text.find("CLIENT_GATEWAY_STARTED pid=");
    const size_t stopped = text.find("CLIENT_GATEWAY_STOPPED");
    const bool cacheRemoved = !CSystem::DirOrFileExist(cache) || CSystem::deleteFile(cache.c_str());
#ifdef _WIN32
    const bool directoryRemoved = RemoveDirectoryW(wideDirectory.c_str()) != FALSE;
#else
    const bool directoryRemoved = rmdir(directory.c_str()) == 0;
#endif
    CHECK_TEST(cacheRemoved && directoryRemoved);
    CHECK_TEST(code == 0 && stopped != std::string::npos);
    if (admission)
    {
        CHECK_TEST(ready < stopped && text.find("TASK_ADMISSION_ROLLBACK_OK", stopped) != std::string::npos &&
            text.find("CLIENT_GATEWAY_STARTED pid=", ready + 1) == std::string::npos &&
            text.find("_REUSED") == std::string::npos);
        return 0;
    }
    if (embedded)
    {
        const size_t second = text.find("CLIENT_GATEWAY_STARTED pid=", stopped + 1);
        CHECK_TEST(ready < stopped && second != std::string::npos && text.find("CLIENT_GATEWAY_STOPPED", second) != std::string::npos);
        CHECK_TEST(text.find("EMBEDDED_GENERATIONS_OK", second) != std::string::npos && text.find("_REUSED") == std::string::npos);
        return 0;
    }
    if (signal)
    {
        CHECK_TEST(ready == std::string::npos && text.find("FIXTURE_CLIENT_WORKER_SIGNALED", stopped) != std::string::npos);
    }
    else
    {
        if (timed)
        {
            CHECK_TEST(text.find("FIXTURE_CLIENT_READY_DEADLINE", stopped) != std::string::npos);
        }
        const std::string prefix = "FIXTURE_CLIENT_PID=";
        const size_t marker = text.find(prefix);
        CHECK_TEST(marker < ready && ready < stopped);
        const size_t begin = marker + prefix.size(), end = text.find_first_of("\r\n", begin);
        const std::string child = text.substr(begin, end - begin);
        CHECK_TEST(!child.empty() && child[0] != '0' && child.find_first_not_of("0123456789") == std::string::npos);
        CHECK_TEST(text.substr(ready, text.find_first_of("\r\n", ready) - ready) == "CLIENT_GATEWAY_STARTED pid=" + child);
        CHECK_TEST(text.find("CLIENT_GATEWAY_STARTED pid=", ready + 1) == std::string::npos);
    }
    return 0;
}

/** 逐个独立子进程覆盖正常输出和三种关闭读端，POSIX另覆盖宿主信号状态
@return 全部实际生命周期、信号保持、退出码及独占缓存清理均符合预期时0
*/
static int OutputLifecycle()
{
    const std::string token = CSystem::uuid(0);
    CHECK_TEST(!token.empty());
    const std::string directory = CSystem::joinPath(".", "NetClientOutput-" + token);
#ifdef _WIN32
    const std::wstring wide = CStringManager::Utf8ToUnicode(directory);
    CHECK_TEST(!wide.empty() && CreateDirectoryW(wide.c_str(), nullptr));
    const int modes = 1;
#else
    CHECK_TEST(mkdir(directory.c_str(), 0700) == 0);
    const int modes = 4;
#endif
    bool passed = true;
    for (int stage = 0; stage != 4; ++stage)
    {
        for (int mode = 0; mode != modes; ++mode)
        {
            const std::string cache = CSystem::joinPath(directory, CStringManager::Format("cache-%d-%d", stage, mode));
            std::string text;
            const int code = Run("--fixture-manager", {"--fixture-output", std::to_string(stage), std::to_string(mode), cache}, text);
            const std::string marker = CStringManager::Format("CLIENT_OUTPUT_OK stage=%d signal=%d result=%d", stage, mode, stage == 0 ? 0 : 1);
            const size_t offset = text.find(marker);
            const bool cleaned = !CSystem::DirOrFileExist(cache) || CSystem::deleteFile(cache.c_str());
            passed = passed && code == 0 && cleaned && offset != std::string::npos &&
                text.find(marker, offset + marker.size()) == std::string::npos &&
                text.find("CLIENT_OUTPUT_FAILED") == std::string::npos;
            if (stage == 0)
            {
                const size_t ready = text.find("CLIENT_GATEWAY_STARTED pid=");
                passed = passed && ready != std::string::npos && text.find("CLIENT_GATEWAY_STOPPED", ready) < offset;
            }
        }
    }
#ifdef _WIN32
    const bool removed = RemoveDirectoryW(wide.c_str()) != FALSE;
#else
    const bool removed = rmdir(directory.c_str()) == 0;
#endif
    CHECK_TEST(removed && passed);
    return 0;
}

/** 通过独有的测试宿主验证停止标记为新文件，与缓存相互独立
@return 冲突配置在就绪前拒绝，独立配置正常退出，临时目录清理完成时为 0
*/
static int StopMarker()
{
    const std::string token = CSystem::uuid(0);
    CHECK_TEST(!token.empty());
    const std::string directory = CSystem::joinPath(".", "NetClientStopMarker-" + token);
#ifdef _WIN32
    const std::wstring wide = CStringManager::Utf8ToUnicode(directory);
    CHECK_TEST(!wide.empty() && CreateDirectoryW(wide.c_str(), nullptr));
#else
    CHECK_TEST(mkdir(directory.c_str(), 0700) == 0);
#endif
    const std::string cache = CSystem::joinPath(directory, "cache");
    std::string longPathOutput;
    const int longPathCode = Run("--fixture-manager", {"--protocol=3", "--run-for-ms=700",
        "--address=127.0.0.1", "--port=1", "--cache-file=" + std::string(4060, 'x')}, longPathOutput);
    bool passed = longPathCode == 2 && (longPathOutput.find("CLIENT_GATEWAY_STARTED") == std::string::npos && longPathOutput.find("invalid client gateway configuration") != std::string::npos);
    passed = CSystem::compareDirectoryIdentityUtf8(directory, directory + "/.") == 1 &&
        CSystem::compareDirectoryIdentityUtf8(directory, ".") == 0 &&
        CSystem::compareDirectoryIdentityUtf8(directory, cache) == -1 && passed;
#ifdef _WIN32
    // 用不存在的本地日志父目录截断在CreateProcessW之前，验证规范UNC能通过程序路径校验。
    uint32_t uncPid = 1;
    uint64_t uncMonitor = 1;
    const std::string missingLog = CSystem::canonicalPathUtf8(directory + "/no-such-parent/out.log", false, true);
    const uint32_t uncError = CSystem::startCapturedProcess("//localhost/GatewayTestShare/not-launched.exe",
        {}, missingLog, uncPid, uncMonitor);
    passed = uncError == ERROR_PATH_NOT_FOUND && uncPid == 0 && uncMonitor == 0 && passed;
#endif
    for (const std::string &stop : {directory, cache})
    {
        std::string text;
        const int code = Run("--fixture-manager", {"--protocol=3", "--run-for-ms=700",
            "--address=127.0.0.1", "--port=1", "--cache-file=" + cache, "--stop-file=" + stop}, text);
        passed = passed && code == 2 && (text.find("CLIENT_GATEWAY_STARTED") == std::string::npos && text.find("invalid client gateway configuration") != std::string::npos);
    }
    // 缓存会按需创建父目录，停止标记不得占用任何待建祖先；预检不得创建这些目录。
    for (const std::string &relative : {"new/nodes.cache", "new/deeper/nodes.cache", "new/../new/nodes.cache"})
    {
        const std::string pending = CSystem::joinPath(directory, relative);
        std::string text;
        const int code = Run("--fixture-manager", {"--protocol=3", "--run-for-ms=700",
            "--address=127.0.0.1", "--port=1", "--cache-file=" + pending,
            "--stop-file=" + CSystem::joinPath(directory, "new")}, text);
        passed = code == 2 && (text.find("CLIENT_GATEWAY_STARTED") == std::string::npos && text.find("invalid client gateway configuration") != std::string::npos) &&
            CSystem::canonicalPathUtf8(CSystem::joinPath(directory, "new"), true).empty() && passed;
    }
    // 相似前缀不是同一个目录项，独立停止文件与待建缓存目录仍可正常使用。
    for (const std::string &relative : {"new/nodes.cache", "new//nodes.cache"})
    {
        std::string nestedOutput;
        const int nested = Run("--fixture-manager", {"--protocol=3", "--run-for-ms=700",
            "--address=127.0.0.1", "--port=1", "--cache-file=" + CSystem::joinPath(directory, relative),
            "--stop-file=" + CSystem::joinPath(directory, "new-other")}, nestedOutput);
        passed = nested == 0 && nestedOutput.find("CLIENT_GATEWAY_STARTED") != std::string::npos &&
            CSystem::canonicalPathUtf8(CSystem::joinPath(directory, "new"), true).empty() && passed;
    }
#ifdef _WIN32
    // 缓存及其临时项不能借同目录停止文件作为数据流宿主。
    {
        std::string text;
        const std::string marker = CSystem::joinPath(directory, "gateway.stop");
        const int code = Run("--fixture-manager", {"--protocol=3", "--run-for-ms=700",
            "--address=127.0.0.1", "--port=1", "--cache-file=" + marker + ":cache",
            "--stop-file=" + marker}, text);
        passed = code == 2 && (text.find("CLIENT_GATEWAY_STARTED") == std::string::npos && text.find("invalid client gateway configuration") != std::string::npos) &&
            !CSystem::fileExists(CStringManager::Utf8ToUnicode(marker)) && passed;
    }
    {
        const std::string pending = CSystem::joinPath(directory, "absent/nodes.cache:part");
        std::string text;
        const int code = Run("--fixture-manager", {"--protocol=3", "--run-for-ms=700",
            "--address=127.0.0.1", "--port=1", "--cache-file=" + pending,
            "--stop-file=" + CSystem::joinPath(directory, "independent.stop")}, text);
        passed = code == 2 && text.find("invalid client gateway configuration") != std::string::npos &&
            CSystem::canonicalPathUtf8(CSystem::joinPath(directory, "absent"), true).empty() && passed;
    }
    // 待建目录项的实际短名尚未确定，启动校验保留可能的 DOS 短名拼写。
    const char* pendingNames[] = {"LongDirectory/nodes.cache", "LongDirectory/deeper/nodes.cache",
        "LongDirectory/nodes.cache", "nodes.cache", "LO~ABCDirectory/nodes.cache"};
    const char* aliases[] = {"LONGDI~1", "LONGDI~1", "LOAB12~1", "NODES~1.CAC", "LO~ABC~1"};
    for (size_t index = 0; index < sizeof(aliases) / sizeof(aliases[0]); ++index)
    {
        std::string text;
        const int code = Run("--fixture-manager", {"--protocol=3", "--run-for-ms=700",
            "--address=127.0.0.1", "--port=1", "--cache-file=" + CSystem::joinPath(directory, pendingNames[index]),
            "--stop-file=" + CSystem::joinPath(directory, aliases[index])}, text);
        passed = code == 2 && (text.find("CLIENT_GATEWAY_STARTED") == std::string::npos && text.find("invalid client gateway configuration") != std::string::npos) &&
            CSystem::canonicalPathUtf8(CSystem::joinPath(directory, "LongDirectory"), true).empty() && passed;
    }
    // 已有缓存的异步更新仍创建临时目录项，不能跳过同目录短名保护。
    const std::string existingCache = CSystem::joinPath(directory, "nodes.cache");
    intptr_t cacheHandle = CSystem::openFileHandle(existingCache.c_str(), 2);
    if (cacheHandle == -1)
    {
        passed = false;
    }
    else
    {
        passed = CSystem::closeFileHandle(&cacheHandle) && passed;
        for (const std::string& marker : {"NODESC~1.ABC", "NOAB12~1.DEF", "NODE~1.~1"})
        {
            std::string text;
            const int code = Run("--fixture-manager", {"--protocol=3", "--run-for-ms=700",
                "--address=127.0.0.1", "--port=1", "--cache-file=" + existingCache,
                "--stop-file=" + CSystem::joinPath(directory, marker)}, text);
            passed = code == 2 && (text.find("CLIENT_GATEWAY_STARTED") == std::string::npos && text.find("invalid client gateway configuration") != std::string::npos) && passed;
        }
        passed = CSystem::deleteFile(CStringManager::Utf8ToUnicode(existingCache)) && passed;
    }
    // 波浪号并不一律非法；只有可表示系统自动短名的停止标记才被保留。
    for (const std::string& marker : {"LONGDI~A", "LongDirectory~1.stop"})
    {
        std::string text;
        const int code = Run("--fixture-manager", {"--protocol=3", "--run-for-ms=700",
            "--address=127.0.0.1", "--port=1", "--cache-file=" + CSystem::joinPath(directory, "LongDirectory/nodes.cache"),
            "--stop-file=" + CSystem::joinPath(directory, marker)}, text);
        passed = code == 0 && text.find("CLIENT_GATEWAY_STARTED") != std::string::npos && passed;
    }
    const std::string markers = CSystem::joinPath(directory, "markers");
    const std::wstring wideMarkers = CStringManager::Utf8ToUnicode(markers);
    if (!CreateDirectoryW(wideMarkers.c_str(), nullptr))
    {
        passed = false;
    }
    else
    {
        std::string text;
        const int code = Run("--fixture-manager", {"--protocol=3", "--run-for-ms=700",
            "--address=127.0.0.1", "--port=1", "--cache-file=" + CSystem::joinPath(directory, "LongDirectory/nodes.cache"),
            "--stop-file=" + CSystem::joinPath(markers, "LONGDI~1")}, text);
        passed = code == 0 && text.find("CLIENT_GATEWAY_STARTED") != std::string::npos && passed;
        passed = RemoveDirectoryW(wideMarkers.c_str()) != FALSE && passed;
    }
#endif
    // 先用真实目录项取得本卷的期望，再分别检查已存在及尚不存在时的大小写拼写。
    const std::string lower = CSystem::joinPath(directory, "\xc3\xa4-nodes.cache");
    const std::string upper = CSystem::joinPath(directory, "\xc3\x84-NODES.cache");
    intptr_t probe = CSystem::openFileHandle(lower.c_str(), 2);
    if (probe == -1)
    {
        passed = false;
    }
    else
    {
        const bool closed = CSystem::closeFileHandle(&probe);
#ifdef _WIN32
        const bool same = GetFileAttributesW(CStringManager::Utf8ToUnicode(upper).c_str()) != INVALID_FILE_ATTRIBUTES;
#else
        struct stat entry = {};
        const bool same = lstat(upper.c_str(), &entry) == 0;
#endif
        passed = closed && passed;
        for (const bool exists : {true, false})
        {
            if (!exists && !CSystem::deleteFile(CStringManager::Utf8ToUnicode(lower)))
            {
                passed = false;
                break;
            }
            std::string text;
            const int code = Run("--fixture-manager", {"--protocol=3", "--run-for-ms=700",
                "--address=127.0.0.1", "--port=1", "--cache-file=" + lower, "--stop-file=" + upper}, text);
            const bool ready = text.find("CLIENT_GATEWAY_STARTED") != std::string::npos;
            passed = (same ? code == 2 && !ready : code == 0 && ready) && passed;
        }
        std::string distinctOutput;
        const int distinct = Run("--fixture-manager", {"--protocol=3", "--run-for-ms=700",
            "--address=127.0.0.1", "--port=1", "--cache-file=" + lower, "--stop-file=" + upper + "-other"}, distinctOutput);
        passed = distinct == 0 && distinctOutput.find("CLIENT_GATEWAY_STARTED") != std::string::npos && passed;
        // 独立拼写的成功用例可能已经写入自己的缓存。
#ifdef _WIN32
        const bool remains = GetFileAttributesW(CStringManager::Utf8ToUnicode(lower).c_str()) != INVALID_FILE_ATTRIBUTES;
#else
        const bool remains = lstat(lower.c_str(), &entry) == 0;
#endif
        if (remains && !CSystem::deleteFile(CStringManager::Utf8ToUnicode(lower)))
        {
            passed = false;
        }
    }
#ifdef _WIN32
    const bool removed = RemoveDirectoryW(wide.c_str()) != FALSE;
#else
    const bool removed = rmdir(directory.c_str()) == 0;
#endif
    return passed && removed ? 0 : 1;
}

#ifdef _WIN32
/** 运行 Guard 测试宿主，验证当前生产参数解析在打开控制页前拒绝非法业务身份及内部参数
@return 测试宿主的各项退出码符合预期时返回 0，否则返回非零
*/
static int GuardArguments()
{
    std::string output;
    const char* numeric[] = {"--business-pid=", "--business-identity=", "--registration=", "--epoch="};
    for (const char* prefix : numeric)
    {
        for (const std::string& value : {"", "0", "-1", "+1", " 1", "1 ", "12x", "18446744073709551616"})
        {
            CHECK_TEST(Run("--fixture-guard", {std::string(prefix) + value}, output) == 2);
        }
    }
    for (const std::string& value : {"", "0:1", "1:0", "1", ":1", "1:", "1:2:3", "+1:2",
        "1:+2", "1: 2", "2147483648:1", "1:18446744073709551616"})
    {
        CHECK_TEST(Run("--fixture-guard", {"--daemon", "--epoch=1", "--startup-command=" + value}, output) == 2);
    }
    std::string seeds = "--seeds=127.0.0.1:1";
    for (unsigned port = 2; seeds.size() <= 4096; ++port)
    {
        seeds += ",127.0.0.1:" + std::to_string(port);
    }
    const std::vector<std::vector<std::string>> invalid = {
        {"--detach", "--business-pid=2147483648", "--business-identity=1", "--registration=1"},
        {"--business-pid=1", "--business-identity=1", "--request-id=a/b"},
        {"--business-pid=1", "--business-identity=1", "--request-id=" + std::string(129, 'a')},
        {"--replace", "--protocol=3", seeds},
        {"--business-pid=4294967296", "--business-identity=1", "--request-id=x"},
        {"--business-pid=1"}, {"--business-identity=1"}, {"--request-id=x"},
        {"--stop"}, {"--detach"}, {"--stop", "--business-pid=1", "--business-identity=1"},
        {"--stop", "--business-pid=1", "--business-identity=1", "--registration=1", "--request-id=x"},
        {"--replace", "--registration=1"}, {"--daemon"}, {"--bootstrap"},
        {"--daemon", "--epoch=1", "--epoch=2"},
        {"--daemon", "--epoch=1", "--business-pid=1"},
        {"--daemon", "--epoch=1", "--destroy"},
        {"--bootstrap", "--epoch=1"}, {"--epoch=1"},
        {"--business-pid=1", "--business-pid=2"},
        {"--business-identity=1", "--business-identity=2"},
        {"--request-id=x", "--request-id=y"},
        {"--stop", "--registration=1", "--registration=2"},
        {"--watch-parent=1"}, {"--background"}, {"--supervised"},
        {"--startup-command=1:1"},
        {"--daemon", "--epoch=1", "--startup-command=1:1", "--startup-command=1:1"}
    };
    for (const auto& arguments : invalid)
    {
        CHECK_TEST(Run("--fixture-guard", arguments, output) == 2 &&
            output.find("CLIENT_GATEWAY_BOUND") == std::string::npos);
    }
    return 0;
}

/** 在独立宿主线程观察私有消息和退出码，生命周期窗口只处理属于本窗口的消息
@return 两次 poll 均保留宿主消息，退出只通知一次时返回 0
*/
static int GuardHostMessages()
{
    int result = 1;
    std::thread owner([&result]() {
        NetClientGatewayLifetime lifetime;
        unsigned stops = 0;
        if (!lifetime.init([&stops]() { ++stops; })) { return; }
        const UINT custom = WM_APP + 71;
        MSG message = {};
        if (!PostThreadMessageW(GetCurrentThreadId(), custom, 31, 47) || !lifetime.poll() ||
            !PeekMessageW(&message, nullptr, custom, custom, PM_REMOVE) || message.message != custom ||
            message.wParam != 31 || message.lParam != 47) { return; }
        PostQuitMessage(79);
        if (!lifetime.poll() && !lifetime.poll() && stops == 1 &&
            PeekMessageW(&message, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE) && message.message == WM_QUIT &&
            message.wParam == 79) { result = 0; }
    });
    owner.join();
    return result;
}

/** 读取实际PE文件的可选头并验证子系统
@param [in] executable 正式产物或控制台反例的完整路径
@return 头部有效且选择 Windows GUI 子系统时返回 true
*/
bool ClientTestGuiImage(const std::string& executable)
{
    std::vector<uint8_t> bytes;
    if (!CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(executable), 64 * 1024 * 1024, bytes) ||
        bytes.size() < 64 || bytes[0] != 'M' || bytes[1] != 'Z') { return false; }
    uint32_t offset = 0;
    std::memcpy(&offset, &bytes[60], sizeof(offset));
    if (offset > bytes.size() - 64 || bytes.size() - offset < 94 ||
        std::memcmp(&bytes[offset], "PE\0\0", 4) != 0) { return false; }
    const uint16_t optionalSize = bytes[offset + 20] | (uint16_t(bytes[offset + 21]) << 8);
    const uint16_t magic = bytes[offset + 24] | (uint16_t(bytes[offset + 25]) << 8);
    return optionalSize >= 70 && optionalSize <= bytes.size() - offset - 24 &&
        (magic == 0x10b || magic == 0x20b) && bytes[offset + 92] == IMAGE_SUBSYSTEM_WINDOWS_GUI && bytes[offset + 93] == 0;
}

/** 验证同目录独立 Guard 可执行文件的真实入口，不取得正式监督租约
@return 正式GUI产物、帮助成功、非法身份拒绝及缺Manager产物提前失败均满足时0
*/
static int GuardExecutable()
{
    const std::string manager = CSystem::joinPath(CSystem::GetName(CSystem::currentExecutablePathUtf8(), 4),
        "NetClientManager1.2.exe");
    CHECK_TEST(CSystem::fileExists(CStringManager::Utf8ToUnicode(manager)));
    const std::string guard = CSystem::joinPath(CSystem::GetName(manager, 4), "NetClientManagerGuard1.2.exe");
    CHECK_TEST(ClientTestGuiImage(manager) && ClientTestGuiImage(guard) && !ClientTestGuiImage(CSystem::currentExecutablePathUtf8()));
    std::string output;
    CHECK_TEST(Run("NetClientManager1.2", {"--watch-parent=1"}, output) == 2 &&
        output.find("Missing or invalid Guard launch identity") != std::string::npos);
    CHECK_TEST(Run("NetClientManagerGuard1.2", {"--help"}, output) == 0 &&
        output.find("--replace") != std::string::npos && output.find("--registration") != std::string::npos);
    for (const std::string& value : {"", "0", "-1", "12x", "2147483648", "42949672960"})
    {
        CHECK_TEST(Run("NetClientManagerGuard1.2", {"--watch-parent=" + value}, output) == 2);
    }
    for (const std::vector<std::string>& options : std::vector<std::vector<std::string>>{
        {"--background"}, {"--daemon"}, {"--daemon", "--destroy"}, {"--replace", "--supervised"},
        {"--stop"}, {"--stop", "--replace"}, {"--business-pid=4294967296"},
        {"--business-pid=2147483647", "--business-identity=0", "--request-id=dead"}})
    {
        CHECK_TEST(Run("NetClientManagerGuard1.2", options, output) == 2 &&
            output.find("CLIENT_GATEWAY_BOUND") == std::string::npos);
    }
    // Guard必须拥有伴随Manager产物；缺件在打开控制页或创建进程前失败。
    const std::string token = CSystem::uuid(0);
    CHECK_TEST(!token.empty());
    const std::string owned = CSystem::joinPath(CSystem::GetName(manager, 4), "guard-layout-" + token);
    const std::wstring directory = CStringManager::Utf8ToUnicode(owned);
    CHECK_TEST(CreateDirectoryW(directory.c_str(), nullptr));
    const std::string host = CSystem::joinPath(owned, "NetClientManagerGuard1.2.exe");
    const std::wstring hostPath = CStringManager::Utf8ToUnicode(host);
    const bool copied = CopyFileW(CStringManager::Utf8ToUnicode(guard).c_str(), hostPath.c_str(), TRUE) != FALSE;
    const int layout = copied ? PlatformTest::runDesktopProcess({host, "--protocol=3", "--address=127.0.0.1", "--port=1",
        "--cache-file=" + CSystem::joinPath(owned, "nodes.cache")}, 15, output) : -1;
    const bool untouched = CSystem::findFilePath(owned, 3).size() == (copied ? 1U : 0U);
    const bool fileRemoved = !copied || DeleteFileW(hostPath.c_str());
    const bool cleaned = RemoveDirectoryW(directory.c_str()) != FALSE;
    CHECK_TEST(layout == 1 && untouched && fileRemoved && cleaned &&
        output.find("CLIENT_GATEWAY_BOUND") == std::string::npos);
    return 0;
}

/** 验证当前Guard拥有Manager、正常退出不恢复，以及两种协议的完整路径回放
@return 真实进程生命周期及当前Supervisor连续恢复参数核对均通过时0
*/
static int GuardLifetime()
{
    CHECK_TEST(NetClientControlAtomicTest::guardNormalExit() == 0);
    std::string text;
    CHECK_TEST(Run("--fixture-manager", {"--fixture-path-replay"}, text) == 0 &&
        text.find("FIXTURE_CLIENT_GUARD_REPLAY") != std::string::npos);
    return 0;
}
#endif

/** 按稳定编号选择用例，返回库测试调度器的退出码
@param [in] argc 参数个数
@param [in] argv 命令行参数
@return 全部通过为0，断言失败为1，参数错误为2
*/
int main(int argc, char** argv)
try
{
    if (argc >= 2 && (std::strcmp(argv[1], "--actual-guard-child") == 0 ||
        std::strncmp(argv[1], "--guard-pid=", 12) == 0))
    {
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments))
        {
            return 2;
        }
        const bool guard = arguments[0] == "--actual-guard-child";
        if (guard)
        {
            arguments.erase(arguments.begin());
        }
        return NetClientControlAtomicTest::supervisorProcessEntry(guard, arguments);
    }
    if (argc == 6 && std::strcmp(argv[1], "--actual-manager-child") == 0)
    {
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments) || arguments.size() != 5)
        {
            return 2;
        }
        return NetClientControlAtomicTest::managerAuthorizationChild(arguments[1], arguments[2], arguments[3], arguments[4]);
    }
    if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "--job-child") == 0)
    {
        return NetClientControlAtomicTest::jobChildEntry(argv[2], argc == 4 ? argv[3] : "");
    }
    if (argc == 4 && std::strcmp(argv[1], "--owned-child") == 0)
    {
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments) || arguments.size() != 3)
        {
            return 2;
        }
        return NetClientControlAtomicTest::ownedChildEntry(arguments[1], arguments[2]);
    }
    if (argc == 7 && std::strcmp(argv[1], "--stop-commit-child") == 0)
    {
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments) || arguments.size() != 6) { return 2; }
        return NetClientControlAtomicTest::stopCommitChild(
            arguments[1], arguments[2], arguments[3], arguments[4], arguments[5]);
    }
    if (argc == 6 && std::strcmp(argv[1], "--guard-death-child") == 0)
    {
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments) || arguments.size() != 5) { return 2; }
        return NetClientControlAtomicTest::guardDeathChild(arguments[1], arguments[2], arguments[3], arguments[4]);
    }
    if (argc == 4 && std::strcmp(argv[1], "--manual-guard-command") == 0)
    {
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments) || arguments.size() != 3) { return 2; }
        return NetClientControlAtomicTest::manualGuardCommandChild(arguments[1], arguments[2]);
    }
    if (argc == 3 && std::strcmp(argv[1], "--supervisor-child") == 0)
    {
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments) || arguments.size() != 2)
        {
            return 2;
        }
        return NetClientControlAtomicTest::supervisorChild(arguments[1]);
    }
    if (argc == 4 && std::strcmp(argv[1], "--snapshot-child") == 0)
    {
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments) || arguments.size() != 3 ||
            arguments[2].size() != 1 || arguments[2][0] < '0' || arguments[2][0] > '2')
        {
            return 2;
        }
        return NetClientControlAtomicTest::snapshotChild(arguments[1], static_cast<uint32_t>(arguments[2][0] - '0'));
    }
    if (argc == 5 && std::strcmp(argv[1], "--atomic-control-child") == 0)
    {
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments) || arguments.size() != 4 ||
            (arguments[3] != "0" && arguments[3] != "1" && arguments[3] != "2"))
        {
            return 2;
        }
        return NetClientControlAtomicTest::child(arguments[1], arguments[2],
            static_cast<uint32_t>(arguments[3][0] - '0'));
    }
    if (argc == 5 && std::strcmp(argv[1], "--sender-use-business") == 0)
    {
        if (!NetClientSenderLaunchSystem::staticSdk()) { return 2; }
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments) || arguments.size() != 4 ||
            arguments[1].empty() || arguments[1].size() > 10 ||
            arguments[1].find_first_not_of("0123456789") != std::string::npos ||
            (arguments[3] != "0" && arguments[3] != "1"))
        {
            return 2;
        }
        const int32_t parent = CStringManager::StrToInt(arguments[1]);
        return parent > 0 ? NetClientGuardUseTest::senderBusiness(static_cast<uint32_t>(parent),
            arguments[2], arguments[3] == "0" ? 0 : 1) : 2;
    }
    if (argc == 3 && std::strcmp(argv[1], "--guard-use-business") == 0)
    {
        const std::string parent(argv[2]);
        if (parent.empty() || parent.size() > 10 || parent.find_first_not_of("0123456789") != std::string::npos)
        {
            return 2;
        }
        const int32_t pid = CStringManager::StrToInt(parent);
        return pid > 0 ? NetClientGuardUseTest::business(static_cast<uint32_t>(pid)) : 2;
    }
    if (argc == 4 && std::strcmp(argv[1], "--client-stop-child") == 0)
    {
        const std::string kind(argv[2]), mode(argv[3]);
        if ((kind != "session" && kind != "opaque") || (mode != "normal" && mode != "unwind")) { return 2; }
        return NetClientStopTest::child(kind == "opaque", mode == "unwind");
    }
    if (argc == 2 && std::strcmp(argv[1], "--bridge-cleanup-child") == 0)
    {
        CSystem::Sleep(30000);
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--client-session-drain-child") == 0)
    {
        const std::string parentText(argv[2]);
        if (parentText.empty() || parentText.find_first_not_of("0123456789") != std::string::npos)
        {
            return 2;
        }
        const int32_t parent = CStringManager::StrToInt(parentText);
        return parent > 0 ? NetClientSessionDrainTest::childMain(static_cast<uint32_t>(parent)) : 2;
    }
    if (argc >= 2 && (std::strcmp(argv[1], "--fixture-manager") == 0 || std::strcmp(argv[1], "--fixture-guard") == 0))
    {
        return RunNetClientTestHost(argc, argv, std::strcmp(argv[1], "--fixture-guard") == 0);
    }

    const LibraryTestCase cases[] = {
        {1, false, Help},
        {2, false, Reject},
        /** 运行独立管理器的正常就绪与定时退出场景
        @return 场景完整通过时 0，否则为非零错误码
        */
        {3, true, []() { return Lifetime(); }},
#ifdef _WIN32
        {4, false, GuardArguments},
        {5, true, GuardLifetime},
#endif
        {6, true, NetClientBridgeTest::toTcp},
        {7, true, NetClientBridgeTest::toLocal},
        {8, true, NetClientBridgeTest::duplexToTcp},
        {9, true, NetClientBridgeTest::duplexToLocal},
        /** 运行工作线程初始化期间提交停止信号的场景
        @return 场景完整通过时 0，否则为非零错误码
        */
        {10, true, []() { return Lifetime(true); }},
        {11, false, TestClientSessionPools},
        {12, false, TestClientDialPools},
        {13, false, TestClientHandshakeLimits},
        /** 运行就绪后短期限及等待上限核对场景
        @return 场景完整通过时 0，否则为非零错误码
        */
        {14, true, []() { return Lifetime(false, true); }},
        {15, false, TestClientConfigure},
        {16, false, TestClientConfigureHooks},
        {17, false, TestClientRuntimeBudgets},
        {18, false, TestClientTaskWait},
        {20, false, StopMarker},
        {21, false, TestClientFileCapabilities},
        {22, false, TestClientMonotonicClock},
#ifdef _WIN32
        {23, false, TestClientWatchdogClock},
        {24, false, GuardExecutable},
#endif
        {25, false, TestClientSessionDrain},
        {26, true, NetClientSessionDrainTest::run},
        {27, false, NetClientBridgeTest::deadlineContract},
        {28, true, NetClientBridgeTest::cleanupContract},
        {29, true, NetClientSessionDrainTest::cleanupContract},
        {30, true, NetClientStopTest::run},
        {31, false, TestClientProcessingDeadlines},
#ifdef _WIN32
        {32, true, []() { return Lifetime(false, false, true); }},
        {33, false, GuardHostMessages},
        {34, false, TestClientGuardOwned},
        {35, true, NetClientBridgeTest::guardRecovery},
#endif
        /** 独立宿主验证实际任务池拒绝接纳后清理并成功重新启动
        @return 失败回滚及重试各项断言通过时0
        */
        {36, true, []() { return Lifetime(false, false, false, true); }},
        {37, true, OutputLifecycle},
        {47, false, GuardCommands},
        {48, true, NetClientGuardUseTest::destroyInUse},
        {51, true, NetClientGuardUseTest::concurrentRegistration},
        {52, true, NetClientGuardUseTest::businessExit},
        {55, true, NetClientGuardUseTest::replacementBindings},
        {53, true, NetClientGuardUseTest::stopThenDetach},
        {56, true, NetClientGuardUseTest::detachThenStop},
        {57, true, NetClientGuardUseTest::bothDetach},
        {58, true, NetClientGuardUseTest::bothStop},
        {59, true, NetClientGuardUseTest::lateRelease},
        /** 有限任务执行中关闭，等待当前工作完成并拒绝执行排队业务
        @return run和uninit两种真实关闭路径满足预期时0
        */
        {60, true, []() { return TaskShutdown(false); }},
        /** 循环任务收到停止后进入清理，清理未完成时管理器不得返回
        @return run和uninit两种真实关闭路径满足预期时0
        */
        {61, true, []() { return TaskShutdown(true); }},
        {64, false, TestClientPreStoppedTask},
        // detachFirst选择本用例固定的业务操作顺序，返回实际SDK及生命周期判定。
        {65, true, []() { return NetClientGuardUseTest::senderLifecycle(false); }},
        {66, true, []() { return NetClientGuardUseTest::senderLifecycle(true); }},
        {67, false, NetClientControlAtomicTest::basic},
        {68, true, NetClientControlAtomicTest::contention},
        {69, true, NetClientControlAtomicTest::publication},
        {70, true, NetClientControlAtomicTest::creation},

        {71, false, NetClientControlAtomicTest::rejection},
        {72, false, NetClientControlAtomicTest::snapshotBasic},
        {73, false, NetClientControlAtomicTest::snapshotCorruption},
        {74, true, NetClientControlAtomicTest::snapshotContention},
        {75, true, NetClientControlAtomicTest::bootIdentity},
        {76, false, NetClientControlAtomicTest::registrySemantics},
        {77, false, NetClientControlAtomicTest::registryFormat},
        {78, false, NetClientControlAtomicTest::registryStartup},
        {79, true, NetClientControlAtomicTest::supervisor},
        {80, true, NetClientControlAtomicTest::ownedChild},
        {81, true, NetClientControlAtomicTest::grantArguments},
        {82, true, NetClientControlAtomicTest::managerAuthorization},
        {83, true, NetClientControlAtomicTest::guardAuthorization},
        {84, true, NetClientControlAtomicTest::guardRecovery},
        {85, true, NetClientControlAtomicTest::guardReplacement},
        {86, true, NetClientControlAtomicTest::guardNormalExit},
        {87, true, NetClientControlAtomicTest::bindingObservation},
        // 固定服务模式及故障阶段，只调用一次公开connect。
        {88, true, []() { return NetClientGuardUseTest::senderWaiting(false, 0); }},
        // 固定服务模式及故障阶段，只调用一次公开connect。
        {89, true, []() { return NetClientGuardUseTest::senderWaiting(true, 0); }},
        // 固定服务模式及故障阶段，只调用一次公开connect。
        {90, true, []() { return NetClientGuardUseTest::senderWaiting(false, 1); }},
        // 固定服务模式及故障阶段，只调用一次公开connect。
        {91, true, []() { return NetClientGuardUseTest::senderWaiting(true, 1); }},
        // 固定服务模式及故障阶段，只调用一次公开connect。
        {92, true, []() { return NetClientGuardUseTest::senderWaiting(false, 2); }},
        // 固定服务模式及故障阶段，只调用一次公开connect。
        {93, true, []() { return NetClientGuardUseTest::senderWaiting(true, 2); }},
        // 实际等待态关闭监听者抛异常后，同一通道仍可创建下一代。
        {94, true, []() { return NetClientGuardUseTest::senderWaiting(false, 3); }},
        {95, false, TestClientDialFailureLifecycle},
        {96, false, NetClientGuardUseTest::senderColdDirect},
        {97, false, NetClientGuardUseTest::senderColdService},
        {98, true, NetClientGuardUseTest::senderSmallPerformance},
#ifdef _WIN32
        {99, true, NetClientGuardUseTest::senderWaitPerformance},
        {100, true, NetClientGuardUseTest::serverControlIsolation},
#endif
        {101, true, NetClientControlAtomicTest::manualGuardRegistration},
        {102, true, NetClientControlAtomicTest::guardDeathDuringCommand},
#ifdef _WIN32
        {103, false, NetClientControlAtomicTest::publicationSharing},
#endif
        {104, true, NetClientControlAtomicTest::guardReplacementDuringCommand},
        {105, true, NetClientControlAtomicTest::stopCommitThenDetach},
        {106, true, NetClientGuardUseTest::concurrentReplacement},
        {107, false, NetClientControlAtomicTest::registryStartupAcknowledgement},
        {108, false, NetClientSenderLaunchSystem::deferredMonitorCleanup},
        {109, true, NetClientGuardUseTest::externalManualLifecycle},
#ifdef _WIN32
        {110, true, NetClientGuardUseTest::externalSnapshotRestart},
#endif
    };
    if (NetClientSenderLaunchSystem::staticSdk()) { return LibraryCaseSelection::run(argc, argv, cases); }
    // 真实动态 SDK 的控制模块位于共享库，无法借用 EXE 中的隔离 Guard 查找器。
    // 单独保留可验证的动态库用例；指定静态夹具编号时参数解析会明确拒绝。
    std::vector<LibraryTestCase> sharedCases;
    for (const LibraryTestCase& entry : cases)
    {
        const bool needsStatic = entry.id == 65 || entry.id == 66 || entry.id == 109 || entry.id == 110 ||
            (entry.id >= 88 && entry.id <= 94) || (entry.id >= 96 && entry.id <= 100);
        if (!needsStatic) { sharedCases.push_back(entry); }
    }
    std::fputs("Shared SDK suite: cases 65-66, 88-94, 96-100 and 109-110 require the static SDK fixture.\n", stderr);
    return PlatformTest::runCases(argc, argv, sharedCases.size(), sharedCases.data(),
        [](void* context, size_t index, bool& stress) -> unsigned {
            const LibraryTestCase& entry = static_cast<LibraryTestCase*>(context)[index];
            stress = entry.stress;
            return entry.id;
        },
        [](void* context, size_t index) -> int { return static_cast<LibraryTestCase*>(context)[index].run(); });
}
catch (const std::exception& error)
{
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}