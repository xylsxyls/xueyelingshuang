#ifndef LOCK_FREE_QUEUE_CHANNEL_INL
#define LOCK_FREE_QUEUE_CHANNEL_INL

#include <algorithm>

template <class Node, class SegmentPool, class RecordType>
LockFreeQueueChannel<Node, SegmentPool, RecordType>::LockFreeQueueChannel(Segment* first) :
m_cancelableReservations(false),
m_reservedConsumerConcurrent(false),
m_head(first),
m_headIndex(0),
m_frontCell(first != nullptr ? &first->m_cells[0] : nullptr),
m_pendingSeal(nullptr),
m_consumerRemaining(4096),
m_consumerInterval(4096),
m_tail(first),
m_share(0)
{

}

template <class Node, class SegmentPool, class RecordType>
void LockFreeQueueChannel<Node, SegmentPool, RecordType>::reset(Segment* first, bool cancelableReservations)
{
    // External quiescence; the owning arena ends the previous generation.
    m_cancelableReservations = cancelableReservations;
    m_reservedConsumerConcurrent = false;
    m_head = first;
    m_headIndex = 0;
    m_frontCell = first != nullptr ? &first->m_cells[0] : nullptr;
    m_pendingSeal = nullptr;
    m_consumerRemaining = m_consumerInterval;
    m_tail.store(first, std::memory_order_relaxed);
    m_share.store(0, std::memory_order_relaxed);
}

template <class Node, class SegmentPool, class RecordType>
void LockFreeQueueChannel<Node, SegmentPool, RecordType>::configureConsumerYieldInterval(uint32_t operations)
{
    m_consumerInterval = operations;
    m_consumerRemaining = operations;
}

template <class Node, class SegmentPool, class RecordType>
void LockFreeQueueChannel<Node, SegmentPool, RecordType>::advanceConsumer(size_t count)
{
    if (count == 1)
    {
        if (--m_consumerRemaining == 0)
        {
            yieldConsumer();
        }
    }
    else if (count >= m_consumerRemaining)
    {
        yieldConsumer();
    }
    else
    {
        m_consumerRemaining -= static_cast<uint32_t>(count);
    }
}

template <class Node, class SegmentPool, class RecordType>
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
void LockFreeQueueChannel<Node, SegmentPool, RecordType>::yieldConsumer()
{
    // 多名生产者同时有交付时，消费者也要给同核的生产者留出执行机会。
    const uint64_t share = m_share.load(std::memory_order_relaxed);
    uint32_t active = static_cast<uint32_t>(share) & 1023;
    // 入队停止后不再更新共享采样。避免空轮询永久沿用多生产者预算。
    if (active > 1 && ((shareEpoch() - static_cast<uint32_t>(share >> 40)) & 0xffffffu) > 1)
    {
        active = 0;
    }
    m_consumerRemaining = active > 1 ? (std::min)(m_consumerInterval, uint32_t(128)) : m_consumerInterval;
    std::this_thread::yield();
}

template <class Node, class SegmentPool, class RecordType>
bool LockFreeQueueChannel<Node, SegmentPool, RecordType>::shareLockFree() const
{
    return m_share.is_lock_free();
}

template <class Node, class SegmentPool, class RecordType>
inline void LockFreeQueueChannel<Node, SegmentPool, RecordType>::balanceProducers()
{
    // 线程可交替服务多个队列。缓存只保存整数，未命中不影响队列的接纳或返回值。
#if defined(_MSC_VER) && _MSC_VER == 1800
    static __declspec(thread) LockFreeQueueShareSample s_samples[4] = {};
    static __declspec(thread) uint8_t s_missSkip = 0;
#else
    static thread_local LockFreeQueueShareSample s_samples[4] = {};
    static thread_local uint8_t s_missSkip = 0;
#endif
    const uintptr_t key = reinterpret_cast<uintptr_t>(this);
    for (size_t i = 0; i < 4; ++i)
    {
        LockFreeQueueShareSample& sample = s_samples[i];
        if (sample.m_key == key)
        {
            if (sample.m_skip != 0)
            {
                --sample.m_skip;
                return;
            }
            updateShare(sample);
            return;
        }
    }
    // 同一时间片已占满时，每 128 次未命中再查一次时钟，已命中的队列不受影响。
    if (s_missSkip != 0)
    {
        --s_missSkip;
        return;
    }
    // 不逐出本时间片内的其他队列，防止反复切换时一条线程被重复登记。
    const uint32_t now = shareEpoch();
    for (size_t i = 0; i < 4; ++i)
    {
        if (s_samples[i].m_key == 0 || s_samples[i].m_epoch != now)
        {
            LockFreeQueueShareSample fresh = {};
            fresh.m_key = key;
            fresh.m_epoch = UINT32_MAX;
            s_samples[i] = fresh;
            updateShare(s_samples[i]);
            return;
        }
    }
    s_missSkip = 127;
}

template <class Node, class SegmentPool, class RecordType>
inline uint32_t LockFreeQueueChannel<Node, SegmentPool, RecordType>::shareEpoch()
{
#if defined(_MSC_VER) && _MSC_VER < 1900
    const uint64_t milliseconds = LockFreeQueueProgress::performanceMilliseconds();
#else
    const uint64_t milliseconds = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
    return static_cast<uint32_t>(milliseconds >> 9) & 0xffffffu;
}

template <class Node, class SegmentPool, class RecordType>
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
void LockFreeQueueChannel<Node, SegmentPool, RecordType>::updateShare(LockFreeQueueShareSample& sample)
{
    // 只统计成功量。即使生产者暂停，其他人也能独立提交，不必等它消耗份额。
    sample.m_skip = 127;
    const uint32_t kCountMask = 1023;
    const uint32_t kTotalMask = 0xfffff;
    uint64_t old = m_share.load(std::memory_order_relaxed);
    const uint32_t now = shareEpoch();
    uint32_t participants = 0;
    uint32_t total = 0;
    for (size_t attempt = 0; attempt < 4; ++attempt)
    {
        const uint32_t epoch = static_cast<uint32_t>(old >> 40);
        const uint32_t present = static_cast<uint32_t>(old) & kCountMask;
        const uint32_t prior = now == epoch ? (static_cast<uint32_t>(old) >> 10) & kCountMask :
            (((now - epoch) & 0xffffffu) == 1 ? present : 0);
        uint32_t current = epoch == now ? present : 0;
        if ((sample.m_epoch != now || current == 0) && current < kCountMask)
        {
            ++current;
        }
        total = (static_cast<uint32_t>(old >> 20) + 1) & kTotalMask;
        const uint64_t next = (uint64_t(now) << 40) | (uint64_t(total) << 20) | (prior << 10) | current;
        if (m_share.compare_exchange_strong(old, next, std::memory_order_relaxed))
        {
            participants = (std::max)(current, prior);
            break;
        }
        // 竞争者已切换时间片，不得用旧读数覆盖。统计冲突不重试业务操作。
        if ((old >> 40) != epoch)
        {
            return;
        }
    }
    if (participants == 0)
    {
        return;
    }
    // 每次本线程取样应能看到约 participants 次全局取样。时间片只估算参与数，
    // 累计领先量跨片保留，避免同一生产者在每个片首都重新取得整份优势。
    const uint32_t distance = (total - sample.m_total) & kTotalMask;
    if (sample.m_epoch == UINT32_MAX || ((now - sample.m_epoch) & 0xffffffu) > 1 || participants == 1 || participants == kCountMask)
    {
        sample.m_lead = 0;
        sample.m_cooldown = 0;
    }
    else
    {
        const int32_t lead = sample.m_lead + static_cast<int32_t>(participants) - static_cast<int32_t>(distance);
        sample.m_lead = (std::max)(int32_t(-32768), (std::min)(int32_t(32768), lead));
    }
    sample.m_epoch = now;
    sample.m_total = total;
    if (sample.m_cooldown != 0)
    {
        --sample.m_cooldown;
    }
    if (sample.m_lead > 1024 && sample.m_cooldown == 0)
    {
        // 两次短暂退避至少间隔 256 次成功提交。休眠失败时只让步一次。
        sample.m_cooldown = 2;
        LockFreeQueueProgress::pausePublisher();
        // 活跃人数可能仍包含已完成任务的生产者。退让期间总进展不足一轮采样时，
        // 重算领先量，避免剩下的几个线程基于过期的参与数轮流休眠。
        const uint32_t after = static_cast<uint32_t>(m_share.load(std::memory_order_relaxed) >> 20);
        if (((after - total) & kTotalMask) < participants)
        {
            sample.m_lead = 0;
        }
    }
    // 多人活跃时每次成功采样均让步，首次建立全队列统计的单人采样也让步。
    else if (participants > 1 || old == 0)
    {
        std::this_thread::yield();
    }
}

template <class Node, class SegmentPool, class RecordType>
template <class Output>
size_t LockFreeQueueChannel<Node, SegmentPool, RecordType>::readyPrefix(
    Node* firstNode, Output** nodes, size_t maximum, uintptr_t clearMask) const
{
    if (firstNode == nullptr || maximum == 0)
    {
        return 0;
    }
    // 单消费者尚未移动游标，同一代的槽位只写一次，首项无需再次读取。
    if (nodes != nullptr)
    {
        nodes[0] = reinterpret_cast<Output*>(reinterpret_cast<uintptr_t>(firstNode) & ~clearMask);
    }
    Segment* const head = m_head;
    const size_t begin = m_headIndex;
    const size_t count = (std::min)(maximum, Segment::kCellCount - begin);
    size_t ready = 1;
    // 先处理至多三个未对齐位置，使后续四项不会跨越16列转置的列边界。
    while (ready < count && ((begin + ready) & 3) != 0)
    {
        const uintptr_t bits = head->m_cells[Segment::mapped(begin + ready)].load(std::memory_order_acquire);
        if (bits <= 1)
        {
            return ready;
        }
        if (nodes != nullptr)
        {
            nodes[ready] = reinterpret_cast<Output*>(bits & ~clearMask);
        }
        ++ready;
    }
    // 四个独立 acquire 读取重叠缓存访问；只输出首个未就绪位置之前的连续前缀。
    // 预读的是整个段生命周期内稳定的原子单元，不解引用尚未交接的载荷。
    for (; ready + 4 <= count; ready += 4)
    {
        // mapped采用16乘16转置；已对齐的四个逻辑位置对应固定16单元间距。
        const size_t mapped = Segment::mapped(begin + ready);
        const uintptr_t first = head->m_cells[mapped].load(std::memory_order_acquire);
        const uintptr_t second = head->m_cells[mapped + 16].load(std::memory_order_acquire);
        const uintptr_t third = head->m_cells[mapped + 32].load(std::memory_order_acquire);
        const uintptr_t fourth = head->m_cells[mapped + 48].load(std::memory_order_acquire);
        if (first <= 1)
        {
            return ready;
        }
        if (nodes != nullptr)
        {
            nodes[ready] = reinterpret_cast<Output*>(first & ~clearMask);
        }
        if (second <= 1)
        {
            return ready + 1;
        }
        if (nodes != nullptr)
        {
            nodes[ready + 1] = reinterpret_cast<Output*>(second & ~clearMask);
        }
        if (third <= 1)
        {
            return ready + 2;
        }
        if (nodes != nullptr)
        {
            nodes[ready + 2] = reinterpret_cast<Output*>(third & ~clearMask);
        }
        if (fourth <= 1)
        {
            return ready + 3;
        }
        if (nodes != nullptr)
        {
            nodes[ready + 3] = reinterpret_cast<Output*>(fourth & ~clearMask);
        }
    }
    for (; ready < count; ++ready)
    {
        const uintptr_t bits = head->m_cells[Segment::mapped(begin + ready)].load(std::memory_order_acquire);
        if (bits <= 1)
        {
            break;
        }
        if (nodes != nullptr)
        {
            nodes[ready] = reinterpret_cast<Output*>(bits & ~clearMask);
        }
    }
    return ready;
}

template <class Node, class SegmentPool, class RecordType>
typename LockFreeQueueChannel<Node, SegmentPool, RecordType>::Segment* LockFreeQueueChannel<Node, SegmentPool,
    RecordType>::protect(Record& record)
{
    for (;;)
    {
        Segment* segment = m_tail.load();
        const bool changed = record.m_hazard.load(std::memory_order_relaxed) != segment;
        if (changed)
        {
            // 换保护对象时先使本地提示失效；即使此次验证失败，也不能沿用上一段的提示。
            record.m_hint = 0;
            record.m_hazard.store(segment);
        }
        // 沿用同一保护时，首个 SC 尾读取已经是保护后的验证；更换保护才需再次读取。
        // A recycled address is safe too: no old hint survives a cleared hazard.
        if (!changed || m_tail.load() == segment)
        {
            return segment;
        }
        record.noteRetry();
        if (!record.m_progress.retry())
        {
            return nullptr;
        }
    }
}

template <class Node, class SegmentPool, class RecordType>
void LockFreeQueueChannel<Node, SegmentPool, RecordType>::help(Segment* segment, size_t position)
{
    size_t shared = segment->m_tail.load(std::memory_order_relaxed);
    if (shared < position)
    {
        // Default publication proves an occupied prefix. During a reserved
        // transition this also exposes the completed slot beyond any reserved
        // holes; frontReserved cancels such holes without waiting for owners.
        segment->m_tail.compare_exchange_strong(shared, position, std::memory_order_release, std::memory_order_relaxed);
    }
}

template <class Node, class SegmentPool, class RecordType>
#ifdef _MSC_VER
__forceinline
#else
inline
#endif
bool LockFreeQueueChannel<Node, SegmentPool, RecordType>::publish(Node* node, Record& record, SegmentPool& pool)
{
    if (m_cancelableReservations)
    {
        if (!record.m_reservedConcurrent)
        {
            if (pool.singlePublisherRegistered())
            {
                return publishSequential<true>(node, record, pool);
            }
            // Registration history cannot decrease before quiescent reset.
            // Cache only the irreversible multi-record result under this lease.
            record.m_reservedConcurrent = true;
        }
        return publishReserved(node, record, pool);
    }
    return publishSequential<false>(node, record, pool);
}

template <class Node, class SegmentPool, class RecordType>
template <bool Reserved>
bool LockFreeQueueChannel<Node, SegmentPool, RecordType>::publishSequential(Node* node, Record& record, SegmentPool& pool)
{
    // 仅计算本次调用实际输掉的槽位 CAS，不含前缀跳过和封段。
    uint32_t collisions = 0;
    for (;;)
    {
        Segment* segment = protect(record);
        if (segment == nullptr)
        {
            return false;
        }
        const size_t tail = segment->m_tail.load(std::memory_order_acquire);
        size_t position = (std::max)(record.m_hint, tail);
        Segment* next = segment->m_next.load(std::memory_order_acquire);
        if (next != nullptr)
        {
            // A consumer may request a partial close to release an idle grown
            // block. Any producer can publish the marker; no closer is awaited.
            close(segment, Reserved ? tail : position);
            m_tail.compare_exchange_strong(segment, next);
            record.m_progress.advance(Segment::kCellCount);
            continue;
        }
        while (position < Segment::kCellCount)
        {
            LockFreeQueueAtomic<uintptr_t>& cell = segment->m_cells[Segment::mapped(position)];
            uintptr_t expected = cell.load(std::memory_order_acquire);
            if (expected == 1)
            {
                if (Reserved)
                {
                    // A reserved tombstone closes one slot, not this segment.
                    return publishReserved(node, record, pool);
                }
                break;
            }
            if (expected == 0)
            {
                if (cell.compare_exchange_strong(expected, reinterpret_cast<uintptr_t>(node), std::memory_order_acq_rel,
                    std::memory_order_acquire))
                {
                    // Enqueue LP; the consumer may immediately free the payload.
                    // Default mode publishes a contiguous prefix. A sole reserved
                    // publisher skips reservation until another record joins;
                    // its next call then uses publishReserved. No node access follows.
                    record.m_hint = position + 1;
                    if (((position + 1) & 15) == 0 ||
                        (Reserved && !pool.singlePublisherRegistered()))
                    {
                        help(segment, position + 1);
                    }
                    return true;
                }
                if (Reserved)
                {
                    // A joining publisher or consumer won this slot. Retry our
                    // own still-private payload using the general reserved path.
                    record.noteRetry();
                    return record.m_progress.retry() && publishReserved(node, record, pool);
                }
                if (expected == 1)
                {
                    break;
                }
                record.noteRetry();
                // 尚未采到多人交付时保留首次争用的交接。多人交付后领先者也会主动
                // 退让，失利者每 16 次才考虑休眠，避免双方同时长时间停止发布。
                ++collisions;
                const bool publisherPause = record.m_progress.waiting() && pool.amplePublisherCapacity() &&
                    ((collisions & 15u) == 0 || (m_share.load(std::memory_order_relaxed) & 1023u) < 2);
                if (!record.m_progress.retry(64, publisherPause))
                {
                    return false;
                }
                if (!publisherPause)
                {
                    // 保留短暂 CPU 退避以降低缓存行反复争抢；周期调度让步仍由 retry 完成。
#if (defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))) || defined(__i386__) || defined(__x86_64__)
                    const size_t kContentionPauses = 2048;
#else
                    const size_t kContentionPauses = 64;
#endif
                    for (size_t pause = 0; pause < kContentionPauses; ++pause)
                    {
#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
                        _mm_pause();
#elif defined(__i386__) || defined(__x86_64__)
                        __asm__ __volatile__("pause");
#else
                        std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
                    }
                }
            }
            ++position;
            position = (std::max)(position, segment->m_tail.load(std::memory_order_acquire));
        }
        help(segment, position);
        if (!advanceTail(segment, pool, &record))
        {
            return false;
        }
    }
}

template <class Node, class SegmentPool, class RecordType>
bool LockFreeQueueChannel<Node, SegmentPool, RecordType>::possiblyReady() const
{
    if (m_frontCell == nullptr)
    {
        // 段边界不能误报为空，已链接后继可能持有完整发布项。
        return m_head != nullptr;
    }
    // 预约模式在生产者链接后继前已耗尽本段；消费者 seal 返回前也封闭 tail。
    // 段内 tail 未超过消费游标时无后续预约；段末由上面的分支处理。
    return m_frontCell->load(std::memory_order_acquire) != 0 ||
        (m_cancelableReservations && m_head->m_tail.load(std::memory_order_acquire) > m_headIndex);
}

template <class Node, class SegmentPool, class RecordType>
Node* LockFreeQueueChannel<Node, SegmentPool, RecordType>::front(SegmentPool& pool)
{
    advanceConsumer();
    if (m_cancelableReservations)
    {
        if (m_frontCell != nullptr)
        {
            const uintptr_t bits = m_frontCell->load(std::memory_order_acquire);
            if (bits > 1)
            {
                return reinterpret_cast<Node*>(bits);
            }
            if (bits == 0)
            {
                if (!m_reservedConsumerConcurrent && !pool.singlePublisherRegistered())
                {
                    // Registration history only increases within this generation.
                    // Cache only the multi-record observation, never a sole owner.
                    m_reservedConsumerConcurrent = true;
                }
                if ((m_pendingSeal != m_head && !m_reservedConsumerConcurrent) ||
                    m_head->m_tail.load(std::memory_order_acquire) <= m_headIndex)
                {
                    // A pending consumer seal must still inspect the reservation
                    // counter so a linked successor cannot be hidden by this cache.
                    return nullptr;
                }
            }
        }
        return frontReserved(pool);
    }
    // Only the consumer changes this address; the segment stays alive until
    // advance retires it. Empty probes need one pointer load and one cell load.
    if (m_frontCell == nullptr)
    {
        return advance(pool);
    }
    const uintptr_t bits = m_frontCell->load(std::memory_order_acquire);
    if (bits == 1)
    {
        return advance(pool);
    }
    return reinterpret_cast<Node*>(bits);
}

template <class Node, class SegmentPool, class RecordType>
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
Node* LockFreeQueueChannel<Node, SegmentPool, RecordType>::advance(SegmentPool& pool)
{
    if (m_head == nullptr || !advanceSegment(pool))
    {
        return nullptr;
    }
    return reinterpret_cast<Node*>(m_frontCell->load(std::memory_order_acquire));
}

template <class Node, class SegmentPool, class RecordType>
inline bool LockFreeQueueChannel<Node, SegmentPool, RecordType>::advanceSegment(SegmentPool& pool)
{
    Segment* next = m_head->m_next.load(std::memory_order_acquire);
    if (next == nullptr)
    {
        // Every preceding item was consumed, and no successor is linked.
        return false;
    }
    Segment* previous = m_head;
    Segment* expected = previous;
    m_tail.compare_exchange_strong(expected, next);
    m_head = next;
    m_headIndex = 0;
    m_frontCell = &next->m_cells[Segment::mapped(0)];
    if (m_pendingSeal == previous)
    {
        m_pendingSeal = nullptr;
    }
    pool.retire(previous);
    return true;
}

template <class Node, class SegmentPool, class RecordType>
void LockFreeQueueChannel<Node, SegmentPool, RecordType>::close(Segment* segment, size_t position)
{
    if (m_cancelableReservations)
    {
        // 预约模式从调用方读取的实际尾游标开始，竞争失败时 CAS 回填新的游标。
        while (position < Segment::kCellCount && !segment->m_tail.compare_exchange_strong(position,
            Segment::kCellCount, std::memory_order_acq_rel, std::memory_order_acquire))
        {

        }
        return;
    }
    for (; position < Segment::kCellCount; ++position)
    {
        LockFreeQueueAtomic<uintptr_t>& cell = segment->m_cells[Segment::mapped(position)];
        uintptr_t expected = cell.load(std::memory_order_acquire);
        // A failed CAS refreshes expected, including a marker that is already present.
        if ((expected == 0 && cell.compare_exchange_strong(expected, 1, std::memory_order_acq_rel,
            std::memory_order_acquire)) || expected == 1)
        {
            return;
        }
    }
}

template <class Node, class SegmentPool, class RecordType>
bool LockFreeQueueChannel<Node, SegmentPool, RecordType>::seal(SegmentPool& pool)
{
    // Sole consumer/maintainer. Normalize one boundary and require an observed
    // empty head. Seal THAT head, even if a concurrent producer has since moved
    // tail onward. Together with the single pending seal, this prevents empty
    // marker chains, including repeated maintenance while producers race.
    Segment* segment = m_head;
    if (front(pool) != nullptr || segment != m_head || m_pendingSeal != nullptr)
    {
        return false;
    }
    return advanceTail(segment, pool, nullptr);
}

template <class Node, class SegmentPool, class RecordType>
bool LockFreeQueueChannel<Node, SegmentPool, RecordType>::advanceTail(Segment* segment, SegmentPool& pool, Record* record)
{
    Segment* next = segment->m_next.load(std::memory_order_acquire);
    if (next == nullptr)
    {
        Segment* candidate = record != nullptr ? pool.acquire() : pool.acquireInitial();
        if (candidate == nullptr)
        {
            return false;
        }
        if (segment->m_next.compare_exchange_strong(
            next, candidate, std::memory_order_acq_rel, std::memory_order_acquire))
        {
            next = candidate;
        }
        else
        {
            pool.release(candidate);
        }
    }
    if (record == nullptr)
    {
        m_pendingSeal = segment;
        close(segment, segment->m_tail.load(std::memory_order_acquire));
    }
    m_tail.compare_exchange_strong(segment, next);
    if (record != nullptr)
    {
        record->m_progress.advance(Segment::kCellCount);
    }
    return true;
}

template <class Node, class SegmentPool, class RecordType>
void LockFreeQueueChannel<Node, SegmentPool, RecordType>::consume(size_t count)
{
    if (count > 1)
    {
        advanceConsumer(count - 1);
    }
    // Sole consumer invokes this only after front succeeded and assignment
    // completed. No cell is cleared until the entire detached segment is safe.
    m_headIndex += count;
    m_frontCell = m_head != nullptr && m_headIndex < Segment::kCellCount
        ? &m_head->m_cells[Segment::mapped(m_headIndex)] : nullptr;
}

template <class Node, class SegmentPool, class RecordType>
typename LockFreeQueueChannel<Node, SegmentPool, RecordType>::Segment* LockFreeQueueChannel<Node, SegmentPool,
    RecordType>::consumerSegment() const
{
    return m_head;
}

template <class Node, class SegmentPool, class RecordType>
bool LockFreeQueueChannel<Node, SegmentPool, RecordType>::publishReserved(Node* node, Record& record, SegmentPool& pool)
{
    for (;;)
    {
        Segment* segment = protect(record);
        if (segment == nullptr)
        {
            return false;
        }
        size_t position = segment->m_tail.load(std::memory_order_relaxed);
        if (position < Segment::kCellCount)
        {
            position = segment->m_tail.fetch_add(1, std::memory_order_acq_rel);
            if (position < Segment::kCellCount)
            {
                uintptr_t expected = 0;
                if (segment->m_cells[Segment::mapped(position)].compare_exchange_strong(expected,
                    reinterpret_cast<uintptr_t>(node), std::memory_order_acq_rel, std::memory_order_acquire))
                {
                    return true;
                }
                if (expected > 1)
                {
                    // 单登记转为多登记时共享尾提示可能落后。跳过已发布的前缀，不消耗竞争预算。
                    continue;
                }
                // 唯一消费者已经取消本预约；载荷从未移交，重新申请位置。
                record.noteRetry();
                if (!record.m_progress.retry())
                {
                    return false;
                }
                continue;
            }
        }
        if (!advanceTail(segment, pool, &record))
        {
            return false;
        }
    }
}

template <class Node, class SegmentPool, class RecordType>
Node* LockFreeQueueChannel<Node, SegmentPool, RecordType>::frontReserved(SegmentPool& pool)
{
    if (m_head == nullptr)
    {
        return nullptr;
    }
    Segment* boundary = nullptr;
    size_t boundaryIndex = 0;
    bool observedReady = false;
    for (;;)
    {
        if (m_head == boundary && m_headIndex >= boundaryIndex)
        {
            return nullptr;
        }
        if (m_headIndex == Segment::kCellCount && !advanceSegment(pool))
        {
            return nullptr;
        }
        LockFreeQueueAtomic<uintptr_t>& cell = m_head->m_cells[Segment::mapped(m_headIndex)];
        uintptr_t bits = cell.load(std::memory_order_acquire);
        if (bits > 1)
        {
            return reinterpret_cast<Node*>(bits);
        }
        if (bits == 0)
        {
            if (boundary == nullptr)
            {
                // 冻结本次空观察的范围；后来不断产生的预约不能让一次 pop 永不返回。
                boundary = m_tail.load(std::memory_order_acquire);
                boundaryIndex = (std::min)(boundary->m_tail.load(std::memory_order_acquire), Segment::kCellCount);
            }
            // 封闭的旧段逐槽检查并取消，只有冻结的末段需预查，避免取消全部在途预约。
            if (m_head == boundary && !observedReady)
            {
                if (!publishedBefore(boundaryIndex))
                {
                    return nullptr;
                }
                observedReady = true;
            }
            if (!cell.compare_exchange_strong(bits, 1, std::memory_order_acq_rel, std::memory_order_acquire))
            {
                return reinterpret_cast<Node*>(bits);
            }
        }
        // 未完成的生产者不构成队头阻塞；取消后它必须在新位置重新发布。
        advanceConsumer();
        ++m_headIndex;
        m_frontCell = m_headIndex < Segment::kCellCount ? &m_head->m_cells[Segment::mapped(m_headIndex)] : nullptr;
    }
}

template <class Node, class SegmentPool, class RecordType>
bool LockFreeQueueChannel<Node, SegmentPool, RecordType>::publishedBefore(size_t boundaryIndex)
{
    for (size_t i = m_headIndex; i < boundaryIndex; ++i)
    {
        if (m_head->m_cells[Segment::mapped(i)].load(std::memory_order_acquire) > 1)
        {
            advanceConsumer(i - m_headIndex + 1);
            return true;
        }
    }
    // 单生产者留下的尾提示可能落后于消费游标，只给实际扫描过的槽位计费。
    if (m_headIndex < boundaryIndex)
    {
        advanceConsumer(boundaryIndex - m_headIndex);
    }
    return false;
}

#endif