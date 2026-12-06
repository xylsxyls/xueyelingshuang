#include "ServerReceive.h"
#include "NetServerEnrollment.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <chrono>
#include <csignal>
#include <thread>

static volatile std::sig_atomic_t g_stop = 0;

/** Publish shutdown intent. IPC cleanup runs on the main executor. */
static void requestStop(int)
{
    g_stop = 1;
}

int main()
{
    std::signal(SIGINT, requestStop);
    std::signal(SIGTERM, requestStop);
    NetExecution execution;
    NetSenderExecutionScope scope(execution);
    NetSenderLocalInbox inbox;
    ProcessWork& work = ProcessWork::instance();
    if (execution.status() != NI_OK || !work.canStartExclusiveReceive() || !work.addProcessReceiveCallback(&inbox))
    {
        return 1;
    }
    const bool receiving = work.initReceive(kNetSenderLocalReceiveBytes, 64);
    while (receiving && !g_stop)
    {
        int32_t pid = 0;
        if (NetSenderService::findGateway(0, pid) == NI_OK)
        {
            NetSenderService service(inbox);
            ServerReceive receiver(service);
            if (service.connectManaged(pid, PROJECT_DTWS_GATEWAY, NetServerEnrollment::proof, nullptr, &receiver) == NI_OK)
            {
                while (!g_stop && !receiver.closed())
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
        if (!g_stop)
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