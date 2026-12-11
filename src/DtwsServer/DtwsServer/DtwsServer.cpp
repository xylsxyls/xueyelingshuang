#include "ServerReceive.h"
#include "NetServerEnrollment.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CSystem/CSystemAPI.h"
#include <chrono>
#include <csignal>
#include <cstdio>
#include <thread>

static volatile std::sig_atomic_t g_stop = 0;
static const int32_t kInitialBlocks = 16;
static const int32_t kGrowthBlocks = 8;
static const int32_t kGrowthRounds = 6;
static const int32_t kIdleSeconds = 60;
static const int64_t kQueueLimitMiB = 4;
static const uint64_t kReserveFloor = 128ULL * 1024 * 1024;

static bool configureIpc(ProcessWork& work, bool lowMemory)
{
    ProcessWorkConfig ipc;
    if (lowMemory)
    {
        ipc.useLowMemory();
        return work.configure(ipc);
    }
    ProcessWorkMemoryConfig& receive = ipc.m_receiveMemory;
    // Preserve the physical-memory percentage check when opening or growing mappings.
    receive.m_reserveBytes = kReserveFloor;
    ipc.m_postMemory.m_reserveBytes = kReserveFloor;
    receive.m_localQueueInitialCapacity = kInitialBlocks;
    return receive.setLocalQueueLimitMB(kQueueLimitMiB) &&
        receive.setReceiveBatchPool(receive.m_receiveBatchBytes, kQueueLimitMiB * 1024 * 1024, 2) &&
        ipc.setSendMappingReserve(kReserveFloor, receive.m_reservePercent) && work.configure(ipc);
}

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
    ProcessWork& work = NetSenderDesktopBackend::processWork();
    const bool lowMemory = ProcessWorkMemory::needsLowMemory(ProcessWorkMemory::Role::Server);
    if (execution.status() != NI_OK || !work.canStartExclusiveReceive() || !configureIpc(work, lowMemory) ||
        !work.addProcessReceiveCallback(&inbox))
    {
        std::fputs("DtwsServer: IPC setup failed\n", stderr);
        return 1;
    }
    // One full gateway fragment per block, expanding only when the existing blocks are full.
    const bool receiving = lowMemory ? work.initLowMemoryReceive(kNetSenderLocalReceiveBytes) : work.initReceive(kNetSenderLocalReceiveBytes, kInitialBlocks, 0,
        kGrowthBlocks, kIdleSeconds, kGrowthRounds);
    if (!receiving)
    {
        std::fputs("DtwsServer: IPC receiver startup failed\n", stderr);
        uint64_t total = 0, available = 0, virtualBytes = 0;
        if (CSystem::queryMemoryAvailability(total, available, virtualBytes))
        {
            std::fprintf(stderr, "physical_mib=%llu available_mib=%llu\n",
                static_cast<unsigned long long>(total >> 20), static_cast<unsigned long long>(available >> 20));
        }
    }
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
