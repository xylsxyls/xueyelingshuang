#include "SemaphoreTestProcess.h"
#if defined(SEMAPHORE_TEST_HOST_LIBRARY) && !defined(_WIN32)
#include "SemaphoreTest.h"
#endif
#include "PlatformTest/PlatformTestAPI.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#ifdef _WIN32
#include <Windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <cstdlib>
#include <limits.h>
#include <dlfcn.h>
#include "Semaphore.h"
#ifndef SEMAPHORE_TEST_EXTERNAL_LAUNCH
#include <spawn.h>
#endif
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#ifndef SEMAPHORE_TEST_EXTERNAL_LAUNCH
extern char** environ;
#endif
#endif

#ifndef _WIN32
/** 解析函数实际所在的文件，移动宿主中可能是独立测试模块
@param [in] address 已加载模块内的函数地址
@return 可用于身份核对的规范路径，失败交给入口报告
*/
static std::string ModulePath(const void* address)
{
    Dl_info info = {};
    if (::dladdr(address, &info) == 0 || info.dli_fname == nullptr)
    {
        throw std::runtime_error("Cannot identify loaded test module");
    }
    // 父进程可能经相对路径启动，子进程使用绝对路径。两端归一为同一实际镜像。
    char canonical[PATH_MAX];
#ifdef __ANDROID__
    // 未解压的原生库由加载器直接从 APK 映射。只归一化容器路径，保留 ABI 和条目名。
    const std::string image(info.dli_fname);
    const size_t entry = image.rfind(".apk!/lib/");
    if (entry != std::string::npos)
    {
        if (::realpath(image.substr(0, entry + 4).c_str(), canonical) == nullptr)
        {
            throw std::runtime_error("Cannot resolve APK containing a test module");
        }
        return std::string(canonical) + image.substr(entry + 4);
    }
#endif
    if (::realpath(info.dli_fname, canonical) == nullptr)
    {
        throw std::runtime_error("Cannot resolve loaded module path");
    }
    return canonical;
}
#endif

/** 确定实际参与摘要的文件。Android 包内不同条目共用同一份完整 APK 摘要
@param [in] path 规范化后的模块路径
@return 模块所在的文件路径
*/
static std::string ImageFile(const std::string& path)
{
#ifdef __ANDROID__
    const size_t entry = path.rfind(".apk!/lib/");
    if (entry != std::string::npos)
    {
        return path.substr(0, entry + 4);
    }
#endif
    return path;
}

SemaphoreTestImage::SemaphoreTestImage() :
m_library(SemaphoreTestProcess::library()),
m_platform(SemaphoreTestProcess::library(true)),
m_program(SemaphoreTestProcess::executable())
{
    const std::string library = ImageFile(m_library);
    const std::string platform = ImageFile(m_platform);
    const std::string program = ImageFile(m_program);
    m_libraryHash = SemaphoreTestProcess::hash(library);
    m_platformHash = platform == library ? m_libraryHash : SemaphoreTestProcess::hash(platform);
    m_binary = program == library ? m_libraryHash :
        (program == platform ? m_platformHash : SemaphoreTestProcess::hash(program));
}

std::string SemaphoreTestProcess::library(bool platform)
{
#ifdef _WIN32
    // 静态库和导入库同名，误用导入库时普通函数也可能链接成功。检查当前进程真实加载的模块。
    HMODULE debug = ::GetModuleHandleA(platform ? "PlatformTestd.dll" : "Semaphored.dll");
    HMODULE release = ::GetModuleHandleA(platform ? "PlatformTest.dll" : "Semaphore.dll");
#ifdef STATIC_LIB
    if (debug != nullptr || release != nullptr)
    {
        throw std::runtime_error(platform ? "Static test loaded PlatformTest DLL" : "Static test loaded Semaphore DLL");
    }
    return executable();
#else
    if (debug != nullptr && release != nullptr)
    {
        throw std::runtime_error("Conflicting Debug and Release test DLLs");
    }
#ifdef _DEBUG
    HMODULE module = debug;
#else
    HMODULE module = release;
#endif
    char path[32768] = {};
    const DWORD length = module == nullptr ? 0 : ::GetModuleFileNameA(module, path, sizeof(path));
    if (length == 0 || length >= sizeof(path))
    {
        throw std::runtime_error("Cannot identify loaded test DLL");
    }
    return std::string(path, length);
#endif
#else
    // 静态链接时地址归属当前程序，动态链接时归属实际加载的库。
    const void* address = platform ? reinterpret_cast<const void*>(&PlatformTest::caseNumber) :
        reinterpret_cast<const void*>(&Semaphore::cleanupFailures);
    return ModulePath(address);
#endif
}

std::string SemaphoreTestProcess::peerIdentity()
{
    const SemaphoreTestImage image;
    return image.m_libraryHash + "-" + image.m_platformHash + "-" + image.m_binary;
}

#ifdef _WIN32
/** 为Windows命令行保留已检查参数中的反斜杠和引号
@param [in] argument 单个参数
@return 带引号的参数文本
*/
static std::string QuoteArgument(const std::string& argument)
{
    std::string quoted = "\"";
    size_t slashes = 0;
    for (size_t i = 0; i < argument.size(); ++i)
    {
        const char value = argument[i];
        if (value == '\\')
        {
            ++slashes;
            continue;
        }
        quoted.append(value == '"' ? slashes * 2 + 1 : slashes, '\\');
        quoted += value;
        slashes = 0;
    }
    quoted.append(slashes * 2, '\\');
    quoted += '"';
    return quoted;
}

/** 进程启动时读取一次固定频率，不在每次采样中重新查询
@return 有效频率或0，后者在调用入口报告时钟不可用
*/
static double ReadClockFrequency()
{
    LARGE_INTEGER frequency;
    return ::QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0 ?
        static_cast<double>(frequency.QuadPart) : 0.0;
}

// 所有工作线程启动前完成初始化，兼容不保证局部静态初始化线程安全的编译器。
static const double kClockFrequency = ReadClockFrequency();
#endif

double SemaphoreTestProcess::now()
{
#ifdef _WIN32
    LARGE_INTEGER value;
    if (kClockFrequency == 0 || !::QueryPerformanceCounter(&value))
    {
        throw std::runtime_error("QPC unavailable");
    }
    return static_cast<double>(value.QuadPart) * 1000 / kClockFrequency;
#else
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}

std::string SemaphoreTestProcess::executable()
{
#if defined(SEMAPHORE_TEST_HOST_LIBRARY) && !defined(_WIN32)
    // Android 的进程主镜像可能是系统运行时，不能代替含本次用例的 JNI 模块。
    return ModulePath(reinterpret_cast<const void*>(&SemaphoreTest::run));
#else
    char path[32768] = {};
#ifdef _WIN32
    const DWORD length = ::GetModuleFileNameA(nullptr, path, sizeof(path));
    if (length == 0 || length >= sizeof(path))
    {
        throw std::runtime_error("Executable path unavailable");
    }
#elif defined(__APPLE__)
    uint32_t length = sizeof(path);
    // 与 dladdr 所在模块使用相同的规范路径，避免经符号链接启动时误报为动态库。
    char canonical[PATH_MAX];
    if (::_NSGetExecutablePath(path, &length) != 0 || ::realpath(path, canonical) == nullptr)
    {
        throw std::runtime_error("Executable path unavailable");
    }
#else
    const ssize_t length = ::readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (length <= 0 || static_cast<size_t>(length) >= sizeof(path) - 1)
    {
        throw std::runtime_error("Executable path unavailable");
    }
#endif
#ifdef __APPLE__
    return canonical;
#else
    return path;
#endif
#endif
}

bool SemaphoreTestProcess::makeDirectory(const std::string& path, bool exclusive)
{
#ifdef _WIN32
    if (::CreateDirectoryA(path.c_str(), nullptr))
    {
        return true;
    }
    if (exclusive || ::GetLastError() != ERROR_ALREADY_EXISTS)
    {
        return false;
    }
    const DWORD attributes = ::GetFileAttributesA(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
    if (::mkdir(path.c_str(), 0700) == 0)
    {
        return true;
    }
    struct stat info = {};
    return !exclusive && errno == EEXIST && ::stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
#endif
}

std::string SemaphoreTestProcess::reportPath(const std::string& path)
{
#ifdef _WIN32
    if (path.empty())
    {
        return path;
    }
    // 文件调用与argv使用系统ANSI代码页，报告统一使用UTF-8。
    const int32_t wideSize = ::MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, path.c_str(), -1, nullptr, 0);
    if (wideSize <= 0)
    {
        throw std::runtime_error("Cannot decode native report path");
    }
    std::vector<wchar_t> wide(wideSize);
    if (::MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, path.c_str(), -1, &wide[0], wideSize) != wideSize)
    {
        throw std::runtime_error("Cannot decode native report path");
    }
    const int32_t bytes = ::WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, &wide[0], wideSize - 1,
        nullptr, 0, nullptr, nullptr);
    if (bytes <= 0)
    {
        throw std::runtime_error("Cannot encode UTF-8 report path");
    }
    std::string result(bytes, '\0');
    if (::WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, &wide[0], wideSize - 1, &result[0], bytes,
        nullptr, nullptr) != bytes)
    {
        throw std::runtime_error("Cannot encode UTF-8 report path");
    }
    return result;
#else
    return path;
#endif
}

bool SemaphoreTestProcess::reserveReport(const std::string& path)
{
#ifdef _WIN32
    HANDLE file = ::CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    return file != INVALID_HANDLE_VALUE && ::CloseHandle(file) != FALSE;
#else
    const int32_t descriptor = ::open(path.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
    return descriptor >= 0 && ::close(descriptor) == 0;
#endif
}

int32_t SemaphoreTestProcess::pollDelay(bool ended, double remaining)
{
    if (!(remaining > 0))
    {
        return -1;
    }
    if (ended)
    {
        return 0;
    }
    // 单次最多10毫秒，不足1纳秒也要交还调度。
    const int32_t nanos = remaining >= 10 ? 10000000 : static_cast<int32_t>(remaining * 1000000);
    return nanos > 0 ? nanos : 1;
}

#if !defined(_WIN32) && !defined(SEMAPHORE_TEST_EXTERNAL_LAUNCH)
/** 只回收由当前执行器持有的直接子进程。终止请求成功仍可能遇到长时间不可中断的系统调用。
@param [in] child 已发出终止请求或已观察到结束的直接子进程
@return 系统退出状态。五秒内无法回收时中止批次，不继续使用可能仍被写入的目录
*/
int32_t SemaphoreTestProcess::reapChild(int32_t child)
{
    const double started = SemaphoreTestProcess::now();
    for (;;)
    {
        int32_t status = 0;
        const pid_t reaped = ::waitpid(child, &status, WNOHANG);
        if (reaped == child)
        {
            return status;
        }
        const int32_t error = reaped < 0 ? errno : 0;
        const int32_t nanos = SemaphoreTestProcess::pollDelay(false, 5000 - (SemaphoreTestProcess::now() - started));
        if ((error != 0 && error != EINTR) || nanos <= 0)
        {
            std::fprintf(stderr, "Cannot reap test child errno=%d\n", error != 0 ? error : ETIMEDOUT);
            throw SemaphoreChildCleanupFailure{static_cast<uint32_t>(child)};
        }
        const struct timespec delay = {0, nanos};
        ::nanosleep(&delay, nullptr);
    }
}
#endif

int32_t SemaphoreTestProcess::run(
    const std::string& executable, const std::vector<std::string>& arguments, const std::string& log,
    uint32_t timeout, bool* started, bool nestedLeaf, std::ostream* progress, int32_t round,
    uint32_t* processId, SemaphoreChildOutcome* outcome)
{
    if (outcome != nullptr)
    {
        *outcome = SemaphoreChildOutcome::Facility;
    }
#if defined(_WIN32) || defined(SEMAPHORE_TEST_EXTERNAL_LAUNCH)
    (void)nestedLeaf;
#endif
    if (started != nullptr)
    {
        *started = false;
    }
    if (processId != nullptr)
    {
        *processId = 0;
    }
    // 两端都拒绝嵌入NUL，避免原生API悄悄截断实际执行的路径或参数。
    if (executable.find('\0') != std::string::npos || log.find('\0') != std::string::npos)
    {
        throw std::invalid_argument("NUL in process path");
    }
    for (size_t i = 0; i < arguments.size(); ++i)
    {
        if (arguments[i].find('\0') != std::string::npos)
        {
            throw std::invalid_argument("NUL in process argument");
        }
    }
    std::string key;
    if (progress != nullptr)
    {
        if (arguments.size() < 2 || arguments[0] != "--execute" || round <= 0)
        {
            throw std::invalid_argument("Expected a numbered case for batch progress");
        }
        key = arguments[1] + "_" + std::to_string(round);
        *progress << "plan_" << key << "=" << timeout << "ms " << reportPath(log) << std::endl;
    }
#ifdef _WIN32
    const double startTime = now();
    std::string command = QuoteArgument(executable);
    for (size_t i = 0; i < arguments.size(); ++i)
    {
        command += " " + QuoteArgument(arguments[i]);
    }
    std::vector<char> buffer(command.begin(), command.end());
    buffer.push_back(0);
    SECURITY_ATTRIBUTES security = {sizeof(security), nullptr, TRUE};
    HANDLE output = ::CreateFileA(
        log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &security, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (output == INVALID_HANDLE_VALUE)
    {
        if (outcome != nullptr && ::GetLastError() == ERROR_FILE_EXISTS)
        {
            *outcome = SemaphoreChildOutcome::ExistingLog;
        }
        return 125;
    }
    HANDLE job = ::CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (job == nullptr || !::SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
    {
        if (job != nullptr)
        {
            ::CloseHandle(job);
        }
        ::CloseHandle(output);
        return 125;
    }
    STARTUPINFOA startup = {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = output;
    startup.hStdError = output;
    PROCESS_INFORMATION process = {};
    DWORD childExit = 0;
    bool observedExit = false;
    bool terminated = false;
    bool unconfirmed = false;
    bool onTime = false;
    bool closed = true;
    int32_t result = 125;
    if (::CreateProcessA(executable.c_str(), &buffer[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
            nullptr, nullptr, &startup, &process))
    {
        // 挂起的进程也需要回收。保存其身份和确认测试已经开始是两件事。
        if (processId != nullptr)
        {
            *processId = process.dwProcessId;
        }
        if (::AssignProcessToJobObject(job, process.hProcess) && ::ResumeThread(process.hThread) != DWORD(-1))
        {
            if (started != nullptr)
            {
                *started = true;
            }
            try
            {
                if (progress != nullptr)
                {
                    *progress << "pid_" << key << "=" << process.dwProcessId << std::endl;
                }
                // 创建、挂起、恢复以及父进程停调都占用本次预算。向上取整只影响系统等待参数。
                const double remaining = timeout - (now() - startTime);
                if (remaining <= 0)
                {
                    result = 124;
                }
                else
                {
                    const DWORD budget = remaining >= INFINITE - 1 ? INFINITE - 1 : static_cast<DWORD>(std::ceil(remaining));
                    const DWORD waited = ::WaitForSingleObject(process.hProcess, budget);
                    if (waited == WAIT_OBJECT_0 && ::GetExitCodeProcess(process.hProcess, &childExit))
                    {
                        observedExit = true;
                        onTime = pollDelay(true, timeout - (now() - startTime)) >= 0;
                        result = onTime ? static_cast<int32_t>(childExit) : 124;
                    }
                    else
                    {
                        result = waited == WAIT_TIMEOUT ? 124 : 125;
                    }
                }
            }
            catch (...)
            {
                // 时钟故障也要经过下面的进程回收与句柄关闭。
                result = 125;
            }
        }
        bool exited = observedExit || ::WaitForSingleObject(process.hProcess, 0) == WAIT_OBJECT_0;
        if (!exited)
        {
            terminated = ::TerminateProcess(process.hProcess, result) != FALSE;
            exited = terminated && ::WaitForSingleObject(process.hProcess, 5000) == WAIT_OBJECT_0;
        }
        // 作业关闭也会终止已纳入的后代。保留直接子进程句柄，确认挂起或已运行的子项确实退出。
        closed = ::CloseHandle(job) != FALSE;
        unconfirmed = !exited && ::WaitForSingleObject(process.hProcess, terminated ? 0 : 5000) != WAIT_OBJECT_0;
        if ((progress != nullptr || outcome != nullptr) && !observedExit && !unconfirmed)
        {
            observedExit = ::GetExitCodeProcess(process.hProcess, &childExit) != FALSE;
        }
        closed = ::CloseHandle(process.hThread) != FALSE && closed;
        closed = ::CloseHandle(process.hProcess) != FALSE && closed;
    }
    else
    {
        closed = ::CloseHandle(job) != FALSE;
    }
    closed = ::CloseHandle(output) != FALSE && closed;
    if (unconfirmed)
    {
        throw SemaphoreChildCleanupFailure{static_cast<uint32_t>(process.dwProcessId)};
    }
    if (!closed)
    {
        result = 125;
    }
    else if (outcome != nullptr && observedExit)
    {
        if (onTime)
        {
            *outcome = SemaphoreChildOutcome::Exited;
        }
        else if (result == 124)
        {
            *outcome = terminated && childExit == 124 ? SemaphoreChildOutcome::Stopped : SemaphoreChildOutcome::Late;
        }
    }
    // 所有权先收尾，再写证据，避免报告异常跳过句柄关闭。
    if (progress != nullptr && observedExit)
    {
        *progress << "child_exit_" << key << "=" << childExit << std::endl;
    }
    return result;
#elif defined(SEMAPHORE_TEST_EXTERNAL_LAUNCH)
    (void)timeout;
    return 77;
#else
    std::vector<char*> values;
    values.push_back(const_cast<char*>(executable.c_str()));
    for (size_t i = 0; i < arguments.size(); ++i)
    {
        values.push_back(const_cast<char*>(arguments[i].c_str()));
    }
    values.push_back(nullptr);
    const double startTime = now();
    posix_spawn_file_actions_t actions;
    if (::posix_spawn_file_actions_init(&actions) != 0)
    {
        return 125;
    }
    posix_spawnattr_t attributes;
    if (::posix_spawnattr_init(&attributes) != 0)
    {
        ::posix_spawn_file_actions_destroy(&actions);
        return 125;
    }
    int32_t error =
        ::posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, log.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (error == 0)
    {
        error = ::posix_spawn_file_actions_adddup2(&actions, STDOUT_FILENO, STDERR_FILENO);
    }
    if (error == 0)
    {
        error = ::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
    }
    if (error == 0)
    {
        // 内层自检只启动不再派生的叶子。沿用外组，外层超时才能同时清理两代进程。
        error = ::posix_spawnattr_setpgroup(&attributes, nestedLeaf ? ::getpgrp() : 0);
    }
    pid_t child = -1;
    if (error == 0)
    {
        error = ::posix_spawn(&child, executable.c_str(), &actions, &attributes, &values[0], environ);
    }
    const int32_t cleanup = ::posix_spawn_file_actions_destroy(&actions);
    const int32_t attributesCleanup = ::posix_spawnattr_destroy(&attributes);
    if (error != 0)
    {
        return 125;
    }
    if (started != nullptr)
    {
        *started = true;
    }
    if (processId != nullptr)
    {
        *processId = static_cast<uint32_t>(child);
    }
    // 已创建的子进程必须经过统一回收，写入失败不能让异常跳过清理。
    bool recorded = true;
    if (progress != nullptr)
    {
        try
        {
            *progress << "pid_" << key << "=" << child << std::endl;
        }
        catch (...)
        {
            recorded = false;
        }
    }
    // 外层拥有整组，内层只能终止自己的直接子进程，绝不对继承的进程组发信号。
    const pid_t target = nestedLeaf ? child : -child;
    for (;;)
    {
        // 先观察但不回收，保留子进程身份，清理后才允许PID复用
        siginfo_t information = {};
        const int32_t waited = ::waitid(P_PID, child, &information, WEXITED | WNOHANG | WNOWAIT);
        if (waited < 0 && errno != EINTR)
        {
            // 观察失败也不能遗留仍归本执行器所有的子进程；ECHILD时不再触碰可能复用的PID
            if (errno == ECHILD || (::kill(target, SIGKILL) != 0 && errno != ESRCH))
            {
                throw SemaphoreChildCleanupFailure{static_cast<uint32_t>(child)};
            }
            reapChild(child);
            return 125;
        }
        // EINTR 时输出参数不参与判定，仍使用启动时的同一截止时间。
        const bool ended = waited == 0 && information.si_pid == child;
        // 以父进程观察完成为准，不把停调后才看到的成功误计为限时通过。
        const int32_t delayNs = recorded ? pollDelay(ended, timeout - (now() - startTime)) : -1;
        if (delayNs <= 0)
        {
            const bool stopped = ::kill(target, SIGKILL) == 0 || errno == ESRCH;
            if (!stopped && !ended)
            {
                // 终止失败时不能再无期限阻塞回收；明确报告未完成清理。
                std::fprintf(stderr, "Cannot terminate owned test process or group errno=%d\n", errno);
                throw SemaphoreChildCleanupFailure{static_cast<uint32_t>(child)};
            }
            const int32_t status = reapChild(child);
            if (!stopped)
            {
                throw SemaphoreChildCleanupFailure{static_cast<uint32_t>(child)};
            }
            if (progress != nullptr)
            {
                if (WIFEXITED(status))
                {
                    *progress << "child_exit_" << key << "=" << WEXITSTATUS(status) << std::endl;
                }
                else if (WIFSIGNALED(status))
                {
                    *progress << "child_signal_" << key << "=" << WTERMSIG(status) << std::endl;
                }
            }
            if (!recorded || cleanup != 0 || attributesCleanup != 0)
            {
                return 125;
            }
            if (outcome != nullptr)
            {
                if (delayNs < 0)
                {
                    *outcome = WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL ?
                        SemaphoreChildOutcome::Stopped : SemaphoreChildOutcome::Late;
                }
                else if (WIFEXITED(status))
                {
                    *outcome = SemaphoreChildOutcome::Exited;
                }
            }
            return delayNs < 0 ? 124 : (WIFEXITED(status) ? WEXITSTATUS(status) : 125);
        }
        struct timespec delay = {0, delayNs};
        ::nanosleep(&delay, nullptr);
    }
#endif
}

/** SHA256 对 32 位字循环右移，调用处的位数限定为 1 至 31。
@param [in] value 数据字
@param [in] count 位数
@return 右移后的字
*/
static uint32_t RotateRight(uint32_t value, uint32_t count)
{
    return (value >> count) | (value << (32 - count));
}

/** 将 64 字节消息块按大端序压入 SHA256 状态。
@param [in,out] state 八个摘要字
@param [in] block 完整消息块
*/
static void HashBlock(uint32_t* state, const uint8_t* block)
{
    static const uint32_t kRound[] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    uint32_t words[64];
    for (size_t i = 0; i < 16; ++i)
    {
        const uint8_t* p = block + i * 4;
        words[i] = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
    }
    for (size_t i = 16; i < 64; ++i)
    {
        const uint32_t x = words[i - 15], y = words[i - 2];
        words[i] = words[i - 16] + (RotateRight(x, 7) ^ RotateRight(x, 18) ^ (x >> 3)) +
            words[i - 7] + (RotateRight(y, 17) ^ RotateRight(y, 19) ^ (y >> 10));
    }
    uint32_t w[8];
    std::memcpy(w, state, sizeof(w));
    for (size_t i = 0; i < 64; ++i)
    {
        const uint32_t e = w[4], a = w[0];
        const uint32_t first = w[7] + (RotateRight(e, 6) ^ RotateRight(e, 11) ^ RotateRight(e, 25)) +
            ((e & w[5]) ^ (~e & w[6])) + kRound[i] + words[i];
        const uint32_t second = (RotateRight(a, 2) ^ RotateRight(a, 13) ^ RotateRight(a, 22)) +
            ((a & w[1]) ^ (a & w[2]) ^ (w[1] & w[2]));
        for (size_t j = 7; j != 0; --j)
        {
            w[j] = w[j - 1];
        }
        w[0] = first + second;
        w[4] += first;
    }
    for (size_t i = 0; i < 8; ++i)
    {
        state[i] += w[i];
    }
}

std::string SemaphoreTestProcess::hash(const std::string& path)
{
    std::ifstream input(path.c_str(), std::ios::binary);
    if (!input)
    {
        throw std::runtime_error("Cannot open image for SHA256");
    }
    uint32_t state[] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    // 批量读取镜像，末批只交给压缩函数完整的64字节块，余数在原缓冲区内补齐。
    uint8_t buffer[4096];
    uint64_t bytes = 0;
    size_t tail = 0;
    uint8_t* block = nullptr;
    do
    {
        input.read(reinterpret_cast<char*>(buffer), sizeof(buffer));
        tail = static_cast<size_t>(input.gcount());
        bytes += tail;
        block = buffer;
        while (tail >= 64)
        {
            HashBlock(state, block);
            block += 64;
            tail -= 64;
        }
    } while (input);
    if (!input.eof() || input.bad())
    {
        throw std::runtime_error("SHA256 read failed");
    }
    const uint64_t bits = bytes * 8;
    if (tail == 0)
    {
        block = buffer;
    }
    block[tail++] = 0x80;
    if (tail > 56)
    {
        std::memset(block + tail, 0, 64 - tail);
        HashBlock(state, block);
        tail = 0;
    }
    std::memset(block + tail, 0, 56 - tail);
    for (size_t i = 0; i < 8; ++i)
    {
        block[63 - i] = static_cast<uint8_t>(bits >> (8 * i));
    }
    HashBlock(state, block);
    const char* digits = "0123456789abcdef";
    std::string result(64, '0');
    for (size_t i = 0; i < result.size(); ++i)
    {
        result[i] = digits[(state[i / 8] >> (28 - 4 * (i % 8))) & 15];
    }
    return result;
}