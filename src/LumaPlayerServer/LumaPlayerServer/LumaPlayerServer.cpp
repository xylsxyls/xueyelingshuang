#include "LumaPlayerServer.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <chrono>
#include <csignal>
#include <cstdio>

// 系统信号回调唯一允许的轻量停止通知。
static volatile sig_atomic_t g_lumaServiceSignal = 0;
/** 只记录系统停止信号，不调用非信号安全的线程或网络库
@param [in] signal 操作系统信号编号
*/
static void LumaServiceSignal(int signal)
{
    (void)signal;
    g_lumaServiceSignal = 1;
}

/** 解析有界无符号十进制参数，拒绝符号、尾随字符和溢出
@param [in] text 输入字符串
@param [in] maximum 允许上限
@param [out] result 成功时写入数值，失败保持不变
@return 参数是否合法
*/
static bool LumaServiceNumber(const std::string& text, uint32_t maximum, uint32_t& result)
{
    if (text.empty() || text.size() > 10 || text.find_first_not_of("0123456789") != std::string::npos)
    {
        return false;
    }
    uint64_t value = 0;
    for (char character : text)
    {
        value = value * 10 + character - '0';
    }
    if (value > maximum)
    {
        return false;
    }
    result = static_cast<uint32_t>(value);
    return true;
}

int main(int argc, char** argv)
{
    std::vector<std::string> arguments;
    if (!CSystem::commandArguments(argc, argv, arguments))
    {
        return 2;
    }
    uint32_t pid = 0;
    uint32_t runFor = 0;
    bool lowMemory = false;
    std::string stopFile;
    for (const std::string& argument : arguments)
    {
        if (argument == "--version")
        {
            std::puts("LumaPlayerServer 1.1");
            return 0;
        }
        if (argument == "--help")
        {
            std::puts("LumaPlayerServer 1.1: --gateway-pid=N (default discover), --run-for-ms=N, --stop-file=UTF8_PATH, --low-memory (automatic on hosts up to 2 GiB); product=101, protocol=3");
            return 0;
        }
        if (argument == "--low-memory")
        {
            lowMemory = true;
        }
        else if (argument.compare(0, 14, "--gateway-pid=") == 0)
        {
            if (!LumaServiceNumber(argument.substr(14), INT32_MAX, pid))
            {
                return 2;
            }
        }
        else if (argument.compare(0, 13, "--run-for-ms=") == 0)
        {
            if (!LumaServiceNumber(argument.substr(13), UINT32_MAX, runFor))
            {
                return 2;
            }
        }
        else if (argument.compare(0, 12, "--stop-file=") == 0)
        {
            stopFile = argument.substr(12);
        }
        else
        {
            std::fputs("invalid LumaPlayerServer option; use --help\n", stderr);
            return 2;
        }
    }
    if (LumaPlayerServiceTask::configureExecution() != NI_OK)
    {
        std::fputs("Failed to configure gateway execution host\n", stderr);
        return 3;
    }
    std::signal(SIGINT, LumaServiceSignal);
    std::signal(SIGTERM, LumaServiceSignal);
    uint64_t physicalBytes = 0, availableBytes = 0, virtualBytes = 0;
    if (CSystem::queryMemoryAvailability(physicalBytes, availableBytes, virtualBytes) &&
        physicalBytes <= 2ULL * 1024 * 1024 * 1024)
    {
        lowMemory = true;
    }
    std::shared_ptr<LumaPlayerServiceTask> task(new LumaPlayerServiceTask(static_cast<int32_t>(pid), lowMemory));
    const uint32_t thread = CTaskThreadManager::instance().init();
    auto executor = CTaskThreadManager::instance().getThreadInterface(thread);
    if (!executor)
    {
        return 3;
    }
    if (!executor->tryPostTaskResult(task).m_committed)
    {
        for (;;)
        {
            const CTaskThreadResult retired = CTaskThreadManager::instance().uninit(thread);
            if (retired.m_status == CTaskThreadOk || retired.m_status == CTaskThreadNotFound ||
                retired.m_status == CTaskThreadCallbackFailure)
            {
                break;
            }
            CSystem::sleepPrecise(1);
        }
        std::fputs("Luma service task was not accepted\n", stderr);
        return 3;
    }
    executor.reset();
    const auto start = std::chrono::steady_clock::now();
    while (!task->done())
    {
        if (g_lumaServiceSignal != 0 || (runFor != 0 &&
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() >= runFor) ||
            (!stopFile.empty() && CSystem::fileExists(CStringManager::Utf8ToUnicode(stopFile))))
        {
            task->stopTask();
        }
        CSystem::Sleep(10);
    }
    for (;;)
    {
        const CTaskThreadResult retired = CTaskThreadManager::instance().uninit(thread);
        if (retired.m_status == CTaskThreadOk || retired.m_status == CTaskThreadNotFound ||
                retired.m_status == CTaskThreadCallbackFailure)
        {
            break;
        }
        CSystem::sleepPrecise(1);
    }
    if (task->error() != NI_OK)
    {
        std::fprintf(stderr, "Luma service failed: %d\n", task->error());
        return 1;
    }
    std::puts("LUMA_SERVICE_STOPPED");
    return 0;
}