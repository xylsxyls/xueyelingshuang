#ifndef LOCK_FREE_QUEUE_ARENA_MAINTENANCE_INL
#define LOCK_FREE_QUEUE_ARENA_MAINTENANCE_INL

#include <algorithm>

template <class T>
typename LockFreeQueueArena<T>::Segment* LockFreeQueueArena<T>::acquireSegment(
    Record& record, bool initialOnly, LockFreeQueueResult* result)
{
    if (result != nullptr)
    {
        *result = LockFreeQueueCapacityLimit;
    }
    // 固定池没有可摘除的后继块，生产者用尽本块后仍可按原条件申请辅助段。
    const bool initialBlockOnly = initialOnly || m_fixedBlock != nullptr;
    Block* block = initialBlockOnly ? m_initial : protectedFirst(record);
    while (block != nullptr)
    {
        if (block->m_state.load() == 1 && block->m_freeSegments.load(std::memory_order_relaxed) != 0)
        {
            // 大池顺序填充时避免每次重扫已用尽的前缀，回绕仍检查所有位图字。
            const size_t start = block->m_segmentWordHint.load(std::memory_order_relaxed);
            size_t word = start;
            for (size_t visited = 0; visited < block->m_segmentWords; ++visited)
            {
                uint32_t bits = block->m_segmentBits[word].load(std::memory_order_relaxed);
                while (bits != 0 && !block->m_segmentBits[word].compare_exchange_strong(
                    bits, bits & (bits - 1), std::memory_order_acquire, std::memory_order_relaxed))
                {
                    if (!record.m_progress.retry())
                    {
                        return nullptr;
                    }
                }
                if (bits != 0)
                {
                    const uint32_t bit = bits & (uint32_t(0) - bits);
                    block->m_freeSegments.fetch_sub(1, std::memory_order_relaxed);
                    if (block->m_state.load() != 1)
                    {
                        block->m_freeSegments.fetch_add(1, std::memory_order_release);
                        block->m_segmentBits[word].fetch_or(bit, std::memory_order_release);
                        // 缩容关闭了当前块。归还段位后沿保护链继续查找，不能据此判定整个池已满。
                        break;
                    }
                    if (start != word)
                    {
                        block->m_segmentWordHint.store(word, std::memory_order_relaxed);
                    }
                    const size_t index = word * 32 + lowBit(bit);
                    Segment* segment = new (&block->m_segments[index]) Segment();
                    segment->m_poolIndex = index;
                    segment->m_owner = block;
                    if (!reserveGeneration(result, record))
                    {
                        releaseSegment(segment, initialOnly ? nullptr : &record);
                        return nullptr;
                    }
                    return segment;
                }
                word = word + 1 == block->m_segmentWords ? 0 : word + 1;
            }
        }
        if (initialBlockOnly)
        {
            break;
        }
        block = protectedNext(block, record);
    }
    return initialOnly || record.m_progress.interrupted() ? nullptr : acquireAuxiliary(record, result);
}

template <class T>
void LockFreeQueueArena<T>::releaseSegment(Segment* segment, Record* producer)
{
    Block* block = static_cast<Block*>(segment->m_owner);
    if (block == nullptr)
    {
        Auxiliary& slot = m_auxiliary[segment->m_poolIndex];
        segment->m_idleSince = 0;
        slot.m_bits.store(reinterpret_cast<uintptr_t>(segment), std::memory_order_release);
        return;
    }
    if (producer != nullptr && m_fixedBlock == nullptr)
    {
        producer->m_block.store(block);
    }
    const size_t index = segment->m_poolIndex;
    block->m_freeSegments.fetch_add(1, std::memory_order_release);
    block->m_segmentBits[index / 32].fetch_or(uint32_t(1) << (index % 32), std::memory_order_release);
}

template <class T>
void LockFreeQueueArena<T>::retireSegment(Segment* segment)
{
    segment->m_retiredNext = nullptr;
    if (m_retiredSegmentTail != nullptr)
    {
        m_retiredSegmentTail->m_retiredNext = segment;
    }
    else
    {
        m_retiredSegments = segment;
    }
    m_retiredSegmentTail = segment;
}

template <class T>
bool LockFreeQueueArena<T>::protectedSegment(Segment* segment) const
{
    const size_t high = m_high.load();
    for (size_t i = 0; i < high; ++i)
    {
        if (m_records[i].m_hazard.load() == segment)
        {
            // A completed ordinary call may retain its hint protection. Claim
            // an INACTIVE record before clearing it; active/attached owners are
            // never modified or awaited. This amortizes producer hazard stores.
            uint32_t inactive = 0;
            // An active owner cannot be cleared. A read-only rejection avoids
            // requesting exclusive access to its hot record on every scan.
            // A zero observation is only a hint; the CAS still owns the lease.
            if (m_records[i].m_active.load(std::memory_order_relaxed) != 0 ||
                !m_records[i].m_active.compare_exchange_strong(
                    inactive, 1, std::memory_order_acquire, std::memory_order_relaxed))
            {
                return true;
            }
            m_records[i].m_hazard.store(nullptr, std::memory_order_release);
            m_records[i].m_active.store(0, std::memory_order_release);
        }
    }
    return false;
}

template <class T>
bool LockFreeQueueArena<T>::protectedBlock(Block* block) const
{
    const size_t high = m_high.load();
    for (size_t i = 0; i < high; ++i)
    {
        // Traversal protection is transferred secondary -> primary. Scan in
        // that same order: if the secondary was already cleared, the SC primary
        // store precedes our primary load. Reversing these loads can miss both.
        const bool secondary = m_traversal[i].load() == block;
        if (secondary || m_records[i].m_block.load() == block)
        {
            return true;
        }
    }
    // A segment hazard pins its claimed segment bit until collectSegments.
    // Private payload/cache bits likewise keep this block nonempty.
    return false;
}

template <class T>
bool LockFreeQueueArena<T>::completelyFree(Block* block) const
{
    // This is a candidate test. Physical release ALSO requires closed+detached
    // state and the SC hazard scan. Producer returns publish their hazards before
    // the release increments observed here; their final bitmap stores are safe.
    return block->freeNodes() == block->m_capacity &&
           block->m_freeSegments.load(std::memory_order_acquire) == block->m_segmentCount;
}

template <class T>
size_t LockFreeQueueArena<T>::collectSegments(size_t budget)
{
    size_t reclaimed = 0;
    Segment* const last = m_retiredSegmentTail;
    while (budget-- != 0 && m_retiredSegments != nullptr)
    {
        Segment* segment = m_retiredSegments;
        // 受保护的段会重新排到尾部，本次最多检查一遍原来的链表。
        const bool reachedEnd = segment == last;
        m_retiredSegments = segment->m_retiredNext;
        if (m_retiredSegments == nullptr)
        {
            m_retiredSegmentTail = nullptr;
        }
        if (protectedSegment(segment))
        {
            retireSegment(segment);
        }
        else
        {
            releaseSegment(segment);
            ++reclaimed;
        }
        if (reachedEnd)
        {
            break;
        }
    }
    return reclaimed;
}

template <class T>
bool LockFreeQueueArena<T>::hasRetiredSegments() const
{
    return m_retiredSegments != nullptr;
}

template <class T>
void LockFreeQueueArena<T>::appendRetiredBlock(Block* block)
{
    block->m_retiredNext = nullptr;
    if (m_retiredBlockTail != nullptr)
    {
        m_retiredBlockTail->m_retiredNext = block;
    }
    else
    {
        m_retiredBlocks = block;
    }
    m_retiredBlockTail = block;
}

template <class T>
LockFreeQueueMaintenanceResult LockFreeQueueArena<T>::maintain(size_t budget)
{
    LockFreeQueueMaintenanceResult result = {LockFreeQueueSuccess, 0, 0};
    if (budget == 0 || !initialized())
    {
        return result;
    }
    const uint64_t time = m_shrinkPolicy ? now() : 0;
    LockFreeQueueShrinkDecision decision = {0, 0};
    size_t allowance = 0;
    if (m_shrinkPolicy)
    {
        if (time == 0)
        {
            result.result = LockFreeQueueClockUnavailable;
        }
        else
        {
            LockFreeQueueShrinkContext context;
            context.initialCapacity = m_config.initialCapacity;
            context.currentCapacity = m_capacity.load();
            context.successfulGrowCount = m_grows.load();
            context.reusableFreeCapacity = available();
            const uint64_t last = m_lastGrow.load();
            context.hasLastSuccessfulGrow = last != 0;
            context.millisecondsSinceLastSuccessfulGrow = last != 0 && time >= last ? time - last : 0;
            try
            {
                decision = m_shrinkPolicy(context);
            }
            catch (...)
            {
                result.result = LockFreeQueuePolicyFailure;
            }
            const size_t retired = m_retiringCapacity.load();
            const size_t removable = context.currentCapacity > m_config.initialCapacity + retired
                                         ? context.currentCapacity - m_config.initialCapacity - retired
                                         : 0;
            if (decision.idleMilliseconds != 0)
            {
                allowance = (std::min)(decision.shrinkCount, removable);
            }
        }
    }
    // A budget is a maximum, not a request to repeat idle scans. Snapshot only
    // visit counts: concurrent arrivals remain eligible on the next call. The
    // sole consumer owns both retired lists and all persistent scan cursors.
    Segment* segmentEnd = m_retiredSegmentTail;
    // 成功初始化后初始块始终在链尾，不可摘除。只给在线增长块分配扫描预算。
    const size_t online = m_fixedBlock == nullptr ? m_blockCount.load() - 1 - m_retiredBlockCount : 0;
    const size_t high = m_high.load();
    size_t remaining[5] = {segmentEnd != nullptr ? budget : 0, high,
        m_retiredBlockCount, online,
        decision.shrinkCount != 0 && decision.idleMilliseconds != 0 && time != 0 ? m_auxiliaryCount : 0};
    while (budget-- != 0 && (remaining[0] | remaining[1] | remaining[2] | remaining[3] | remaining[4]) != 0)
    {
        // Round-robin categories persist across calls: even budget=1 eventually
        // reaches cache, segment and block work. No full pool scan is performed.
        const size_t phase = m_maintenanceTurn++ % 5;
        if (remaining[phase] == 0)
        {
            continue;
        }
        --remaining[phase];
        if (phase == 0)
        {
            // A protected segment rotates to the tail; do not poll it again in
            // this call. Empty pop and subsequent maintenance still retry it.
            if (m_retiredSegments == segmentEnd)
            {
                remaining[0] = 0;
            }
            collectSegments(1);
            continue;
        }
        if (phase == 1)
        {
            Record& record = m_records[m_recordScan++ % high];
            // 仅用快照筛除空登记。若此后出现新缓存，下次维护仍会访问。
            // 非空时必须先取得登记，不能清除活跃生产者的保护。
            uint32_t expected = 0;
            if (record.m_active.load(std::memory_order_relaxed) == 0 &&
                (record.m_cachedMask.load(std::memory_order_relaxed) != 0 ||
                    record.m_hazard.load(std::memory_order_relaxed) != nullptr) &&
                record.m_active.compare_exchange_strong(
                    expected, 1, std::memory_order_acquire, std::memory_order_relaxed))
            {
                result.reclaimedNodes += releaseCache(record);
                leave(record, true);
            }
            continue;
        }
        if (phase == 2)
        {
            // A pinned first block rotates to the end; it cannot starve older
            // safe blocks. This runs even when policy/clock evaluation failed.
            Block* block = m_retiredBlocks;
            m_retiredBlocks = block->m_retiredNext;
            if (m_retiredBlocks == nullptr)
            {
                m_retiredBlockTail = nullptr;
            }
            if (!protectedBlock(block) && completelyFree(block))
            {
                const size_t amount = block->m_capacity;
                const size_t bytes = block->m_bytes;
                deleteBlock(block, true);
                m_capacity.fetch_sub(amount);
                m_budget.fetch_sub(amount);
                m_retiringCapacity.fetch_sub(amount);
                m_bytes.fetch_sub(bytes);
                --m_retiredBlockCount;
                m_blockCount.fetch_sub(1);
                result.releasedCapacity += amount;
            }
            else
            {
                appendRetiredBlock(block);
            }
            continue;
        }
        if (phase == 4)
        {
            // remaining[4] 仅在缩容参数和时钟均有效时分配扫描额度。
            Auxiliary& slot = m_auxiliary[m_auxiliaryScan++ % m_auxiliaryCount];
            uintptr_t cached = slot.m_bits.load(std::memory_order_relaxed);
            if (cached > 1 && (cached & 1) == 0 &&
                slot.m_bits.compare_exchange_strong(
                    cached, cached | 1, std::memory_order_acquire, std::memory_order_relaxed))
            {
                Segment* segment = reinterpret_cast<Segment*>(cached);
                if (segment->m_idleSince == 0 || time < segment->m_idleSince)
                {
                    // 轮次开始后可能经历策略执行或调度停顿，首次独占空闲段时才开始计时。
                    segment->m_idleSince = now();
                    if (segment->m_idleSince == 0)
                    {
                        result.result = LockFreeQueueClockUnavailable;
                    }
                }
                else if (time - segment->m_idleSince >= decision.idleMilliseconds)
                {
                    delete segment;
                    cached = 0;
                    m_bytes.fetch_sub(sizeof(Segment));
                }
                slot.m_bits.store(cached, std::memory_order_release);
            }
            continue;
        }
        if (m_scan == nullptr)
        {
            m_scan = m_blocks.load();
            m_previous = nullptr;
        }
        Block* block = m_scan;
        Block* next = block->m_next.load();
        // 多登记时先排除明显占用的块，避免为它遍历全部保护槽。预筛不能作为回收依据。
        // 仍须在保护检查后复核空闲，避免把领取前的空闲与领取完成后的保护清除拼成一次观察。
        const uint64_t activity = block->m_activity.load();
        bool detached = false;
        if (block->m_state.load() == 1 && activity != UINT64_MAX &&
            (high <= 1 || completelyFree(block)) && !protectedBlock(block) && completelyFree(block))
        {
            if (!block->m_idleObserved || block->m_seenActivity != activity || (time != 0 && time < block->m_idleSince))
            {
                // 本轮前半段可能刚刚归还私有缓存，不能用进入 maintain 的时刻回填空闲起点。
                block->m_idleSince = now();
                block->m_idleObserved = block->m_idleSince != 0;
                block->m_seenActivity = activity;
                if (!block->m_idleObserved && m_shrinkPolicy && result.result == LockFreeQueueSuccess)
                {
                    result.result = LockFreeQueueClockUnavailable;
                }
            }
            else if (allowance != 0 && time - block->m_idleSince >= decision.idleMilliseconds &&
                     block->m_capacity <= allowance)
            {
                uint32_t open = 1;
                if (block->m_state.compare_exchange_strong(open, 2))
                {
                    if (!protectedBlock(block) && completelyFree(block) && block->m_activity.load() == activity)
                    {
                        Block* expected = block;
                        detached = m_previous == nullptr ? m_blocks.compare_exchange_strong(expected, next)
                                                         : m_previous->m_next.compare_exchange_strong(expected, next);
                    }
                    if (detached)
                    {
                        // The sole maintainer publishes DETACHED before touching
                        // any successor. A traversal can skip a closing-but-linked
                        // block; it cannot validate an obsolete detached chain.
                        block->m_state.store(3);
                        appendRetiredBlock(block);
                        ++m_retiredBlockCount;
                        // 每个新摘除的块增加一次回收机会，轮转的旧块不增加额度。
                        ++remaining[2];
                        m_retiringCapacity.fetch_add(block->m_capacity);
                        m_availableBase.fetch_sub(block->m_capacity, std::memory_order_relaxed);
                        allowance -= block->m_capacity;
                    }
                    else
                    {
                        block->m_idleObserved = false;
                        block->m_state.store(1);
                    }
                }
            }
        }
        else
        {
            block->m_idleObserved = false;
        }
        // 初始块仍作为末个增长块的真实后继参与摘链，游标直接回到下一轮。
        m_scan = next == m_initial ? nullptr : next;
        if (!detached)
        {
            m_previous = block;
        }
    }
    return result;
}

template <class T>
size_t LockFreeQueueArena<T>::available() const
{
    if (m_fixedBlock != nullptr)
    {
        return m_fixedBlock->freeNodes();
    }
    const size_t returned = consumed();
    const size_t count = m_availableBase.load(std::memory_order_acquire) + returned;
    const size_t capacity = m_capacity.load();
    // A concurrent mixed snapshot is never an admission gate. Clamp modular
    // underflow to zero rather than interpreting it as unlimited free storage.
    return count <= capacity ? count : 0;
}

template <class T>
LockFreeQueuePoolStatistics LockFreeQueueArena<T>::statistics() const
{
    LockFreeQueuePoolStatistics result = {};
    result.currentCapacity = m_capacity.load();
    result.retiringBlockCapacity = m_retiringCapacity.load();
    const size_t budget = m_budget.load();
    result.reservedCapacity = budget > result.currentCapacity ? budget - result.currentCapacity : 0;
    result.peakReservedCapacity = m_peak.load();
    result.retainedBytes = sizeof(LockFreeQueueArena) + m_bytes.load();
    result.protectionBytes = m_recordBytes;
    result.blockCount = m_blockCount.load();
    result.successfulGrowCount = m_grows.load();
    result.allocationCalls = m_allocations.load();
    if (!initialized())
    {
        return result;
    }
    result.reusableFreeCapacity = available();
    const size_t unavailable = (std::min)(result.currentCapacity, result.retiringBlockCapacity);
    const size_t free = (std::min)(result.currentCapacity - unavailable, result.reusableFreeCapacity);
    result.usedNodes = result.currentCapacity - unavailable - free;
    const size_t high = m_high.load();
    for (size_t i = 0; i < high; ++i)
    {
        if (m_records[i].m_active.load(std::memory_order_relaxed) != 0)
        {
            ++result.activeProducers;
        }
        const uint64_t retries = m_records[i].m_retries.load(std::memory_order_relaxed);
        result.casRetries = retries > UINT64_MAX - result.casRetries ? UINT64_MAX : result.casRetries + retries;
    }
    return result;
}

template <class T>
size_t LockFreeQueueArena<T>::published() const
{
    size_t count = 0;
    const size_t high = m_high.load(std::memory_order_acquire);
    for (size_t i = 0; i < high; ++i)
    {
        count += m_records[i].m_published.load(std::memory_order_acquire);
    }
    return count;
}

template <class T>
#ifdef _MSC_VER
__forceinline
#else
inline
#endif
size_t LockFreeQueueArena<T>::consumed() const
{
    if (m_fixedBlock != nullptr)
    {
        return m_entryOnly ? static_cast<size_t>(m_fixedBlock->m_externalReturns.load(std::memory_order_acquire)) :
            m_fixedBlock->m_returnedNodes.load(std::memory_order_acquire);
    }
    return m_returned.load(std::memory_order_acquire);
}

#endif