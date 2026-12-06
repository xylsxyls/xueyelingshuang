#include "ServerReceive.h"
#include "NetServerEnrollment.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <thread>

static_assert(ATOMIC_BOOL_LOCK_FREE == 2, "The shutdown flag must be signal-safe");
static std::atomic<bool> g_stop(false);

/** Publish shutdown intent. IPC cleanup runs on the main executor. */
static void requestStop(int)
{
    g_stop.store(true, std::memory_order_relaxed);
}

int main()
{
    std::signal(SIGINT, requestStop);
    std::signal(SIGTERM, requestStop);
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
            NetSenderService service(inbox);
            ServerReceive receiver(service);
            if (service.connectManaged(pid, PROJECT_QUANT_GATEWAY, NetServerEnrollment::proof, nullptr, &receiver) == NI_OK)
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
                service.shutdown();
            }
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
    return receiving ? 0 : 1;
}