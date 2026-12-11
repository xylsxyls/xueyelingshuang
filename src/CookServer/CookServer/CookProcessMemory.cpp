#include "CookProcessMemory.h"
#include "ProcessWork/ProcessWorkAPI.h"
#include "NetSender/NetSenderAPI.h"
#include "CSystem/CSystemAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <algorithm>

namespace {
const uint64_t MiB = 1024ULL * 1024;
const uint64_t ReserveBytes = 128 * MiB;
const uint32_t ReservePercent = 5;
// 网关和语音发送器都声明 128 KiB 正文；ProcessWork 另需 12 字节头。
const int32_t BlockBytes = 131072 + 12;
const int32_t InitialBlocks = 8;
const int32_t GrowthBlocks = 8;
const int32_t GrowthRounds = 7;
}

bool CookProcessMemory::configure(std::string& error)
{
    CTaskThreadManager& threads = CTaskThreadManager::instance();
    ProcessWorkConfig ipc;
    CTaskThreadConfig& worker = ipc.m_manager.m_defaultThread;
    // 减少每个空闲执行者的启动记录，保留队列及任务池的正常增长能力。
    worker.m_taskMap.initialCapacity = 16;
    worker.m_queue.initialCapacity = 16;
    ipc.m_readThread = worker;
    ipc.m_receiveThread = worker;
    ipc.m_postThread = worker;
    if (threads.configure(ipc.m_manager).m_status != CTaskThreadOk)
    {
        error = "cannot configure Cook task thread pools";
        return false;
    }
    ipc.m_receiveMemory.m_reserveBytes = ipc.m_postMemory.m_reserveBytes = ReserveBytes;
    ipc.m_receiveMemory.m_reservePercent = ipc.m_postMemory.m_reservePercent = ReservePercent;
    ipc.m_receiveMemory.m_growthBytes = MiB;
    ipc.m_postMemory.m_postBufferMaximum = 64;
    if (!ipc.m_receiveMemory.setLocalQueueLimitMB(4) || !ipc.m_postMemory.setLocalQueueLimitMB(4) ||
        !ipc.m_receiveMemory.setReceiveBatchPool(65568, 4 * MiB, 2) ||
        !ipc.setSendMappingReserve(ReserveBytes, ReservePercent))
    {
        error = "invalid Cook ProcessWork memory settings";
        return false;
    }
    if (ProcessWorkMemory::needsLowMemory(ProcessWorkMemory::Role::Server))
    {
        ipc.useLowMemory();
    }
    if (!NetSenderDesktopBackend::processWork().configure(ipc))
    {
        error = "cannot configure Cook ProcessWork memory";
        return false;
    }
    return true;
}

bool CookProcessMemory::startReceiver(std::string& error)
{
    ProcessWork& work = NetSenderDesktopBackend::processWork();
    const int32_t initial = work.lowMemoryMode() ? ProcessWorkMemory::LowMemoryBlocks : InitialBlocks;
    const int32_t growth = work.lowMemoryMode() ? ProcessWorkMemory::LowMemoryBlocks : GrowthBlocks;
    if (work.initReceive(BlockBytes, initial, 1, growth, 60, GrowthRounds))
    {
        LOGINFO("Cook IPC ready: payloadBytes=%d initialBlocks=%d maxBlocks=%d backlogMiB=%d idleSeconds=60",
            BlockBytes - 12, initial, initial + growth * GrowthRounds, work.lowMemoryMode() ? 2 : 4);
        return true;
    }
    error = "cannot initialize ProcessWork IPC receiver";
    uint64_t physical = 0, available = 0, virtualBytes = 0;
    if (CSystem::queryMemoryAvailability(physical, available, virtualBytes))
    {
        const uint64_t startupBytes = ProcessWorkMemory::initialReceiveBytes(BlockBytes, initial);
        const uint64_t reserve = work.lowMemoryMode() ? ProcessWorkMemory::LowMemoryThreshold : (std::max)(ReserveBytes, physical / 100 * ReservePercent);
        error += " (availableMiB=" + std::to_string(available / MiB) + ", totalMiB=" + std::to_string(physical / MiB) +
            ", reserveMiB=" + std::to_string(reserve / MiB) + ", startupBytes=" + std::to_string(startupBytes) + ")";
    }
    return false;
}
