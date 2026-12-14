#include "ProcessWorkMemory.h"
#include "ProcessWorkReceiveQueue.h"
#include "ProcessWorkProtocol.h"
#include "CSystem/CSystemAPI.h"
#include <algorithm>
#include <limits>

ProcessWorkQueueOptions::ProcessWorkQueueOptions() :
m_distributedCounters(-1), m_maintenanceInterval(64), m_maintenanceBudget(8), m_capacityRetries(4096),
m_capacitySleepMilliseconds(1), m_consumerYieldInterval(4096), m_cancelableReservations(false)
{

}

LockFreeQueueResult ProcessWorkQueueOptions::configureProducerCounters(bool distributed)
{
    m_distributedCounters = distributed ? 1 : 0;
    return LockFreeQueueSuccess;
}

LockFreeQueueResult ProcessWorkQueueOptions::configureCancelableReservations(bool enabled)
{
    m_cancelableReservations = enabled;
    return LockFreeQueueSuccess;
}

LockFreeQueueResult ProcessWorkQueueOptions::configureEntryOnly(bool enabled)
{
    return enabled ? LockFreeQueueInvalidConfiguration : LockFreeQueueSuccess;
}

LockFreeQueueResult ProcessWorkQueueOptions::configureAutomaticMaintenance(uint32_t interval, size_t workBudget)
{
    if (interval == 0 || workBudget == 0)
    {
        return LockFreeQueueInvalidConfiguration;
    }
    m_maintenanceInterval = interval;
    m_maintenanceBudget = workBudget;
    return LockFreeQueueSuccess;
}

LockFreeQueueResult ProcessWorkQueueOptions::configureCapacityWait(uint32_t retriesBeforeSleep, uint32_t sleepMilliseconds)
{
    if (sleepMilliseconds == 0)
    {
        return LockFreeQueueInvalidConfiguration;
    }
    m_capacityRetries = retriesBeforeSleep;
    m_capacitySleepMilliseconds = sleepMilliseconds;
    return LockFreeQueueSuccess;
}

LockFreeQueueResult ProcessWorkQueueOptions::configureConsumerYieldInterval(uint32_t operations)
{
    if (operations == 0 || operations > 65536)
    {
        return LockFreeQueueInvalidConfiguration;
    }
    m_consumerYieldInterval = operations;
    return LockFreeQueueSuccess;
}

bool ProcessWorkQueueOptions::valid() const
{
    return m_distributedCounters >= -1 && m_distributedCounters <= 1 && m_maintenanceInterval != 0 &&
        m_maintenanceBudget != 0 && m_capacitySleepMilliseconds != 0 &&
        m_consumerYieldInterval != 0 && m_consumerYieldInterval <= 65536;
}

ProcessWorkMemoryConfig::ProcessWorkMemoryConfig() :
m_reserveBytes(256ULL * 1024 * 1024), m_reservePercent(10), m_lowMemory(false),
m_growthBytes(4ULL * 1024 * 1024), m_retryMilliseconds(100), m_localQueueBytes(-1),
m_localQueueInitialCapacity(64), m_receiveBatchReserve(0), m_receiveBatchBytes(65536 + 32),
m_receiveBatchMaximumBytes(-1), m_receiveBatchCacheLimit(8), m_postBufferReserve(0), m_postBufferSlotBytes(128), m_postBufferMaximum(-1)
{

}

const uint64_t ProcessWorkMemory::LowMemoryThreshold;

bool ProcessWorkMemory::needsLowMemory(Role role, uint64_t total, uint64_t available)
{
    if (total == 0 || available > total) { return false; }
    return role == Role::Server ? total < (8ULL << 30) : available < total - available;
}

bool ProcessWorkMemory::needsLowMemory(Role role)
{
    uint64_t total = 0, available = 0, addressSpace = 0, commit = 0;
    return CSystem::queryMemoryAvailability(total, available, addressSpace, commit) &&
        needsLowMemory(role, total, available);
}

void ProcessWorkMemoryConfig::useLowMemory()
{
    m_lowMemory = true;
    m_reserveBytes = ProcessWorkMemory::LowMemoryThreshold;
    m_reservePercent = 0;
    const int64_t queueBytes = 2 * 1024 * 1024;
    m_growthBytes = (std::min)(m_growthBytes, uint64_t(1024 * 1024));
    m_localQueueBytes = m_localQueueBytes < 0 ? queueBytes : (std::min)(m_localQueueBytes, queueBytes);
    const size_t initialLimit = (std::min)(m_localQueueInitialCapacity, uint32_t(8));
    m_queuePool.initialCapacity = (std::min)(m_queuePool.initialCapacity, initialLimit);
    m_freeQueuePool.initialCapacity = (std::min)(m_freeQueuePool.initialCapacity, initialLimit);
    // 两个池独立配置时保留默认兼容值，使 queueConfig 采用各池自己的初始容量。
    m_localQueueInitialCapacity = m_queuePool.initialCapacity == m_freeQueuePool.initialCapacity ?
        static_cast<uint32_t>(m_queuePool.initialCapacity) : 64;
    m_receiveBatchReserve = 0;
    m_receiveBatchBytes = (std::min)(m_receiveBatchBytes, uint32_t(65536 + 32));
    m_receiveBatchMaximumBytes = m_receiveBatchMaximumBytes < 0 ? queueBytes : (std::min)(m_receiveBatchMaximumBytes, queueBytes);
    m_receiveBatchCacheLimit = m_receiveBatchCacheLimit == 0 ? 0 : 1;
    m_postBufferReserve = 0;
    m_postBufferMaximum = m_postBufferMaximum < 0 ? 32 : (std::min)(m_postBufferMaximum, int64_t(32));
}

bool ProcessWorkMemoryConfig::setLocalQueueLimitMB(int64_t megabytes)
{
    const int64_t bytesPerMB = 1024 * 1024;
    if (megabytes != -1 && (megabytes <= 0 || megabytes > INT64_MAX / bytesPerMB))
    {
        return false;
    }
    m_localQueueBytes = megabytes == -1 ? -1 : megabytes * bytesPerMB;
    return true;
}

/** 校验接收批次大小、保留数量和硬上限，用除法避免预留数乘法溢出
@param [in] bytes 标准记录区大小
@param [in] maximum 实际存储最大字节数，-1不限
@param [in] cache 已归还批次的缓存数量，-1不限
@param [in] reserve 启动时预留的标准批次数
@return true表示启动预留和至少一个完整标准批次能放入上限
*/
static bool ValidReceiveBatchPool(uint32_t bytes, int64_t maximum, int64_t cache, uint32_t reserve)
{
    if (bytes < 17 || bytes > INT32_MAX || cache < -1 || maximum < -1)
    {
        return false;
    }
    const uint64_t limit = maximum == -1 ? static_cast<uint64_t>(INT64_MAX) : static_cast<uint64_t>(maximum);
    return limit / (static_cast<uint64_t>(bytes) + sizeof(ProcessWorkReceiveBatch)) >= (std::max)(uint32_t(1), reserve);
}

int32_t ProcessWorkMemoryConfig::receivePayloadLimit(int32_t blockBytes) const
{
    if (blockBytes < 12 || blockBytes == INT32_MAX || m_localQueueBytes < -1 || m_receiveBatchMaximumBytes < -1)
    {
        return -1;
    }
    int64_t limit = blockBytes - 12;
    // 本机积压计入 12 字节包头、终止字节和每条记录的 264 字节记账。
    if (m_localQueueBytes != -1) { limit = (std::min)(limit, m_localQueueBytes - 277); }
    if (m_receiveBatchMaximumBytes != -1)
    {
        // 完整批次另存 4 字节长度，并计入批次对象本身的空间。
        limit = (std::min)(limit, m_receiveBatchMaximumBytes - static_cast<int64_t>(sizeof(ProcessWorkReceiveBatch)) - 17);
    }
    return static_cast<int32_t>((std::max)(int64_t(-1), limit));
}

bool ProcessWorkMemoryConfig::setReceiveBatchPool(uint32_t batchBytes, int64_t maximumBytes, int64_t cacheLimit)
{
    if (!ValidReceiveBatchPool(batchBytes, maximumBytes, cacheLimit, m_receiveBatchReserve))
    {
        return false;
    }
    m_receiveBatchBytes = batchBytes;
    m_receiveBatchMaximumBytes = maximumBytes;
    m_receiveBatchCacheLimit = cacheLimit;
    return true;
}

bool ProcessWorkMemory::valid(const ProcessWorkMemoryConfig& config)
{
    return config.m_reservePercent <= 90 && config.m_growthBytes != 0 && config.m_retryMilliseconds != 0 &&
        config.m_localQueueBytes >= -1 && config.m_localQueueBytes != 0 &&
        config.m_localQueueInitialCapacity != 0 &&
        ValidReceiveBatchPool(config.m_receiveBatchBytes, config.m_receiveBatchMaximumBytes, config.m_receiveBatchCacheLimit, config.m_receiveBatchReserve) &&
        config.m_receiveBatchReserve <= (std::numeric_limits<uint32_t>::max)() - 32 && config.m_postBufferMaximum >= -1 &&
        (config.m_postBufferSlotBytes == 64 || config.m_postBufferSlotBytes == 128) &&
        (config.m_postBufferMaximum == -1 || config.m_postBufferReserve <= static_cast<uint64_t>(config.m_postBufferMaximum));
}

bool ProcessWorkMemory::queueConfig(const ProcessWorkMemoryConfig& config, bool freeQueue, LockFreeQueuePoolConfig& pool)
{
    const LockFreeQueuePoolConfig& selected = freeQueue ? config.m_freeQueuePool : config.m_queuePool;
    if (config.m_localQueueInitialCapacity != 64 && selected.initialCapacity != 64 &&
        selected.initialCapacity != config.m_localQueueInitialCapacity)
    {
        return false;
    }
    try
    {
        pool = selected;
        if (config.m_localQueueInitialCapacity != 64)
        {
            pool.initialCapacity = config.m_localQueueInitialCapacity;
        }
        return true;
    }
    catch (...)
    {
        // 复制业务提供的增长通知可能失败，调用方仅在成功后使用输出配置。
        return false;
    }
}

uint64_t ProcessWorkMemory::initialReceiveBytes(int32_t bytes, int32_t initial)
{
    if (bytes < 12 || bytes == INT32_MAX || initial < 1 || initial > 0xffffff)
    {
        return 0;
    }
    // 完全内联的小包不创建逐正文映射，只计元数据及管理余量。
    const uint64_t bodyBytes = static_cast<size_t>(bytes) <= sizeof(static_cast<ProcessWorkSharedBlock*>(nullptr)->m_inlineData) ?
        0 : (static_cast<uint64_t>(bytes) + 65536) * initial;
    return bodyBytes + 2 * 65536 +
        (static_cast<uint64_t>(initial) / 256 + 1) * (sizeof(ProcessWorkSharedMetadata) + 65536);
}

bool ProcessWorkMemory::allows(const ProcessWorkMemoryConfig& config, uint64_t bytes)
{
    return allows(config, bytes, false);
}

bool ProcessWorkMemory::allows(const ProcessWorkMemoryConfig& config, uint64_t bytes, bool totalOnly)
{
    if (!valid(config))
    {
        return false;
    }
    uint64_t available = 0;
    uint64_t total = 0;
    uint64_t virtualBytes = 0;
    uint64_t commitBytes = 0;
    if (!CSystem::queryMemoryAvailability(total, available, virtualBytes, commitBytes))
    {
        return false;
    }
    // Windows 单独给进程虚拟地址空间留出余量；其他原生平台未提供这项限制。
    const uint64_t virtualReserve = 16ULL * 1024 * 1024;
    if (!totalOnly && virtualBytes != UINT64_MAX && (virtualBytes <= virtualReserve || bytes > virtualBytes - virtualReserve))
    {
        return false;
    }
    if (totalOnly) { return allowsPhysical(config, bytes, total, total); }
    if (bytes > commitBytes) { return false; }
    const uint64_t capacity = config.m_lowMemory ? available : (std::min)(available, commitBytes);
    return allowsPhysical(config, bytes, total, capacity);
}

bool ProcessWorkMemory::allowsPhysical(const ProcessWorkMemoryConfig& config, uint64_t bytes, uint64_t total, uint64_t capacity)
{
    if (config.m_lowMemory)
    {
        return capacity >= LowMemoryThreshold && bytes <= capacity;
    }
    const uint64_t reserve = (std::max)(config.m_reserveBytes, total / 100 * config.m_reservePercent);
    return reserve < capacity && bytes <= capacity - reserve;
}
