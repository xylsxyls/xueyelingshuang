#include "ProcessWorkReceiveQueue.h"
#include <algorithm>
#include "ProcessWorkTime.h"
#include <cstring>
#include <limits>
#include <climits>
#include <new>

/** 复制接收记录，短包以固定宽度首尾复制避免逐包调用通用memcpy
@param [out] target 至少bytes个可写字节，与source不重叠
@param [in] source 至少bytes个可读字节，允许未对齐；不会读取声明范围之外
@param [in] bytes 已校验的完整包头及正文长度，至少12字节
*/
static void CopyReceiveRecord(char* target, const char* source, size_t bytes)
{
    if (bytes <= 16)
    {
        std::memcpy(target, source, 8);
        std::memcpy(target + bytes - 8, source + bytes - 8, 8);
    }
    else if (bytes <= 32)
    {
        std::memcpy(target, source, 16);
        std::memcpy(target + bytes - 16, source + bytes - 16, 16);
    }
    else if (bytes <= 48)
    {
        std::memcpy(target, source, 16);
        std::memcpy(target + 16, source + 16, 16);
        std::memcpy(target + bytes - 16, source + bytes - 16, 16);
    }
    else
    {
        std::memcpy(target, source, bytes);
    }
}

ProcessWorkReceiveBatch::ProcessWorkReceiveBatch(size_t capacity) :
m_data(new (std::nothrow) char[capacity]), m_capacity(capacity), m_size(0)
{

}

ProcessWorkReceiveBatch::~ProcessWorkReceiveBatch()
{
    delete[] m_data;
}

ProcessWorkReceiveQueue::ProcessWorkReceiveQueue() :
m_building(nullptr), m_reserved(0), m_knownReleased(0), m_nextMemoryRetry(0), m_charged(0),
m_active(nullptr), m_readOffset(0), m_completed(0), m_released(0), m_cached(0), m_allocatedBytes(0), m_notified(false), m_notification(new Semaphore), m_storageGrows(0)
{

}

ProcessWorkReceiveQueue::~ProcessWorkReceiveQueue()
{
    clear();
}

/** 按实际批次预留求两个队列的启动配置及需要检查的系统预算。
@param [in] config 接收内存配置
@param [out] pool,freePool 实际就绪及空闲队列池配置
@param [out] budget 需要查询系统余量的字节数；小型惰性默认配置为 0
@return 各参数相容且预算可表示时返回 true
*/
static bool ReceiveQueuePools(const ProcessWorkMemoryConfig& config, LockFreeQueuePoolConfig& pool,
    LockFreeQueuePoolConfig& freePool, uint64_t& budget)
{
    if (!ProcessWorkMemory::valid(config) || !config.m_queueOptions.valid() || !config.m_freeQueueOptions.valid() ||
        !ProcessWorkMemory::queueConfig(config, false, pool) || !ProcessWorkMemory::queueConfig(config, true, freePool))
    {
        return false;
    }
    if (config.m_receiveBatchReserve != 0)
    {
        const size_t needed = static_cast<size_t>(config.m_receiveBatchReserve) + 32;
        pool.initialCapacity = (std::max)(pool.initialCapacity, needed);
        freePool.initialCapacity = (std::max)(freePool.initialCapacity, needed);
    }
    const uint64_t initial = (std::max)(pool.initialCapacity, freePool.initialCapacity);
    const uint64_t table = uint64_t(2) * 1024 * 1024 + static_cast<uint64_t>(config.m_receiveBatchReserve) * sizeof(ProcessWorkReceiveBatch*);
    const uint64_t reserve = (static_cast<uint64_t>(config.m_receiveBatchBytes) + sizeof(ProcessWorkReceiveBatch)) * config.m_receiveBatchReserve;
    if (initial > (UINT64_MAX - table - reserve) / 512) { return false; }
    budget = reserve != 0 || initial > 64 ? reserve + table + initial * 512 : 0;
    return true;
}

bool ProcessWorkReceiveQueue::canDeliver(const ProcessWorkMemoryConfig& config)
{
    return canDeliver(config, 0);
}

bool ProcessWorkReceiveQueue::canDeliver(const ProcessWorkMemoryConfig& config, uint64_t initialBytes)
{
    LockFreeQueuePoolConfig ready, idle;
    uint64_t budget = 0;
    if (!ReceiveQueuePools(config, ready, idle, budget) || ready.maximumCapacity == 1) { return false; }
    // 队列准备与共享块打开各有一次系统预算检查。替换前只按物理总量判定各自是否可能满足。
    if (initialBytes && !ProcessWorkMemory::allows(config, (std::max)(budget, initialBytes), true)) { return false; }
    // 一个就绪节点用作哨兵，空闲队列装不下时可直接释放批次。
    LockFreeQueue<ProcessWorkReceiveBatch*> probe(false);
    return probe.configurePool(ready) == LockFreeQueueSuccess && probe.configurePool(idle) == LockFreeQueueSuccess;
}

bool ProcessWorkReceiveQueue::configure(const ProcessWorkMemoryConfig& config)
{
    try
    {
        LockFreeQueuePoolConfig pool, freePool;
        uint64_t budget = 0;
        if (hasPending() || !ReceiveQueuePools(config, pool, freePool, budget) ||
            (budget != 0 && !ProcessWorkMemory::allows(config, budget)))
        {
            return false;
        }
        std::unique_ptr<Semaphore> notification(new Semaphore(config.m_notification));
        if (notification->initializationResult().status != SEMAPHORE_OK)
        {
            return false;
        }
        clear();
        m_config = config;
        m_ready.destroy();
        m_free.destroy();
        if (!config.m_queueOptions.apply(m_ready, false) || !config.m_freeQueueOptions.apply(m_free, false) ||
            m_ready.configurePool(pool) != LockFreeQueueSuccess || m_free.configurePool(freePool) != LockFreeQueueSuccess ||
            m_ready.setGrowPolicy(config.m_queueGrow) != LockFreeQueueSuccess || m_free.setGrowPolicy(config.m_freeQueueGrow) != LockFreeQueueSuccess ||
            m_ready.setShrinkPolicy(config.m_queueShrink) != LockFreeQueueSuccess || m_free.setShrinkPolicy(config.m_freeQueueShrink) != LockFreeQueueSuccess ||
            m_ready.tryInit() != LockFreeQueueSuccess || m_free.tryInit() != LockFreeQueueSuccess)
        {
            m_ready.destroy();
            m_free.destroy();
            return false;
        }
        try
        {
            m_unused.reserve(config.m_receiveBatchReserve);
        }
        catch (...)
        {
            m_ready.destroy();
            m_free.destroy();
            return false;
        }
        for (uint32_t i = 0; i < config.m_receiveBatchReserve; ++i)
        {
            ProcessWorkReceiveBatch* batch = new (std::nothrow) ProcessWorkReceiveBatch(m_config.m_receiveBatchBytes);
            if (batch == nullptr || batch->m_data == nullptr)
            {
                delete batch;
                clear();
                m_ready.destroy();
                m_free.destroy();
                return false;
            }
            // 初始化期间触及预留正文页；性能计时不包含首次触页。
            std::memset(batch->m_data, 0, m_config.m_receiveBatchBytes);
            m_allocatedBytes.fetch_add(static_cast<uint64_t>(m_config.m_receiveBatchBytes) + sizeof(ProcessWorkReceiveBatch), std::memory_order_relaxed);
            // 只在没有已归还热块时启用备用块，避免低积压也循环触及全部预分配内存。
            m_unused.push_back(batch);
        }
        m_notification.swap(notification);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

ProcessWorkReceiveBatch* ProcessWorkReceiveQueue::acquire(size_t bytes)
{
    ProcessWorkReceiveBatch* batch = nullptr;
    if (bytes <= m_config.m_receiveBatchBytes && m_free.pop(&batch))
    {
        m_cached.fetch_sub(1, std::memory_order_relaxed);
        batch->m_size = 0;
        return batch;
    }
    if (bytes <= m_config.m_receiveBatchBytes && !m_unused.empty())
    {
        batch = m_unused.back();
        m_unused.pop_back();
        batch->m_size = 0;
        return batch;
    }
    size_t capacity = (std::max)(bytes, static_cast<size_t>(m_config.m_receiveBatchBytes));
    uint64_t allocation = static_cast<uint64_t>(capacity) + sizeof(ProcessWorkReceiveBatch);
    const uint64_t limit = m_config.m_receiveBatchMaximumBytes == -1 ? static_cast<uint64_t>(INT64_MAX) :
        static_cast<uint64_t>(m_config.m_receiveBatchMaximumBytes);
    if (allocation > limit)
    {
        return nullptr;
    }
    // 为超标准记录先归还空闲块；仍在回调的批次保留所有权，搬运线程稍后重试。
    while (m_allocatedBytes.load(std::memory_order_acquire) > limit - allocation)
    {
        if (!m_unused.empty())
        {
            batch = m_unused.back();
            m_unused.pop_back();
        }
        else if (m_free.pop(&batch))
        {
            m_cached.fetch_sub(1, std::memory_order_relaxed);
        }
        else
        {
            return nullptr;
        }
        destroy(batch);
    }
    const uint64_t now = ProcessWorkTime::milliseconds();
    if (now < m_nextMemoryRetry)
    {
        return nullptr;
    }
    try
    {
        const uint64_t before = m_allocatedBytes.load(std::memory_order_acquire);
        if (m_config.m_policy)
        {
            ProcessWorkMemoryGrowContext context;
            context.m_kind = ProcessWorkReceiveBuffers;
            context.m_initialCapacity = (m_config.m_receiveBatchBytes + sizeof(ProcessWorkReceiveBatch)) * static_cast<uint64_t>(m_config.m_receiveBatchReserve);
            context.m_currentCapacity = before;
            context.m_successfulGrowCount = m_storageGrows;
            context.m_requiredGrowth = allocation;
            const uint64_t amount = (std::min)(m_config.m_policy->grow(context), limit - before);
            if (amount < allocation || amount > (std::numeric_limits<size_t>::max)())
            {
                m_nextMemoryRetry = now + m_config.m_retryMilliseconds;
                return nullptr;
            }
            allocation = amount;
            capacity = static_cast<size_t>(allocation - sizeof(ProcessWorkReceiveBatch));
        }
        if (!ProcessWorkMemory::allows(m_config, allocation))
        {
            m_nextMemoryRetry = now + m_config.m_retryMilliseconds;
            return nullptr;
        }
        batch = new (std::nothrow) ProcessWorkReceiveBatch(capacity);
        if (batch == nullptr || batch->m_data == nullptr)
        {
            delete batch;
            m_nextMemoryRetry = now + m_config.m_retryMilliseconds;
            return nullptr;
        }
        const uint64_t previous = m_allocatedBytes.fetch_add(allocation, std::memory_order_release);
        ++m_storageGrows;
        if (m_config.m_policy)
        {
            ProcessWorkMemoryGrowth growth;
            growth.m_kind = ProcessWorkReceiveBuffers;
            growth.m_previousCapacity = previous;
            growth.m_addedCapacity = allocation;
            growth.m_currentCapacity = previous + allocation;
            growth.m_successfulGrowCount = m_storageGrows;
            try
            {
                m_config.m_policy->grown(growth);
            }
            catch (...)
            {
                // 实际存储已建立；观察者异常不影响消息接纳，不重复释放或通知。
            }
        }
        return batch;
    }
    catch (...)
    {
        m_nextMemoryRetry = now + m_config.m_retryMilliseconds;
        return nullptr;
    }
}

bool ProcessWorkReceiveQueue::append(const char* source, size_t bytes)
{
    if (source == nullptr || bytes < 12 || bytes > static_cast<size_t>(INT32_MAX) ||
        bytes > (std::numeric_limits<size_t>::max)() - 5)
    {
        return false;
    }
    const bool limited = m_config.m_localQueueBytes != -1;
    const uint64_t charge = limited ? static_cast<uint64_t>(bytes) + 265 : 1;
    if (limited)
    {
        const uint64_t maximum = static_cast<uint64_t>(m_config.m_localQueueBytes);
        if (charge > maximum)
        {
            return false;
        }
        if (m_reserved - m_knownReleased > maximum - charge)
        {
            m_knownReleased = m_released.load(std::memory_order_acquire);
            if (m_reserved - m_knownReleased > maximum - charge)
            {
                return false;
            }
        }
    }
    const size_t record = bytes + 5;
    if (m_building != nullptr && m_building->m_capacity - m_building->m_size < record && !flush())
    {
        return false;
    }
    if (m_building == nullptr)
    {
        m_building = acquire(record);
        if (m_building == nullptr)
        {
            return false;
        }
    }
    const uint32_t length = static_cast<uint32_t>(bytes + 1);
    char* target = m_building->m_data + m_building->m_size;
    std::memcpy(target, &length, sizeof(length));
    CopyReceiveRecord(target + sizeof(length), source, bytes);
    target[sizeof(length) + bytes] = '\0';
    m_building->m_size += record;
    m_reserved += charge;
    m_charged.store(m_reserved, std::memory_order_release);
    return true;
}

bool ProcessWorkReceiveQueue::flush()
{
    if (m_building == nullptr)
    {
        return true;
    }
    if (m_ready.tryPushAndFence(m_building) != LockFreeQueueSuccess)
    {
        return false;
    }
    m_building = nullptr;
    if (!m_notified.load(std::memory_order_acquire) && !m_notified.exchange(true, std::memory_order_acq_rel))
    {
        m_notification->trySignal(true, false);
    }
    return true;
}

void ProcessWorkReceiveQueue::recycle(ProcessWorkReceiveBatch* batch)
{
    if (batch->m_capacity == m_config.m_receiveBatchBytes &&
        (m_config.m_receiveBatchCacheLimit == -1 || m_cached.load(std::memory_order_relaxed) <
        (std::max)(static_cast<uint64_t>(m_config.m_receiveBatchCacheLimit), static_cast<uint64_t>(m_config.m_receiveBatchReserve))))
    {
        m_cached.fetch_add(1, std::memory_order_relaxed);
        if (m_free.tryPush(batch) == LockFreeQueueSuccess)
        {
            return;
        }
        m_cached.fetch_sub(1, std::memory_order_relaxed);
    }
    destroy(batch);
}

void ProcessWorkReceiveQueue::destroy(ProcessWorkReceiveBatch* batch)
{
    if (batch != nullptr)
    {
        const uint64_t allocation = static_cast<uint64_t>(batch->m_capacity) + sizeof(ProcessWorkReceiveBatch);
        delete batch;
        m_allocatedBytes.fetch_sub(allocation, std::memory_order_release);
    }
}

void ProcessWorkReceiveQueue::wake()
{
    m_notification->trySignal(true, false);
}

void ProcessWorkReceiveQueue::clear()
{
    while (!m_unused.empty())
    {
        destroy(m_unused.back());
        m_unused.pop_back();
    }
    destroy(m_building);
    m_building = nullptr;
    destroy(m_active);
    m_active = nullptr;
    ProcessWorkReceiveBatch* batch = nullptr;
    while (m_ready.pop(&batch))
    {
        destroy(batch);
    }
    while (m_free.pop(&batch))
    {
        destroy(batch);
    }
    m_readOffset = 0;
    m_reserved = 0;
    m_knownReleased = 0;
    m_completed = 0;
    m_nextMemoryRetry = 0;
    m_charged.store(0);
    m_released.store(0);
    m_cached.store(0);
    m_allocatedBytes.store(0);
    m_storageGrows = 0;
    m_notified.store(false);
    m_notification->reset();
}

uint64_t ProcessWorkReceiveQueue::used() const
{
    if (m_config.m_localQueueBytes == -1)
    {
        return 0;
    }
    // 先读取完成端再读取发布端，避免查询途中消费赶上旧发布快照导致无符号下溢。
    const uint64_t released = m_released.load(std::memory_order_acquire);
    return m_charged.load(std::memory_order_acquire) - released;
}

bool ProcessWorkReceiveQueue::hasPending() const
{
    const uint64_t released = m_released.load(std::memory_order_acquire);
    return m_charged.load(std::memory_order_acquire) != released;
}

Semaphore& ProcessWorkReceiveQueue::notification()
{
    return *m_notification;
}
