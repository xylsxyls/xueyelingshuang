#include "LogTestServerReceive.h"
#include "NetServerEnrollment.h"
#include "CDump/CDumpAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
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

int main()
{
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
    if (execution.status() != NI_OK || !work.canStartExclusiveReceive() || !work.addProcessReceiveCallback(&inbox))
    {
        return 1;
    }
    const bool receiving = work.initReceive(kNetSenderLocalReceiveBytes, 64);
    while (receiving && !g_stop.load(std::memory_order_relaxed))
    {
        int32_t pid = 0;
        if (NetSenderService::findGateway(0, pid) == NI_OK)
        {
            NetSenderServiceGateway service(inbox);
            LogTestServerReceive receiver(service);
            if (service.connect(pid, PROJECT_LOGTEST, NetServerEnrollment::proof, nullptr, &receiver) == NI_OK)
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