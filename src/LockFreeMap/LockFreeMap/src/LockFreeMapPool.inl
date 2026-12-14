#ifndef LOCK_FREE_MAP_POOL_INL
#define LOCK_FREE_MAP_POOL_INL

template <typename T>
void LockFreeMapPoolDestroy<T>::destroy(T& value, LockFreeMapHazardRecord* record)
{
    (void)record;
    value.~T();
}

template <typename T>
void LockFreeMapPoolDestroy<T>::destroyWholeStore(T& value)
{
    value.~T();
}

template <typename T>
LockFreeMapPoolSlot<T>::LockFreeMapPoolSlot() :
m_references(0),
m_block(nullptr),
m_version(0)
{

}

template <typename T>
const T& LockFreeMapPoolSlot<T>::value() const
{
    return *reinterpret_cast<const T*>(&m_storage);
}

template <typename T>
T& LockFreeMapPoolSlot<T>::mutableValue()
{
    return *reinterpret_cast<T*>(&m_storage);
}

template <typename T>
LockFreeMapPoolBlock<T>::LockFreeMapPoolBlock(size_t count) :
m_occupancy(0),
m_pending(0),
m_activity(1),
m_slots(nullptr),
m_count(0),
m_hint(0),
m_collectHint(0),
m_directory(0),
m_idleActivity(0),
m_idleStart(0)
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
, m_allocation(nullptr)
#endif
{
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    if (kAlignmentPadding != 0)
    {
        // 只调整内部槽数组，用户载荷仍须满足既有基本对齐约束。
        const size_t maximum = (std::numeric_limits<size_t>::max)();
        if (count > (maximum - kAlignmentPadding) / sizeof(LockFreeMapPoolSlot<T>))
        {
            return;
        }
        m_allocation = new (std::nothrow) unsigned char[count * sizeof(LockFreeMapPoolSlot<T>) + kAlignmentPadding];
        if (m_allocation == nullptr)
        {
            return;
        }
        const size_t offset = (64 - (reinterpret_cast<uintptr_t>(m_allocation) & 63)) & 63;
        try
        {
            // 一次建立数组生命周期，使槽的下标访问及同块指针相减均有定义。
            m_slots = ::new (static_cast<void*>(m_allocation + offset)) LockFreeMapPoolSlot<T>[count];
        }
        catch (...)
        {
            // 数组表达式已逆序析构成功构造的元素，此处只归还原始存储。
            delete[] m_allocation;
            m_allocation = nullptr;
            return;
        }
    }
    else
#endif
    {
        m_slots = new (std::nothrow) LockFreeMapPoolSlot<T>[count];
    }
    m_count = m_slots == nullptr ? 0 : count;
    for (size_t index = 0; index < m_count; ++index)
    {
        m_slots[index].m_block = this;
    }
}

template <typename T>
LockFreeMapPoolBlock<T>::~LockFreeMapPoolBlock()
{
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    if (m_allocation != nullptr)
    {
        for (size_t index = m_count; index != 0; --index)
        {
            m_slots[index - 1].~LockFreeMapPoolSlot<T>();
        }
        delete[] m_allocation;
        return;
    }
#endif
    delete[] m_slots;
}

template <typename T>
LockFreeMapPoolRecord<T>::LockFreeMapPoolRecord() :
m_state(0),
m_block(nullptr),
m_retired(nullptr)
{

}

template <typename T>
LockFreeMapPool<T>::LockFreeMapPool(const LockFreeMapPoolConfig& config, LockFreeMapReclamation& domain, bool deferred) :
m_config(config),
m_domain(&domain),
m_records(new (std::nothrow) LockFreeMapPoolRecord<T>[config.blockRecordLimit]),
m_budget(0),
m_capacity(0),
m_openCapacity(0),
m_retained(0),
m_inUse(0),
m_bytes(0),
m_cursor(0),
m_grows(0),
m_allocations(0),
m_lastGrow(0),
m_deferred(deferred),
m_canShrink(true),
m_pending(0),
m_span(0),
m_hint(0)
{
    const auto* policy = m_config.shrink.target<LockFreeMapShrinkDecision(*)(const LockFreeMapShrinkContext&)>();
    m_canShrink = m_config.shrink && (policy == nullptr || *policy != &LockFreeMapPoolConfig::defaultShrink);
    // 标准 new[] 只保证基本对齐，扩展对齐需要其他分配后端
    // 当前通过编译期检查拒绝，防止构造未正确对齐的对象
    static_assert(std::alignment_of<T>::value <= std::alignment_of<std::max_align_t>::value,
        "LockFreeMap payload requires unsupported extended alignment");
}

template <typename T>
LockFreeMapPool<T>::~LockFreeMapPool()
{
    freeMemory();
    delete[] m_records;
}

template <typename T>
size_t LockFreeMapPool<T>::slotLimit()
{
    return (std::numeric_limits<size_t>::max)() /
        (sizeof(LockFreeMapPoolSlot<T>) + sizeof(LockFreeMapPoolBlock<T>) + LockFreeMapPoolBlock<T>::kAlignmentPadding);
}

template <typename T>
bool LockFreeMapPool<T>::valid(const LockFreeMapPoolConfig& config)
{
    const size_t limit = (std::numeric_limits<size_t>::max)();
    const size_t countLimit = slotLimit();
    if (config.maximumCapacity < -1 || config.blockRecordLimit == 0 ||
        config.blockRecordLimit > limit / sizeof(LockFreeMapPoolRecord<T>) ||
        config.initialCapacity > countLimit)
    {
        return false;
    }
    if (config.maximumCapacity >= 0)
    {
        const uint64_t maximum = static_cast<uint64_t>(config.maximumCapacity);
        if (maximum > countLimit || maximum < config.initialCapacity)
        {
            return false;
        }
    }
    return true;
}

template <typename T>
void LockFreeMapPool<T>::increment(std::atomic<uint64_t>& counter)
{
    uint64_t current = counter.load();
    while (current != (std::numeric_limits<uint64_t>::max)() &&
        !counter.compare_exchange_weak(current, current + 1))
    {

    }
}

template <typename T>
size_t LockFreeMapPool<T>::capacityLimit() const
{
    const size_t limit = slotLimit();
    return m_config.maximumCapacity >= 0 && static_cast<uint64_t>(m_config.maximumCapacity) < limit ?
        static_cast<size_t>(m_config.maximumCapacity) : limit;
}

template <typename T>
bool LockFreeMapPool<T>::canReachCapacity(size_t required) const
{
    if (required <= m_openCapacity.load())
    {
        return true;
    }
    if (!m_config.grow || required > capacityLimit())
    {
        return false;
    }
    if (m_span.load() < m_config.blockRecordLimit)
    {
        return true;
    }
    for (size_t index = 0; index < m_config.blockRecordLimit; ++index)
    {
        // 已关闭待回收的目录可在维护后再次参与增长，预检本身不执行回收。
        const uint32_t state = m_records[index].m_state.load();
        if (state == 0 || state == 3)
        {
            return true;
        }
    }
    return false;
}

template <typename T>
LockFreeMapStatus LockFreeMapPool<T>::initialize()
{
    if (m_records == nullptr)
    {
        return LOCK_FREE_MAP_ALLOCATION_FAILURE;
    }
    return m_config.initialCapacity == 0 ? LOCK_FREE_MAP_OK : grow(true);
}

template <typename T>
LockFreeMapStatus LockFreeMapPool<T>::grow(bool initial, LockFreeMapHazardRecord* hint)
{
    if (m_records == nullptr)
    {
        return LOCK_FREE_MAP_ALLOCATION_FAILURE;
    }
    const size_t maximum = capacityLimit();
    size_t previous = m_budget.load();
    size_t requested = initial ? m_config.initialCapacity : 0;
    size_t count = 0;
    for (;;)
    {
        if (previous >= maximum)
        {
            return m_capacity.load() < previous ? LOCK_FREE_MAP_RESERVED : LOCK_FREE_MAP_CAPACITY;
        }
        // 满额和在途预留先报告真实容量状态，尚有额度时才询问策略，每次增长只询问一次。
        if (requested == 0)
        {
            LockFreeMapGrowContext context;
            context.initialCapacity = m_config.initialCapacity;
            context.successfulGrowCount = m_grows.load();
            context.currentCapacity = m_capacity.load();
            try
            {
                requested = m_config.grow ? m_config.grow(context) : 0;
            }
            catch (...)
            {
                return LOCK_FREE_MAP_POLICY_EXCEPTION;
            }
            if (requested == 0)
            {
                return LOCK_FREE_MAP_GROW_DENIED;
            }
        }
        count = requested < maximum - previous ? requested : maximum - previous;
        if (m_budget.compare_exchange_weak(previous, previous + count))
        {
            break;
        }
    }
    LockFreeMapPoolRecord<T>* record = nullptr;
    for (size_t index = 0; index < m_config.blockRecordLimit; ++index)
    {
        if (m_records[index].m_state.load(std::memory_order_relaxed) != 0)
        {
            continue;
        }
        uint32_t expected = 0;
        if (m_records[index].m_state.compare_exchange_strong(expected, 1))
        {
            record = &m_records[index];
            break;
        }
    }
    if (record == nullptr)
    {
        m_budget.fetch_sub(count);
        return LOCK_FREE_MAP_RECORD_LIMIT;
    }
    LockFreeMapPoolBlock<T>* block = nullptr;
    try
    {
        block = new (std::nothrow) LockFreeMapPoolBlock<T>(count);
    }
    catch (...)
    {
        record->m_state.store(0);
        m_budget.fetch_sub(count);
        return LOCK_FREE_MAP_ALLOCATION_FAILURE;
    }
    // 块头和槽数组分别统计，槽申请失败仍发生了一次成功的块头申请。
    if (block != nullptr)
    {
        increment(m_allocations);
    }
    if (block == nullptr || block->m_slots == nullptr)
    {
        delete block;
        record->m_state.store(0);
        m_budget.fetch_sub(count);
        return LOCK_FREE_MAP_ALLOCATION_FAILURE;
    }
    increment(m_allocations);
    m_bytes.fetch_add(sizeof(*block) + count * sizeof(LockFreeMapPoolSlot<T>) + LockFreeMapPoolBlock<T>::kAlignmentPadding);
    size_t span = m_span.load();
    const size_t position = static_cast<size_t>(record - m_records);
    while (span <= position && !m_span.compare_exchange_weak(span, position + 1))
    {

    }
    block->m_directory = position;
    record->m_block.store(block);
    // 先发布再记账，并发统计可能暂时少计本批容量
    // 但不能把尚未申请的预留额度报告成已分配容量
    // 状态 1 保证全部记账完成前不能退役该块
    m_capacity.fetch_add(count);
    m_openCapacity.fetch_add(count);
    if (!initial)
    {
        increment(m_grows);
        // 只有缩容策略消费距上次增长的时间，固定池保留计数和通知即可。
        if (m_canShrink)
        {
            // 本次读时钟失败或倒退就清空时间，不能拿更早一批的时间估算。
            // 遇到并发发布时重新采样，禁止延迟发布者用旧样本覆盖新样本。
            uint64_t previousTime = m_lastGrow.load();
            for (;;)
            {
                const uint64_t sample = LockFreeMapClock::milliseconds();
                if (m_lastGrow.compare_exchange_strong(previousTime, sample < previousTime ? 0 : sample))
                {
                    break;
                }
            }
        }
    }
    record->m_state.store(2);
    if (hint != nullptr && !m_canShrink)
    {
        // 新块发布后优先从其空槽开始，避免再扫描刚确认占满的旧块。
        // 仅保存坐标，take仍校验目录并通过槽CAS取得独占权。
        const size_t channel = m_deferred ? 1 : 0;
        hint->m_directoryHint[channel] = position;
        hint->m_slotHint[channel] = 0;
    }
    if (!initial && m_config.m_onGrowth)
    {
        try
        {
            m_config.m_onGrowth(count, m_grows.load());
        }
        catch (...)
        {
            // 成功容量已发布；失败的观察回调不改变数据操作的提交语义。
        }
    }
    return LOCK_FREE_MAP_OK;
}

template <typename T>
LockFreeMapPoolSlot<T>* LockFreeMapPool<T>::take(LockFreeMapGuard& guard)
{
    const size_t closed = (std::numeric_limits<size_t>::max)() / 2 + 1;
    const size_t channel = m_deferred ? 1 : 0;
    if (!m_canShrink)
    {
        LockFreeMapPoolSlot<T>* cached = static_cast<LockFreeMapPoolSlot<T>*>(guard.m_record->takeCache(this, channel, false));
        if (cached != nullptr)
        {
            return cached;
        }
    }
    const size_t span = m_span.load();
    const size_t hint = m_canShrink ? m_hint.load(std::memory_order_relaxed) : guard.m_record->m_directoryHint[channel];
    size_t directory = hint < span ? hint : 0;
    for (size_t visit = 0; visit < span; ++visit)
    {
        const size_t directoryIndex = directory;
        if (++directory == span)
        {
            directory = 0;
        }
        LockFreeMapPoolRecord<T>& record = m_records[directoryIndex];
        LockFreeMapPoolBlock<T>* block = record.m_block.load();
        if (block == nullptr)
        {
            continue;
        }
        bool pinned = false;
        if (m_canShrink)
        {
            guard.m_record->m_pointer[2].m_value.store(block);
            if (record.m_block.load() != block)
            {
                continue;
            }
            size_t occupied = block->m_occupancy.load();
            while (occupied < closed - 1 && occupied < block->m_count)
            {
                if (block->m_occupancy.compare_exchange_weak(occupied, occupied + 1))
                {
                    increment(block->m_activity);
                    pinned = true;
                    break;
                }
            }
            guard.m_record->m_pointer[2].m_value.store(nullptr);
            if (!pinned)
            {
                continue;
            }
        }
        // 永久禁用自动缩容时，目录和块保持到外部静止期释放
        // 槽所有权仍由 CAS 取得
        // 此时无需额外块保护和连续空闲计数
        size_t position = m_canShrink ? block->m_hint.load(std::memory_order_relaxed) : guard.m_record->m_slotHint[channel];
        // 首次定位时错开不同记录的起点，连续申请沿用上一次找到的空槽提示。
        if (!m_canShrink && m_deferred && (position == 0 || directoryIndex != hint) && m_domain->multipleRecords())
        {
            // 并发覆盖优先复用各操作记录附近的槽，避免所有写者追逐刚释放的同一缓存行
            // 槽仍由 CAS 取得；本段占满后继续检查整块，不保留私有空槽
            position = guard.m_record->m_poolHome % block->m_count;
        }
        if (position >= block->m_count)
        {
            position = 0;
        }
        for (size_t slotIndex = 0; slotIndex < block->m_count; ++slotIndex)
        {
            LockFreeMapPoolSlot<T>& slot = block->m_slots[position];
            if (++position == block->m_count)
            {
                position = 0;
            }
            size_t expected = 0;
            if (slot.m_references.load(std::memory_order_relaxed) == 0 &&
                slot.m_references.compare_exchange_strong(expected, (std::numeric_limits<size_t>::max)() - 2))
            {
                if (m_canShrink)
                {
                    block->m_hint.store(position, std::memory_order_relaxed);
                    m_hint.store(directoryIndex, std::memory_order_relaxed);
                    m_inUse.fetch_add(1);
                }
                else
                {
                    if (m_config.growFreeThreshold != 0)
                    {
                        m_inUse.fetch_add(1);
                    }
                    guard.m_record->m_slotHint[channel] = position;
                    guard.m_record->m_directoryHint[channel] = directoryIndex;
                }
                return &slot;
            }
            if (slotIndex == 31 && visit == 0 && block->m_count > 32 && !m_canShrink && m_domain->multipleRecords())
            {
                // 首块附近连续探测失败时先尝试其他记录的空槽，避免近满大池每次都全表扫描。
                // 未取得仍继续遍历，末尾还要复查扫描期间新归还的缓存。
                LockFreeMapPoolSlot<T>* cached = static_cast<LockFreeMapPoolSlot<T>*>(m_domain->takeIdleCache(this, channel));
                if (cached != nullptr)
                {
                    return cached;
                }
            }
        }
        if (pinned)
        {
            block->m_occupancy.fetch_sub(1);
        }
    }
    if (m_canShrink)
    {
        guard.m_record->m_pointer[2].m_value.store(nullptr);
    }
    else if (m_domain->multipleRecords())
    {
        // 单记录时入口已尝试本记录缓存，无法再从其他记录取得槽。
        return static_cast<LockFreeMapPoolSlot<T>*>(m_domain->takeIdleCache(this, channel));
    }
    return nullptr;
}

template <typename T>
template <typename Reclaim, typename... Arguments>
#if defined(__EMSCRIPTEN__) && defined(__clang__) && defined(__OPTIMIZE__)
// 仅合并 Wasm 热点调用边界，保留异常捕获和资源归还路径
__attribute__((always_inline)) inline
#endif
LockFreeMapPoolSlot<T>* LockFreeMapPool<T>::emplace(uint64_t version,
    LockFreeMapGuard& guard, LockFreeMapStatus& status, const Reclaim& reclaim, Arguments&&... arguments)
{
    LockFreeMapPoolSlot<T>* slot = take(guard);
    if (slot == nullptr)
    {
        // 增长策略可能拒绝申请，先归还旧索引持有的槽。只清理了删除计划也要重新取槽。
        if (reclaim())
        {
            slot = take(guard);
        }
        if (slot == nullptr && (m_canShrink || m_pending.load() != 0))
        {
            size_t released = 0;
            maintain(m_config.blockRecordLimit, released);
            slot = take(guard);
        }
        if (slot == nullptr)
        {
            // 单一记录下固定池已逐槽查满，达到硬上限时增长不会调用策略，无需再次扫描。
            // 有并发或重入记录时仍复查可能刚归还的槽。
            if (!m_canShrink && m_capacity.load() >= capacityLimit() && !m_domain->multipleRecords())
            {
                status = LOCK_FREE_MAP_CAPACITY;
                return nullptr;
            }
            status = grow(false, guard.m_record);
            slot = take(guard);
            if (slot == nullptr)
            {
                if (status == LOCK_FREE_MAP_OK)
                {
                    // 本次已发布实际槽位，但被其他竞争者抢先取得
                    // 返回冲突允许重试，这表示其他操作已经推进
                    // 不表示等待唯一分配者发布私人批次
                    status = LOCK_FREE_MAP_CONFLICT;
                }
                return nullptr;
            }
        }
    }
    try
    {
        ::new (&slot->m_storage) T(std::forward<Arguments>(arguments)...);
    }
    catch (...)
    {
        if (m_canShrink || m_config.growFreeThreshold != 0)
        {
            m_inUse.fetch_sub(1);
        }
        slot->m_references.store(0, std::memory_order_release);
        if (m_canShrink)
        {
            slot->m_block->m_occupancy.fetch_sub(1);
        }
        status = LOCK_FREE_MAP_USER_EXCEPTION;
        return nullptr;
    }
    slot->m_version = version;
    if (m_canShrink)
    {
        m_retained.fetch_add(1);
    }
    slot->m_references.store(1, std::memory_order_release);
    status = LOCK_FREE_MAP_OK;
    if (m_config.growFreeThreshold != 0)
    {
        size_t capacity = m_openCapacity.load();
        size_t occupied = m_inUse.load();
        if (capacity <= occupied || capacity - occupied <= m_config.growFreeThreshold)
        {
            size_t released = 0;
            maintain(m_config.blockRecordLimit, released);
            capacity = m_openCapacity.load();
            occupied = m_inUse.load();
            // 预扩容失败不得撤销已经构造成功的候选
            if (capacity <= occupied || capacity - occupied <= m_config.growFreeThreshold)
            {
                grow(false, guard.m_record);
            }
        }
    }
    return slot;
}

template <typename T>
void LockFreeMapPool<T>::retain(LockFreeMapPoolSlot<T>* slot)
{
    slot->m_references.fetch_add(1);
}

template <typename T>
bool LockFreeMapPool<T>::tryRetain(LockFreeMapPoolSlot<T>* slot)
{
    size_t references = slot->m_references.load();
    while (references != 0 && references < (std::numeric_limits<size_t>::max)() - 3)
    {
        if (slot->m_references.compare_exchange_weak(references, references + 1))
        {
            return true;
        }
    }
    return false;
}

template <typename T>
void LockFreeMapPool<T>::release(LockFreeMapPoolSlot<T>* slot, LockFreeMapHazardRecord* record)
{
    if (slot == nullptr)
    {
        return;
    }
    size_t references = slot->m_references.load();
    for (;;)
    {
        const size_t desired = references == 1 ? (std::numeric_limits<size_t>::max)() : references - 1;
        if (slot->m_references.compare_exchange_weak(references, desired))
        {
            if (references == 1)
            {
                retireOrDestroy(slot, record);
            }
            return;
        }
    }
}

template <typename T>
void LockFreeMapPool<T>::destroy(LockFreeMapPoolSlot<T>* slot, LockFreeMapHazardRecord* record)
{
    LockFreeMapPoolDestroy<T>::destroy(slot->mutableValue(), record);
    const size_t channel = m_deferred ? 1 : 0;
    if (!m_canShrink && record != nullptr && record->m_poolCache[channel].load(std::memory_order_relaxed) == nullptr)
    {
        void* owner = record->m_poolOwner[channel].load(std::memory_order_relaxed);
        if (owner == nullptr || owner == this)
        {
            // 记录持有者是唯一发布者。池身份和槽状态必须先于空槽指针可见。
            if (owner == nullptr)
            {
                record->m_poolOwner[channel].store(this, std::memory_order_relaxed);
            }
            slot->m_references.store((std::numeric_limits<size_t>::max)() - 3, std::memory_order_relaxed);
            record->m_poolCache[channel].store(slot, std::memory_order_release);
            return;
        }
    }
    LockFreeMapPoolBlock<T>* block = slot->m_block;
    if (m_canShrink)
    {
        m_retained.fetch_sub(1);
    }
    if (m_canShrink || m_config.growFreeThreshold != 0)
    {
        m_inUse.fetch_sub(1);
    }
    const size_t position = static_cast<size_t>(slot - block->m_slots);
    if (!m_canShrink && record != nullptr)
    {
        // 只缓存目录和槽坐标，不缓存借用指针
        // 显式释放可能清空全部块，take 必须重新校验两个坐标
        // 即使其他线程已复用该槽，也必须通过 CAS 重新取得所有权
        record->m_directoryHint[channel] = block->m_directory;
        record->m_slotHint[channel] = position;
    }
    slot->m_references.store(0, std::memory_order_release);
    if (m_canShrink)
    {
        block->m_hint.store(position, std::memory_order_relaxed);
        block->m_occupancy.fetch_sub(1);
    }
}

template <typename T>
void LockFreeMapPool<T>::releaseDetached(LockFreeMapPoolSlot<T>* slot, LockFreeMapHazardRecord* record)
{
    if (slot == nullptr)
    {
        return;
    }
    if (slot->m_references.load() != 1)
    {
        release(slot, record);
        return;
    }
    // 唯一拥有者且没有新引用入口，其他线程不能再改变引用数
    // 值借用仍需检查 hazard；摘除入口的顺序一致发布已经先于本次扫描
#ifndef __EMSCRIPTEN__
    slot->m_references.store((std::numeric_limits<size_t>::max)(), std::memory_order_relaxed);
#endif
    // Wasm 保持独占引用到退役或归还；不会开放空槽，也不会跳过值保护检查
    retireOrDestroy(slot, record);
}

template <typename T>
void LockFreeMapPool<T>::retireOrDestroy(LockFreeMapPoolSlot<T>* slot, LockFreeMapHazardRecord* record)
{
    if (m_deferred && m_domain->protectsValue(slot))
    {
        LockFreeMapPoolBlock<T>* const block = slot->m_block;
        if (block->m_pending.fetch_add(1) == 0)
        {
            // 从零转为首个退役槽时直接记录位置，短借用结束后也不必从块首探测。
            // 并发维护可观察到旧提示；它仍按块容量回绕，所有权只由引用状态决定。
            block->m_collectHint.store(static_cast<size_t>(slot - block->m_slots), std::memory_order_relaxed);
        }
        m_pending.fetch_add(1);
        slot->m_references.store((std::numeric_limits<size_t>::max)() - 1);
    }
    else
    {
        destroy(slot, record);
    }
}

template <typename T>
void LockFreeMapPool<T>::collect(LockFreeMapPoolBlock<T>* block)
{
    if (block->m_pending.load() == 0)
    {
        return;
    }
    // 独占目录期间只有本次维护能减少本块待回收数。其他线程仍可登记新退役槽。
    // 从受保护位置开始环扫，已核对的受保护槽覆盖全部余量时即可结束。
    const size_t retired = (std::numeric_limits<size_t>::max)() - 1;
    size_t index = block->m_collectHint.load(std::memory_order_relaxed);
    size_t held = 0;
    for (size_t visit = 0; visit < block->m_count; ++visit)
    {
        LockFreeMapPoolSlot<T>* slot = &block->m_slots[index];
        if (slot->m_references.load() == retired)
        {
            if (m_domain->protectsValue(slot))
            {
                if (held == 0 && visit != 0)
                {
                    block->m_collectHint.store(index, std::memory_order_relaxed);
                }
                ++held;
                if (held == block->m_pending.load())
                {
                    break;
                }
            }
            else
            {
                // 退役槽禁止重新取得引用，其他维护者无法同时领取当前目录。
                slot->m_references.store(retired + 1);
                m_pending.fetch_sub(1);
                const size_t remaining = block->m_pending.fetch_sub(1) - 1;
                destroy(slot);
                if (remaining == held)
                {
                    break;
                }
            }
        }
        if (++index == block->m_count)
        {
            index = 0;
        }
    }
}

template <typename T>
LockFreeMapStatus LockFreeMapPool<T>::maintain(size_t budget, size_t& released, bool releaseIdleCaches,
    LockFreeMapHazardRecord* owner)
{
    released = 0;
    if (m_records == nullptr)
    {
        return LOCK_FREE_MAP_ALLOCATION_FAILURE;
    }
    if (!m_canShrink)
    {
        // 容量压力和显式维护归还空闲原始槽；普通覆盖保留有界空槽缓存，缺槽时take仍能借用。
        if (releaseIdleCaches)
        {
            const size_t channel = m_deferred ? 1 : 0;
            size_t cursor = 0;
            for (size_t visit = 0; visit < budget; ++visit)
            {
                // 优先归还自己的空槽，再扫描空闲记录。扫描不占用第二条操作记录。
                LockFreeMapPoolSlot<T>* cached = visit == 0 && owner != nullptr ?
                    static_cast<LockFreeMapPoolSlot<T>*>(owner->takeCache(this, channel, false)) : nullptr;
                if (cached == nullptr)
                {
                    cached = static_cast<LockFreeMapPoolSlot<T>*>(m_domain->takeIdleCache(this, channel, &cursor));
                }
                if (cached == nullptr)
                {
                    break;
                }
                if (m_config.growFreeThreshold != 0)
                {
                    m_inUse.fetch_sub(1);
                }
                cached->m_references.store(0, std::memory_order_release);
            }
        }
        if (m_pending.load() != 0)
        {
            const size_t span = m_span.load();
            const size_t visits = budget < span ? budget : span;
            for (size_t visit = 0; visit < visits; ++visit)
            {
                LockFreeMapPoolRecord<T>& record = m_records[m_cursor.fetch_add(1) % span];
                uint32_t expected = 2;
                if (record.m_state.compare_exchange_strong(expected, 1))
                {
                    collect(record.m_block.load());
                    record.m_state.store(2);
                }
            }
        }
        return LOCK_FREE_MAP_OK;
    }
    LockFreeMapShrinkContext context;
    context.initialCapacity = m_config.initialCapacity;
    context.successfulGrowCount = m_grows.load();
    context.currentCapacity = m_capacity.load();
    const size_t retained = m_inUse.load();
    const size_t openCapacity = m_openCapacity.load();
    context.reusableCapacity = openCapacity > retained ? openCapacity - retained : 0;
    const uint64_t lastGrow = m_lastGrow.load();
    const uint64_t time = LockFreeMapClock::milliseconds();
    context.hasSuccessfulGrow = context.successfulGrowCount != 0;
    context.millisecondsSinceLastGrow = lastGrow != 0 && time >= lastGrow ? time - lastGrow : 0;
    LockFreeMapShrinkDecision decision;
    LockFreeMapStatus status = LOCK_FREE_MAP_OK;
    try
    {
        // 仅配置了非空自定义缩容策略的池能进入此分支。
        decision = m_config.shrink(context);
    }
    catch (...)
    {
        status = LOCK_FREE_MAP_POLICY_EXCEPTION;
    }
    size_t remaining = decision.idleMilliseconds == 0 ? 0 : decision.shrinkCount;
    const size_t closed = (std::numeric_limits<size_t>::max)() / 2 + 1;
    const size_t span = m_span.load();
    const size_t visits = budget < span ? budget : span;
    for (size_t iteration = 0; iteration < visits; ++iteration)
    {
        const size_t index = m_cursor.fetch_add(1) % span;
        LockFreeMapPoolRecord<T>& record = m_records[index];
        uint32_t expected = 3;
        if (record.m_state.compare_exchange_strong(expected, 1))
        {
            LockFreeMapPoolBlock<T>* retired = record.m_retired;
            if (!m_domain->protectsBlock(retired))
            {
                const size_t count = retired->m_count;
                delete retired;
                record.m_retired = nullptr;
                m_bytes.fetch_sub(sizeof(LockFreeMapPoolBlock<T>) + count * sizeof(LockFreeMapPoolSlot<T>) + LockFreeMapPoolBlock<T>::kAlignmentPadding);
                m_capacity.fetch_sub(count);
                m_budget.fetch_sub(count);
                released += count;
                record.m_state.store(0);
            }
            else
            {
                record.m_state.store(3);
            }
            continue;
        }
        expected = 2;
        if (!record.m_state.compare_exchange_strong(expected, 1))
        {
            continue;
        }
        LockFreeMapPoolBlock<T>* block = record.m_block.load();
        collect(block);
        const uint64_t activity = block->m_activity.load();
        if (block->m_occupancy.load() != 0 || activity == (std::numeric_limits<uint64_t>::max)())
        {
            block->m_idleStart = 0;
            record.m_state.store(2);
            continue;
        }
        if (block->m_idleStart == 0 || block->m_idleActivity != activity)
        {
            block->m_idleActivity = activity;
            // 不能把空闲起点回填为策略回调之前的时间
            // 因为此线程暂停期间，其他操作可能使用并归还过该块
            block->m_idleStart = LockFreeMapClock::milliseconds();
        }
        if (remaining < block->m_count ||
            !LockFreeMapClock::idleElapsed(block->m_idleStart, time, decision.idleMilliseconds))
        {
            record.m_state.store(2);
            continue;
        }
        size_t open = m_openCapacity.load();
        bool reserved = false;
        while (open >= m_config.initialCapacity && open - m_config.initialCapacity >= block->m_count)
        {
            if (m_openCapacity.compare_exchange_weak(open, open - block->m_count))
            {
                reserved = true;
                break;
            }
        }
        size_t zero = 0;
        if (!reserved || !block->m_occupancy.compare_exchange_strong(zero, closed))
        {
            if (reserved)
            {
                m_openCapacity.fetch_add(block->m_count);
            }
            record.m_state.store(2);
            continue;
        }
        if (block->m_activity.load() != activity)
        {
            block->m_occupancy.store(0);
            m_openCapacity.fetch_add(block->m_count);
            record.m_state.store(2);
            continue;
        }
        remaining -= block->m_count;
        record.m_retired = record.m_block.exchange(nullptr);
        record.m_state.store(3);
    }
    return status;
}

template <typename T>
size_t LockFreeMapPool<T>::retained(size_t* occupied) const
{
    if (m_canShrink)
    {
        if (occupied != nullptr)
        {
            *occupied = m_inUse.load();
        }
        return m_retained.load();
    }
    size_t busy = 0;
    size_t count = 0;
    const size_t span = m_span.load();
    for (size_t index = 0; index < span; ++index)
    {
        LockFreeMapPoolBlock<T>* block = m_records[index].m_block.load();
        if (block == nullptr)
        {
            continue;
        }
        for (size_t slot = 0; slot < block->m_count; ++slot)
        {
            const size_t references = block->m_slots[slot].m_references.load();
            if (references != 0)
            {
                ++busy;
                if (references != (std::numeric_limits<size_t>::max)() - 2 &&
                    references != (std::numeric_limits<size_t>::max)() - 3)
                {
                    ++count;
                }
            }
        }
    }
    if (occupied != nullptr)
    {
        *occupied = busy;
    }
    return count;
}

template <typename T>
LockFreeMapPoolStats LockFreeMapPool<T>::stats() const
{
    LockFreeMapPoolStats result;
    result.capacity = m_capacity.load();
    const size_t budget = m_budget.load();
    result.reserved = budget > result.capacity ? budget - result.capacity : 0;
    const size_t open = m_openCapacity.load();
    size_t occupied = 0;
    result.retained = retained(&occupied);
    result.reusable = open > occupied ? open - occupied : 0;
    result.bytes = m_bytes.load();
    result.successfulGrowCount = m_grows.load();
    result.systemAllocations = m_allocations.load();
    return result;
}

template <typename T>
size_t LockFreeMapPool<T>::metadataBytes() const
{
    return m_records == nullptr ? 0 : m_config.blockRecordLimit * sizeof(LockFreeMapPoolRecord<T>);
}

template <typename T>
void LockFreeMapPool<T>::freeMemory(bool wholeStore)
{
    // 本入口要求外部静止并完成跨线程交接；资源销毁与元数据复位不承担并发发布。
    const size_t span = m_span.load(std::memory_order_relaxed);
    if (span == 0 || m_records == nullptr)
    {
        return;
    }
    // 高水位在块发布之前登记，未登记目录从未拥有块或缓存。
    m_domain->clearPoolCaches(this);
    for (size_t index = 0; index < span; ++index)
    {
        LockFreeMapPoolRecord<T>& record = m_records[index];
        LockFreeMapPoolBlock<T>* block = record.m_block.load(std::memory_order_relaxed);
        record.m_block.store(nullptr, std::memory_order_relaxed);
        // 外部静止后整块即将释放；仅跳过可证明没有副作用的载荷析构。
        const bool trivial = wholeStore ? LockFreeMapPoolDestroy<T>::kTrivialWholeStore : std::is_trivially_destructible<T>::value;
        if (block != nullptr && !trivial)
        {
            for (size_t slot = 0; slot < block->m_count; ++slot)
            {
                const size_t references = block->m_slots[slot].m_references.load(std::memory_order_relaxed);
                if (references != 0 && references != (std::numeric_limits<size_t>::max)() - 3)
                {
                    if (wholeStore)
                    {
                        LockFreeMapPoolDestroy<T>::destroyWholeStore(block->m_slots[slot].mutableValue());
                    }
                    else
                    {
                        block->m_slots[slot].mutableValue().~T();
                    }
                }
            }
        }
        delete block;
        delete record.m_retired;
        record.m_retired = nullptr;
        record.m_state.store(0, std::memory_order_relaxed);
    }
    m_budget.store(0, std::memory_order_relaxed);
    m_capacity.store(0, std::memory_order_relaxed);
    m_openCapacity.store(0, std::memory_order_relaxed);
    m_retained.store(0, std::memory_order_relaxed);
    m_inUse.store(0, std::memory_order_relaxed);
    m_bytes.store(0, std::memory_order_relaxed);
    m_pending.store(0, std::memory_order_relaxed);
    m_span.store(0, std::memory_order_relaxed);
    m_hint.store(0, std::memory_order_relaxed);
}

#endif