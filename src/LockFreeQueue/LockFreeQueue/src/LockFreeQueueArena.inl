#ifndef LOCK_FREE_QUEUE_ARENA_INL
#define LOCK_FREE_QUEUE_ARENA_INL

#include <algorithm>

template <class T>
LockFreeQueueArena<T>::LockFreeQueueArena() :
m_entryOnly(false), m_records(nullptr), m_traversal(nullptr), m_recordStorage(nullptr), m_recordBytes(0), m_auxiliary(nullptr),
m_auxiliaryCount(0), m_auxiliaryScan(0), m_high(0), m_blocks(nullptr), m_initial(nullptr), m_fixedBlock(nullptr),
m_capacity(0), m_availableBase(0), m_returned(0), m_budget(0), m_peak(0), m_retiringCapacity(0), m_bytes(0),
m_blockCount(0), m_grows(0), m_allocations(0), m_lastGrow(0), m_segmentSequence(0), m_limit(0),
m_retiredSegments(nullptr), m_retiredSegmentTail(nullptr), m_retiredBlocks(nullptr), m_retiredBlockTail(nullptr),
m_retiredBlockCount(0), m_scan(nullptr), m_previous(nullptr), m_recordScan(0), m_maintenanceTurn(0)
{
    static_assert(sizeof(Record) % 64 == 0, "Record stride must isolate producer cache lines");
    static_assert(std::alignment_of<Segment>::value >= 2, "Auxiliary owner bit requires aligned segments");
}

template <class T>
LockFreeQueueArena<T>::~LockFreeQueueArena()
{
    destroy();
}

template <class T>
bool LockFreeQueueArena<T>::validate(const LockFreeQueuePoolConfig& config, bool entryOnly, size_t& limit)
{
    const size_t maximum = (std::numeric_limits<size_t>::max)();
    if (config.initialCapacity == 0 || config.maximumProducers == 0 || config.maximumCapacity < -1 ||
        config.producerYieldInterval == 0 || config.producerYieldInterval > UINT16_MAX ||
        config.maximumProducers > (maximum - sizeof(LockFreeQueueArena) - 4096 - 4 * sizeof(Auxiliary)) /
            (sizeof(Record) + sizeof(LockFreeQueueAtomic<Block*>) + 4 * sizeof(Auxiliary)))
    {
        return false;
    }
    const size_t fixed =
        config.maximumProducers * (sizeof(Record) + sizeof(LockFreeQueueAtomic<Block*>) + 4 * sizeof(Auxiliary)) +
        sizeof(LockFreeQueueArena) + 4096 + 4 * sizeof(Auxiliary);
    // 外部池仅为额度预留发布段和元数据，地址空间上限不再随载荷尺寸缩小。
    const size_t payload = entryOnly ? 0 : sizeof(Node);
    limit = (maximum - fixed) / (payload + 2 * sizeof(uintptr_t) + sizeof(uint32_t));
    if (config.maximumCapacity != -1)
    {
        if (static_cast<uint64_t>(config.maximumCapacity) > static_cast<uint64_t>(limit))
        {
            return false;
        }
        limit = static_cast<size_t>(config.maximumCapacity);
    }
    return config.initialCapacity <= limit;
}

template <class T>
LockFreeQueueResult LockFreeQueueArena<T>::configure(const LockFreeQueuePoolConfig& config)
{
    if (initialized())
    {
        return LockFreeQueueInvalidState;
    }
    size_t limit = 0;
    if (!validate(config, m_entryOnly, limit))
    {
        return LockFreeQueueInvalidConfiguration;
    }
    try
    {
        // 新增的观察函数可能在复制捕获对象时失败，先准备副本再无异常地提交配置。
        LockFreeQueuePoolConfig candidate(config);
        m_config.initialCapacity = candidate.initialCapacity;
        m_config.growThreshold = candidate.growThreshold;
        m_config.maximumCapacity = candidate.maximumCapacity;
        m_config.maximumProducers = candidate.maximumProducers;
        m_config.producerYieldInterval = candidate.producerYieldInterval;
        m_config.m_onGrowth.swap(candidate.m_onGrowth);
        return LockFreeQueueSuccess;
    }
    catch (...)
    {
        return LockFreeQueueAllocationFailure;
    }
}

template <class T>
LockFreeQueueResult LockFreeQueueArena<T>::configureEntryOnly(bool enabled)
{
    if (initialized())
    {
        return LockFreeQueueInvalidState;
    }
    // 切回值模式会收紧可寻址上限。失败时保留已接受的配置及原模式。
    size_t limit = 0;
    if (m_entryOnly && !enabled && !validate(m_config, false, limit))
    {
        return LockFreeQueueInvalidConfiguration;
    }
    m_entryOnly = enabled;
    return LockFreeQueueSuccess;
}

template <class T>
bool LockFreeQueueArena<T>::entryOnly() const
{
    return m_entryOnly;
}

template <class T>
typename LockFreeQueueArena<T>::Block* LockFreeQueueArena<T>::creditOwner(Node* credit) const
{
    // 外部专用模式的 Node* 只是传递额度的标识，禁止按 Node 解引用。
    return m_entryOnly ? reinterpret_cast<Block*>(credit) : credit->block();
}

template <class T>
LockFreeQueueResult LockFreeQueueArena<T>::setGrowPolicy(const LockFreeQueueGrowPolicy& policy)
{
    try
    {
        LockFreeQueueGrowPolicy candidate(policy);
        m_growPolicy.swap(candidate);
        return LockFreeQueueSuccess;
    }
    catch (...)
    {
        return LockFreeQueueAllocationFailure;
    }
}

template <class T>
LockFreeQueueResult LockFreeQueueArena<T>::setShrinkPolicy(const LockFreeQueueShrinkPolicy& policy)
{
    try
    {
        LockFreeQueueShrinkPolicy candidate(policy);
        m_shrinkPolicy.swap(candidate);
        return LockFreeQueueSuccess;
    }
    catch (...)
    {
        return LockFreeQueueAllocationFailure;
    }
}

template <class T>
typename LockFreeQueueArena<T>::Block* LockFreeQueueArena<T>::createBlock(size_t amount, bool initial)
{
    const size_t maximum = (std::numeric_limits<size_t>::max)();
    const size_t nodeCount = m_entryOnly ? 0 : amount;
    const size_t nodeWords = (nodeCount + 31) / 32;
    const size_t segments = (amount + Segment::kCellCount - 1) / Segment::kCellCount + 2;
    const size_t segmentWords = (segments + 31) / 32;
    size_t bytes = sizeof(Block) + 4 * 63;
    const size_t counts[] = {nodeCount, segments, nodeWords, segmentWords};
    const size_t widths[] = {
        sizeof(Node), sizeof(Segment), sizeof(std::atomic<uint32_t>), sizeof(std::atomic<uint32_t>)};
    for (size_t i = 0; i < 4; ++i)
    {
        if (counts[i] > (maximum - bytes) / widths[i])
        {
            return nullptr;
        }
        bytes += counts[i] * widths[i];
    }
    increment(m_allocations);
    unsigned char* storage = nullptr;
    try
    {
        storage = new unsigned char[bytes];
    }
    catch (...)
    {
        return nullptr;
    }
    uintptr_t cursor = (reinterpret_cast<uintptr_t>(storage) + 63) & ~uintptr_t(63);
    Block* block = new (reinterpret_cast<void*>(cursor)) Block(amount, initial, nodeWords, segments, segmentWords);
    block->m_storage = storage;
    block->m_bytes = bytes;
    cursor = (cursor + sizeof(Block) + 63) & ~uintptr_t(63);
    block->m_nodes = m_entryOnly ? nullptr : reinterpret_cast<Node*>(cursor);
    cursor = (cursor + nodeCount * sizeof(Node) + 63) & ~uintptr_t(63);
    block->m_segments = reinterpret_cast<Segment*>(cursor);
    // Reserve storage and initialize allocation maps only. Each exclusive claim
    // starts its objects' lifetimes before publication. A grower need not touch
    // every payload/segment page while other producers wait for usable capacity.
    cursor = (cursor + segments * sizeof(Segment) + 63) & ~uintptr_t(63);
    block->m_nodeBits = m_entryOnly ? nullptr : reinterpret_cast<std::atomic<uint32_t>*>(cursor);
    for (size_t i = 0; i < nodeWords; ++i)
    {
        const size_t left = amount - i * 32;
        uint32_t mask = left >= 32 ? UINT32_MAX : (uint32_t(1) << left) - 1;
        if (initial && i == 0)
        {
            mask &= ~uint32_t(1);
        }
        new (&block->m_nodeBits[i]) std::atomic<uint32_t>(mask);
    }
    cursor += nodeWords * sizeof(std::atomic<uint32_t>);
    block->m_segmentBits = reinterpret_cast<std::atomic<uint32_t>*>(cursor);
    for (size_t i = 0; i < segmentWords; ++i)
    {
        const size_t left = segments - i * 32;
        const uint32_t mask = left >= 32 ? UINT32_MAX : (uint32_t(1) << left) - 1;
        new (&block->m_segmentBits[i]) std::atomic<uint32_t>(mask);
    }
    return block;
}

template <class T>
void LockFreeQueueArena<T>::deleteBlock(Block* block, bool empty)
{
    // Maintenance proved there are no live payloads before releasing storage.
    // Ending those empty node lifetimes needs no per-node destructor loop.
    // For nontrivial T, each claimed payload bit at quiescence names a constructed
    // Node (including unused private caches). Free bits may be unconstructed;
    // their former payload, if any, was already destroyed before bit publication.
    // 平凡析构的载荷没有释放动作，整块结束存储期时不必逐字查找占用节点。
    if (!empty && !std::is_trivially_destructible<T>::value)
    {
        for (size_t word = 0; word < block->m_nodeWords; ++word)
        {
            uint32_t claimed = ~block->m_nodeBits[word].load(std::memory_order_relaxed);
            if (block->m_initial && word == 0)
            {
                claimed &= ~uint32_t(1);
            }
            while (claimed != 0)
            {
                const uint32_t bit = claimed & (uint32_t(0) - claimed);
                const size_t index = word * 32 + lowBit(bit);
                // 按位号递增，首个越界位及后续位均是末字补齐位。
                if (index >= block->m_capacity)
                {
                    break;
                }
                block->m_nodes[index].~Node();
                claimed ^= bit;
            }
        }
    }
    unsigned char* storage = block->m_storage;
    block->~Block();
    delete[] storage;
}

template <class T>
LockFreeQueueResult LockFreeQueueArena<T>::initialize()
{
    destroy();
    if (!validate(m_config, m_entryOnly, m_limit))
    {
        return LockFreeQueueInvalidConfiguration;
    }
    m_recordBytes = m_config.maximumProducers * (sizeof(Record) + sizeof(LockFreeQueueAtomic<Block*>)) + 70;
    m_auxiliaryCount = m_config.maximumProducers * 4 + 4;
    const size_t auxiliaryBytes = m_auxiliaryCount * sizeof(Auxiliary);
    increment(m_allocations);
    try
    {
        m_recordStorage = new unsigned char[m_recordBytes + auxiliaryBytes];
    }
    catch (...)
    {
        m_recordBytes = 0;
        return LockFreeQueueAllocationFailure;
    }
    m_records = reinterpret_cast<Record*>((reinterpret_cast<uintptr_t>(m_recordStorage) + 63) & ~uintptr_t(63));
    for (size_t i = 0; i < m_config.maximumProducers; ++i)
    {
        new (&m_records[i]) Record();
        m_records[i].m_progress.configureInterval(static_cast<uint16_t>(m_config.producerYieldInterval));
    }
    m_traversal = reinterpret_cast<LockFreeQueueAtomic<Block*>*>(m_records + m_config.maximumProducers);
    for (size_t i = 0; i < m_config.maximumProducers; ++i)
    {
        new (&m_traversal[i]) LockFreeQueueAtomic<Block*>(nullptr);
    }
    m_auxiliary = reinterpret_cast<Auxiliary*>(
        (reinterpret_cast<uintptr_t>(m_traversal + m_config.maximumProducers) + 7) & ~uintptr_t(7));
    for (size_t i = 0; i < m_auxiliaryCount; ++i)
    {
        new (&m_auxiliary[i]) Auxiliary();
    }
    m_initial = createBlock(m_config.initialCapacity, true);
    if (m_initial == nullptr)
    {
        // 回滚存储，保留本次初始化的申请次数，供失败诊断。下次初始化重新计数。
        const uint64_t attempts = m_allocations.load();
        destroy();
        m_allocations.store(attempts);
        return LockFreeQueueAllocationFailure;
    }
    m_capacity.store(m_config.initialCapacity);
    m_fixedBlock = m_limit == m_config.initialCapacity ? m_initial : nullptr;
    if (m_fixedBlock == nullptr)
    {
        m_availableBase.store(m_config.initialCapacity - 1);
    }
    m_budget.store(m_config.initialCapacity);
    m_peak.store(m_config.initialCapacity);
    m_bytes.store(m_recordBytes + auxiliaryBytes + m_initial->m_bytes);
    m_blockCount.store(1);
    m_blocks.store(m_initial);
    m_initial->m_state.store(1);
    if (!atomicsLockFree())
    {
        destroy();
        return LockFreeQueueAtomicUnavailable;
    }
    return LockFreeQueueSuccess;
}

template <class T>
void LockFreeQueueArena<T>::destroy()
{
    Block* block = m_blocks.load(std::memory_order_relaxed);
    while (block != nullptr)
    {
        Block* next = block->m_next.load(std::memory_order_relaxed);
        deleteBlock(block);
        block = next;
    }
    block = m_retiredBlocks;
    while (block != nullptr)
    {
        Block* next = block->m_retiredNext;
        deleteBlock(block);
        block = next;
    }
    if (m_records != nullptr)
    {
        for (size_t i = 0; i < m_config.maximumProducers; ++i)
        {
            m_records[i].~Record();
        }
    }
    if (m_auxiliary != nullptr)
    {
        for (size_t i = 0; i < m_auxiliaryCount; ++i)
        {
            const uintptr_t bits = m_auxiliary[i].m_bits.load(std::memory_order_relaxed);
            delete reinterpret_cast<Segment*>(bits & ~uintptr_t(1));
            m_auxiliary[i].~Auxiliary();
        }
    }
    delete[] m_recordStorage;
    m_records = nullptr;
    m_traversal = nullptr;
    m_recordStorage = nullptr;
    m_recordBytes = 0;
    m_auxiliary = nullptr;
    m_auxiliaryCount = 0;
    m_auxiliaryScan = 0;
    // 销毁与重新初始化均要求外部静止，无需在各计数器之间建立同步顺序。
    m_blocks.store(nullptr, std::memory_order_relaxed);
    m_initial = nullptr;
    m_fixedBlock = nullptr;
    m_retiredSegments = nullptr;
    m_retiredSegmentTail = nullptr;
    m_retiredBlocks = nullptr;
    m_retiredBlockTail = nullptr;
    m_retiredBlockCount = 0;
    m_scan = nullptr;
    m_previous = nullptr;
    m_recordScan = 0;
    m_maintenanceTurn = 0;
    m_availableBase.store(0, std::memory_order_relaxed);
    m_returned.store(0, std::memory_order_relaxed);
    m_high.store(0, std::memory_order_relaxed);
    m_capacity.store(0, std::memory_order_relaxed);
    m_budget.store(0, std::memory_order_relaxed);
    m_peak.store(0, std::memory_order_relaxed);
    m_retiringCapacity.store(0, std::memory_order_relaxed);
    m_bytes.store(0, std::memory_order_relaxed);
    m_blockCount.store(0, std::memory_order_relaxed);
    m_grows.store(0, std::memory_order_relaxed);
    m_allocations.store(0, std::memory_order_relaxed);
    m_lastGrow.store(0, std::memory_order_relaxed);
    m_segmentSequence.store(0, std::memory_order_relaxed);
}

template <class T>
#if defined(_MSC_VER)
__forceinline
#else
inline
#endif
typename LockFreeQueueArena<T>::Record* LockFreeQueueArena<T>::enter(bool wait, LockFreeQueueResult* result, bool yielded)
{
    if (!initialized())
    {
        if (result != nullptr)
        {
            *result = LockFreeQueueNotInitialized;
        }
        return nullptr;
    }
#if defined(_MSC_VER) && _MSC_VER == 1800
    static __declspec(thread) size_t s_hint = 0;
    static __declspec(thread) uint32_t s_rejections = 0;
#else
    static thread_local size_t s_hint = 0;
    static thread_local uint32_t s_rejections = 0;
#endif
    // Observe the registered bound in SC order before publishing any hazard.
    // A TLS index may have come from another queue; it is never a cached pointer.
    const size_t high = m_high.load();
    const size_t preferred = s_hint < high ? s_hint : 0;
    Record& record = m_records[preferred];
    uint32_t expected = record.m_active.load(std::memory_order_relaxed);
    const bool available = expected == 0;
    if (available && record.m_active.compare_exchange_strong(
        expected, 1, std::memory_order_acquire, std::memory_order_relaxed))
    {
        if (high == 0)
        {
            LockFreeQueueProgress progress;
            raiseHigh(preferred, progress);
        }
        s_hint = preferred;
        if (result != nullptr)
        {
            *result = LockFreeQueueSuccess;
        }
        return &record;
    }
    return retryEnter(wait, result, s_hint, s_rejections, preferred, available, yielded);
}

template <class T>
#if defined(_MSC_VER)
__declspec(noinline)
#endif
void LockFreeQueueArena<T>::raiseHigh(size_t index, LockFreeQueueProgress& progress)
{
    size_t high = m_high.load();
    while (high < index + 1 && !m_high.compare_exchange_strong(high, index + 1))
    {
        progress.retry();
    }
}

template <class T>
#if defined(_MSC_VER)
__declspec(noinline)
#endif
typename LockFreeQueueArena<T>::Record* LockFreeQueueArena<T>::retryEnter(bool wait,
    LockFreeQueueResult* result, size_t& hint, uint32_t& rejections, size_t preferred, bool competing, bool yielded)
{
    LockFreeQueueProgress progress;
    size_t firstStep = 1;
    for (;;)
    {
        // Complete the first scan after the preferred-slot attempt in enter.
        // Keep its observed competition, including when maximumProducers is one.
        for (size_t step = firstStep; step < m_config.maximumProducers; ++step)
        {
            const size_t i = step == 0 ? preferred : (step <= preferred ? step - 1 : step);
            uint32_t expected = m_records[i].m_active.load(std::memory_order_relaxed);
            const bool available = expected == 0;
            if (available && m_records[i].m_active.compare_exchange_strong(
                expected, 1, std::memory_order_acquire, std::memory_order_relaxed))
            {
                raiseHigh(i, progress);
                hint = i;
                if (result != nullptr)
                {
                    *result = LockFreeQueueSuccess;
                }
                return &m_records[i];
            }
            competing = competing || available;
        }
        if (!wait || !competing)
        {
            if (result != nullptr)
            {
                *result = competing ? LockFreeQueueBusy : LockFreeQueueCapacityLimit;
            }
            if ((++rejections & 1023) == 0 && !yielded)
            {
                std::this_thread::yield();
            }
            return nullptr;
        }
        progress.retry();
        competing = false;
        preferred = hint < m_high.load(std::memory_order_relaxed) ? hint : 0;
        firstStep = 0;
    }
}

template <class T>
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
bool LockFreeQueueArena<T>::amplePublisherCapacity() const
{
    // A positive sleep can take a whole scheduler quantum. Only a very large
    // spare pool can amortize that handoff; smaller workloads keep CPU backoff.
    // Constant division avoids overflow and a variable divide. The frozen
    // limit also rejects impossible cases without reading consumer counters.
    const size_t kParkingCapacityPerParticipant = 1048576;
    if (m_limit < kParkingCapacityPerParticipant)
    {
        return false;
    }
    const size_t participants = (std::max)(size_t(1), m_high.load(std::memory_order_relaxed));
    return m_limit / kParkingCapacityPerParticipant >= participants &&
        available() / kParkingCapacityPerParticipant >= participants;
}

template <class T>
void LockFreeQueueArena<T>::leave(Record& record, bool releaseLease, bool retainPublication)
{
    if (m_fixedBlock == nullptr)
    {
        record.m_block.store(nullptr, std::memory_order_release);
    }
    if (!retainPublication)
    {
        record.m_hazard.store(nullptr, std::memory_order_release);
    }
    if (releaseLease)
    {
        record.m_active.store(0, std::memory_order_release);
    }
}

template <class T>
bool LockFreeQueueArena<T>::singlePublisherRegistered() const
{
    // A new record raises this bound before it can reserve or publish a slot.
    return m_high.load() <= 1;
}

template <class T>
bool LockFreeQueueArena<T>::initialized() const
{
    return m_initial != nullptr;
}

template <class T>
bool LockFreeQueueArena<T>::atomicsLockFree() const
{
    LockFreeQueueAtomic<uintptr_t> publicationBits;
    return publicationBits.is_lock_free() && m_blocks.is_lock_free() && m_returned.is_lock_free() &&
        m_capacity.is_lock_free() && m_grows.is_lock_free() &&
        (m_records == nullptr || (m_records[0].m_active.is_lock_free() && m_records[0].m_hazard.is_lock_free())) &&
        (m_initial == nullptr || (m_initial->m_segmentBits[0].is_lock_free() && m_initial->m_activity.is_lock_free() &&
            (m_initial->m_nodeWords == 0 || m_initial->m_nodeBits[0].is_lock_free()) &&
            m_initial->m_externalClaims.is_lock_free() && m_initial->m_externalRefunds.is_lock_free() &&
            m_initial->m_externalReturns.is_lock_free()));
}

template <class T>
bool LockFreeQueueArena<T>::shrinkEnabled() const
{
    return static_cast<bool>(m_shrinkPolicy);
}

template <class T>
bool LockFreeQueueArena<T>::automaticMaintenanceNeeded() const
{
    // Node returns are immediate. Only policy work or a previously detached
    // block needs periodic full maintenance; segment retirement has its own budget.
    return static_cast<bool>(m_shrinkPolicy) || m_retiredBlocks != nullptr;
}

template <class T>
typename LockFreeQueueArena<T>::Block* LockFreeQueueArena<T>::fixedEntryBlock() const
{
    return m_entryOnly ? m_fixedBlock : nullptr;
}

template <class T>
bool LockFreeQueueArena<T>::fixedCapacity() const
{
    return m_fixedBlock != nullptr;
}

template <class T>
typename LockFreeQueueArena<T>::Block* LockFreeQueueArena<T>::initialBlock() const
{
    return m_initial;
}

template <class T>
size_t LockFreeQueueArena<T>::bitCount(uint32_t bits)
{
    bits -= (bits >> 1) & UINT32_C(0x55555555);
    bits = (bits & UINT32_C(0x33333333)) + ((bits >> 2) & UINT32_C(0x33333333));
    bits = (bits + (bits >> 4)) & UINT32_C(0x0f0f0f0f);
    return static_cast<size_t>((bits * UINT32_C(0x01010101)) >> 24);
}

template <class T>
size_t LockFreeQueueArena<T>::lowBit(uint32_t bit)
{
#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
    unsigned long position = 0;
    _BitScanForward(&position, bit);
    return position;
#elif defined(__GNUC__) || defined(__clang__)
    return static_cast<size_t>(__builtin_ctz(bit));
#else
    size_t position = 0;
    while ((bit & 1) == 0)
    {
        ++position;
        bit >>= 1;
    }
    return position;
#endif
}

template <class T>
void LockFreeQueueArena<T>::increment(std::atomic<uint64_t>& value)
{
    LockFreeQueueProgress progress;
    uint64_t old = value.load(std::memory_order_relaxed);
    while (old != UINT64_MAX && !value.compare_exchange_weak(old, old + 1, std::memory_order_relaxed))
    {
        progress.retry();
    }
}

#endif