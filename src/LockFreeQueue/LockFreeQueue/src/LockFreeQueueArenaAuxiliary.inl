#ifndef LOCK_FREE_QUEUE_ARENA_AUXILIARY_INL
#define LOCK_FREE_QUEUE_ARENA_AUXILIARY_INL

template <class T>
bool LockFreeQueueArena<T>::reserveGeneration(LockFreeQueueResult* result, Record& record)
{
    uint64_t generation = m_segmentSequence.load(std::memory_order_relaxed);
    while (generation != UINT64_MAX &&
        !m_segmentSequence.compare_exchange_strong(generation, generation + 1, std::memory_order_relaxed))
    {
        if (!record.m_progress.retry())
        {
            if (result != nullptr)
            {
                *result = LockFreeQueueBusy;
            }
            return false;
        }
    }
    if (generation == UINT64_MAX)
    {
        if (result != nullptr)
        {
            *result = LockFreeQueueSequenceExhausted;
        }
        return false;
    }
    if (result != nullptr)
    {
        *result = LockFreeQueueSuccess;
    }
    return true;
}

template <class T>
typename LockFreeQueueArena<T>::Segment* LockFreeQueueArena<T>::acquireAuxiliary(
    Record& record, LockFreeQueueResult* result)
{
    const size_t start = static_cast<size_t>(&record - m_records) * 4;
    bool competing = false;
    // Exhaust reusable cached descriptors before allocating any new storage.
    for (size_t pass = 0; pass < 2; ++pass)
    {
        // 每个登记有四个起始槽，表尾另有四个槽。每轮环绕一遍，避免逐项除法。
        size_t next = start;
        for (size_t step = 0; step < m_auxiliaryCount; ++step)
        {
            const size_t index = next;
            next = index + 1 == m_auxiliaryCount ? 0 : index + 1;
            Auxiliary& slot = m_auxiliary[index];
            uintptr_t bits = slot.m_bits.load(std::memory_order_relaxed);
            if ((bits & 1) != 0 || (pass == 0 ? bits == 0 : bits != 0))
            {
                continue;
            }
            if (!slot.m_bits.compare_exchange_strong(
                bits, bits | 1, std::memory_order_acquire, std::memory_order_relaxed))
            {
                competing = true;
                continue;
            }
            Segment* segment = reinterpret_cast<Segment*>(bits);
            if (segment == nullptr)
            {
                increment(m_allocations);
                try
                {
                    segment = new Segment();
                }
                catch (...)
                {
                    slot.m_bits.store(0, std::memory_order_release);
                    if (result != nullptr)
                    {
                        *result = LockFreeQueueAllocationFailure;
                    }
                    return nullptr;
                }
                segment->m_poolIndex = index;
                // 新段的构造函数已清空槽位，空 owner 标识独立分配的辅助段。
                m_bytes.fetch_add(sizeof(Segment));
            }
            else
            {
                segment->m_idleSince = 0;
                segment->reset();
            }
            if (!reserveGeneration(result, record))
            {
                slot.m_bits.store(reinterpret_cast<uintptr_t>(segment), std::memory_order_release);
                return nullptr;
            }
            // Publish owned pointer too: externally quiescent destruction must
            // account for segments still in the queue or retirement list.
            slot.m_bits.store(reinterpret_cast<uintptr_t>(segment) | 1, std::memory_order_relaxed);
            return segment;
        }
    }
    // 扫描中输掉领取竞争不等同于所有登记槽真实占满；push 必须由本线程重新尝试。
    if (competing)
    {
        record.m_progress.interrupt();
    }
    if (result != nullptr)
    {
        *result = competing ? LockFreeQueueBusy : LockFreeQueueCapacityLimit;
    }
    return nullptr;
}

#endif