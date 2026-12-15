#ifndef LOCK_FREE_QUEUE_ARENA_ALLOCATION_INL
#define LOCK_FREE_QUEUE_ARENA_ALLOCATION_INL

#include <algorithm>

template <class T>
typename LockFreeQueueArena<T>::Node* LockFreeQueueArena<T>::takeCached(Record& record)
{
    const uint32_t cached = record.m_cachedMask.load(std::memory_order_relaxed);
    if (cached == 0)
    {
        return nullptr;
    }
    if (m_entryOnly)
    {
        record.m_cachedMask.store(cached - 1, std::memory_order_relaxed);
        return reinterpret_cast<Node*>(record.m_cachedBlock);
    }
    return takeValue(record, cached);
}

template <class T>
typename LockFreeQueueArena<T>::Node* LockFreeQueueArena<T>::takeValue(Record& record, uint32_t cached)
{
    // Separate successive payloads in one private batch across cache lines.
    // The bitmap and physical node identities are unchanged.
    uint32_t selected = cached;
    if (sizeof(Node) < 64)
    {
        selected = cached & UINT32_C(0x88888888);
        if (selected == 0)
        {
            selected = cached & UINT32_C(0x44444444);
        }
        if (selected == 0)
        {
            selected = cached & UINT32_C(0x22222222);
        }
        if (selected == 0)
        {
            selected = cached;
        }
    }
    const uint32_t bit = selected & (uint32_t(0) - selected);
    Node* node = &record.m_cachedBlock->m_nodes[record.m_wordHint * 32 + lowBit(bit)];
    if (std::is_trivially_destructible<T>::value)
    {
        // 平凡载荷销毁时不扫描位图，只初始化实际交付的节点。
        new (node) Node(record.m_cachedBlock);
    }
    record.m_cachedMask.store(cached ^ bit, std::memory_order_relaxed);
    return node;
}

template <class T>
inline size_t LockFreeQueueArena<T>::claimBatch(bool fixed, bool& shareLastBatch) const
{
    const size_t physical = fixed ? m_limit : m_capacity.load(std::memory_order_relaxed);
    // 不足两个批量份额时，任何登记数下都只领一项。
    if (physical < kBatchDivisor * 2)
    {
        shareLastBatch = false;
        return 1;
    }
    const size_t participants = (std::max)(size_t(1), m_high.load(std::memory_order_relaxed));
    // 连续相除避免参与者数乘四溢出。固定池尾批逐项领取，避免一个登记拿走全部余量。
    size_t batch = (std::max)(size_t(1),
        (std::min)(m_entryOnly ? size_t(128) : size_t(32), physical / participants / kBatchDivisor));
    shareLastBatch = fixed && participants > 1 && batch > 1;
    if (!fixed && batch > 1 && m_config.growThreshold != 0)
    {
        // 保留触发正阈值的最后一次单项领取，私有缓存不能跨过它。
        const size_t free = available();
        const size_t margin = free > m_config.growThreshold ? free - m_config.growThreshold : 0;
        batch = margin > 1 ? (std::min)(batch, margin - 1) : 1;
    }
    return batch;
}

template <class T>
typename LockFreeQueueArena<T>::Node* LockFreeQueueArena<T>::takeBlock(Block* block, Record& record)
{
    const bool fixed = m_fixedBlock != nullptr;
    if (!fixed && block->m_state.load() != 1)
    {
        return nullptr;
    }
    bool shareLastBatch = false;
    if (m_entryOnly)
    {
        size_t batch = 0;
        const uint64_t capacity = block->m_capacity - (block->m_initial ? 1 : 0);
        uint64_t claimed = block->m_externalClaims.load(std::memory_order_acquire);
        for (;;)
        {
            // 两种归还只增加且合计不超过累计领取；先读领取，再读归还。
            // 领取 CAS 验证本次快照；失败只因其他生产者已推进，不等待归还者。
            const uint64_t returned = block->m_externalReturns.load(std::memory_order_acquire) +
                block->m_externalRefunds.load(std::memory_order_acquire);
            if (returned > claimed)
            {
                if (!record.m_progress.retry())
                {
                    return nullptr;
                }
                claimed = block->m_externalClaims.load(std::memory_order_acquire);
                continue;
            }
            const uint64_t used = claimed - returned;
            if (used >= capacity)
            {
                return nullptr;
            }
            // 跳过已满块时无需计算批量。首次有额度后只算一次，竞争失败仍重算剩余额度。
            if (batch == 0)
            {
                batch = claimBatch(fixed, shareLastBatch);
            }
            const size_t remaining = static_cast<size_t>(capacity - used);
            const size_t wanted = shareLastBatch && remaining <= batch ? 1 : (std::min)(batch, remaining);
            // 余下序号不足一批时仍可逐项用完，先在 64 位域截断再转回本机位宽。
            const size_t count = static_cast<size_t>((std::min)(uint64_t(wanted), UINT64_MAX - claimed));
            if (count == 0)
            {
                record.m_creditExhausted = true;
                return nullptr;
            }
            if (block->m_externalClaims.compare_exchange_strong(claimed, claimed + count,
                std::memory_order_acquire, std::memory_order_relaxed))
            {
                // 本块的累计领取量已经由 CAS 更新。仅可增长池还要登记跨块占用并复核摘除。
                if (!fixed)
                {
                    m_availableBase.fetch_sub(count, std::memory_order_relaxed);
                    if (block->m_state.load() != 1)
                    {
                        m_availableBase.fetch_add(count, std::memory_order_relaxed);
                        block->m_externalRefunds.fetch_add(count, std::memory_order_release);
                        return nullptr;
                    }
                }
                record.m_cachedBlock = block;
                record.m_cachedMask.store(static_cast<uint32_t>(count - 1), std::memory_order_relaxed);
                return reinterpret_cast<Node*>(block);
            }
            if (!record.m_progress.retry())
            {
                return nullptr;
            }
        }
    }
    const size_t freeNodes = block->freeNodes();
    if (freeNodes == 0)
    {
        return nullptr;
    }
    size_t batch = claimBatch(fixed, shareLastBatch);
    if (shareLastBatch && freeNodes <= batch)
    {
        batch = 1;
    }
    // 近满时消费者往往连续归还同一字内的节点，优先复查上次命中的字。
    size_t word = record.m_wordHint < block->m_nodeWords ? record.m_wordHint : 0;
    for (size_t visited = 0; visited < block->m_nodeWords; ++visited)
    {
        uint32_t bits = block->m_nodeBits[word].load(std::memory_order_relaxed);
        while (bits != 0)
        {
            const uint32_t low = bits & (uint32_t(0) - bits);
            const uint32_t window = batch == 32 ? UINT32_MAX : (uint32_t(0) - low) ^ ((uint32_t(0) - low) << batch);
            const uint32_t taken = bits & window;
            if (block->m_nodeBits[word].compare_exchange_strong(
                bits, bits ^ taken, std::memory_order_acquire, std::memory_order_relaxed))
            {
                const size_t count = bitCount(taken);
                block->m_freeNodes.fetch_sub(count, std::memory_order_relaxed);
                if (!fixed)
                {
                    m_availableBase.fetch_sub(count, std::memory_order_relaxed);
                    // 摘除者先关闭块再扫描保护记录，领取方在提交前复核状态。
                    if (block->m_state.load() != 1)
                    {
                        m_availableBase.fetch_add(count, std::memory_order_relaxed);
                        block->m_freeNodes.fetch_add(count, std::memory_order_release);
                        block->m_nodeBits[word].fetch_or(taken, std::memory_order_release);
                        return nullptr;
                    }
                }
                // 非平凡载荷销毁时按占用位扫描，私有批次的未用节点也须具备可析构状态。
                if (!std::is_trivially_destructible<T>::value)
                {
                    uint32_t initialize = taken;
                    while (initialize != 0)
                    {
                        const uint32_t bit = initialize & (uint32_t(0) - initialize);
                        new (&block->m_nodes[word * 32 + lowBit(bit)]) Node(block);
                        initialize ^= bit;
                    }
                }
                record.m_cachedBlock = block;
                record.m_wordHint = word;
                return takeValue(record, taken);
            }
            if (!record.m_progress.retry())
            {
                return nullptr;
            }
            // 同一字竞争失败后，原空闲快照可能已过时。只缩小本次领取，不延迟提交。
            if (shareLastBatch && batch > 1 && block->freeNodes() <= batch)
            {
                batch = 1;
            }
        }
        word = word + 1 == block->m_nodeWords ? 0 : word + 1;
    }
    return nullptr;
}

template <class T>
typename LockFreeQueueArena<T>::Block* LockFreeQueueArena<T>::protectedFirst(Record& record)
{
    for (;;)
    {
        Block* block = m_blocks.load();
        record.m_block.store(block);
        if (m_blocks.load() == block)
        {
            if (block != nullptr && block->m_state.load() == 3)
            {
                record.m_progress.interrupt();
                return nullptr;
            }
            if (block != nullptr && !block->m_initial)
            {
                increment(block->m_activity);
            }
            return block;
        }
        // A changed head proves another operation progressed; no owner is awaited.
        if (!record.m_progress.retry())
        {
            return nullptr;
        }
    }
}

template <class T>
typename LockFreeQueueArena<T>::Block* LockFreeQueueArena<T>::protectedNext(
    Block* block, Record& record)
{
    // 初始块始终在尾部且不可摘除，增长只插入表头。到尾部时无需再转移保护。
    if (block == m_initial)
    {
        record.m_block.store(nullptr, std::memory_order_release);
        return nullptr;
    }
    Block* next = block->m_next.load();
    LockFreeQueueAtomic<Block*>& traversal = m_traversal[&record - m_records];
    traversal.store(next);
    // A detached predecessor cannot validate its obsolete next pointer.
    if (block->m_state.load() == 3 || block->m_next.load() != next)
    {
        traversal.store(nullptr, std::memory_order_release);
        record.m_progress.interrupt();
        return nullptr;
    }
    record.m_block.store(next);
    traversal.store(nullptr, std::memory_order_release);
    if (next != nullptr && !next->m_initial)
    {
        increment(next->m_activity);
    }
    return next;
}

template <class T>
typename LockFreeQueueArena<T>::Node* LockFreeQueueArena<T>::findNode(Record& record)
{
    // 固定池的唯一块在本代不可摘除。仅省去块链保护，发布段仍由通道单独保护。
    if (m_fixedBlock != nullptr)
    {
        return takeBlock(m_fixedBlock, record);
    }
    Block* block = protectedFirst(record);
    while (block != nullptr)
    {
        Node* node = takeBlock(block, record);
        if (node != nullptr)
        {
            return node;
        }
        if (record.m_progress.interrupted())
        {
            return nullptr;
        }
        block = protectedNext(block, record);
    }
    return nullptr;
}

template <class T>
void LockFreeQueueArena<T>::releaseNode(Node* node, Record* producer, Block* externalOwner)
{
    // 固定池本代只有一个块，归还时无需解引用节点的所有者字段。
    Block* block = m_fixedBlock != nullptr ? m_fixedBlock : (externalOwner != nullptr ? externalOwner : creditOwner(node));
    if (producer != nullptr && m_fixedBlock == nullptr)
    {
        producer->m_block.store(block);
    }
    if (!m_entryOnly && externalOwner == nullptr)
    {
        node->reset();
    }
    if (producer == nullptr)
    {
        if (m_entryOnly)
        {
            releaseEntryCredits(*block, 1);
            return;
        }
        if (m_fixedBlock == nullptr)
        {
            m_returned.store(m_returned.load(std::memory_order_relaxed) + 1, std::memory_order_release);
        }
        block->m_returnedNodes.store(
            block->m_returnedNodes.load(std::memory_order_relaxed) + 1, std::memory_order_release);
    }
    else
    {
        if (m_fixedBlock == nullptr)
        {
            m_availableBase.fetch_add(1, std::memory_order_relaxed);
        }
        if (m_entryOnly)
        {
            block->m_externalRefunds.fetch_add(1, std::memory_order_release);
            return;
        }
        block->m_freeNodes.fetch_add(1, std::memory_order_release);
    }
    // 普通池最后发布空闲位，此后不再访问节点或所属块。
    const size_t index = static_cast<size_t>(node - block->m_nodes);
    block->m_nodeBits[index / 32].fetch_or(uint32_t(1) << (index % 32), std::memory_order_release);
}

template <class T>
void LockFreeQueueArena<T>::releaseNodes(Node* const* nodes, size_t count, Block* const* externalOwners)
{
    if (m_entryOnly)
    {
        // 值批量输出也可以来自固定外部池。所有成功项共用同一额度块，无须再分组。
        if (m_fixedBlock != nullptr)
        {
            releaseEntryCredits(*m_fixedBlock, count);
            return;
        }
        m_returned.store(m_returned.load(std::memory_order_relaxed) + count, std::memory_order_release);
        for (size_t i = 0; i < count;)
        {
            Block* block = reinterpret_cast<Block*>(nodes[i]);
            const size_t begin = i++;
            while (i < count && nodes[i] == nodes[begin])
            {
                ++i;
            }
            const size_t returned = i - begin;
            block->m_externalReturns.store(block->m_externalReturns.load(std::memory_order_relaxed) + returned,
                std::memory_order_release);
        }
        return;
    }
    if (count == 1)
    {
        releaseNode(nodes[0], nullptr, externalOwners != nullptr ? externalOwners[0] : nullptr);
        return;
    }
    if (m_fixedBlock != nullptr)
    {
        if (m_fixedBlock->m_nodeWords == 1)
        {
            // 物理容量不超过 32，所有归还位都在同一字。按消费顺序析构自有值。
            uint32_t mask = 0;
            for (size_t i = 0; i < count; ++i)
            {
                mask |= uint32_t(1) << static_cast<size_t>(nodes[i] - m_fixedBlock->m_nodes);
                if (externalOwners == nullptr || externalOwners[i] == nullptr)
                {
                    nodes[i]->reset();
                }
            }
            m_fixedBlock->m_returnedNodes.store(
                m_fixedBlock->m_returnedNodes.load(std::memory_order_relaxed) + count, std::memory_order_release);
            m_fixedBlock->m_nodeBits[0].fetch_or(mask, std::memory_order_release);
            return;
        }
        releaseValueNodes<true>(nodes, count, externalOwners);
    }
    else
    {
        releaseValueNodes<false>(nodes, count, externalOwners);
    }
}

template <class T>
template <bool Fixed>
void LockFreeQueueArena<T>::releaseValueNodes(Node* const* nodes, size_t count, Block* const* externalOwners)
{
    Block* blocks[64];
    size_t words[64];
    uint32_t masks[64];
    // 本次至多 64 个节点，128 槽本地索引总有空位；不访问共享表、不申请内存。
    uint8_t positions[128] = {};
    size_t groups = 0;
    for (size_t i = 0; i < count; ++i)
    {
        Node* node = nodes[i];
        Block* externalOwner = externalOwners != nullptr ? externalOwners[i] : nullptr;
        Block* block = Fixed ? m_fixedBlock : (externalOwner != nullptr ? externalOwner : node->block());
        const size_t index = static_cast<size_t>(node - block->m_nodes);
        const size_t word = index / 32;
        size_t position = (Fixed ? word : (reinterpret_cast<uintptr_t>(block) >> 6) ^ word) & 127;
        size_t group = 0;
        while (positions[position] != 0)
        {
            group = positions[position] - 1;
            if (words[group] == word && (Fixed || blocks[group] == block))
            {
                break;
            }
            position = (position + 1) & 127;
        }
        if (positions[position] == 0)
        {
            group = groups++;
            positions[position] = static_cast<uint8_t>(group + 1);
            if (!Fixed)
            {
                blocks[group] = block;
            }
            words[group] = word;
            masks[group] = 0;
        }
        masks[group] |= uint32_t(1) << (index % 32);
        if (externalOwner == nullptr)
        {
            node->reset();
        }
    }
    // 固定池只有一个块，整批只记一次归还量，避免分组重复写同一计数。
    if (Fixed)
    {
        m_fixedBlock->m_returnedNodes.store(m_fixedBlock->m_returnedNodes.load(std::memory_order_relaxed) + count,
            std::memory_order_release);
    }
    else
    {
        m_returned.store(m_returned.load(std::memory_order_relaxed) + count, std::memory_order_release);
    }
    for (size_t group = 0; group < groups; ++group)
    {
        Block* block = Fixed ? m_fixedBlock : blocks[group];
        if (!Fixed)
        {
            block->m_returnedNodes.store(block->m_returnedNodes.load(std::memory_order_relaxed) + bitCount(masks[group]),
                std::memory_order_release);
        }
        block->m_nodeBits[words[group]].fetch_or(masks[group], std::memory_order_release);
    }
}

template <class T>
void LockFreeQueueArena<T>::releaseEntryCredits(Block& block, size_t count)
{
    // 固定 Entry 池只有一个不可退役块；其外部归还量同时就是全池消费量。
    // 可扩容池仍保留跨块累计量，块内空闲量直接使用外部归还计数。
    if (m_fixedBlock == nullptr)
    {
        m_returned.store(m_returned.load(std::memory_order_relaxed) + count, std::memory_order_release);
    }
    block.m_externalReturns.store(block.m_externalReturns.load(std::memory_order_relaxed) + count, std::memory_order_release);
}

template <class T>
size_t LockFreeQueueArena<T>::releaseCache(Record& record)
{
    const uint32_t bits = record.m_cachedMask.load(std::memory_order_relaxed);
    if (bits == 0)
    {
        return 0;
    }
    Block* block = record.m_cachedBlock;
    const size_t word = record.m_wordHint;
    const size_t count = m_entryOnly ? static_cast<size_t>(bits) : bitCount(bits);
    if (m_fixedBlock == nullptr)
    {
        record.m_block.store(block);
    }
    record.m_cachedMask.store(0, std::memory_order_relaxed);
    record.m_cachedBlock = nullptr;
    if (m_fixedBlock == nullptr)
    {
        m_availableBase.fetch_add(count, std::memory_order_relaxed);
    }
    if (m_entryOnly)
    {
        block->m_externalRefunds.fetch_add(count, std::memory_order_release);
    }
    else
    {
        block->m_freeNodes.fetch_add(count, std::memory_order_release);
        block->m_nodeBits[word].fetch_or(bits, std::memory_order_release);
    }
    return count;
}

template <class T>
bool LockFreeQueueArena<T>::reclaimCaches(Record& caller, size_t registered)
{
    bool reclaimed = false;
    // 登记 i 领取时 m_high 至少为 i+1，批量至少为 2 才可能留下缓存。
    // 按整代容量上限截断扫描，不能用缩容后的当前容量漏掉已有缓存。
    const size_t high = (std::min)(registered, m_limit / kBatchDivisor / 2);
    for (size_t i = 0; i < high; ++i)
    {
        Record& record = m_records[i];
        if (&record == &caller || record.m_cachedMask.load(std::memory_order_relaxed) == 0)
        {
            continue;
        }
        uint32_t expected = 0;
        if (record.m_active.compare_exchange_strong(expected, 1, std::memory_order_acquire, std::memory_order_relaxed))
        {
            if (releaseCache(record) != 0)
            {
                reclaimed = true;
            }
            leave(record, true);
        }
    }
    return reclaimed;
}

template <class T>
LockFreeQueueResult LockFreeQueueArena<T>::grow(Record& record, bool required)
{
    LockFreeQueueProgress committedProgress;
    size_t budget = m_budget.load();
    if (budget >= m_limit)
    {
        return LockFreeQueueCapacityLimit;
    }
    const size_t returned = required ? consumed() : 0;
    const bool custom = static_cast<bool>(m_growPolicy);
    LockFreeQueueGrowContext context;
    // 仅必要增长的进展复核和自定义策略需要调用前的容量快照。
    context.currentCapacity = required || custom ? m_capacity.load() : 0;
    size_t amount = 0;
    if (custom)
    {
        // 回调可能很慢，返回后再按最新预算决定实际授予量。
        context.initialCapacity = m_config.initialCapacity;
        context.successfulGrowCount = m_grows.load();
        try
        {
            amount = m_growPolicy(context);
        }
        catch (...)
        {
            return LockFreeQueuePolicyFailure;
        }
        if (amount == 0)
        {
            return LockFreeQueueGrowthDeclined;
        }
        budget = m_budget.load();
    }
    for (;;)
    {
        if (budget >= m_limit)
        {
            return LockFreeQueueCapacityLimit;
        }
        if (!custom)
        {
            // Preserve proportional growth when no candidate is outstanding.
            // Competing default growers reserve only the uncovered demand, or
            // one initial-sized batch so a paused allocator cannot own progress.
            const size_t current = m_capacity.load();
            const size_t pending = budget > current ? budget - current : 0;
            const size_t minimum = (std::max)(m_config.initialCapacity, current / 8);
            amount = current > pending ? (std::max)(minimum, current - pending) : minimum;
        }
        const size_t granted = (std::min)(amount, m_limit - budget);
        if (m_budget.compare_exchange_strong(budget, budget + granted))
        {
            amount = granted;
            break;
        }
        if (!record.m_progress.retry())
        {
            return LockFreeQueueBusy;
        }
    }
    size_t peak = m_peak.load(std::memory_order_relaxed);
    const size_t reserved = budget + amount;
    while (peak < reserved && !m_peak.compare_exchange_weak(peak, reserved, std::memory_order_relaxed))
    {
        committedProgress.retry();
    }
    // Optional proactive growth can be cancelled by a newer free-count snapshot.
    // Required growth only retries on newer resource progress, not the same stale snapshot.
    if (available() > m_config.growThreshold && (!required ||
        m_capacity.load() != context.currentCapacity || consumed() != returned))
    {
        m_budget.fetch_sub(amount);
        return LockFreeQueueSuccess;
    }
    Block* block = createBlock(amount, false);
    if (block == nullptr)
    {
        m_budget.fetch_sub(amount);
        return LockFreeQueueAllocationFailure;
    }
    if (available() > m_config.growThreshold && (!required ||
        m_capacity.load() != context.currentCapacity || consumed() != returned))
    {
        deleteBlock(block, true);
        m_budget.fetch_sub(amount);
        return LockFreeQueueSuccess;
    }
    Block* head = m_blocks.load();
    for (;;)
    {
        block->m_next.store(head, std::memory_order_relaxed);
        if (m_blocks.compare_exchange_strong(head, block))
        {
            break;
        }
        if (!record.m_progress.retry())
        {
            deleteBlock(block, true);
            m_budget.fetch_sub(amount);
            return LockFreeQueueBusy;
        }
    }
    // A published-but-not-open block remains charged and cannot be allocated or
    // shrunk. Other growers can reserve their own budget without waiting for it.
    m_capacity.fetch_add(amount);
    m_availableBase.fetch_add(amount, std::memory_order_relaxed);
    m_bytes.fetch_add(block->m_bytes);
    m_blockCount.fetch_add(1);
    increment(m_grows);
    // 取时失败也要更新记录，不能让缩容策略用上一次的成功时间推算本次间隔。
    // 竞争失败后重新取时，避免以先前读出的时刻覆盖并发更新。
    uint64_t last = m_lastGrow.load(std::memory_order_relaxed);
    for (;;)
    {
        const uint64_t time = now();
        if ((time != 0 && time <= last) || m_lastGrow.compare_exchange_strong(last, time, std::memory_order_relaxed))
        {
            break;
        }
        committedProgress.retry();
    }
    block->m_state.store(1);
    if (m_config.m_onGrowth)
    {
        try
        {
            m_config.m_onGrowth(amount, m_grows.load());
        }
        catch (...)
        {
            // 已发布的增长不能因观察者异常撤销，调用方仍可安全使用新增容量。
        }
    }
    return LockFreeQueueSuccess;
}

template <class T>
#ifdef _MSC_VER
__forceinline
#else
inline
#endif
typename LockFreeQueueArena<T>::Node* LockFreeQueueArena<T>::acquireNode(Record& record, LockFreeQueueResult& result)
{
    Node* node = takeCached(record);
    if (node != nullptr)
    {
        // These nodes were charged and the threshold evaluated at batch claim.
        // Using one changes no reusable capacity; do not poll shared counters or
        // repeatedly invoke a failed proactive policy for the same reservation.
        result = LockFreeQueueSuccess;
        return node;
    }
    return acquireUncachedNode(record, result);
}

template <class T>
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
typename LockFreeQueueArena<T>::Node* LockFreeQueueArena<T>::acquireUncachedNode(Record& record, LockFreeQueueResult& result)
{
    Node* node = nullptr;
    record.m_creditExhausted = false;
    for (;;)
    {
        // 自定义小步增长可能形成很长的满块链。空闲快照为零时先回收缓存，
        // 不能用快照判满。预算用尽时把实际领取放在归还进度复核内。
        const bool custom = m_fixedBlock == nullptr && m_growPolicy;
        const size_t returned = custom ? consumed() : 0;
        const bool deferred = custom && m_availableBase.load(std::memory_order_acquire) + returned == 0;
        if (!deferred)
        {
            node = findNode(record);
        }
        size_t registered = 0;
        if (node == nullptr && !record.m_progress.interrupted())
        {
            registered = m_high.load();
            if (reclaimCaches(record, registered))
            {
                node = findNode(record);
            }
        }
        if (node != nullptr)
        {
            break;
        }
        if (record.m_creditExhausted)
        {
            result = LockFreeQueueSequenceExhausted;
            return nullptr;
        }
        if (record.m_progress.interrupted())
        {
            result = LockFreeQueueBusy;
            return nullptr;
        }
        // 共享领取和空闲缓存回收都未取得额度。只在固定池慢路径调整下一次让步，
        // 不保留空位、不等待其他登记，也不改变后面的归还复查及失败判定。
        if (m_fixedBlock != nullptr && registered > 1)
        {
            record.m_progress.noteCapacityPressure();
        }
        const bool limitProbe = deferred && m_budget.load() >= m_limit;
        // 不同时间读取归还数和领取数可能拼出零。归还数有变化时即使第二次
        // 快照仍为零也必须实际查找，避免尚有空位时仅凭混合读数调用增长策略。
        if (limitProbe || available() != 0 || (deferred && consumed() != returned))
        {
            // 扫描期间消费者可能刚归还整批额度。正的可用数不能直接解释为
            // 私有缓存占用；先按新的归还进度复查，避免把正常并发消费误报成资源失败。
            size_t observed = consumed();
            for (;;)
            {
                node = findNode(record);
                if (node != nullptr)
                {
                    break;
                }
                if (record.m_creditExhausted)
                {
                    result = LockFreeQueueSequenceExhausted;
                    return nullptr;
                }
                if (record.m_progress.interrupted())
                {
                    result = LockFreeQueueBusy;
                    return nullptr;
                }
                const size_t completed = consumed();
                if (completed == observed)
                {
                    // 已按位图或外部额度完整查找，期间没有新消费归还。
                    // 动态池再核对增长预算，若缩容或退款已解除上限，仍走必要增长。
                    if (m_fixedBlock != nullptr || (limitProbe && m_budget.load() >= m_limit))
                    {
                        result = LockFreeQueueCapacityLimit;
                        return nullptr;
                    }
                    break;
                }
                observed = completed;
                record.m_progress.advance();
            }
        }
        if (node != nullptr)
        {
            break;
        }
        // 空闲统计是弱一致快照，可能先于实际位图或额度的归还发布。
        // 两次实际领取仍失败时走必要扩容，不以正的统计值拒绝，也不等待某个归还者。
        // 未进入正空闲复查的固定池仍须实际复查一次，覆盖并发归还。
        result = m_fixedBlock != nullptr ? LockFreeQueueCapacityLimit : grow(record, true);
        if (record.m_progress.interrupted())
        {
            return nullptr;
        }
        if (result != LockFreeQueueSuccess)
        {
            // 在容量/内存/策略失败前复查一次；其他生产者可能刚发布可用块。
            node = findNode(record);
            if (node != nullptr)
            {
                break;
            }
            // 资源错误已经确定，清掉复查时的竞争提示，普通 push 不把它误当竞争继续重试。
            record.m_progress.resume();
            return nullptr;
        }
        // 新块被其他生产者先领取时继续实际申请；成功扩容证明全局有进展。
        // 不限制总尝试次数，持续竞争的 CAS 仍按 push/try 的既有契约处理。
        record.m_progress.advance();
    }
    result = LockFreeQueueSuccess;
    if (m_config.growThreshold != 0 && m_fixedBlock == nullptr &&
        creditOwner(node)->freeNodes() <= m_config.growThreshold)
    {
        const size_t current = m_capacity.load();
        const size_t reserved = m_budget.load();
        const size_t pending = reserved > current ? reserved - current : 0;
        if (reserved < m_limit && pending <= m_config.growThreshold && available() <= m_config.growThreshold)
        {
            // Proactive failure never revokes the acquired node.
            grow(record);
            // 提前扩容竞争失败不能撤销本次已经取得的节点。
            record.m_progress.resume();
        }
    }
    return node;
}

template <class T>
uint64_t LockFreeQueueArena<T>::now()
{
#if defined(_MSC_VER) && _MSC_VER < 1900
    const uint64_t actual = LockFreeQueueProgress::performanceMilliseconds();
#else
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count();
    const uint64_t actual = elapsed > 0 ? static_cast<uint64_t>(elapsed) : 0;
#endif
    return actual;
}

#endif