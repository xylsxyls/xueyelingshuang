#include "CDumpTest.h"
#include "CDump/CDumpAPI.h"
#include "PlatformTest/PlatformTestAPI.h"
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#if defined(__APPLE__) || defined(__ANDROID__)
#define CDUMP_TEST_POSIX_REPORT
#include <cstdlib>
#include <dirent.h>
#include <signal.h>
#include <unistd.h>
#endif
#if defined(_WIN32) || defined(CDUMP_TEST_POSIX_REPORT) || (defined(__linux__) && defined(__GLIBC__) && !defined(__EMSCRIPTEN__))
#include <atomic>
#include <thread>
#endif
#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
// 仅测试程序编入私有副本，便于模拟 DbgHelp 返回失败并检查调用次序。
#define InstallWindowsDump InstallIsolatedWindowsDump
#include "../../CDump/CDump/src/mdump.cpp"
#undef InstallWindowsDump
#elif defined(__linux__) && defined(__GLIBC__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <dirent.h>
#include <signal.h>
#include <stdint.h>
#include <sys/resource.h>
#if defined(__aarch64__)
#include <sys/syscall.h>
#endif
#include <sys/wait.h>
#include <unistd.h>
#endif

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #test); return 1; } } while (false)

#if defined(_WIN32) || defined(CDUMP_TEST_POSIX_REPORT) || (defined(__linux__) && defined(__GLIBC__) && !defined(__EMSCRIPTEN__))
/** 同时发起有效和无效的首次注册，保留各个线程的实际结果
@param [in] first 第一组使用的有效目录
@param [in] second 第二组使用的有效目录
@return 唯一成功者来自第一组返回0、第二组返回1，线程启动失败或结果不符返回-1
*/
static int RegisterConcurrently(const std::string& first, const std::string& second)
{
    const unsigned count = 8;
    const std::string invalid(512, 'x');
    const std::string* const directories[] = {&invalid, &second, &first, &second};
    std::thread workers[count];
    bool results[count] = {};
    std::atomic<unsigned> ready(0);
    std::atomic<bool> start(false);
    unsigned created = 0;
    try
    {
        for (; created < count; ++created)
        {
            const unsigned index = created;
            workers[index] = std::thread([&, index]() {
                ready.fetch_add(1);
                while (!start.load())
                {
                    std::this_thread::yield();
                }
                const std::string& directory = *directories[index % 4];
                results[index] = directory.empty() ? CDump::declareDumpFile() : CDump::declareDumpFile(directory);
            });
        }
    }
    catch (...)
    {
        // 仍要放行并回收已经启动的线程。
    }
    while (ready.load() < created)
    {
        std::this_thread::yield();
    }
    start.store(true);
    for (unsigned i = 0; i < created; ++i)
    {
        workers[i].join();
    }
    if (created != count)
    {
        return -1;
    }
    int winner = -1;
    for (unsigned i = 0; i < count; ++i)
    {
        if (results[i])
        {
            if (winner != -1 || i % 4 == 0)
            {
                return -1;
            }
            winner = static_cast<int>(i % 2);
        }
    }
    return winner;
}
#endif

#if defined(CDUMP_TEST_POSIX_REPORT) || (defined(__linux__) && defined(__GLIBC__) && !defined(__EMSCRIPTEN__))
/** 读取信号报告头，检查原因码和非零指令地址
@param [in,out] in 当前日志输入流
@param [in] number 预期的信号编号
@param [out] actualCode 需要核对原因码时传入，允许为空
@return 报告头完整且符合预期时返回 true
*/
static bool ReadSignalHeader(std::istream& in, int number, int* actualCode = nullptr)
{
    std::string line;
    if (!std::getline(in, line) || line != "signalNum = " + std::to_string(number) ||
        !std::getline(in, line) || line.compare(0, 10, "si_code = ") != 0)
    {
        return false;
    }
    int code = 0;
    std::istringstream reason(line.substr(10));
    if (!(reason >> code) || !reason.eof() ||
        !std::getline(in, line) || line.compare(0, 7, "pc = 0x") != 0)
    {
        return false;
    }
    if (actualCode)
    {
        *actualCode = code;
    }
    unsigned long long address = 0;
    std::istringstream pc(line.substr(7));
    return (pc >> std::hex >> address) && pc.eof() && address != 0;
}
#endif

#ifdef CDUMP_TEST_POSIX_REPORT
// 仅由原信号处理器写入，分别验证三参数和单参数转发。
static volatile sig_atomic_t s_receivedAbort = 0, s_receivedBus = 0;
static void ReceiveAbort(int number, siginfo_t* info, void* context)
{
    s_receivedAbort = number == SIGABRT && info && info->si_signo == number && context;
}
static void ReceiveBus(int number)
{
    s_receivedBus = number == SIGBUS;
}

/** 在可写目录竞争注册，验证真实信号的报告、原处理器转发和忽略处置。移动端无需派生子进程。 */
static int RegisterAndReport()
{
    const char* base = std::getenv("TMPDIR");
#ifdef __ANDROID__
    const char* fallback = ".";
#else
    const char* fallback = "/tmp";
#endif
    std::string dir = std::string(base && *base ? base : fallback) + "/CDumpTest-XXXXXX";
    CHECK(mkdtemp(&dir[0]));
    struct sigaction action = {}, oldAbort = {}, oldBus = {}, oldSegv = {};
    sigemptyset(&action.sa_mask);
    action.sa_sigaction = ReceiveAbort;
    action.sa_flags = SA_SIGINFO;
    CHECK(sigaction(SIGABRT, &action, &oldAbort) == 0);
    action.sa_handler = ReceiveBus;
    action.sa_flags = 0;
    CHECK(sigaction(SIGBUS, &action, &oldBus) == 0);
    action.sa_handler = SIG_IGN;
    CHECK(sigaction(SIGSEGV, &action, &oldSegv) == 0);
    bool ok = !CDump::declareDumpFile(std::string(".\0x", 3)) &&
        !CDump::declareDumpFile(dir + "/absent") &&
        RegisterConcurrently(dir, dir) >= 0 && !CDump::declareDumpFile(dir);
    struct sigaction current = {};
    ok = ok && sigaction(SIGSEGV, nullptr, &current) == 0 && current.sa_handler == SIG_IGN &&
        raise(SIGABRT) == 0 && s_receivedAbort && raise(SIGBUS) == 0 && s_receivedBus;
    sigaction(SIGABRT, &oldAbort, nullptr);
    sigaction(SIGBUS, &oldBus, nullptr);
    sigaction(SIGSEGV, &oldSegv, nullptr);
    unsigned abortLogs = 0, busLogs = 0;
    DIR* entries = opendir(dir.c_str());
    if (!entries)
    {
        return 1;
    }
    while (dirent* entry = readdir(entries))
    {
        std::string name = entry->d_name;
        if (name == "." || name == "..")
        {
            continue;
        }
        const std::string file = dir + "/" + name;
        std::ifstream input(file.c_str());
        if (ReadSignalHeader(input, SIGABRT))
        {
            ++abortLogs;
        }
        else
        {
            input.clear();
            input.seekg(0);
            if (ReadSignalHeader(input, SIGBUS))
            {
                ++busLogs;
            }
            else
            {
                ok = false;
            }
        }
        input.close();
        ok = name.compare(0, 10, "core-file_") == 0 && name.size() > 4 &&
            name.substr(name.size() - 4) == ".log" && ok;
        if (unlink(file.c_str()) != 0)
        {
            ok = false;
        }
    }
    closedir(entries);
    CHECK(rmdir(dir.c_str()) == 0 && ok && abortLogs == 1 && busLogs == 1);
    return 0;
}
#endif

/** 验证当前进程的一次性注册契约
@return 成功返回 0
*/
static int RegisterOnce()
{
#ifdef CDUMP_TEST_POSIX_REPORT
    return RegisterAndReport();
#elif defined(_WIN32) || (defined(__linux__) && defined(__GLIBC__) && !defined(__EMSCRIPTEN__))
    CHECK(!CDump::declareDumpFile(std::string(".\0ignored", 9)));
    CHECK(!CDump::declareDumpFile(std::string(512, 'x')));
#ifdef _WIN32
    char image[MAX_PATH] = {};
    const DWORD count = GetModuleFileNameA(nullptr, image, MAX_PATH);
    CHECK(count && count < MAX_PATH && !CDump::declareDumpFile(image));
#else
    CHECK(!CDump::declareDumpFile("/proc/self/exe"));
#endif
    CHECK(RegisterConcurrently("", "") >= 0 && !CDump::declareDumpFile("."));
#if defined(__linux__)
    struct sigaction installed = {};
    CHECK(sigaction(SIGABRT, nullptr, &installed) == 0 && installed.sa_handler != SIG_DFL && installed.sa_handler != SIG_IGN);
    CHECK(sigaction(SIGSEGV, nullptr, &installed) == 0 && installed.sa_handler != SIG_DFL && installed.sa_handler != SIG_IGN);
#endif
#else
    CHECK(!CDump::declareDumpFile() && !CDump::declareDumpFile("."));
#endif
    return 0;
}

#ifdef _WIN32
// 独占子进程用于检查转储身份的应用异常码
static const DWORD kTestException = 0xe0424242u;
// 子进程成功生成转储且第二组目录赢得注册时，单独报告给父进程。
static const int kAlternateDirectoryWon = 23;

// 白盒回调只读当前用例的私有目录，记录调用 DbgHelp 时报告是否已经可读。
static std::wstring s_probeDirectory;
static bool s_sawReport = false;
static BOOL WINAPI FailOptionalDump(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
    PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION)
{
    WIN32_FIND_DATAW item = {};
    HANDLE found = FindFirstFileW((s_probeDirectory + L"\\*.log").c_str(), &item);
    if (found != INVALID_HANDLE_VALUE)
    {
        FindClose(found);
        std::ifstream input((s_probeDirectory + L"\\" + item.cFileName).c_str());
        const std::string content((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        s_sawReport = content.find("Code: 0xe0424242\n") != std::string::npos;
    }
    return FALSE;
}

/** 在独立实现副本模拟 dump 写入失败，确认先写报告且只清理失败的 dump。 */
static int ReportBeforeDump()
{
    wchar_t temp[MAX_PATH] = {};
    const DWORD size = GetTempPathW(MAX_PATH, temp);
    CHECK(size && size < MAX_PATH);
    s_probeDirectory = std::wstring(temp) + L"CDumpTest-report-" + std::to_wstring(GetCurrentProcessId()) +
        L"-" + std::to_wstring(GetTickCount64());
    CHECK(CreateDirectoryW(s_probeDirectory.c_str(), nullptr));
    const std::wstring prefix = s_probeDirectory + L"\\probe";
    CHECK(prefix.size() + 55 < MAX_PATH);
    std::wmemcpy(s_prefix, prefix.c_str(), prefix.size() + 1);
    InterlockedExchange(&s_installClaimed, 2);
    s_writeDump = FailOptionalDump;
    EXCEPTION_RECORD record = {};
    CONTEXT context = {};
    RtlCaptureContext(&context);
    record.ExceptionCode = kTestException;
    EXCEPTION_POINTERS fault = {&record, &context};
    const LONG disposition = WriteDump(&fault);
    WIN32_FIND_DATAW item = {};
    HANDLE found = FindFirstFileW((s_probeDirectory + L"\\*.log").c_str(), &item);
    bool complete = false;
    if (found != INVALID_HANDLE_VALUE)
    {
        FindClose(found);
        const std::wstring path = s_probeDirectory + L"\\" + item.cFileName;
        std::ifstream input(path.c_str());
        const std::string content((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        complete = content.find("MiniDumpWriteDump: failed\n") != std::string::npos;
        input.close();
        DeleteFileW(path.c_str());
    }
    CHECK(RemoveDirectoryW(s_probeDirectory.c_str()) && s_sawReport && complete &&
        disposition == EXCEPTION_CONTINUE_SEARCH);
    return 0;
}

/** 向系统过滤器交付一次受控异常，本地 SEH 帧负责正常收尾
@return 系统过滤器成功完成转储时返回 0
*/
static int ExerciseFilter()
{
    const ULONG_PTR threadId = GetCurrentThreadId();
    LONG disposition = EXCEPTION_CONTINUE_SEARCH;
    __try
    {
        RaiseException(kTestException, 0, 1, &threadId);
    }
    __except ((disposition = UnhandledExceptionFilter(GetExceptionInformation())), EXCEPTION_EXECUTE_HANDLER)
    {
        return disposition == EXCEPTION_EXECUTE_HANDLER ? 0 : 2;
    }
    return 2;
}

/** 在转储目录表中核对实际异常流
@param [in] path 本次子进程输出的文件
@param [in] threadId 创建子进程时由系统报告的主线程 ID
@param [in] worker 是否预期来自工作线程
@param [out] programCounter 校验成功时取得转储中故障线程的指令地址
@return 签名、版本、线程、异常码及上下文均有效时返回 true
*/
static bool CheckDump(const std::wstring& path, DWORD threadId, bool worker, DWORD64& programCounter)
{
    std::ifstream input(path.c_str(), std::ios::binary);
    MINIDUMP_HEADER header = {};
    if (!input.read(reinterpret_cast<char*>(&header), sizeof(header)) ||
        header.Signature != MINIDUMP_SIGNATURE || LOWORD(header.Version) != MINIDUMP_VERSION)
    {
        return false;
    }
    input.seekg(header.StreamDirectoryRva);
    for (ULONG i = 0; i < header.NumberOfStreams; ++i)
    {
        MINIDUMP_DIRECTORY entry = {};
        if (!input.read(reinterpret_cast<char*>(&entry), sizeof(entry)))
        {
            return false;
        }
        if (entry.StreamType == ExceptionStream && entry.Location.DataSize >= sizeof(MINIDUMP_EXCEPTION_STREAM))
        {
            MINIDUMP_EXCEPTION_STREAM info = {};
            input.seekg(entry.Location.Rva);
            if (!input.read(reinterpret_cast<char*>(&info), sizeof(info)) ||
                (worker ? info.ThreadId == threadId : info.ThreadId != threadId) ||
                info.ExceptionRecord.ExceptionCode != kTestException || info.ExceptionRecord.NumberParameters != 1 ||
                info.ThreadId != info.ExceptionRecord.ExceptionInformation[0])
            {
                return false;
            }
            CONTEXT context = {};
#ifdef _WIN64
            const size_t required = offsetof(CONTEXT, Rip) + sizeof(context.Rip);
#else
            const size_t required = offsetof(CONTEXT, Eip) + sizeof(context.Eip);
#endif
            input.seekg(info.ThreadContext.Rva);
            if (info.ThreadContext.DataSize < required || !input.read(reinterpret_cast<char*>(&context), required))
            {
                return false;
            }
#ifdef _WIN64
            programCounter = context.Rip;
#else
            programCounter = context.Eip;
#endif
            return programCounter != 0;
        }
    }
    return false;
}

/** 启动本程序的独立转储子进程并在超时后回收
@param [in] directory 已存在的独占目录，无末尾分隔符
@param [in] worker 是否启动工作线程场景
@param [out] threadId 成功创建的子进程主线程 ID
@param [out] alternateWon 子进程报告的注册成功目录是否为 alternate
@return 子进程在规定时间内完成过滤器调用时返回 true
*/
static bool RunDumpChild(const std::wstring& directory, bool worker, DWORD& threadId, bool& alternateWon)
{
    wchar_t executable[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    if (!length || length >= MAX_PATH)
    {
        return false;
    }
    std::wstring command = L"\"";
    command += executable;
    command += worker ? L"\" --dump-worker" : L"\" --dump-main";
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child = {};
    if (!CreateProcessW(executable, &command[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
        directory.c_str(), &startup, &child))
    {
        return false;
    }
    threadId = child.dwThreadId;
    CloseHandle(child.hThread);
    const bool completed = WaitForSingleObject(child.hProcess, 20000) == WAIT_OBJECT_0;
    if (!completed)
    {
        TerminateProcess(child.hProcess, 2);
        WaitForSingleObject(child.hProcess, 5000);
    }
    DWORD code = 0;
    const bool reported = completed && GetExitCodeProcess(child.hProcess, &code);
    alternateWon = reported && worker && code == kAlternateDirectoryWon;
    CloseHandle(child.hProcess);
    return reported && (code == 0 || alternateWon);
}

/** 核对指定线程生成的转储、文本和输出目录并回收子进程文件
@param [in] worker 是否从 Unicode 工作目录启动工作线程场景
@return 两个同名文件的内容均匹配本次异常且完成清理时返回 0
*/
static int CheckDumpFiles(bool worker)
{
    wchar_t temp[MAX_PATH] = {};
    const DWORD length = GetTempPathW(MAX_PATH, temp);
    CHECK(length && length < MAX_PATH);
    const std::wstring dir = std::wstring(temp) + (worker ? L"CDumpTest \xD83D\xDE80-" : L"CDumpTest-") +
        std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    CHECK(CreateDirectoryW(dir.c_str(), nullptr));
    std::wstring output = dir + L"\\output";
    if (!CreateDirectoryW(output.c_str(), nullptr))
    {
        RemoveDirectoryW(dir.c_str());
        return 1;
    }
    std::wstring alternate = dir + L"\\alternate";
    if (!CreateDirectoryW(alternate.c_str(), nullptr))
    {
        RemoveDirectoryW(output.c_str());
        RemoveDirectoryW(dir.c_str());
        return 1;
    }
    DWORD threadId = 0;
    bool alternateWon = false;
    const bool completed = RunDumpChild(dir, worker, threadId, alternateWon);
    if (alternateWon)
    {
        output.swap(alternate);
    }
    WIN32_FIND_DATAW data = {};
    HANDLE search = FindFirstFileW((output + L"\\*").c_str(), &data);
    unsigned dumps = 0, logs = 0;
    std::wstring dumpStem, logStem;
    std::string logText;
    DWORD64 programCounter = 0;
    bool validDump = true, alternateEmpty = true, clean = true;
    if (search != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            {
                const std::wstring name = data.cFileName, file = output + L"\\" + name;
                if (name.size() > 4 && name.substr(name.size() - 4) == L".dmp")
                {
                    ++dumps;
                    dumpStem = name.substr(0, name.size() - 4);
                    validDump = CheckDump(file, threadId, worker, programCounter) && validDump;
                }
                if (name.size() > 4 && name.substr(name.size() - 4) == L".log")
                {
                    std::ifstream input(file.c_str());
                    logText.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
                    ++logs;
                    logStem = name.substr(0, name.size() - 4);
                }
                clean = DeleteFileW(file.c_str()) && clean;
            }
        } while (FindNextFileW(search, &data));
        clean = GetLastError() == ERROR_NO_MORE_FILES && clean;
        FindClose(search);
    }
    std::ostringstream firstFrame;
    firstFrame << "Call Stack:\n#0 0x" << std::hex << programCounter << '\n';

    // 子进程已经结束，此时新工作目录内出现的文件就是写错位置的证据
    search = FindFirstFileW((alternate + L"\\*").c_str(), &data);
    if (search != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            {
                alternateEmpty = false;
                clean = DeleteFileW((alternate + L"\\" + data.cFileName).c_str()) && clean;
            }
        } while (FindNextFileW(search, &data));
        FindClose(search);
    }
    clean = RemoveDirectoryW(alternate.c_str()) && clean;
    clean = RemoveDirectoryW(output.c_str()) && clean;
    clean = RemoveDirectoryW(dir.c_str()) && clean;
    CHECK(clean);
    CHECK(completed);
    CHECK(alternateEmpty);
    CHECK(dumps == 1 && logs == 1 && dumpStem == logStem);
    CHECK(validDump);
    CHECK(logText.find(firstFrame.str()) != std::string::npos);
    CHECK(logText.find("Code: 0xe0424242\n") != std::string::npos);
    CHECK(logText.find("MiniDumpWriteDump: OK\n") != std::string::npos);
    return 0;
}

/** 验证主线程转储
@return 文件和线程身份匹配时返回 0
*/
static int DumpFiles()
{
    return CheckDumpFiles(false);
}

/** 验证工作线程转储和相对目录的固定时机
@return 文件和线程身份匹配时返回 0
*/
static int WorkerDump()
{
    return CheckDumpFiles(true);
}
#elif defined(__linux__) && defined(__GLIBC__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
/** 核对连续帧号、非零地址、声明的帧数以及首帧所属的可执行映射
@param [in] file 本次子进程生成的原生日志路径
@param [in] number 子进程主动投递的信号
@param [in] asyncTag 是否模拟 Linux ARM64 异步标记故障
@return 信号、回溯和映射互相匹配时返回 true
*/
static bool CheckSignalLog(const std::string& file, int number, bool asyncTag)
{
    std::ifstream input(file.c_str());
    std::string line;
    int code = 0;
    if (!ReadSignalHeader(input, number, &code) || (asyncTag ? code != 8 : code > 0) || !std::getline(input, line))
    {
        return false;
    }
    const std::string prefix = "backtrace() returned ";
    int count = 0;
    if (line.compare(0, prefix.size(), prefix) != 0)
    {
        return false;
    }
    std::istringstream header(line.substr(prefix.size()));
    if (!(header >> count) || count <= 0 || count > 128 || line != prefix + std::to_string(count) + " addresses")
    {
        return false;
    }
    uintptr_t first = 0;
    for (int i = 0; i < count; ++i)
    {
        const std::string label = "#" + std::to_string(i) + " 0x";
        if (!std::getline(input, line) || line.compare(0, label.size(), label) != 0)
        {
            return false;
        }
        std::istringstream frame(line.substr(label.size()));
        uintptr_t pc = 0;
        if (!(frame >> std::hex >> pc) || !frame.eof() || pc == 0)
        {
            return false;
        }
        if (i == 0)
        {
            first = pc;
        }
    }
    while (std::getline(input, line) && line != "/proc/self/maps")
    {
        // 中间允许 glibc 输出平台相关的符号行
    }
    while (std::getline(input, line))
    {
        std::istringstream mapping(line);
        uintptr_t start = 0, end = 0;
        char dash = 0;
        std::string permissions;
        if (mapping >> std::hex >> start >> dash >> end >> permissions && dash == '-' &&
            permissions.size() >= 3 && permissions[2] == 'x' && start <= first && first < end)
        {
            return true;
        }
    }
    return false;
}

/** 在独立进程投递信号，核对日志与默认终止处置
@param [in] number SIGABRT 或 SIGSEGV
@param [in] asyncTag 为 true 时向自身投递 ARM64 的 SEGV_MTEAERR 原因码
@return 确认信号及堆栈帧且清理成功时返回 0
*/
static int CheckSignalExit(int number, bool asyncTag = false)
{
    const char* base = std::getenv("TMPDIR");
    std::string dir = std::string(base && *base ? base : "/tmp") + "/CDumpTest-XXXXXX";
    CHECK(mkdtemp(&dir[0]));
    const std::string output = dir + "/";
    const pid_t child = fork();
    if (child == 0)
    {
        const char* option = number == SIGABRT ? "--dump-child" : "--segv-child";
        execl("/proc/self/exe", "CDumpTest", asyncTag ? "--tag-child" : option,
            dir.c_str(), static_cast<char*>(nullptr));
        _exit(2);
    }
    int status = 0;
    bool completed = false;
    if (child > 0)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        pid_t waited;
        do
        {
            waited = waitpid(child, &status, WNOHANG);
            if (waited < 0 && errno != EINTR)
            {
                break;
            }
            completed = waited == child;
            if (!completed)
            {
                usleep(20000);
            }
        } while (!completed && std::chrono::steady_clock::now() < deadline);
        if (!completed && (waited == 0 || errno == EINTR))
        {
            kill(child, SIGKILL);
            while (waitpid(child, &status, 0) < 0 && errno == EINTR)
            {
                // 信号中断等待时继续回收本用例的子进程
            }
        }
    }
    bool valid = true;
    size_t logs = 0;
    DIR* entries = opendir(dir.c_str());
    if (entries)
    {
        while (dirent* entry = readdir(entries))
        {
            const std::string name = entry->d_name;
            if (name.compare(0, 10, "core-file_") == 0)
            {
                const std::string file = output + name;
                ++logs;
                valid = CheckSignalLog(file, number, asyncTag) && valid;
                valid = std::remove(file.c_str()) == 0 && valid;
            }
        }
        closedir(entries);
    }
    CHECK(rmdir(dir.c_str()) == 0 && completed && WIFSIGNALED(status) && WTERMSIG(status) == number && logs == 1 && valid);
    return 0;
}

/** 分别验证两个一次性处理器，避免第一个进程的默认处置影响下一项
@return 两个子进程的终止状态和诊断日志均正确时返回 0
*/
static int DumpFiles()
{
    CHECK(CheckSignalExit(SIGABRT) == 0);
    CHECK(CheckSignalExit(SIGSEGV) == 0);
#if defined(__aarch64__)
    CHECK(CheckSignalExit(SIGSEGV, true) == 0);
#endif
    return 0;
}
#endif

/** 按稳定编号运行；转储用例在独立子进程触发异常或信号
@param [in] argc 命令行参数个数
@param [in] argv 用例选项及对应参数
@return 全部选定用例通过时返回 0，失败返回非零
*/
int main(int argc, char** argv)
{
#ifdef _WIN32
    if (argc == 2 && (std::strcmp(argv[1], "--dump-main") == 0 || std::strcmp(argv[1], "--dump-worker") == 0))
    {
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
        const bool workerCase = std::strcmp(argv[1], "--dump-worker") == 0;
        const int winner = workerCase ? RegisterConcurrently("output\\", "alternate\\") :
            (CDump::declareDumpFile("output") ? 0 : -1);
        if (winner < 0 || !SetCurrentDirectoryW(winner == 0 ? L"alternate" : L"output") ||
            CDump::declareDumpFile("."))
        {
            return 2;
        }
        if (!workerCase)
        {
            return ExerciseFilter();
        }
        int result = 2;
        // 由真实工作线程交付异常，join 后读取该次调用的返回码
        std::thread worker([&result]() { result = ExerciseFilter(); });
        worker.join();
        return result == 0 && winner == 1 ? kAlternateDirectoryWon : result;
    }
#elif defined(__linux__) && defined(__GLIBC__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    if (argc == 3 && (std::strcmp(argv[1], "--dump-child") == 0 || std::strcmp(argv[1], "--segv-child") == 0
#if defined(__aarch64__)
        || std::strcmp(argv[1], "--tag-child") == 0
#endif
        ))
    {
        // 子进程交付一次信号。父进程核对终止原因，本用例只保留 CDump 报告。
        struct sigaction installed = {};
        const struct rlimit noCore = {0, 0};
        const int number = std::strcmp(argv[1], "--dump-child") == 0 ? SIGABRT : SIGSEGV;
        if (setrlimit(RLIMIT_CORE, &noCore) != 0 ||
            !CDump::declareDumpFile(argv[2]) || sigaction(number, nullptr, &installed) != 0 ||
            installed.sa_handler == SIG_DFL || installed.sa_handler == SIG_IGN)
        {
            return 2;
        }
#if defined(__aarch64__)
        if (std::strcmp(argv[1], "--tag-child") == 0)
        {
            // 只向本进程投递相同的 siginfo；无需 CPU 启用 MTE。
            siginfo_t event = {};
            event.si_signo = SIGSEGV;
            event.si_code = 8;
            return syscall(SYS_rt_sigqueueinfo, getpid(), SIGSEGV, &event) == 0 ? 0 : 2;
        }
#endif
        return raise(number) == 0 ? 0 : 2;
    }
#endif
    const LibraryTestCase cases[] = {{kRegisterOnce, false, RegisterOnce}
#if defined(_WIN32) || (defined(__linux__) && defined(__GLIBC__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__))
        , {kDumpFiles, true, DumpFiles}
#endif
#ifdef _WIN32
        , {kWorkerDump, true, WorkerDump}
        , {kReportFirst, true, ReportBeforeDump}
#endif
    };
    return LibraryCaseSelection::run(argc, argv, cases);
}