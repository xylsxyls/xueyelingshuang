#include "NetTestProcess.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <poll.h>
#include <cstdlib>
#include <unistd.h>
extern char** environ;
#endif

NetTestProcess::NetTestProcess() :
m_monitor(0),
m_job(0),
m_pid(0),
m_exited(false),
m_exitCode(0)
#ifndef _WIN32
, m_supervisor(0), m_control(-1), m_status(-1), m_treeExited(false),
m_supervisorReaped(false), m_observationFailed(false), m_messageBytes(0), m_message()
#endif
{

}

NetTestProcess::~NetTestProcess()
{
#ifdef _WIN32
    // 作业绑定失败的挂起子进程没有 kill-on-close 保障；必须保留原句柄直到确实退出。
    // 该清理属于测试执行器，外层批次监督器仍负责总超时，不把系统失败当作回收成功。
    bool stopped = terminate();
    if (!stopped && m_job == 0 && m_monitor != 0)
    {
        std::fputs("Unbound test child cleanup pending; retaining original handle\n", stderr);
        do
        {
            CSystem::Sleep(1);
            stopped = terminate();
        } while (!stopped);
    }
    if (m_job != 0)
    {
        // 即使直接子进程已正常退出，也要等待仍在作业中的后代全部结束。
        while (!terminateTree()) { CSystem::Sleep(1); }
    }
    CSystem::closeProcessMonitor(m_monitor);
    if (m_job != 0)
    {
        CloseHandle(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(m_job)));
    }
#endif
#ifndef _WIN32
    terminate();
    if (m_control >= 0)
    {
        close(m_control);
    }
    if (m_status >= 0)
    {
        close(m_status);
    }
    if (!m_supervisorReaped && m_supervisor != 0)
    {
        // Closing the exclusively owned control descriptor also requests recursive cleanup.
        // Never kill the supervisor: nested ownership and group anchors live in it.
        const uint64_t deadline = CSystem::monotonicMilliseconds() + 5000;
        while (!reapPosix() && CSystem::monotonicMilliseconds() < deadline)
        {
            CSystem::Sleep(1);
        }
        if (!m_supervisorReaped)
        {
            std::fputs("POSIX test supervisor cleanup remains incomplete\n", stderr);
        }
    }
#endif
}

#ifndef _WIN32
#ifdef __APPLE__
/** 在私有临时目录打开同一个 FIFO 的两端；每个描述符自创建即禁止 exec 继承。
@param [out] descriptors 成功时由调用者关闭的阻塞读端和写端
@return 两端已打开且临时名字都已删除时为 true
*/
static bool CreateApplePipe(int* descriptors)
{
    char directory[] = "/tmp/NetTestPipe-XXXXXX";
    if (mkdtemp(directory) == nullptr)
    {
        return false;
    }
    char path[sizeof(directory) + sizeof("/pipe")] = {};
    std::snprintf(path, sizeof(path), "%s/pipe", directory);
    const bool created = mkfifo(path, 0600) == 0;
    int reader = -1, writer = -1;
    if (created)
    {
        reader = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        if (reader >= 0)
        {
            writer = open(path, O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        }
    }
    // 非阻塞打开可在同一线程上配对；配对完成后恢复普通管道的阻塞语义。
    const bool opened = writer >= 0 && fcntl(reader, F_SETFL, 0) == 0 && fcntl(writer, F_SETFL, 0) == 0;
    const bool unlinked = !created || unlink(path) == 0;
    const bool removed = rmdir(directory) == 0;
    if (!opened || !unlinked || !removed)
    {
        if (reader >= 0) { close(reader); }
        if (writer >= 0) { close(writer); }
        return false;
    }
    descriptors[0] = reader;
    descriptors[1] = writer;
    return true;
}
#endif

/** Create a close-on-exec pipe without retaining standard-stream descriptor slots.
@param [out] descriptors Two owned endpoints, each at least three.
@return True on success; partial endpoints are closed on failure.
*/
static bool CreateOwnedPipe(int* descriptors)
{
#ifdef __APPLE__
    if (!CreateApplePipe(descriptors))
#else
    if (pipe2(descriptors, O_CLOEXEC) != 0)
#endif
    {
        return false;
    }
    for (int index = 0; index < 2; ++index)
    {
        if (descriptors[index] < 3)
        {
            const int raised = fcntl(descriptors[index], F_DUPFD_CLOEXEC, 3);
            if (raised >= 0)
            {
                close(descriptors[index]);
                descriptors[index] = raised;
            }
        }
        if (descriptors[index] < 3)
        {
            close(descriptors[0]);
            close(descriptors[1]);
            return false;
        }
    }
    return true;
}

// All descriptors start close-on-exec. Only explicit spawn dup2 actions expose the
// supervisor's three endpoints; sibling observers' control writers cannot leak.
NetTestPosixDescriptors::NetTestPosixDescriptors() : m_values(), m_count(0)
{
}

NetTestPosixDescriptors::~NetTestPosixDescriptors()
{
    for (int index = 0; index < m_count; ++index)
    {
        if (m_values[index] >= 0)
        {
            close(m_values[index]);
        }
    }
}

int NetTestPosixDescriptors::keep(int value)
{
    if (value >= 0)
    {
        m_values[m_count++] = value;
    }
    return value;
}

void NetTestPosixDescriptors::release(int value)
{
    for (int index = 0; index < m_count; ++index)
    {
        if (m_values[index] == value)
        {
            m_values[index] = -1;
        }
    }
}

bool NetTestProcess::startPosix(const std::string& executable, const std::vector<std::string>& arguments,
    const std::string& logFile)
{
    if (m_supervisor != 0 || access(executable.c_str(), X_OK) != 0)
    {
        return false;
    }
    struct sigaction childDisposition = {};
    if (sigaction(SIGCHLD, nullptr, &childDisposition) != 0 || childDisposition.sa_handler == SIG_IGN ||
        (childDisposition.sa_flags & SA_NOCLDWAIT) != 0)
    {
        return false;
    }
    const std::string helper = CSystem::joinPath(CSystem::GetName(CSystem::currentExecutablePathUtf8(), 4),
        "NetTestProcessSupervisor");
    if (access(helper.c_str(), X_OK) != 0)
    {
        return false;
    }
    // 每个端点在创建时即设置 close-on-exec，并发启动只继承各自显式复制的端点。
    NetTestPosixDescriptors owned;
    int control[2] = { -1, -1 }, status[2] = { -1, -1 };
    if (!CreateOwnedPipe(control))
    {
        return false;
    }
    owned.keep(control[0]); owned.keep(control[1]);
    if (!CreateOwnedPipe(status))
    {
        return false;
    }
    owned.keep(status[0]); owned.keep(status[1]);
    const int log = owned.keep(open(logFile.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600));
    if (log < 0)
    {
        return false;
    }
    // Reserve distinct destinations before constructing file actions: no dup2 can
    // overwrite another endpoint, even when stdin/stdout were closed by the caller.
    const int childControl = owned.keep(fcntl(control[0], F_DUPFD_CLOEXEC, 3));
    const int childStatus = owned.keep(fcntl(status[1], F_DUPFD_CLOEXEC, 3));
    const int childLog = owned.keep(fcntl(log, F_DUPFD_CLOEXEC, 3));
    if (childControl < 0 || childStatus < 0 || childLog < 0 ||
        fcntl(status[0], F_SETFL, O_NONBLOCK) != 0)
    {
        return false;
    }
    std::vector<std::string> values = { helper, "--supervise", CStringManager::Format("%d", childControl),
        CStringManager::Format("%d", childStatus), CStringManager::Format("%d", childLog),
        CStringManager::Format("%d", static_cast<int>(getpid())), executable };
    values.insert(values.end(), arguments.begin(), arguments.end());
    std::vector<char*> command;
    for (std::string& value : values)
    {
        command.push_back(const_cast<char*>(value.c_str()));
    }
    command.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    if (posix_spawn_file_actions_init(&actions) != 0)
    {
        return false;
    }
    int error = posix_spawnattr_init(&attributes);
    if (error != 0)
    {
        posix_spawn_file_actions_destroy(&actions);
        return false;
    }
    error = posix_spawn_file_actions_adddup2(&actions, control[0], childControl);
    if (error == 0)
    {
        error = posix_spawn_file_actions_adddup2(&actions, status[1], childStatus);
    }
    if (error == 0)
    {
        error = posix_spawn_file_actions_adddup2(&actions, log, childLog);
    }
    if (error == 0)
    {
        error = posix_spawnattr_setpgroup(&attributes, 0);
    }
    if (error == 0)
    {
        error = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
    }
    pid_t supervisor = 0;
    if (error == 0)
    {
        error = posix_spawn(&supervisor, helper.c_str(), &actions, &attributes, command.data(), environ);
    }
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    if (error != 0)
    {
        return false;
    }
    m_supervisor = static_cast<int32_t>(supervisor);
    m_control = control[1]; owned.release(m_control);
    m_status = status[0]; owned.release(m_status);
    // Parent copies of the supervisor endpoints must close before waiting for EOF.
    owned.release(control[0]); close(control[0]);
    owned.release(status[1]); close(status[1]);
    owned.release(childControl); close(childControl);
    owned.release(childStatus); close(childStatus);
    owned.release(childLog); close(childLog);
    // 三个lambda均无参数：观察器返回失败-1、尚未收到STARTED的PID为0、已经收到有效PID为1；时钟返回单调毫秒；等待器休眠1毫秒且无返回值。
    const int32_t observed = waitObserved(10000, [&]() {
        if (!observePosix()) { return -1; }
        return m_pid == 0 ? 0 : 1;
    }, []() { return CSystem::monotonicMilliseconds(); }, []() { CSystem::Sleep(1); });
    if (observed != 1 || m_pid == 0 || m_observationFailed)
    {
        terminate();
        return false;
    }
    return true;
}

bool NetTestProcess::observePosix()
{
    if (m_status < 0)
    {
        return !m_observationFailed;
    }
    for (;;)
    {
        const ssize_t bytes = read(m_status, reinterpret_cast<uint8_t*>(&m_message) + m_messageBytes,
            sizeof(m_message) - m_messageBytes);
        if (bytes < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK)
            {
                break;
            }
            m_observationFailed = true; break;
        }
        if (bytes == 0)
        {
            if (!m_treeExited || m_messageBytes != 0)
            {
                m_observationFailed = true;
            }
            close(m_status); m_status = -1; break;
        }
        m_messageBytes += static_cast<uint32_t>(bytes);
        if (m_messageBytes != sizeof(m_message))
        {
            continue;
        }
        m_messageBytes = 0;
        if (m_message.m_magic != kNetTestSupervisorMagic || m_message.m_error != 0)
        {
            m_observationFailed = true;
            continue;
        }
        if (m_message.m_kind == NET_TEST_SUPERVISOR_STARTED && m_pid == 0 && m_message.m_value > 1)
        {
            m_pid = static_cast<uint32_t>(m_message.m_value);
        }
        else if (m_message.m_kind == NET_TEST_SUPERVISOR_EXITED && m_pid != 0 && !m_exited)
        {
            m_exitCode = m_message.m_value;
            m_exited = true;
        }
        else if (m_message.m_kind == NET_TEST_SUPERVISOR_DRAINED && m_exited && !m_treeExited)
        {
            m_treeExited = true;
        }
        else
        {
            m_observationFailed = true;
        }
    }
    return !m_observationFailed;
}

bool NetTestProcess::reapPosix()
{
    if (m_supervisorReaped)
    {
        return true;
    }
    if (m_supervisor == 0)
    {
        return false;
    }
    int status = 0;
    const pid_t result = waitpid(static_cast<pid_t>(m_supervisor), &status, WNOHANG);
    if (result == 0 || (result < 0 && errno == EINTR))
    {
        return false;
    }
    m_supervisorReaped = true;
    if (result < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
    {
        m_observationFailed = true;
    }
    return true;
}
#endif

bool NetTestProcess::start(const std::string& executable, const std::vector<std::string>& arguments,
    const std::string& logFile, bool normalStartup, const std::string& windowsWorkingDirectory)
{
    if (m_pid != 0 || executable.empty() || logFile.empty() ||
        executable.find('\0') != std::string::npos || logFile.find('\0') != std::string::npos)
    {
        return false;
    }
    for (size_t index = 0; index < arguments.size(); ++index)
    {
        if (arguments[index].find('\0') != std::string::npos)
        {
            return false;
        }
    }
    m_logFile = logFile;
#ifdef _WIN32
    return startWindows(executable, arguments, logFile, normalStartup, windowsWorkingDirectory);
#else
    (void)normalStartup;
    if (!windowsWorkingDirectory.empty() || executable[0] != '/' || logFile[0] != '/')
    {
        return false;
    }
    return startPosix(executable, arguments, logFile);
#endif
}

bool NetTestProcess::startWindows(const std::string& executable, const std::vector<std::string>& arguments,
    const std::string& logFile, bool normalStartup, const std::string& workingDirectory)
{
#ifdef _WIN32
    const std::wstring path = CStringManager::Utf8ToUnicode(executable);
    const std::wstring destination = CStringManager::Utf8ToUnicode(logFile);
    // 检查value是否为Windows绝对路径；相对路径不能触发当前目录下的同名程序。
    // value 为借用的Windows宽字符路径；返回是否具备盘符绝对路径或UNC路径前缀。
    const auto absolute = [](const std::wstring& value) -> bool
    {
        return value.size() > 2 && ((value[1] == L':' && (value[2] == L'/' || value[2] == L'\\')) ||
            (value[0] == L'\\' && value[1] == L'\\'));
    };
    const std::wstring directory = CStringManager::Utf8ToUnicode(workingDirectory);
    if ((!workingDirectory.empty() && (!absolute(directory) || directory.find(L'\0') != std::wstring::npos ||
        CStringManager::UnicodeToUtf8(directory) != workingDirectory)) ||
        !absolute(path) || !absolute(destination) || path.size() > 32750 || destination.size() > 32750 ||
        CStringManager::UnicodeToUtf8(path) != executable || CStringManager::UnicodeToUtf8(destination) != logFile ||
        path.find(L'"') != std::wstring::npos || arguments.size() > 64)
    {
        return false;
    }
    std::wstring command = L"\"" + path + L"\"";
    for (size_t index = 0; index < arguments.size(); ++index)
    {
        if (arguments[index].size() > 32760)
        {
            return false;
        }
        const std::wstring value = CStringManager::Utf8ToUnicode(arguments[index]);
        if (CStringManager::UnicodeToUtf8(value) != arguments[index])
        {
            return false;
        }
        command += L" \"";
        size_t slashes = 0;
        for (size_t character = 0; character < value.size(); ++character)
        {
            if (value[character] == L'\\')
            {
                ++slashes;
                continue;
            }
            command.append(slashes * (value[character] == L'"' ? 2 : 1), L'\\');
            slashes = 0;
            if (value[character] == L'"')
            {
                command += L'\\';
            }
            command += value[character];
        }
        command.append(slashes * 2, L'\\');
        command += L'"';
        if (command.size() > 32760)
        {
            return false;
        }
    }
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(L'\0');
    SIZE_T attributeSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
    if (attributeSize == 0)
    {
        return false;
    }
    // 所有可能分配容器内存的步骤放在内核资源获取前。
    std::vector<uint8_t> attributes(attributeSize);
    STARTUPINFOEXW startup = {};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES | (normalStartup ? 0 : STARTF_USESHOWWINDOW);
    startup.StartupInfo.wShowWindow = SW_HIDE;
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &attributeSize))
    {
        return false;
    }
    SECURITY_ATTRIBUTES security = {};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;
    HANDLE output = CreateFileW(destination.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &security,
        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    HANDLE inherited[] = { output, input };
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    bool valid = output != INVALID_HANDLE_VALUE && input != INVALID_HANDLE_VALUE && job != nullptr &&
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) &&
        UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            inherited, sizeof(inherited), nullptr, nullptr);
    startup.StartupInfo.hStdOutput = output;
    startup.StartupInfo.hStdError = output;
    startup.StartupInfo.hStdInput = input;
    PROCESS_INFORMATION child = {};
    if (valid)
    {
        valid = CreateProcessW(path.c_str(), buffer.data(), nullptr, nullptr, TRUE,
            CREATE_SUSPENDED | (normalStartup ? 0 : CREATE_NO_WINDOW) | CREATE_NEW_PROCESS_GROUP | EXTENDED_STARTUPINFO_PRESENT,
            nullptr, directory.empty() ? nullptr : directory.c_str(), &startup.StartupInfo, &child) != FALSE;
    }
    if (valid)
    {
        // 创建即取得回收责任；后续绑定或恢复失败不能丢掉尚未确认退出的进程。
        m_monitor = reinterpret_cast<uintptr_t>(child.hProcess);
        m_pid = child.dwProcessId;
        valid = AssignProcessToJobObject(job, child.hProcess) != FALSE;
        if (valid)
        {
            m_job = reinterpret_cast<uintptr_t>(job);
            job = nullptr;
            valid = ResumeThread(child.hThread) != DWORD(-1);
        }
        if (!valid) { terminate(); }
    }
    if (child.hThread != nullptr)
    {
        CloseHandle(child.hThread);
    }
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    if (output != INVALID_HANDLE_VALUE)
    {
        CloseHandle(output);
    }
    if (input != INVALID_HANDLE_VALUE)
    {
        CloseHandle(input);
    }
    if (!valid)
    {
        if (job != nullptr)
        {
            CloseHandle(job);
        }
        return false;
    }
    return true;
#else
    (void)executable;
    (void)arguments;
    (void)logFile;
    (void)normalStartup;
    (void)workingDirectory;
    return false;
#endif
}

int32_t NetTestProcess::poll(int32_t& exitCode)
{
    exitCode = 0;
#ifndef _WIN32
    if (!observePosix())
    {
        return -1;
    }
#endif
    if (m_pid == 0)
    {
        return -1;
    }
    if (m_exited)
    {
        exitCode = m_exitCode;
        return 1;
    }
#ifdef _WIN32
    const int32_t state = CSystem::pollProcessMonitor(m_monitor, m_exitCode);
    if (state <= 0)
    {
        return state;
    }
#else
    return 0;
#endif
    m_exited = true;
    exitCode = m_exitCode;
    return 1;
}

int32_t NetTestProcess::wait(uint32_t timeoutMs, int32_t& exitCode)
{
    // 三个lambda均无参数：观察器将真实退出码写入exitCode并返回poll状态；时钟返回单调毫秒；等待器休眠1毫秒且无返回值。
    return waitObserved(timeoutMs, [&]() { return poll(exitCode); },
        []() { return CSystem::monotonicMilliseconds(); }, []() { CSystem::Sleep(1); });
}

int32_t NetTestProcess::waitTree(uint32_t timeoutMs)
{
    // 三个lambda均无参数：观察器返回整个进程树的pollTree状态；时钟返回单调毫秒；等待器休眠1毫秒且无返回值。
    return waitObserved(timeoutMs, [&]() { return pollTree(); },
        []() { return CSystem::monotonicMilliseconds(); }, []() { CSystem::Sleep(1); });
}

int32_t NetTestProcess::pollTree()
{
#ifdef _WIN32
    if (m_job == 0)
    {
        return -1;
    }
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting = {};
    if (!QueryInformationJobObject(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(m_job)),
        JobObjectBasicAccountingInformation, &accounting, sizeof(accounting), nullptr))
    {
        return -1;
    }
    return accounting.ActiveProcesses == 0 ? 1 : 0;
#else
    if (m_pid == 0 || !observePosix())
    {
        return -1;
    }
    if (m_treeExited && reapPosix())
    {
        return m_observationFailed ? -1 : 1;
    }
    return 0;
#endif
}

bool NetTestProcess::terminate()
{
#ifndef _WIN32
    if (m_supervisor == 0)
    {
        return m_pid == 0;
    }
    // EOF cannot raise SIGPIPE and remains reliable when the direct target already exited.
    if (m_control >= 0)
    {
        close(m_control);
        m_control = -1;
    }
    const uint64_t deadline = CSystem::monotonicMilliseconds() + 5000;
    do
    {
        observePosix();
        if (reapPosix())
        {
            return m_treeExited && !m_observationFailed;
        }
        CSystem::Sleep(1);
    } while (CSystem::monotonicMilliseconds() < deadline);
    return false;
#else
    if (m_pid == 0 || m_exited)
    {
        return true;
    }
    int32_t code = 0;
    const int32_t state = poll(code);
    if (state != 0)
    {
        return state == 1;
    }
    // 使用启动时的内核句柄，不通过可复用PID重新打开进程
    if (!TerminateProcess(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(m_monitor)), 125))
    {
        return poll(code) == 1;
    }
    return wait(5000, code) == 1;
#endif
}

bool NetTestProcess::terminateTree()
{
#ifdef _WIN32
    if (m_job == 0)
    {
        return terminate();
    }
    // 作业由startWindows独占创建并在恢复主线程前绑定，只影响本次测试树。
    if (waitTree(0) != 1 &&
        !TerminateJobObject(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(m_job)), 125))
    {
        return false;
    }
    if (waitTree(5000) != 1)
    {
        return false;
    }
    int32_t code = 0;
    return wait(5000, code) == 1;
#else
    return terminate();
#endif
}

bool NetTestProcess::output(std::string& text) const
{
    std::vector<uint8_t> bytes;
    if (!CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(m_logFile), 16 * 1024 * 1024, bytes))
    {
        return false;
    }
    std::string value(bytes.begin(), bytes.end());
    text.swap(value);
    return true;
}

uint32_t NetTestProcess::pid() const
{
    return m_pid;
}

bool NetTestProcess::ownedProcesses(const std::string& executable, std::vector<uint32_t>& processes) const
{
#ifdef _WIN32
    const uint64_t exitObservationEnd = CSystem::monotonicMilliseconds() + 1000;
    if (m_job == 0) { return false; }
    std::wstring expected = CStringManager::Utf8ToUnicode(CSystem::canonicalPathUtf8(executable, true));
    std::replace(expected.begin(), expected.end(), L'/', L'\\');
    if (expected.empty()) { return false; }
    HANDLE job = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(m_job));
    std::vector<uint32_t> found;
    // 这里只约束测试夹具快照的资源预算，不限制被测网关的接纳能力。
    for (size_t capacity = 16; capacity <= 4096; capacity *= 2)
    {
        std::vector<uint64_t> storage((sizeof(JOBOBJECT_BASIC_PROCESS_ID_LIST) +
            capacity * sizeof(ULONG_PTR) + sizeof(uint64_t) - 1) / sizeof(uint64_t));
        JOBOBJECT_BASIC_PROCESS_ID_LIST* list = reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST*>(storage.data());
        if (!QueryInformationJobObject(job, JobObjectBasicProcessIdList, list,
            static_cast<DWORD>(storage.size() * sizeof(uint64_t)), nullptr))
        {
            const DWORD error = GetLastError();
            if (error == ERROR_MORE_DATA) { continue; }
            std::fprintf(stderr, "OWNED_SNAPSHOT job error=%lu\n", error);
            return false;
        }
        for (DWORD index = 0; index < list->NumberOfProcessIdsInList; ++index)
        {
            const DWORD id = static_cast<DWORD>(list->ProcessIdList[index]);
            HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, id);
            if (process == nullptr)
            {
                const DWORD error = GetLastError();
                if (error == ERROR_INVALID_PARAMETER) { continue; }
                std::fprintf(stderr, "OWNED_SNAPSHOT open pid=%lu error=%lu\n", id, error);
                return false;
            }
            wchar_t path[32768] = {};
            DWORD size = 32768;
            BOOL member = FALSE;
            const bool jobQueried = IsProcessInJob(process, job, &member) != FALSE;
            const DWORD jobError = jobQueried ? ERROR_SUCCESS : GetLastError();
            const bool imageQueried = jobQueried && QueryFullProcessImageNameW(process, 0, path, &size) != FALSE;
            const DWORD imageError = jobQueried && !imageQueried ? GetLastError() : ERROR_SUCCESS;
            DWORD status = WaitForSingleObject(process, 0);
            DWORD waitError = status == WAIT_FAILED ? GetLastError() : ERROR_SUCCESS;
            if (jobQueried && member && !imageQueried && status == WAIT_TIMEOUT)
            {
                // 已确认的作业成员退出时，映像可能先不可查询，进程对象稍后才置位。
                // 全调用共享至多一秒观察预算，只等待同一句柄；不按名称放行或重开PID。
                const uint64_t now = CSystem::monotonicMilliseconds();
                const DWORD remaining = now >= exitObservationEnd ? 0 : static_cast<DWORD>(exitObservationEnd - now);
                status = WaitForSingleObject(process, remaining);
                waitError = status == WAIT_FAILED ? GetLastError() : ERROR_SUCCESS;
                if (status == WAIT_OBJECT_0)
                {
                    std::fprintf(stderr, "OWNED_SNAPSHOT exited_during_image_query root=%u pid=%lu image_error=%lu\n",
                        m_pid, id, imageError);
                }
            }
            if (status == WAIT_OBJECT_0) { CloseHandle(process); continue; }
            if (!jobQueried || !imageQueried || status != WAIT_TIMEOUT)
            {
                const DWORD rootStatus = WaitForSingleObject(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(m_monitor)), 0);
                const DWORD rootError = rootStatus == WAIT_FAILED ? GetLastError() : ERROR_SUCCESS;
                std::fprintf(stderr, "OWNED_SNAPSHOT query pid=%lu root=%u job_query=%u job_error=%lu member=%u image_query=%u image_error=%lu status=%lu wait_error=%lu root_status=%lu root_error=%lu\n",
                    id, m_pid, jobQueried ? 1U : 0U, jobError, member ? 1U : 0U, imageQueried ? 1U : 0U,
                    imageError, status, waitError, rootStatus, rootError);
                CloseHandle(process);
                return false;
            }
            CloseHandle(process);
            if (member && _wcsicmp(path, expected.c_str()) == 0) { found.push_back(id); }
        }
        processes.swap(found);
        return true;
    }
    return false;
#else
    (void)executable;
    (void)processes;
    return false;
#endif
}

bool NetTestProcess::terminateOwned(uint32_t processId, const std::string& executable, uint64_t identity) const
{
#ifdef _WIN32
    std::wstring expected = CStringManager::Utf8ToUnicode(CSystem::canonicalPathUtf8(executable, true));
    std::replace(expected.begin(), expected.end(), L'/', L'\\');
    if (m_job == 0 || processId == 0 || identity == 0 || expected.empty()) { return false; }
    HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE, FALSE, processId);
    if (process == nullptr) { return false; }
    wchar_t path[32768] = {};
    DWORD size = 32768;
    BOOL member = FALSE;
    FILETIME created = {}, exited = {}, kernel = {}, user = {};
    const bool sameInstance = GetProcessTimes(process, &created, &exited, &kernel, &user) &&
        ((static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime) == identity;
    const bool valid = IsProcessInJob(process, reinterpret_cast<HANDLE>(static_cast<uintptr_t>(m_job)), &member) &&
        member && QueryFullProcessImageNameW(process, 0, path, &size) && _wcsicmp(path, expected.c_str()) == 0 &&
        WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    const bool stopped = valid && sameInstance && TerminateProcess(process, 125) && WaitForSingleObject(process, 5000) == WAIT_OBJECT_0;
    CloseHandle(process);
    return stopped;
#else
    (void)processId;
    (void)executable;
    (void)identity;
    return false;
#endif
}

bool NetTestProcess::identity(uint64_t& birth) const
{
#ifdef _WIN32
    FILETIME created = {}, exited = {}, kernel = {}, user = {};
    if (m_monitor == 0 || !GetProcessTimes(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(m_monitor)),
        &created, &exited, &kernel, &user))
    {
        return false;
    }
    birth = (static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    return birth != 0;
#else
    return !m_exited && CSystem::processIdentity(m_pid, birth);
#endif
}