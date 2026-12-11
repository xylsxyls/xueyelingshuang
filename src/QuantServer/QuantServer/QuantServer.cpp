#include "ServerReceive.h"
#include "NetServerEnrollment.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CSystem/CSystemAPI.h"
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <thread>

static_assert(ATOMIC_BOOL_LOCK_FREE == 2, "The shutdown flag must be signal-safe");
static std::atomic<bool> g_stop(false);

/** Publish shutdown intent. IPC cleanup runs on the main executor. */
static void requestStop(int)
{
    g_stop.store(true, std::memory_order_relaxed);
}

static int32_t configureGatewayLink(void* context, NetSenderLink& link)
{
    const ProcessWorkMemoryConfig& memory = *static_cast<const ProcessWorkMemoryConfig*>(context);
    NetSenderIpcOptions options;
    options.m_reserveBytes = memory.m_reserveBytes;
    options.m_reservePercent = memory.m_reservePercent;
    return link.configureRawIpcOptions(options);
}

static int32_t configureManagedGateway(void* context, NetEndpointRouter&, NetSenderServiceGateway& gateway)
{
    NetSenderServiceGatewayConfig config;
    config.m_context = context;
    config.m_configureLink = configureGatewayLink;
    return gateway.configure(config);
}

// Also leave the last startup failure beside the executable for launches from Explorer.
static int startupFailure(const char* stage, int code, bool retrying = false)
{
    uint64_t total = 0, available = 0, addressSpace = 0;
    const bool known = CSystem::queryMemoryAvailability(total, available, addressSpace);
    char message[256];
    std::sprintf(message, "QuantServer 1.1 %s: stage=%s result=%d memory_known=%d total_MiB=%llu available_MiB=%llu\n",
        retrying ? "retrying" : "startup failed", stage, code, int(known),
        static_cast<unsigned long long>(total >> 20), static_cast<unsigned long long>(available >> 20));
    std::fputs(message, stderr);
    std::fflush(stderr);
    try
    {
        const std::string dir = CSystem::parentDirectoryUtf8(CSystem::currentExecutablePathUtf8());
        if (!dir.empty())
        {
            const std::string path = CSystem::joinPath(dir, "QuantServer-startup.log");
            intptr_t log = CSystem::openFileHandle(path.c_str(), 2);
            if (log == -1) { log = CSystem::openFileHandle(path.c_str(), 3); }
            if (log != -1)
            {
                const uint32_t length = static_cast<uint32_t>(std::strlen(message));
                if (CSystem::writeFileHandle(log, 0, reinterpret_cast<const uint8_t*>(message), length))
                {
                    CSystem::resizeFileHandle(log, length);
                }
                CSystem::closeFileHandle(&log);
            }
        }
    }
    catch (const std::bad_alloc&) {}
    return 1;
}

int main()
{
    std::signal(SIGINT, requestStop);
    std::signal(SIGTERM, requestStop);
    NetExecution execution;
    NetSenderExecutionScope scope(execution);
    NetSenderLocalInbox inbox;
    ProcessWork& work = NetSenderDesktopBackend::processWork();
    // Keep all five gateway payload sizes, but bound the number of queued bodies of each size.
    NetBufferPoolConfig bodies;
    const int32_t slots[] = {1024, 512, 128, 16, 2};
    bodies.m_classes[0].initialCapacity = 16;
    for (size_t i = 0; i < sizeof(slots) / sizeof(slots[0]); ++i)
    {
        bodies.m_classes[i].maximumCapacity = slots[i];
    }
    NetSenderLocalInboxPools pools;
    pools.m_data = pools.m_control = pools.m_open = bodies;
    pools.m_queue.initialCapacity = 32;
    pools.m_queue.maximumCapacity = 1024;
    LockFreeHashMapPoolConfig records;
    records.initialCapacity = 32;
    records.maximumCapacity = 1024;
    records.directoryCapacity = 128;
    records.lookupCacheCapacity = 0;

    ProcessWorkConfig ipc;
    ProcessWorkMemoryConfig& memory = ipc.m_receiveMemory;
    NetSenderServiceConfig serviceConfig;
    const bool lowMemory = ProcessWorkMemory::needsLowMemory(ProcessWorkMemory::Role::Server);
    if (lowMemory)
    {
        ipc.useLowMemory();
        pools.m_queue.initialCapacity = 8;
        records.initialCapacity = 8;
        // The managed gateway link opens its own IPC sender, independently of the receiver.
        serviceConfig.m_context = &memory;
        serviceConfig.m_configureManaged = configureManagedGateway;
    }
    if (execution.status() != NI_OK) { return startupFailure("execution", execution.status()); }
    if (!work.canStartExclusiveReceive()) { return startupFailure("ipc_owner", 0); }
    if (lowMemory && !work.configure(ipc)) { return startupFailure("ipc_config", 0); }
    if (!lowMemory && (!memory.setLocalQueueLimitMB(4) || !memory.setReceiveBatchPool(memory.m_receiveBatchBytes, 4 * 1024 * 1024, 2)))
    {
        return startupFailure("receive_limits", 0);
    }
    const int32_t inboxStatus = inbox.configurePools(pools);
    if (inboxStatus != NI_OK) { return startupFailure("inbox_pools", inboxStatus); }
    if (!work.addProcessReceiveCallback(&inbox)) { return startupFailure("ipc_callback", 0); }
    const int32_t blocks = lowMemory ? ProcessWorkMemory::LowMemoryBlocks : 16;
    bool reported = false;
    while (!g_stop.load(std::memory_order_relaxed) &&
        !work.initReceive(kNetSenderLocalReceiveBytes, blocks, 0, blocks, 60, 7, memory))
    {
        if (!reported)
        {
            const uint64_t initialBytes = ProcessWorkMemory::initialReceiveBytes(kNetSenderLocalReceiveBytes, blocks);
            startupFailure(ProcessWorkMemory::allows(memory, initialBytes) ? "ipc_receiver" : "ipc_memory_budget", 0, true);
            reported = true;
        }
        std::this_thread::sleep_for(std::chrono::seconds(2));
    }
    if (!g_stop.load(std::memory_order_relaxed))
    {
        std::puts("QuantServer 1.1 IPC ready, waiting for gateway");
        std::fflush(stdout);
    }
    while (!g_stop.load(std::memory_order_relaxed))
    {
        int32_t pid = 0;
        if (NetSenderService::findGateway(0, pid) == NI_OK)
        {
            NetSenderService service(inbox);
            ServerReceive receiver(service);
            if (service.configure(serviceConfig) == NI_OK && service.configureQueuePools(bodies, records) == NI_OK &&
                service.connectManaged(pid, PROJECT_QUANT_GATEWAY, NetServerEnrollment::proof, nullptr, &receiver) == NI_OK)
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
    return 0;
}
