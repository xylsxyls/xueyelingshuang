#include "LogTestServerReceive.h"
#include "NetServerEnrollment.h"
#include "CDump/CDumpAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <thread>

static_assert(ATOMIC_BOOL_LOCK_FREE == 2, "The shutdown flag must be signal-safe");
static std::atomic<bool> g_stop(false);

/** Publish shutdown intent. IPC cleanup runs on the main executor. */
static void RequestStop(int)
{
    g_stop.store(true, std::memory_order_relaxed);
}

#ifdef _WIN32
static std::atomic<bool> g_stopped(false);

static BOOL WINAPI ConsoleStop(DWORD event)
{
    if (event == CTRL_CLOSE_EVENT || event == CTRL_BREAK_EVENT || event == CTRL_C_EVENT)
    {
        RequestStop(0);
        if (event == CTRL_CLOSE_EVENT)
        {
            for (size_t attempt = 0; attempt < 450 && !g_stopped.load(); ++attempt)
            {
                CSystem::Sleep(10);
            }
        }
        return TRUE;
    }
    return FALSE;
}
#endif

/** 在登记回调前限制 IPC 积压和批次缓存，收发映射继续服从系统余量保护
@param [in,out] work 桌面网关实际使用的 ProcessWork
@return 配置成功返回 true
*/
static bool ConfigureSmallReceiver(ProcessWork& work)
{
    ProcessWorkConfig config;
#ifdef _WIN32
    ProcessWorkMemoryConfig& memory = config.m_receiveMemory;
    memory.m_reserveBytes = 128ULL * 1024 * 1024;
    return memory.setLocalQueueLimitMB(4) &&
        memory.setReceiveBatchPool(memory.m_receiveBatchBytes, 4 * 1024 * 1024, 2) &&
        config.setSendMappingReserve(memory.m_reserveBytes, memory.m_reservePercent) &&
        work.configure(config);
#else
    config.useLowMemory();
    return work.configure(config);
#endif
}

int main(int argc, char** argv)
{
    uint64_t total = 0, available = 0, virtualBytes = 0;
#ifdef _WIN32
    bool lowMemory = CSystem::queryMemoryAvailability(total, available, virtualBytes) && total <= 2ULL * 1024 * 1024 * 1024;
#else
    bool lowMemory = CSystem::queryMemoryAvailability(total, available, virtualBytes) &&
        ProcessWorkMemory::needsLowMemory(ProcessWorkMemory::Role::Server, total, available);
#endif
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--help") == 0)
        {
#ifdef _WIN32
            std::puts("LogTestServer 1.2 [--low-memory] (automatic on hosts with up to 2 GiB RAM)");
#else
            std::puts("LogTestServer 1.2 [--low-memory] (automatic below 8 GiB physical RAM)");
#endif
            return 0;
        }
        if (std::strcmp(argv[i], "--low-memory") == 0) { lowMemory = true; }
    }
    CDump::declareDumpFile();
    std::signal(SIGINT, RequestStop);
    std::signal(SIGTERM, RequestStop);
#ifdef _WIN32
    SetConsoleCtrlHandler(ConsoleStop, TRUE);
#endif
    NetExecution execution;
    NetSenderExecutionScope scope(execution);
    NetSenderLocalInbox inbox;
    ProcessWork& work = NetSenderDesktopBackend::processWork();
    if (execution.status() != NI_OK || !work.canStartExclusiveReceive() ||
        (lowMemory && !ConfigureSmallReceiver(work)) || !work.addProcessReceiveCallback(&inbox))
    {
        std::fputs("LogTestServer IPC configuration failed\n", stderr);
        return 1;
    }
#ifdef _WIN32
    const bool receiving = lowMemory ? work.initReceive(kNetSenderLocalReceiveBytes, 16, 0, 16, 60, 7) :
        work.initReceive(kNetSenderLocalReceiveBytes, 64);
#else
    const bool receiving = lowMemory ? work.initLowMemoryReceive(kNetSenderLocalReceiveBytes) :
        work.initReceive(kNetSenderLocalReceiveBytes, 64);
#endif
    if (!receiving)
    {
        std::fprintf(stderr, "LogTestServer IPC startup failed (available bytes at startup: %llu)\n",
            static_cast<unsigned long long>(available));
    }
    else if (lowMemory)
    {
        std::printf("LogTestServer low-memory IPC: %d blocks, payload limit %d bytes\n",
            work.receiveBufferCount(), work.receivePayloadLimit());
        std::fflush(stdout);
    }
    while (receiving && !g_stop.load(std::memory_order_relaxed))
    {
        int32_t pid = 0;
        if (NetSenderService::findGateway(0, pid) == NI_OK)
        {
            NetSenderServiceGateway service(inbox);
            LogTestServerReceive receiver(service, lowMemory);
            if ((!lowMemory || service.configureReceiveWindow(256 * 1024) == NI_OK) &&
                service.connect(pid, PROJECT_LOGTEST, NetServerEnrollment::proof, nullptr, &receiver,
                    32, 1, lowMemory ? 64 : 0) == NI_OK)
            {
                while (!g_stop.load(std::memory_order_relaxed) && !receiver.closed())
                {
                    execution.begin();
                    if (!service.poll())
                    {
                        break;
                    }
                    receiver.advance();
                    std::this_thread::sleep_for(std::chrono::milliseconds(execution.remainingWaitMs(2)));
                }
            }
            service.shutdown();
        }
        if (!g_stop.load(std::memory_order_relaxed))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
    }
    while (!work.uninitReceiveCallback(&inbox))
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
#ifdef _WIN32
    g_stopped.store(true);
#endif
    return receiving ? 0 : 1;
}