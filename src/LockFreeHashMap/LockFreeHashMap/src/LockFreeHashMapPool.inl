#pragma once
#include <algorithm>
#include <chrono>
#include <limits>
#include <new>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

inline LockFreeHashMapPoolEntry::LockFreeHashMapPoolEntry() :
m_address(0),
m_count(0)
{

}

template <typename T>
LockFreeHashMapPoolSlot<T>::LockFreeHashMapPoolSlot() :
m_block(nullptr),
m_retired(0),
m_index(0),
m_kind(0)
{

}

template <typename T>
T* LockFreeHashMapPoolSlot<T>::payload()
{
#if defined(__cpp_lib_launder)
    // 通用池调用者也可用本接口做定位构造。无活对象时不能调用 launder。
    if (m_kind.load(std::memory_order_relaxed) != 0)
    {
        return livePayload();
    }
#endif
    return reinterpret_cast<T*>(&m_payload);
}

template <typename T>
T* LockFreeHashMapPoolSlot<T>::livePayload()
{
    T* address = reinterpret_cast<T*>(&m_payload);
#if defined(__cpp_lib_launder)
    return std::launder(address);
#else
    return address;
#endif
}

template <typename T>
LockFreeHashMapPoolBlock<T>::LockFreeHashMapPoolBlock() :
m_allocation(nullptr),
m_slots(nullptr),
m_bits(nullptr),
m_count(0),
m_words(0),
m_leases(0),
m_retired(0),
m_idle(0),
m_idleLease(0),
m_allocationAttempts(0),
m_reclaimCursor(0),
m_retiredHint(0),
m_pendingSlots(0)
{

}

template <typename T>
size_t LockFreeHashMapPoolBlock<T>::retiredHint() const
{
    if (m_words > 16 && m_pendingSlots.load(std::memory_order_relaxed) == 0)
    {
        return 0;
    }
    return m_retiredHint.load(std::memory_order_relaxed);
}

template <typename T>
LockFreeHashMapPoolBlock<T>::~LockFreeHashMapPoolBlock()
{
    // 只有借用数归零的空块才能关闭。整块释放仍结束每个槽对象的生命周期。
    const bool closed = m_leases.load(std::memory_order_relaxed) == (uint64_t(1) << 63);
    for (size_t i = 0; i < m_count; ++i)
    {
        if (!closed && m_slots[i].m_kind.load(std::memory_order_relaxed) != 0)
        {
            // 与标准容器相同，用户载荷的析构必须不抛异常
            m_slots[i].livePayload()->~T();
        }
        m_slots[i].~LockFreeHashMapPoolSlot<T>();
    }
    delete[] m_allocation;
    delete[] m_bits;
}

template <typename T>
bool LockFreeHashMapPoolBlock<T>::initialize(size_t count)
{
    typedef LockFreeHashMapPoolSlot<T> Slot;
    const size_t alignment = (std::max)(size_t(64), size_t(std::alignment_of<Slot>::value));
    const size_t maximum = (std::numeric_limits<size_t>::max)();
    if (!Slot::kAligned || m_allocation != nullptr || count == 0 || count > 65535 || count > (maximum - alignment + 1) / sizeof(Slot))
    {
        return false;
    }
    try
    {
        ++m_allocationAttempts;
        m_allocation = new (std::nothrow) unsigned char[count * sizeof(Slot) + alignment - 1];
        if (m_allocation == nullptr)
        {
            return false;
        }
        uintptr_t address = reinterpret_cast<uintptr_t>(m_allocation);
        size_t adjustment = static_cast<size_t>((alignment - (address & (alignment - 1))) & (alignment - 1));
        m_words = (count + 63) / 64;
        ++m_allocationAttempts;
        m_bits = new (std::nothrow) std::atomic<uint64_t>[m_words * 2];
        if (m_bits == nullptr)
        {
            return false;
        }
        // 占用位图的末字只开放有效槽。后半区退役位图全部从零开始。
        const size_t tail = count & 63;
        const uint64_t mask = tail == 0 ? 0 : (~uint64_t(0) << tail);
#if defined(__cpp_lib_atomic_value_initialization)
        // 原子默认构造已清零，只需封闭超出块容量的尾部位。
        if (mask != 0)
        {
            m_bits[m_words - 1].store(mask, std::memory_order_relaxed);
        }
#else
        // 较早的标准库默认构造不提供初值，必须在发布前完成全部原子的初始化。
        for (size_t i = 0; i < m_words * 2; ++i)
        {
            std::atomic_init(&m_bits[i], i == m_words - 1 ? mask : uint64_t(0));
        }
#endif
        // 使用数组定位构造的返回地址，后续下标访问始终落在同一个槽数组内。
        m_slots = ::new (static_cast<void*>(m_allocation + adjustment)) Slot[count];
        m_count = count;
        for (size_t i = 0; i < count; ++i)
        {
            m_slots[i].m_block = this;
            m_slots[i].m_index = static_cast<uint32_t>(i);
        }
        return true;
    }
    catch (...)
    {
        return false;
    }
}

template <typename T>
LockFreeHashMapPool<T>::LockFreeHashMapPool() :
m_directory(nullptr),
m_high(0),
m_budget(0),
m_peak(0),
m_grows(0),
m_allocations(0),
m_lastGrow(0),
m_cursor(0),
m_closedBlocks(0)
{

}

template <typename T>
LockFreeHashMapPool<T>::~LockFreeHashMapPool()
{
    freeBlocks();
    delete[] m_directory;
}

/** 无业务增长策略时，每次扩充当前容量的一半且至少 64 个槽；grow 再按物理单块上限裁剪
@param [in] capacity 已发布的容量
@return 请求新增的槽数
*/
inline size_t LockFreeHashMapDefaultGrowth(size_t capacity)
{
    return (std::max)(size_t(64), capacity / 2);
}

template <typename T>
bool LockFreeHashMapPool<T>::validConfig(const LockFreeHashMapPoolConfig& config, size_t required)
{
    const size_t maximum = (std::numeric_limits<size_t>::max)();
    const size_t blockLimit = 65535;
    const size_t initialBlocks = config.initialCapacity / blockLimit + (config.initialCapacity % blockLimit != 0 ? 1 : 0);
    const bool shape = LockFreeHashMapPoolSlot<T>::kAligned && config.maximumCapacity >= -1 && config.directoryCapacity != 0 &&
        config.directoryCapacity <= maximum / sizeof(LockFreeHashMapPoolEntry) && LockFreeHashMapEpoch::validCount(config.protectionRecordCount) &&
        (std::max)(config.initialCapacity, required) <= maximum / sizeof(LockFreeHashMapPoolSlot<T>) &&
        (config.maximumCapacity < 0 || static_cast<uint64_t>(config.maximumCapacity) >= (std::max)(config.initialCapacity, required)) &&
        (config.lookupCacheCapacity == 0 || (config.lookupCacheCapacity & (config.lookupCacheCapacity - 1)) == 0) &&
        initialBlocks <= config.directoryCapacity;
    if (!shape || required <= config.initialCapacity)
    {
        return shape;
    }
    size_t remainingBlocks = config.directoryCapacity - initialBlocks;
    size_t capacity = config.initialCapacity;
    while (remainingBlocks != 0 && !config.growPolicy)
    {
        const size_t count = LockFreeHashMapDefaultGrowth(capacity);
        if (count >= blockLimit)
        {
            break;
        }
        if (count >= required - capacity)
        {
            return true;
        }
        capacity += count;
        --remainingBlocks;
    }
    // 初始尾块不能填大；每次增长另用一项目录。用户策略不在预检中执行，只排除必然放不下的情况。
    const size_t missing = required - capacity;
    return missing / blockLimit + (missing % blockLimit != 0 ? 1 : 0) <= remainingBlocks;
}

template <typename T>
LockFreeHashMapStatus LockFreeHashMapPool<T>::initialize(const LockFreeHashMapPoolConfig& config)
{
    if (!LockFreeHashMapPoolSlot<T>::kAligned)
    {
        return LockFreeHashMapUnsupported;
    }
    if (m_directory != nullptr || !validConfig(config))
    {
        return LockFreeHashMapInvalidArgument;
    }
    return initializeValidated(config);
}

template <typename T>
LockFreeHashMapStatus LockFreeHashMapPool<T>::initializeValidated(const LockFreeHashMapPoolConfig& config)
{
    std::atomic<uintptr_t> pointer(0);
    std::atomic<uint32_t> kind(0);
    if (!pointer.is_lock_free() || !kind.is_lock_free())
    {
        return LockFreeHashMapUnsupported;
    }
    m_config = config;
    if (!m_epoch.initialize(config.protectionRecordCount))
    {
        // 仅失败时区分后端不支持与申请失败，成功路径不重复探测原子类型。
        return m_epoch.supported() ? LockFreeHashMapNoMemory : LockFreeHashMapUnsupported;
    }
    try
    {
        m_directory = new (std::nothrow) LockFreeHashMapPoolEntry[config.directoryCapacity];
    }
    catch (...)
    {
        return LockFreeHashMapNoMemory;
    }
    if (m_directory == nullptr)
    {
        return LockFreeHashMapNoMemory;
    }
    size_t remaining = config.initialCapacity;
    while (remaining != 0)
    {
        size_t count = (std::min)(remaining, size_t(65535));
        LockFreeHashMapStatus status = grow(count, nullptr);
        if (status != LockFreeHashMapOk)
        {
            freeBlocks();
            return status;
        }
        remaining -= count;
    }
    return LockFreeHashMapOk;
}

template <typename T>
LockFreeHashMapEpoch* LockFreeHashMapPool<T>::epoch()
{
    return &m_epoch;
}

template <typename T>
LockFreeHashMapPoolSlot<T>* LockFreeHashMapPool<T>::take(LockFreeHashMapPoolBlock<T>* block, LockFreeHashMapEpochRecord& record)
{
    const uint64_t closed = uint64_t(1) << 63;
    const uint64_t versionMask = UINT64_C(0x7fffffff00000000);
    // 保护代际保证块仍存活。满块无需修改租借计数；发现空位后仍须借用并重新验证。
    size_t word = record.m_wordHint;
    if (word >= block->m_words)
    {
        word %= block->m_words;
    }
    // 单保护记录下不存在并行借槽的四份临时预留，满块可跳过整张占用位图。
    if (block->m_words > 16 && m_epoch.count() == 1 &&
        static_cast<uint32_t>(block->m_leases.load(std::memory_order_relaxed)) == block->m_count)
    {
        return nullptr;
    }
    size_t checked = 0;
    while (block->m_bits[word].load(std::memory_order_relaxed) == UINT64_C(0xffffffffffffffff))
    {
        if (++checked == block->m_words)
        {
            return nullptr;
        }
        if (++word == block->m_words)
        {
            word = 0;
        }
    }
    uint64_t leases = block->m_leases.load(std::memory_order_relaxed);
    uint64_t next = 0;
    LockFreeHashMapContention contention;
    for (;;)
    {
        if ((leases & closed) != 0 || (leases & UINT64_C(0xffffffff)) > UINT64_C(0xfffffffb))
        {
            return nullptr;
        }
        // 活动序号饱和后仍可分配，仅由唯一维护者在无租约时重置并重新计时
        next = leases + 4 + ((leases & versionMask) == versionMask ? 0 : (uint64_t(1) << 32));
        if (block->m_leases.compare_exchange_weak(leases, next))
        {
            break;
        }
        contention.pause();
    }
    for (; checked < block->m_words; ++checked)
    {
        uint64_t occupied = block->m_bits[word].load(std::memory_order_relaxed);
        while (~occupied != 0)
        {
            uint64_t available = ~occupied;
            uint64_t claimed = 0;
            size_t count = 0;
            while (available != 0 && count < 4)
            {
                uint64_t lowest = available & (~available + 1);
                claimed |= lowest;
                available &= ~lowest;
                ++count;
            }
            if (block->m_bits[word].compare_exchange_weak(occupied, occupied | claimed))
            {
                // 先预留四份以防计数溢出；不足四槽时在发布缓存之前归还多余预留
                if (count < 4)
                {
                    block->m_leases.fetch_sub(4 - count);
                }
                size_t first = firstBit(claimed);
                claimed &= ~(uint64_t(1) << first);
                size_t cached = 0;
                while (claimed != 0)
                {
                    size_t bit = firstBit(claimed);
                    record.m_cachedSlots[cached++] = reinterpret_cast<uintptr_t>(block->m_slots + word * 64 + bit);
                    claimed &= ~(uint64_t(1) << bit);
                }
                record.m_cachedCount.store(cached, std::memory_order_relaxed);
                record.m_wordHint = static_cast<uint32_t>(word);
                return block->m_slots + word * 64 + first;
            }
            contention.pause();
        }
        if (++word == block->m_words)
        {
            word = 0;
        }
    }
    block->m_leases.fetch_sub(4);
    return nullptr;
}

template <typename T>
LockFreeHashMapPoolSlot<T>* LockFreeHashMapPool<T>::scan(LockFreeHashMapEpochRecord& record, size_t& capacity)
{
    capacity = 0;
    size_t cached = record.m_cachedCount.load(std::memory_order_relaxed);
    if (cached != 0)
    {
        LockFreeHashMapPoolSlot<T>* result = reinterpret_cast<LockFreeHashMapPoolSlot<T>*>(record.m_cachedSlots[cached - 1]);
        record.m_cachedCount.store(cached - 1, std::memory_order_relaxed);
        return result;
    }
    size_t high = scanLimit();
    if (high == 0)
    {
        return nullptr;
    }
    size_t index = record.m_blockHint;
    if (index >= high)
    {
        index %= high;
    }
    for (size_t checked = 0; checked < high; ++checked)
    {
        uintptr_t address = m_directory[index].m_address.load();
        if (address != 0 && (address & 1) == 0)
        {
            LockFreeHashMapPoolBlock<T>* block = reinterpret_cast<LockFreeHashMapPoolBlock<T>*>(address);
            LockFreeHashMapPoolSlot<T>* result = take(block, record);
            if (result != nullptr)
            {
                record.m_blockHint = index;
                return result;
            }
            capacity += block->m_count;
        }
        else if (address > 1)
        {
            // 关闭块仍占已发布容量，读取目录副本，不解引用已关闭的地址。
            capacity += m_directory[index].m_count.load();
        }
        if (++index == high)
        {
            index = 0;
        }
    }
    return nullptr;
}

template <typename T>
bool LockFreeHashMapPool<T>::hasRetired() const
{
    const size_t high = scanLimit();
    for (size_t index = 0; index < high; ++index)
    {
        const uintptr_t address = m_directory[index].m_address.load();
        if (address == 0 || (address & 1) != 0)
        {
            continue;
        }
        const LockFreeHashMapPoolBlock<T>* block = reinterpret_cast<LockFreeHashMapPoolBlock<T>*>(address);
        const size_t hint = block->retiredHint();
        if (hint == 0)
        {
            continue;
        }
        // 计数可能包含尚未发布或已经被领取的槽，只有实际看到退役位才触发恢复。
        size_t word = hint - 1;
        for (size_t checked = 0; checked < block->m_words; ++checked)
        {
            if (block->m_bits[block->m_words + word].load(std::memory_order_relaxed) != 0)
            {
                return true;
            }
            if (++word == block->m_words)
            {
                word = 0;
            }
        }
    }
    return false;
}

template <typename T>
LockFreeHashMapPoolSlot<T>* LockFreeHashMapPool<T>::transfer(LockFreeHashMapEpochRecord& record)
{
    uint64_t epoch = m_epoch.current();
    for (size_t i = 0; i < m_epoch.count(); ++i)
    {
        LockFreeHashMapEpochRecord* other = m_epoch.record(i);
        if (other == &record || other->m_cachedCount.load(std::memory_order_relaxed) == 0)
        {
            continue;
        }
        uint64_t empty = 0;
        if (!other->m_epoch.compare_exchange_strong(empty, epoch))
        {
            continue;
        }
        LockFreeHashMapPoolSlot<T>* result = nullptr;
        size_t count = other->m_cachedCount.load(std::memory_order_relaxed);
        if (count != 0)
        {
            result = reinterpret_cast<LockFreeHashMapPoolSlot<T>*>(other->m_cachedSlots[count - 1]);
            other->m_cachedCount.store(count - 1, std::memory_order_relaxed);
        }
        other->m_epoch.store(0, std::memory_order_release);
        if (result != nullptr)
        {
            return result;
        }
    }
    return nullptr;
}

template <typename T>
LockFreeHashMapPoolSlot<T>* LockFreeHashMapPool<T>::acquire(LockFreeHashMapEpochRecord& record, LockFreeHashMapStatus& status)
{
    return acquireForWrite(record, status, true, nullptr);
}

template <typename T>
LockFreeHashMapPoolSlot<T>* LockFreeHashMapPool<T>::acquireForWrite(LockFreeHashMapEpochRecord& record,
    LockFreeHashMapStatus& status, bool recoverCapacity, bool* deferred)
{
    /** 独立池没有表的清理信息
    @return 始终为 true，保留调用者要求的推迟语义
    */
    return acquireImpl(record, status, recoverCapacity, deferred, []() { return true; });
}

template <typename T>
template <typename Pending>
LockFreeHashMapPoolSlot<T>* LockFreeHashMapPool<T>::acquireImpl(LockFreeHashMapEpochRecord& record,
    LockFreeHashMapStatus& status, bool recoverCapacity, bool* deferred, const Pending& needsSweep)
{
    if (deferred != nullptr)
    {
        *deferred = false;
    }
    const bool outside = deferred != nullptr && recoverCapacity;
    status = LockFreeHashMapOk;
    size_t capacity = 0;
    LockFreeHashMapPoolSlot<T>* result = scan(record, capacity);
    LockFreeHashMapContention contention;
    while (result == nullptr)
    {
        // 空池没有可转移或退役的槽，不必反复扫描保护记录和回收位图。
        if (m_epoch.count() > 1 && budget() != 0)
        {
            result = transfer(record);
            if (result != nullptr)
            {
                break;
            }
            // 当前调用已持有记录。只有能另借记录且回收有进展时才值得再查一轮。
            if (recoverCapacity && !outside && reclaim() != 0)
            {
                result = scan(record, capacity);
                if (result == nullptr)
                {
                    result = transfer(record);
                }
                if (result != nullptr)
                {
                    break;
                }
            }
        }
        // 上限已满时保留真实的容量错误，外层仍会按预算尝试回收。
        if (defaultGrowthLimited())
        {
            status = LockFreeHashMapCapacityLimit;
            break;
        }
        // 满池且没有清理请求和实际退役位时直接评估增长，省去退出、回收及原键重查。
        if (outside && budget() != 0 && (needsSweep() || hasRetired()))
        {
            *deferred = true;
            status = LockFreeHashMapGrowthDeclined;
            break;
        }
        status = evaluateGrowth(record, capacity);
        // 需求增长时的用户异常和申请失败不能被并发归还的槽掩盖。唯一记录下也没有其他操作可归还槽。
        if (status != LockFreeHashMapOk && (status == LockFreeHashMapUserException ||
            status == LockFreeHashMapNoMemory || m_epoch.count() == 1 || budget() == 0))
        {
            break;
        }
        // 评估期间可能发布新槽或有其他线程归还槽。
        result = scan(record, capacity);
        if (result == nullptr && status != LockFreeHashMapOk)
        {
            // 增长评估期间可能有操作退出，最后复查已经交还的缓存槽。
            result = transfer(record);
        }
        if (result != nullptr)
        {
            status = LockFreeHashMapOk;
        }
        else if (status == LockFreeHashMapOk)
        {
            // 新发布的可用槽被别人先取走属于竞争，保留申请并重新评估资源。
            contention.pause();
        }
        else
        {
            break;
        }
    }
    if (result != nullptr && m_config.growFreeThreshold != 0 && !defaultGrowthLimited())
    {
        // 借用数包含临时预留和缓存，块容量减借用数是本块可用槽的保守下界。
        const LockFreeHashMapPoolBlock<T>* block = result->m_block;
        const size_t leases = static_cast<size_t>(block->m_leases.load() & UINT64_C(0xffffffff));
        // 当前记录独占的缓存已计入借用，不与块内尚未借出的空位重叠。
        const size_t available = leases < block->m_count ? block->m_count - leases : 0;
        if (available + record.m_cachedCount.load(std::memory_order_relaxed) > m_config.growFreeThreshold)
        {
            return result;
        }
        LockFreeHashMapPoolStats state = {};
        observe<false>(state, m_config.growFreeThreshold);
        if (state.reusableFree <= m_config.growFreeThreshold)
        {
            // 空闲量是弱一致观察。仅在本次实际归还了槽时更新，唯一记录由当前申请独占。
            if (m_epoch.count() > 1 && reclaim() != 0)
            {
                state = LockFreeHashMapPoolStats();
                observe<false>(state, m_config.growFreeThreshold);
            }
            if (state.reusableFree <= m_config.growFreeThreshold && !defaultGrowthLimited())
            {
                evaluateGrowth(record, state.capacity);
            }
        }
    }
    return result;
}

template <typename T>
void LockFreeHashMapPool<T>::release(LockFreeHashMapPoolSlot<T>* slot)
{
    if (slot == nullptr)
    {
        return;
    }
    destroyPayload(slot);
    releaseEmpty(slot);
}

template <typename T>
void LockFreeHashMapPool<T>::releaseEmpty(LockFreeHashMapPoolSlot<T>* slot)
{
    LockFreeHashMapPoolBlock<T>* block = slot->m_block;
    block->m_bits[slot->m_index / 64].fetch_and(~(uint64_t(1) << (slot->m_index & 63)), std::memory_order_release);
    block->m_leases.fetch_sub(1);
}

template <typename T>
void LockFreeHashMapPool<T>::destroyPayload(LockFreeHashMapPoolSlot<T>* slot)
{
    if (slot->m_kind.load(std::memory_order_relaxed) != 0)
    {
        slot->livePayload()->~T();
        slot->m_kind.store(0, std::memory_order_relaxed);
    }
    slot->m_retired.store(0, std::memory_order_relaxed);
}

template <typename T>
void LockFreeHashMapPool<T>::drain(LockFreeHashMapEpochRecord& record)
{
    const size_t count = record.m_cachedCount.load(std::memory_order_relaxed);
    if (count == 0)
    {
        return;
    }
    // 只有当前持有者能修改缓存，统计者仅读计数。
    record.m_cachedCount.store(0, std::memory_order_relaxed);
    for (size_t i = 0; i < count; ++i)
    {
        releaseEmpty(reinterpret_cast<LockFreeHashMapPoolSlot<T>*>(record.m_cachedSlots[i]));
    }
}

template <typename T>
void LockFreeHashMapPool<T>::retire(LockFreeHashMapPoolSlot<T>* slot)
{
    if (slot != nullptr)
    {
        // 摘除先于取代际，扫描开始后的退役必定落在新的代际中
        slot->m_retired.store(m_epoch.current(), std::memory_order_relaxed);
        LockFreeHashMapPoolBlock<T>* block = slot->m_block;
        const size_t word = slot->m_index / 64;
        // 每个大块槽最多有一份退役责任。先登记再发布，领取和推迟都不改变计数。
        if (block->m_words > 16)
        {
            block->m_pendingSlots.fetch_add(1, std::memory_order_relaxed);
        }
        // 提示只影响扫描顺序。小块只需记录曾经退役过，大块还可优先尝试最近的位图字。
        const size_t hint = block->m_retiredHint.load(std::memory_order_relaxed);
        if (hint == 0 || (block->m_words > 16 && hint != word + 1))
        {
            block->m_retiredHint.store(word + 1, std::memory_order_relaxed);
        }
        block->m_bits[block->m_words + word].fetch_or(uint64_t(1) << (slot->m_index & 63), std::memory_order_release);
    }
}

template <typename T>
size_t LockFreeHashMapPool<T>::reclaim(size_t wordLimit)
{
    return reclaimImpl(wordLimit, false);
}

template <typename T>
size_t LockFreeHashMapPool<T>::reclaimImpl(size_t wordLimit, bool pressure)
{
    uint64_t cutoff = m_epoch.advance();
    // 辅助回收可嵌套在节点申请中；它的借用不应把下一次业务操作的提示迁移到另一条记录。
    // 先取得完整保护，确定需要析构载荷时再登记重入链。
    LockFreeHashMapEpochGuard guard(&m_epoch, false, false);
    if (guard.record() == nullptr)
    {
        return 0;
    }
    uint64_t minimum = 0;
    const size_t high = scanLimit();
    size_t freed = 0;
    // 只有部分扫描需要轮转。完整回收不更新共享游标，避免按块进行无效的原子写入。
    const bool limited = wordLimit != 0;
    const size_t start = !limited || high <= 1 ? 0 : m_cursor.fetch_add(1, std::memory_order_relaxed) % high;
    for (size_t checked = 0; checked < high; ++checked)
    {
        size_t index = start + checked;
        if (index >= high)
        {
            index -= high;
        }
        uintptr_t address = m_directory[index].m_address.load();
        if (address == 0 || (address & 1) != 0)
        {
            continue;
        }
        LockFreeHashMapPoolBlock<T>* block = reinterpret_cast<LockFreeHashMapPoolBlock<T>*>(address);
        const size_t step = limited ? (std::min)(wordLimit, block->m_words) : block->m_words;
        // 无退役责任的块可跳过空位图，仍按相同预算推进。紧急申请优先检查提示字。
        const size_t hint = block->retiredHint();
        const size_t words = hint == 0 ? 0 : step;
        size_t word = 0;
        if (pressure && hint != 0)
        {
            word = hint - 1;
        }
        else if (words != 0 && step != block->m_words)
        {
            word = block->m_reclaimCursor.fetch_add(step, std::memory_order_relaxed) % block->m_words;
        }
        for (size_t visited = 0; visited < words; ++visited)
        {
            uint64_t bits = block->m_bits[block->m_words + word].load();
            if (bits != 0)
            {
                // 截止代际已经冻结。仅在遇到退役位时观察保护，自己的记录确保最小值非零。
                if (minimum == 0)
                {
                    minimum = m_epoch.minimum();
                    if (minimum == 1)
                    {
                        // 所有有效退役代际均不小于一，本轮没有任何可安全析构的槽。
                        return 0;
                    }
                }
                // 位图交换一次性取得本字的退役责任；占用位在析构结束前不归还，槽身份不能被复用
                bits = block->m_bits[block->m_words + word].exchange(0, std::memory_order_acq_rel);
            }
            uint64_t claimed = 0;
            uint64_t deferred = 0;
            while (bits != 0)
            {
                size_t bit = firstBit(bits);
                uint64_t mask = uint64_t(1) << bit;
                LockFreeHashMapPoolSlot<T>* slot = block->m_slots + word * 64 + bit;
                uint64_t retired = slot->m_retired.load();
                if (retired != 0 && retired <= cutoff && retired < minimum)
                {
                    claimed |= mask;
                }
                else
                {
                    deferred |= mask;
                }
                bits &= ~mask;
            }
            if (deferred != 0)
            {
                // 尚不安全的槽只归还退役责任；保留同字中其他线程新发布的位，不等待本轮析构
                block->m_bits[block->m_words + word].fetch_or(deferred, std::memory_order_release);
            }
            if (claimed != 0)
            {
                // 只扫描位图时不执行用户代码，首次析构前才登记重入链。
                if (freed == 0)
                {
                    guard.track();
                }
                // 退役位已经独占移出；析构后才发布可复用位，暂停的析构不会暴露半个空槽
                const size_t previous = freed;
                uint64_t released = 0;
                size_t releasedCount = 0;
                while (claimed != 0)
                {
                    size_t bit = firstBit(claimed);
                    uint64_t mask = uint64_t(1) << bit;
                    LockFreeHashMapPoolSlot<T>* slot = block->m_slots + word * 64 + bit;
                    destroyPayload(slot);
                    LockFreeHashMapEpochRecord& record = *guard.record();
                    const size_t cached = record.m_cachedCount.load(std::memory_order_relaxed);
                    if (cached < 4)
                    {
                        record.m_cachedSlots[cached] = reinterpret_cast<uintptr_t>(slot);
                        record.m_cachedCount.store(cached + 1, std::memory_order_relaxed);
                    }
                    else
                    {
                        released |= mask;
                        ++releasedCount;
                    }
                    claimed &= ~mask;
                    ++freed;
                }
                // 仅扣除本次实际完成的槽。缓存仍归当前保护记录独占，其他槽尚未开放复用。
                if (block->m_words > 16)
                {
                    block->m_pendingSlots.fetch_sub(freed - previous, std::memory_order_relaxed);
                }
                if (released != 0)
                {
                    block->m_bits[word].fetch_and(~released, std::memory_order_release);
                    block->m_leases.fetch_sub(releasedCount);
                }
                if (pressure)
                {
                    return freed;
                }
            }
            if (++word == block->m_words)
            {
                word = 0;
            }
        }
        if (limited)
        {
            wordLimit -= step;
            if (wordLimit == 0)
            {
                break;
            }
        }
    }
    return freed;
}

template <typename T>
LockFreeHashMapStatus LockFreeHashMapPool<T>::grow(size_t requested, LockFreeHashMapEpochRecord* record)
{
    size_t maximum = (std::numeric_limits<size_t>::max)();
    if (m_config.maximumCapacity >= 0 && static_cast<uint64_t>(m_config.maximumCapacity) < maximum)
    {
        maximum = static_cast<size_t>(m_config.maximumCapacity);
    }
    requested = (std::min)(requested, size_t(65535));
    if (requested == 0)
    {
        return LockFreeHashMapGrowthDeclined;
    }
    size_t budget = m_budget.load();
    size_t count = 0;
    LockFreeHashMapContention contention;
    for (;;)
    {
        if (budget >= maximum)
        {
            return LockFreeHashMapCapacityLimit;
        }
        count = (std::min)(requested, maximum - budget);
        if (m_budget.compare_exchange_weak(budget, budget + count))
        {
            break;
        }
        contention.pause();
    }
    size_t peak = m_peak.load(std::memory_order_relaxed);
    while (peak < budget + count && !m_peak.compare_exchange_weak(peak, budget + count))
    {
        contention.pause();
    }
    // 连续扩容优先尝试尾部，目录已到尽头时环回查找缩容和申请失败留下的空位。
    size_t index = scanLimit();
    size_t remaining = m_config.directoryCapacity;
    for (;;)
    {
        if (index == m_config.directoryCapacity)
        {
            index = 0;
        }
        uintptr_t empty = 0;
        if (m_directory[index].m_address.load(std::memory_order_relaxed) == 0 &&
            m_directory[index].m_address.compare_exchange_strong(empty, 1))
        {
            break;
        }
        if (--remaining == 0)
        {
            m_budget.fetch_sub(count);
            return LockFreeHashMapDirectoryFull;
        }
        ++index;
    }
    LockFreeHashMapPoolBlock<T>* block = nullptr;
    bool initialized = false;
    try
    {
        increment(m_allocations);
        block = new (std::nothrow) LockFreeHashMapPoolBlock<T>();
        initialized = block != nullptr && block->initialize(count);
        if (block != nullptr)
        {
            for (size_t attempt = 0; attempt < block->m_allocationAttempts; ++attempt)
            {
                increment(m_allocations);
            }
        }
    }
    catch (...)
    {
        initialized = false;
    }
    if (!initialized)
    {
        // 申请失败和异常共用回滚出口，未发布的块始终由本线程独占。
        delete block;
        m_directory[index].m_address.store(0);
        m_budget.fetch_sub(count);
        return LockFreeHashMapNoMemory;
    }
    // 成功分配后再抬高上界，避免反复失败留下不断增长的空目录。维护者若已标记裁剪，增长必须取消标记，即使本项在旧上界内。
    size_t high = m_high.load();
    while ((high & kTrimming) != 0 || high <= index)
    {
        const size_t desired = (std::max)(high & ~kTrimming, index + 1);
        if (m_high.compare_exchange_weak(high, desired))
        {
            break;
        }
        contention.pause();
    }
    m_directory[index].m_count.store(count);
    m_directory[index].m_address.store(reinterpret_cast<uintptr_t>(block));
    if (record == nullptr)
    {
        return LockFreeHashMapOk;
    }
    // 不保留块指针，后续申请仍按目录和保护记录重新验证。
    record->m_blockHint = index;
    record->m_wordHint = 0;
    increment(m_grows);
    uint64_t time = now();
    uint64_t last = m_lastGrow.load();
    while (last < time && !m_lastGrow.compare_exchange_weak(last, time))
    {
        contention.pause();
    }
    if (m_config.m_onGrowth)
    {
        try
        {
            m_config.m_onGrowth(count, m_grows.load());
        }
        catch (...)
        {
            // 新块已可使用；观察异常不伪装成申请失败。
        }
    }
    return LockFreeHashMapOk;
}

template <typename T>
bool LockFreeHashMapPool<T>::defaultGrowthLimited() const
{
    return !m_config.growPolicy && m_config.maximumCapacity >= 0 &&
        m_budget.load() >= static_cast<uint64_t>(m_config.maximumCapacity);
}

template <typename T>
LockFreeHashMapStatus LockFreeHashMapPool<T>::evaluateGrowth(LockFreeHashMapEpochRecord& record, size_t capacity)
{
    size_t count = 0;
    try
    {
        if (m_config.growPolicy)
        {
            LockFreeHashMapGrowContext context = { m_config.initialCapacity, m_grows.load(), capacity };
            count = m_config.growPolicy(context);
        }
        else
        {
            // 显式释放全部块后按需重建初始容量，避免小增量先耗尽有限的目录。
            // grow 仍按单块上限和可用预算裁剪，用户策略不受此下限影响。
            count = LockFreeHashMapDefaultGrowth(capacity);
            if (capacity < m_config.initialCapacity)
            {
                count = (std::max)(count, m_config.initialCapacity - capacity);
            }
        }
    }
    catch (...)
    {
        return LockFreeHashMapUserException;
    }
    return grow(count, &record);
}

template <typename T>
template <bool Detailed>
void LockFreeHashMapPool<T>::observe(LockFreeHashMapPoolStats& result, size_t freeLimit)
{
    for (size_t i = 0; i < m_epoch.count(); ++i)
    {
        LockFreeHashMapEpochRecord* record = m_epoch.record(i);
        result.cachedFree += record->m_cachedCount.load(std::memory_order_relaxed);
        if (Detailed)
        {
            result.activeProtectionRecords += record->m_epoch.load() != 0 ? 1 : 0;
            result.retainedBytes += record->m_snapshotBytes.load(std::memory_order_relaxed);
        }
        if (freeLimit != 0 && result.cachedFree > freeLimit)
        {
            result.reusableFree = result.cachedFree;
            return;
        }
    }
    result.reusableFree = result.cachedFree;
    const size_t high = scanLimit();
    for (size_t i = 0; i < high; ++i)
    {
        const uintptr_t address = m_directory[i].m_address.load();
        if (address <= 1)
        {
            continue;
        }
        const size_t count = m_directory[i].m_count.load();
        result.capacity += count;
        if (Detailed)
        {
            ++result.blockCount;
            result.retainedBytes += sizeof(LockFreeHashMapPoolBlock<T>) + count * sizeof(LockFreeHashMapPoolSlot<T>) +
                (std::max)(size_t(64), size_t(std::alignment_of<LockFreeHashMapPoolSlot<T>>::value)) - 1 +
                ((count + 63) / 64) * 2 * sizeof(std::atomic<uint64_t>);
        }
        LockFreeHashMapPoolBlock<T>* block = reinterpret_cast<LockFreeHashMapPoolBlock<T>*>(address & ~uintptr_t(1));
        if ((address & 1) != 0 || (block->m_leases.load() >> 63) != 0)
        {
            result.closedCapacity += count;
            continue;
        }
        for (size_t word = 0; word < block->m_words; ++word)
        {
            uint64_t bits = block->m_bits[word].load(std::memory_order_relaxed);
            result.reusableFree += population(~bits);
            if (Detailed && bits != 0)
            {
                // 占用字末端可能含封闭的无效位。整字连续读取，稀疏字只检查有效置位槽。
                const size_t base = word * 64;
                const size_t end = (std::min)(base + 64, block->m_count);
                const bool full = bits == ~uint64_t(0);
                for (size_t index = base; index < end && bits != 0; ++index)
                {
                    if (!full)
                    {
                        index = base + firstBit(bits);
                        bits &= bits - 1;
                        if (index >= end)
                        {
                            break;
                        }
                    }
                    const LockFreeHashMapPoolSlot<T>& slot = block->m_slots[index];
                    const uint32_t kind = slot.m_kind.load();
                    result.keyNodes += kind == 1 ? 1 : 0;
                    result.valueVersions += kind == 2 ? 1 : 0;
                    result.retired += slot.m_retired.load() != 0 ? 1 : 0;
                }
            }
            if (freeLimit != 0 && result.reusableFree > freeLimit)
            {
                return;
            }
        }
    }
    const size_t unavailable = result.reusableFree + result.closedCapacity;
    result.occupied = result.capacity >= unavailable ? result.capacity - unavailable : 0;
}

template <typename T>
LockFreeHashMapResult LockFreeHashMapPool<T>::shrink()
{
    if (!m_config.shrinkPolicy && m_closedBlocks == 0)
    {
        return LockFreeHashMapResult();
    }
    const uint64_t cutoff = m_epoch.advance();
    LockFreeHashMapEpochGuard guard(&m_epoch);
    if (guard.record() == nullptr)
    {
        return LockFreeHashMapResult(LockFreeHashMapProtectionUnavailable);
    }
    LockFreeHashMapStatus status = LockFreeHashMapOk;
    LockFreeHashMapShrinkDecision decision;
    size_t capacity = 0;
    uint64_t time = 0;
    if (m_config.shrinkPolicy)
    {
        // 只转移已空闲记录；暂停操作持有的最多四槽继续占预算，不等待其退出
        drain(*guard.record());
        for (size_t i = 0; i < m_epoch.count(); ++i)
        {
            LockFreeHashMapEpochRecord* record = m_epoch.record(i);
            uint64_t empty = 0;
            if (record != guard.record() && record->m_cachedCount.load(std::memory_order_relaxed) != 0 &&
                record->m_epoch.compare_exchange_strong(empty, m_epoch.current()))
            {
                drain(*record);
                record->m_epoch.store(0, std::memory_order_release);
            }
        }
        LockFreeHashMapPoolStats state = {};
        observe<false>(state);
        capacity = state.capacity;
        const size_t available = state.reusableFree;
        time = now();
        uint64_t last = m_lastGrow.load();
        // 次数和是否已经增长描述同一个事实，须取自一次观察。
        const uint64_t grows = m_grows.load();
        LockFreeHashMapShrinkContext context = { m_config.initialCapacity, grows, capacity, available,
            grows != 0, time >= last && last != 0 ? time - last : 0 };
        try
        {
            decision = m_config.shrinkPolicy(context);
        }
        catch (...)
        {
            // 本轮不发起新的关闭，已经关闭的块仍按原保护代际释放。
            status = LockFreeHashMapUserException;
        }
        // 连续维护不能把已关闭的容量再次计入可缩减额度。
        capacity -= state.closedCapacity;
    }
    const bool canClose = decision.idleMilliseconds != 0 && time != 0;
    if ((!canClose || decision.shrinkCount == 0) && m_closedBlocks == 0)
    {
        return LockFreeHashMapResult(status);
    }
    const uint64_t minimum = m_closedBlocks == 0 ? 0 : m_epoch.minimum();
    size_t freed = 0;
    const uint64_t closed = uint64_t(1) << 63;
    const uint64_t versionMask = UINT64_C(0x7fffffff00000000);
    size_t high = scanLimit();
    for (size_t i = 0; i < high; ++i)
    {
        uintptr_t address = m_directory[i].m_address.load();
        if (address <= 1)
        {
            continue;
        }
        LockFreeHashMapPoolBlock<T>* block = reinterpret_cast<LockFreeHashMapPoolBlock<T>*>(address & ~uintptr_t(1));
        // 只有唯一维护者会关闭和释放块。关闭后至少等下一轮推进代际，再检查早先读者。
        if ((address & 1) != 0)
        {
            const uint64_t retired = block->m_retired;
            if (retired != 0 && retired <= cutoff && retired < minimum)
            {
                const size_t count = block->m_count;
                m_directory[i].m_address.store(0);
                delete block;
                m_budget.fetch_sub(count);
                --m_closedBlocks;
                freed += count;
            }
            continue;
        }
        if (!canClose || decision.shrinkCount < block->m_count)
        {
            continue;
        }
        uint64_t leases = block->m_leases.load();
        if ((leases & UINT64_C(0xffffffff)) == 0 &&
            capacity >= m_config.initialCapacity && block->m_count <= capacity - m_config.initialCapacity)
        {
            // 饱和后，旧的活动序号无法证明连续空闲。仅在无借用且未关闭时重置，
            // 由唯一维护者废弃旧起点。并发借用会使本次 CAS 或下一轮的关闭 CAS 失败。
            if (leases == versionMask)
            {
                if (!block->m_leases.compare_exchange_strong(leases, 0))
                {
                    continue;
                }
                leases = 0;
                block->m_idle = 0;
            }
            uint64_t idle = block->m_idle;
            if (idle == 0 || block->m_idleLease != leases)
            {
                // 策略执行或调度暂停期间仍可能借还此块，必须在观察到空闲序号后才开始计时。
                block->m_idle = now();
                block->m_idleLease = leases;
            }
            // 起点和终点都向下取整到毫秒，差值相等时可能还差不足一毫秒。
            else if (time > idle && time - idle > decision.idleMilliseconds && block->m_leases.compare_exchange_strong(leases, closed))
            {
                m_directory[i].m_address.store(address | 1);
                block->m_retired = m_epoch.current();
                ++m_closedBlocks;
                decision.shrinkCount -= block->m_count;
                capacity -= block->m_count;
            }
        }
    }
    if (freed != 0)
    {
        trimDirectory();
    }
    return LockFreeHashMapResult(status, false, freed);
}

template <typename T>
size_t LockFreeHashMapPool<T>::scanLimit() const
{
    return m_high.load() & ~kTrimming;
}

template <typename T>
void LockFreeHashMapPool<T>::trimDirectory()
{
    // 仅唯一维护者置位。此前完成预留的增长可见，此后增长在发布前取消标记或重新抬高上界。
    size_t marked = m_high.fetch_or(kTrimming) | kTrimming;
    size_t end = marked & ~kTrimming;
    while (end != 0 && m_directory[end - 1].m_address.load() == 0)
    {
        --end;
    }
    m_high.compare_exchange_strong(marked, end);
}

template <typename T>
size_t LockFreeHashMapPool<T>::occupied()
{
    LockFreeHashMapEpochGuard guard(&m_epoch, false);
    if (guard.record() == nullptr)
    {
        return 0;
    }
    LockFreeHashMapPoolStats state = {};
    observe<false>(state);
    return state.occupied;
}

template <typename T>
LockFreeHashMapPoolStats LockFreeHashMapPool<T>::stats()
{
    LockFreeHashMapPoolStats result = {};
    LockFreeHashMapEpochGuard guard(&m_epoch, false);
    if (guard.record() == nullptr)
    {
        return result;
    }
    result.protectionRecords = m_epoch.count();
    result.successfulGrowCount = m_grows.load();
    result.systemAllocationCount = m_allocations.load();
    result.retainedBytes = sizeof(*this) + m_config.directoryCapacity * sizeof(LockFreeHashMapPoolEntry) +
        m_epoch.count() * ((sizeof(LockFreeHashMapEpochRecord) + 63) & ~size_t(63)) + 63;
    observe<true>(result);
    result.budget = m_budget.load();
    result.peakBudget = m_peak.load();
    result.reservedCapacity = result.budget > result.capacity ? result.budget - result.capacity : 0;
    return result;
}

template <typename T>
void LockFreeHashMapPool<T>::freeBlocks()
{
    // 外部已经静止，无需竞争目录项或发布跨线程顺序。
    const size_t high = m_high.load(std::memory_order_relaxed);
    if (high == 0)
    {
        return;
    }
    for (size_t i = 0; i < m_epoch.count(); ++i)
    {
        m_epoch.record(i)->m_cachedCount.store(0, std::memory_order_relaxed);
    }
    for (size_t i = 0; i < high; ++i)
    {
        const uintptr_t address = m_directory[i].m_address.load(std::memory_order_relaxed);
        if (address > 1)
        {
            m_directory[i].m_address.store(0, std::memory_order_relaxed);
            delete reinterpret_cast<LockFreeHashMapPoolBlock<T>*>(address & ~uintptr_t(1));
        }
    }
    m_high.store(0, std::memory_order_relaxed);
    m_budget.store(0, std::memory_order_relaxed);
    m_closedBlocks = 0;
}

template <typename T>
size_t LockFreeHashMapPool<T>::budget() const
{
    return m_budget.load();
}

template <typename T>
const LockFreeHashMapPoolConfig& LockFreeHashMapPool<T>::config() const
{
    return m_config;
}

template <typename T>
void LockFreeHashMapPool<T>::setPolicies(const LockFreeHashMapGrowPolicy& grow, const LockFreeHashMapShrinkPolicy& shrink)
{
    m_config.growPolicy = grow;
    m_config.shrinkPolicy = shrink;
}

template <typename T>
uint64_t LockFreeHashMapPool<T>::now()
{
    try
    {
#if defined(_WIN32) && defined(_MSC_VER) && _MSC_VER < 1900
        // v120 的 steady_clock 继承 system_clock，不能用于连续空闲时间判定
        LARGE_INTEGER ticks = {}, frequency = {};
        if (!QueryPerformanceCounter(&ticks) || !QueryPerformanceFrequency(&frequency) || ticks.QuadPart < 0 || frequency.QuadPart <= 0)
        {
            return 0;
        }
        uint64_t seconds = static_cast<uint64_t>(ticks.QuadPart / frequency.QuadPart);
        uint64_t remainder = static_cast<uint64_t>(ticks.QuadPart % frequency.QuadPart);
        if (seconds > ((std::numeric_limits<uint64_t>::max)() - 1001) / 1000)
        {
            return 0;
        }
        return seconds * 1000 + static_cast<uint64_t>(double(remainder) * 1000 / double(frequency.QuadPart)) + 1;
#else
        int64_t value = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        return value > 0 ? static_cast<uint64_t>(value) : 1;
#endif
    }
    catch (...)
    {
        return 0;
    }
}

template <typename T>
size_t LockFreeHashMapPool<T>::population(uint64_t bits)
{
    bits -= (bits >> 1) & UINT64_C(0x5555555555555555);
    bits = (bits & UINT64_C(0x3333333333333333)) + ((bits >> 2) & UINT64_C(0x3333333333333333));
    return static_cast<size_t>((((bits + (bits >> 4)) & UINT64_C(0x0f0f0f0f0f0f0f0f)) * UINT64_C(0x0101010101010101)) >> 56);
}

template <typename T>
size_t LockFreeHashMapPool<T>::firstBit(uint64_t bits)
{
#if defined(_MSC_VER) && defined(_WIN64)
    unsigned long index = 0;
    _BitScanForward64(&index, bits);
    return index;
#elif defined(_MSC_VER)
    unsigned long index = 0;
    if (_BitScanForward(&index, static_cast<unsigned long>(bits)) != 0)
    {
        return index;
    }
    _BitScanForward(&index, static_cast<unsigned long>(bits >> 32));
    return index + 32;
#elif defined(__GNUC__) || defined(__clang__)
    return static_cast<size_t>(__builtin_ctzll(bits));
#else
    size_t index = 0;
    while ((bits & 1) == 0)
    {
        ++index;
        bits >>= 1;
    }
    return index;
#endif
}

template <typename T>
void LockFreeHashMapPool<T>::increment(std::atomic<uint64_t>& counter)
{
    uint64_t value = counter.load(std::memory_order_relaxed);
    LockFreeHashMapContention contention;
    while (value != (std::numeric_limits<uint64_t>::max)() && !counter.compare_exchange_weak(value, value + 1))
    {
        // 统计计数同样不能在持续竞争下不间断空转
        contention.pause();
    }
}

template <typename T>
LockFreeHashMapPoolReturn<T>::LockFreeHashMapPoolReturn(LockFreeHashMapPool<T>* pool) :
m_pool(pool)
{

}

template <typename T>
void LockFreeHashMapPoolReturn<T>::operator()(LockFreeHashMapPoolSlot<T>* slot) const
{
    m_pool->release(slot);
}