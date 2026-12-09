#include "CookVideoHttp.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "CookMediaTickets.h"
#include "CookVoiceProcessManager.h"
#include "CookServerHelper.h"
#include "Config.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "RapidJsonCpp/RapidJsonCppAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <map>
#include <ctime>
#include <cstdlib>
#include <cerrno>
#include <iostream>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#include <sys/wait.h>
#include <signal.h>
#endif

/** 生成不可猜测且适合路径的能力名，不输出日志 */
static std::string VideoHttpRandom()
{
    uint8_t bytes[32];
    if (NetInterface::entropyBytes(CSystem::secureRandomBytesCallback, nullptr, bytes, sizeof(bytes)) != NI_OK) return "";
    const char* hex = "0123456789abcdef";
    std::string result;
    for (uint8_t value : bytes) { result += hex[value >> 4]; result += hex[value & 15]; }
    return result;
}

CookVideoHttp::CookVideoHttp() : m_job(nullptr), m_process(nullptr) {}
CookVideoHttp::~CookVideoHttp() { stop(); }

bool CookVideoHttp::start(std::string& message)
{
    if (!g_config.m_videoHttpEnabled) return true;
    const std::string nonce = VideoHttpRandom();
    const std::string root = CookServerHelper::textToJsonUtf8(g_config.m_resourceRootPath);
    m_directory = CSystem::joinPath(root, "data/video-http/" + nonce);
    if (nonce.empty() || !CSystem::createDirectoriesUtf8(m_directory))
    { message = "Cannot create private video HTTP runtime directory"; return false; }
    const std::string ownerPath = CSystem::currentExecutablePathUtf8();
    const size_t separator = ownerPath.find_last_of("/\\");
    const size_t nameOffset = separator == std::string::npos ? 0 : separator + 1;
    const std::string ownerName = ownerPath.substr(nameOffset);
    if (ownerName.compare(0, 10, "CookServer") != 0)
    {
        message = "Cannot select matching CookHttpServer for the renamed CookServer executable";
        return false;
    }
    const std::string mediaName = "CookHttpServer" + ownerName.substr(10);
    const std::string exe = ownerPath.substr(0, nameOffset) + mediaName;
    if (!CSystem::plainFileUtf8(exe))
    {
        message = "Missing matching media executable: " + mediaName;
        return false;
    }
    const std::string pid = CStringManager::toStringInt64(CSystem::currentProcessPid());
#ifdef _WIN32
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limit, sizeof(limit)))
    { if (job) CloseHandle(job); message = "Cannot create owned video HTTP job"; return false; }
    m_job = job;
    std::wstring command = CStringManager::Utf8ToUnicode("\"" + exe + "\" --video-http-child \"" + m_directory + "\" " + pid + " \"" + root + "\"");
    std::vector<wchar_t> writable(command.begin(), command.end());
    writable.push_back(0);
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    if (!CreateProcessW(CStringManager::Utf8ToUnicode(exe).c_str(), writable.data(), nullptr, nullptr, FALSE,
                        CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process))
    { message = "Cannot launch " + mediaName + ": Windows error " + std::to_string(GetLastError()); stop(); return false; }
    m_process = process.hProcess;
    if (!AssignProcessToJobObject(job, process.hProcess) || ResumeThread(process.hThread) == static_cast<DWORD>(-1))
    {
        const DWORD code = GetLastError();
        TerminateProcess(process.hProcess, 1);
        CloseHandle(process.hThread);
        message = "Cannot attach or resume " + mediaName + ": Windows error " + std::to_string(code); stop(); return false;
    }
    CloseHandle(process.hThread);
#else
    const pid_t child = fork();
    if (child == 0)
    {
        execl(exe.c_str(), exe.c_str(), "--video-http-child", m_directory.c_str(), pid.c_str(), root.c_str(), static_cast<char*>(nullptr));
        CSystem::childProcessExit(1);
    }
    if (child < 0) { message = "Cannot launch video HTTP child"; return false; }
    m_process = reinterpret_cast<void*>(static_cast<intptr_t>(child));
#endif
    const std::wstring ready = CStringManager::Utf8ToUnicode(CSystem::joinPath(m_directory, "ready"));
    const std::wstring errorPath = CStringManager::Utf8ToUnicode(CSystem::joinPath(m_directory, "startup-error"));
    const uint64_t startTime = CSystem::monotonicMilliseconds();
    const uint32_t timeoutMs = 30000;
    std::string exitReason;
    for (;;)
    {
        const bool running = alive(&exitReason);
        std::vector<uint8_t> data;
        if (CSystem::readBinaryFile(errorPath, 1024, data) && !data.empty())
        {
            message.assign(data.begin(), data.end());
            break;
        }
        if (!running)
        {
            message = mediaName + " exited before ready: " + exitReason + " (see CookHttpServer log)";
            break;
        }
        if (CSystem::readBinaryFile(ready, 128, data) && data.size() == 2 && data[0] == 1 && data[1] <= 1)
        {
            CookMediaTickets::init(m_directory, data[1] == 1);
#ifdef _WIN32
            const uint32_t childPid = GetProcessId(static_cast<HANDLE>(m_process));
#else
            const uint32_t childPid = static_cast<uint32_t>(reinterpret_cast<intptr_t>(m_process));
#endif
            if (!CookVoiceProcessManager::instance().startParent(static_cast<int32_t>(childPid), nonce))
            {
                message = "Cannot initialize voice process control";
                return false;
            }
            std::cout << "COOK_VIDEO_HTTP_READY port=" << g_config.m_videoHttpPort << " pid=" << childPid
                << " image=" << mediaName << " authorization=" << (data[1] == 1 ? "available" : "unavailable") << std::endl;
            if (data[1] == 0)
            {
                LOGWARNING("Cook media listener ready without Account HTTP authority; protected media requests remain unavailable");
            }
            return true;
        }
        if (CSystem::monotonicMilliseconds() - startTime >= timeoutMs)
        {
            message = mediaName + " startup timed out after " + std::to_string(timeoutMs) + " ms at " +
                g_config.m_videoHttpListenHost + ":" + std::to_string(g_config.m_videoHttpPort) + " (see CookHttpServer log for last stage)";
            break;
        }
        CSystem::Sleep(20);
    }
    stop();
    return false;
}

bool CookVideoHttp::alive(std::string* exitReason) const
{
    if (!g_config.m_videoHttpEnabled) return true;
    if (!m_process) return false;
#ifdef _WIN32
    const HANDLE child = static_cast<HANDLE>(m_process);
    const DWORD wait = WaitForSingleObject(child, 0);
    if (wait == WAIT_TIMEOUT) return true;
    if (exitReason)
    {
        DWORD code = 0;
        if (wait == WAIT_OBJECT_0 && GetExitCodeProcess(child, &code))
            *exitReason = "exitCode=" + std::to_string(code);
        else
            *exitReason = "Windows error " + std::to_string(GetLastError());
    }
    return false;
#else
    siginfo_t status = {};
    int result;
    do
    {
        result = waitid(P_PID, static_cast<id_t>(reinterpret_cast<intptr_t>(m_process)), &status, WEXITED | WNOHANG | WNOWAIT);
    } while (result < 0 && errno == EINTR);
    if (result == 0 && status.si_pid == 0) return true;
    if (exitReason)
    {
        if (result < 0) *exitReason = "waitid errno=" + std::to_string(errno);
        else *exitReason = std::string(status.si_code == CLD_EXITED ? "exitCode=" : "signal=") + std::to_string(status.si_status);
    }
    return false;
#endif
}

void CookVideoHttp::stop()
{
    CookVoiceProcessManager::instance().shutdown(false);
    if (m_process)
    {
        const std::string stop = CSystem::joinPath(m_directory, "stop");
        intptr_t output = CSystem::openFileHandle(stop.c_str(), 2);
        if (output != -1) CSystem::closeFileHandle(&output);
#ifdef _WIN32
        if (WaitForSingleObject(static_cast<HANDLE>(m_process), 3000) == WAIT_TIMEOUT && m_job)
            TerminateJobObject(static_cast<HANDLE>(m_job), 1);
        WaitForSingleObject(static_cast<HANDLE>(m_process), 3000);
        CloseHandle(static_cast<HANDLE>(m_process));
#else
        const pid_t child = static_cast<pid_t>(reinterpret_cast<intptr_t>(m_process));
        kill(child, SIGTERM);
        waitpid(child, nullptr, 0);
#endif
        m_process = nullptr;
    }
#ifdef _WIN32
    if (m_job) CloseHandle(static_cast<HANDLE>(m_job));
#endif
    m_job = nullptr;
    CookMediaTickets::uninit();
    if (!m_directory.empty())
    {
        CSystem::deleteFile(CStringManager::Utf8ToUnicode(CSystem::joinPath(m_directory, "stop")));
        CSystem::deleteFile(CStringManager::Utf8ToUnicode(CSystem::joinPath(m_directory, "ready")));
        CSystem::deleteFile(CStringManager::Utf8ToUnicode(CSystem::joinPath(m_directory, "ready.part")));
        CSystem::deleteFile(CStringManager::Utf8ToUnicode(CSystem::joinPath(m_directory, "startup-error")));
        CSystem::deleteFile(CStringManager::Utf8ToUnicode(CSystem::joinPath(m_directory, "startup-error.part")));
#ifdef _WIN32
        RemoveDirectoryW(CStringManager::Utf8ToUnicode(m_directory).c_str());
#else
        rmdir(m_directory.c_str());
#endif
        m_directory.clear();
    }
}

bool CookVideoHttp::issue(const std::string& path, const std::string& version, const std::string& viewer,
    std::string& url, std::string& message, int32_t* expiresIn,
    const std::string& grant, const std::string& resource, bool refresh)
{
    return CookMediaTickets::issue(path, version, viewer, url, message, expiresIn, grant, resource, refresh);
}
