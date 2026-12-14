#include "LogSender.h"
#include "ProcessWork/ProcessWorkAPI.h"
#include "ProtoMessageManager/ProtoMessageManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include "IntDateTime/IntDateTimeAPI.h"
#include <chrono>
#include <cstdio>
#include <cstdarg>
#ifdef __unix__
#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif
#include "LogTestMessage.pb.h"

LogSenderAPI LogSenderInterface* logInstance()
{
    return &LogSender::instance();
}

LogSender::LogSender()
{
    m_processPid = CSystem::currentProcessPid();
    m_processName = CSystem::GetCurrentExeFullName();
    m_loginName = CSystem::getComputerName();
}

LogSender& LogSender::instance()
{
    static LogSender logSender;
    return logSender;
}

void LogSender::logTestUniqueOpen()
{
    if (logTestExist())
    {
        return;
    }
    logTestOpen();
}

void LogSender::logTestUniqueClose()
{
    if (!logTestExist())
    {
        return;
    }
    logTestClose();
}

void LogSender::logTestOpen()
{
    const std::string directory = CSystem::GetCurrentDllPath();
    if (directory.empty())
    {
        return;
    }
    std::string name = "LogTest" + LOGTEST_CLIENT_VERSION;
#ifdef _MSC_VER
    name.append(".exe");
#endif
#if defined(__linux__) && defined(__aarch64__)
    const std::string armName = name + "_arm64";
    if (CSystem::DirOrFileExist(directory + armName) ||
        CSystem::DirOrFileExist(directory + "../LogTest/" + armName))
    {
        name = armName;
    }
#endif
    std::string path = directory + name;
    if (!CSystem::DirOrFileExist(path))
    {
        path = directory + "../LogTest/" + name;
    }
    if (!CSystem::DirOrFileExist(path))
    {
        return;
    }
#ifdef _MSC_VER
    if (reinterpret_cast<intptr_t>(::ShellExecuteA(nullptr, "open", path.c_str(), nullptr, nullptr, SW_HIDE)) <= 32)
    {
        return;
    }
#elif __unix__
    char launcher[] = "setsid";
    char forkChild[] = "-f";
    char* arguments[] = {launcher, forkChild, &path[0], nullptr};
    pid_t child = 0;
    if (posix_spawnp(&child, launcher, nullptr, nullptr, arguments, environ) != 0)
    {
        return;
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR)
    {
    }
#endif
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline && !logTestExist())
    {
        CSystem::Sleep(10);
    }
}

void LogSender::logSend(const LogPackage& package, const char* format, ...)
{
    std::string str;
    va_list args;
    va_start(args, format);
#ifdef _WIN32
    int size = _vscprintf(format, args);
#elif __unix__
    va_list argcopy;
    va_copy(argcopy, args);
    int size = vsnprintf(nullptr, 0, format, argcopy);
    va_end(argcopy);
#endif
    //?resize分配后string类会自动在最后分配\0，resize(5)则总长6
    if (size < 0)
    {
        va_end(args);
        return;
    }
    str.resize(size);
    if (size != 0)
    {
#ifdef _WIN32
        //?即便分配了足够内存，长度必须加1，否则会崩溃
        vsprintf_s(&str[0], size + 1, format, args);
#elif __unix__
        vsnprintf(&str[0], size + 1, format, args);
#endif
    }
    va_end(args);

    IntDateTime currentTime;
    const uint64_t time = static_cast<uint32_t>(currentTime.getDate()) |
        (static_cast<uint64_t>(currentTime.getTime()) << 32);

    bool isSend = false;
    bool isLocal = false;
    logtest::LogTestMessage message;
    message.set_logintdatetime(time);
    message.set_logpeopleid(package.m_peopleId);
    message.set_logprocesspid(m_processPid);
    message.set_loglevel(package.m_logLevel);
    message.set_logthreadid(CSystem::SystemThreadId());
    message.set_logname(package.m_logName);
    message.set_logfilename(package.m_fileName);
    message.set_logfunname(package.m_funName);
    if (package.m_isWriteLog)
    {
        message.set_logprocessname(m_processName);
    }
    if (package.m_isSendNet)
    {
        message.set_logprocessname(m_processName);
        message.set_logloginname(m_loginName);
        isSend = true;
    }
    message.set_logbuffer(str);
    std::string strMessage;
    if (!message.SerializeToString(&strMessage))
    {
        return;
    }

    if (package.m_isSendScreen)
    {
        isLocal = true;
    }

    send(strMessage, isSend ? LOGTEST_SEND_MESSAGE : isLocal ? LOGTEST_LOCAL_MESSAGE : LOGTEST_FILE_MESSAGE);
}

/** 判断接收器是否存在但本次发送尚未提交
@param [in] result ProcessWork 尝试发送的返回码
@return 生产者登记、并发竞争或队列容量暂时受限时返回 true
*/
static bool LogReceiverBusy(int32_t result)
{
    return result == PROCESS_WORK_BUSY || result == PROCESS_WORK_RESOURCE || result == PROCESS_WORK_CAPACITY;
}

void LogSender::logTestClose()
{
    ProtoMessage message;
    message[LOG_CLOSE] = (int32_t)true;
    std::string strMessage;
    if (!message.toString(strMessage))
    {
        return;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    for (;;)
    {
        const int32_t result = ProcessWork::instance().trySend("LogTest" + LOGTEST_CLIENT_VERSION,
            strMessage.data(), static_cast<int32_t>(strMessage.size()), LOGTEST_MESSAGE, false, false);
        if (result == PROCESS_WORK_SENT)
        {
            break;
        }
        if (!LogReceiverBusy(result) || std::chrono::steady_clock::now() >= deadline)
        {
            return;
        }
        CSystem::Sleep(1);
    }
    while (std::chrono::steady_clock::now() < deadline && logTestExist())
    {
        CSystem::Sleep(10);
    }
}

void LogSender::set(bool dealLog)
{
    ProtoMessage message;
    message[LOG_SET] = (int32_t)true;
    message[LOG_SET_DEAL_LOG] = (int32_t)dealLog;
    std::string strMessage;
    if (message.toString(strMessage))
    {
        send(strMessage, LOGTEST_MESSAGE);
    }
}

bool LogSender::logTestExist()
{
    const int32_t result = ProcessWork::instance().trySend("LogTest" + LOGTEST_CLIENT_VERSION,
        nullptr, 0, HEART, false, false);
    return result == PROCESS_WORK_SENT || LogReceiverBusy(result);
}

void LogSender::send(const std::string& message, int32_t type)
{
    ProcessWork::instance().send("LogTest" + LOGTEST_CLIENT_VERSION, message, static_cast<MessageType>(type));
}