#ifndef LOCK_FREE_QUEUE_INL
#define LOCK_FREE_QUEUE_INL

#include <algorithm>

template <class T>
LockFreeQueue<T>::LockFreeQueue() :
LockFreeQueue(true)
{

}

template <class T>
LockFreeQueue<T>::LockFreeQueue(bool initializeImmediately) :
m_channel(nullptr),
m_cancelableReservations(false),
m_prepared(0),
m_distributedCounters(false),
m_capacityRetriesBeforeSleep(4096),
m_capacitySleepMilliseconds(1),
m_maintenance(0),
m_maintenanceInterval(64),
m_maintenanceBudget(8),
m_prefixSingleBudget(0),
m_emptyReclamation(0),
m_emptyHintBudget(0)
{
    if (initializeImmediately)
    {
        init();
    }
}

template <class T>
LockFreeQueue<T>::~LockFreeQueue() = default;

template <class T>
bool LockFreeQueue<T>::init()
{
    return tryInit() == LockFreeQueueSuccess;
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::tryInit()
{
    resetState();
    LockFreeQueueResult result = m_arena.initialize();
    if (result != LockFreeQueueSuccess)
    {
        return result;
    }
    SegmentPool pool(m_arena, nullptr);
    typename Arena::Segment* first = pool.acquireInitial();
    if (first == nullptr)
    {
        m_arena.destroy();
        return LockFreeQueueAllocationFailure;
    }
    m_channel.reset(first, m_cancelableReservations);
    // 节点池初始化后，另核对发布和协作采样计数。
    if (!m_prepared.is_lock_free() || !m_channel.shareLockFree())
    {
        destroy();
        return LockFreeQueueAtomicUnavailable;
    }
    return LockFreeQueueSuccess;
}

template <class T>
void LockFreeQueue<T>::destroy()
{
    resetState();
    m_arena.destroy();
}

template <class T>
void LockFreeQueue<T>::resetState()
{
    m_channel.reset(nullptr);
    m_prepared.store(0, std::memory_order_relaxed);
    m_maintenance = 0;
    m_prefixSingleBudget = 0;
    m_emptyReclamation = 0;
    m_emptyHintBudget = 0;
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::configurePool(const LockFreeQueuePoolConfig& config)
{
    return m_arena.configure(config);
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::configureProducerCounters(bool distributed)
{
    if (m_arena.initialized())
    {
        return LockFreeQueueInvalidState;
    }
    m_distributedCounters = distributed;
    return LockFreeQueueSuccess;
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::configureAutomaticMaintenance(uint32_t interval, size_t workBudget)
{
    if (m_arena.initialized())
    {
        return LockFreeQueueInvalidState;
    }
    if (interval == 0 || workBudget == 0)
    {
        return LockFreeQueueInvalidConfiguration;
    }
    m_maintenanceInterval = interval;
    m_maintenanceBudget = workBudget;
    return LockFreeQueueSuccess;
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::configureCapacityWait(uint32_t retriesBeforeSleep, uint32_t sleepMilliseconds)
{
    if (m_arena.initialized())
    {
        return LockFreeQueueInvalidState;
    }
    if (sleepMilliseconds == 0)
    {
        return LockFreeQueueInvalidConfiguration;
    }
    m_capacityRetriesBeforeSleep = retriesBeforeSleep;
    m_capacitySleepMilliseconds = sleepMilliseconds;
    return LockFreeQueueSuccess;
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::configureConsumerYieldInterval(uint32_t operations)
{
    if (m_arena.initialized())
    {
        return LockFreeQueueInvalidState;
    }
    if (operations == 0 || operations > 65536)
    {
        return LockFreeQueueInvalidConfiguration;
    }
    m_channel.configureConsumerYieldInterval(operations);
    return LockFreeQueueSuccess;
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::configureEntryOnly(bool enabled)
{
    return m_arena.configureEntryOnly(enabled);
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::configureCancelableReservations(bool enabled)
{
    if (m_arena.initialized())
    {
        return LockFreeQueueInvalidState;
    }
    m_cancelableReservations = enabled;
    return LockFreeQueueSuccess;
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::setGrowPolicy(const LockFreeQueueGrowPolicy& policy)
{
    return m_arena.setGrowPolicy(policy);
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::setShrinkPolicy(const LockFreeQueueShrinkPolicy& policy)
{
    return m_arena.setShrinkPolicy(policy);
}

template <class T>
bool LockFreeQueue<T>::push(const T& value)
{
    return tryPush(value, true, true) == LockFreeQueueSuccess;
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::tryPush(const T& value, bool retryContention, bool retryCapacity)
{
    return pushRetry(value, retryContention, retryCapacity, nullptr);
}

template <class T>
void LockFreeQueue<T>::publicationFence()
{
#if defined(_MSC_VER) && !defined(__clang__) && _MSC_VER == 1800 && (defined(_M_X64) || defined(_M_IX86))
    // v120 x86/x64 的槽位 CAS 使用带完整硬件及编译器屏障的 Interlocked。
    // 发布之后未执行任何需要再次排序的队列写入，不再重复发出 MFENCE。
    _ReadWriteBarrier();
#else
    std::atomic_thread_fence(std::memory_order_seq_cst);
#endif
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::tryPushAndFence(const T& value, bool retryContention, bool retryCapacity)
{
    const LockFreeQueueResult result = pushRetry(value, retryContention, retryCapacity, nullptr);
    if (result == LockFreeQueueSuccess)
    {
        publicationFence();
    }
    return result;
}

template <class T>
#ifdef _MSC_VER
__forceinline
#else
inline
#endif
LockFreeQueueResult LockFreeQueue<T>::tryAcquireProducer(LockFreeQueueProducer<T>& producer,
    bool retryContention, bool retryCapacity)
{
    if (producer.attached())
    {
        return LockFreeQueueInvalidState;
    }
    LockFreeQueueResult result = LockFreeQueueSuccess;
    Record* record = m_arena.enter(retryContention, &result);
    if (record == nullptr)
    {
        if (result != LockFreeQueueCapacityLimit || !retryCapacity)
        {
            return result;
        }
        return retryAcquireProducer(producer, retryContention);
    }
    producer.m_owner = this;
    producer.m_record = record;
    return LockFreeQueueSuccess;
}

template <class T>
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
LockFreeQueueResult LockFreeQueue<T>::retryAcquireProducer(LockFreeQueueProducer<T>& producer, bool retryContention)
{
    uint32_t capacityRetries = 0;
    for (;;)
    {
        bool yielded = false;
        if (!LockFreeQueueProgress::waitCapacity(capacityRetries, m_capacityRetriesBeforeSleep,
            m_capacitySleepMilliseconds, &yielded))
        {
            return LockFreeQueueResourceUnavailable;
        }
        LockFreeQueueResult result = LockFreeQueueSuccess;
        Record* record = m_arena.enter(retryContention, &result, yielded);
        if (record != nullptr)
        {
            producer.m_owner = this;
            producer.m_record = record;
            return LockFreeQueueSuccess;
        }
        if (result != LockFreeQueueCapacityLimit)
        {
            return result;
        }
    }
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::tryPushEntry(LockFreeQueueEntry<T>& entry, bool retryContention, bool retryCapacity)
{
    return pushRetry(entry, retryContention, retryCapacity, nullptr);
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::tryPushEntryAndFence(LockFreeQueueEntry<T>& entry, bool retryContention, bool retryCapacity)
{
    const LockFreeQueueResult result = pushRetry(entry, retryContention, retryCapacity, nullptr);
    if (result == LockFreeQueueSuccess)
    {
        publicationFence();
    }
    return result;
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::pushImpl(LockFreeQueueEntry<T>& entry, bool wait, Record* retained, bool yielded)
{
    // 临时登记由 enter 检查初始化，保留登记跳过 enter，在解引用前单独检查。
    if (retained != nullptr && !m_arena.initialized())
    {
        return LockFreeQueueNotInitialized;
    }
    LockFreeQueueResult result = LockFreeQueueSuccess;
    Record* record = retained == nullptr ? m_arena.enter(wait, &result, yielded) : retained;
    LockFreeQueueArenaLease<T> lease(m_arena, record, retained == nullptr);
    if (record == nullptr)
    {
        return result;
    }
    record->m_progress.begin(wait);
    record->m_progress.advance(1, yielded);
    Node* credit = m_arena.acquireNode(*record, result);
    if (credit == nullptr)
    {
        return result;
    }
    // 固定 EntryOnly 的归还块在初始化时已确定，所有消费入口都可直接取得。
    if (m_arena.fixedEntryBlock() == nullptr)
    {
        // EntryOnly 用块地址本身表示额度，只有混合模式需要另存值节点地址。
        if (!m_arena.entryOnly())
        {
            entry.m_cookie = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(credit));
        }
        entry.m_owner = m_arena.creditOwner(credit);
    }
    Node* address = reinterpret_cast<Node*>(reinterpret_cast<uintptr_t>(&entry) | uintptr_t(2));
    result = publishNode(address, credit, *record);
    if (result != LockFreeQueueSuccess)
    {
        entry.m_cookie = 0;
        entry.m_owner = nullptr;
    }
    // 成功后消费者可能已经归还外部对象，不再读取或写入 entry。
    return result;
}

template <class T>
template <class Payload>
#ifdef _MSC_VER
__forceinline
#else
inline
#endif
LockFreeQueueResult LockFreeQueue<T>::pushRetry(Payload& value, bool retryContention, bool retryCapacity, Record* retained)
{
    LockFreeQueueResult result = pushImpl(value, retryContention, retained);
    if (result != LockFreeQueueSuccess && (retryContention || retryCapacity))
    {
        result = retryPushFailure(value, retryContention, retryCapacity, retained, result);
    }
    if (result == LockFreeQueueSuccess)
    {
        // 临时登记已归还，登记槽可保留段保护提示。此处只更新调度统计，不再访问已交付的载荷。
        m_channel.balanceProducers();
    }
    return result;
}

template <class T>
template <class Payload>
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
LockFreeQueueResult LockFreeQueue<T>::retryPushFailure(Payload& value, bool retryContention, bool retryCapacity,
    Record* retained, LockFreeQueueResult result)
{
    uint32_t capacityRetries = 0;
    LockFreeQueueProgress progress;
    for (;;)
    {
        bool yielded = false;
        if (result == LockFreeQueueBusy && retryContention)
        {
            progress.retry();
        }
        else
        {
            if (!retryCapacity || (result != LockFreeQueueCapacityLimit && result != LockFreeQueueGrowthDeclined))
            {
                return result;
            }
            // 领取失败时私有缓存已耗尽，发布因资源失败时已归还缓存。
            // 满池休眠期间若已有消费归还，恢复有限次快速尝试，避免落后者醒来仅试一次又睡眠。
            const bool sleeping = m_capacityRetriesBeforeSleep != 0 && capacityRetries == m_capacityRetriesBeforeSleep;
            const size_t before = sleeping ? m_arena.consumed() : 0;
            if (!LockFreeQueueProgress::waitCapacity(capacityRetries, m_capacityRetriesBeforeSleep,
                m_capacitySleepMilliseconds, &yielded))
            {
                return LockFreeQueueResourceUnavailable;
            }
            if (sleeping && m_arena.consumed() != before)
            {
                capacityRetries = 0;
            }
        }
        result = pushImpl(value, retryContention, retained, yielded);
    }
}

template <class T>
void LockFreeQueue<T>::releaseProducer(Record& record)
{
    m_arena.releaseCache(record);
    m_arena.leave(record, true);
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::pushImpl(const T& value, bool wait, Record* retained, bool yielded)
{
    if (!m_arena.initialized())
    {
        return LockFreeQueueNotInitialized;
    }
    if (m_arena.entryOnly())
    {
        return LockFreeQueueInvalidConfiguration;
    }
    LockFreeQueueResult result = LockFreeQueueSuccess;
    Record* record = retained == nullptr ? m_arena.enter(wait, &result, yielded) : retained;
    LockFreeQueueArenaLease<T> lease(m_arena, record, retained == nullptr);
    if (record == nullptr)
    {
        return result;
    }
    record->m_progress.begin(wait);
    record->m_progress.advance(1, yielded);
    Node* node = nullptr;
    for (;;)
    {
        node = m_arena.acquireNode(*record, result);
        if (node != nullptr)
        {
            break;
        }
        if (!wait || !record->m_progress.interrupted())
        {
            return result;
        }
        record->m_progress.resume();
        record->m_progress.retry();
    }
    try
    {
        node->construct(value);
    }
    catch (...)
    {
        m_arena.releaseNode(node, record);
        m_arena.releaseCache(*record);
        return LockFreeQueueConstructionFailure;
    }
    return publishNode(node, node, *record);
}

template <class T>
LockFreeQueueResult LockFreeQueue<T>::publishNode(Node* address, Node* credit, Record& record)
{
    if (m_distributedCounters)
    {
        record.m_published.store(record.m_published.load(std::memory_order_relaxed) + 1, std::memory_order_release);
    }
    else
    {
        m_prepared.fetch_add(1, std::memory_order_relaxed);
    }
    SegmentPool pool(m_arena, &record);
    while (!m_channel.publish(address, record, pool))
    {
        if (record.m_progress.interrupted() && record.m_progress.waiting())
        {
            record.m_progress.resume();
            record.m_progress.retry();
            continue;
        }
        if (m_distributedCounters)
        {
            record.m_published.store(record.m_published.load(std::memory_order_relaxed) - 1, std::memory_order_release);
        }
        else
        {
            m_prepared.fetch_sub(1, std::memory_order_relaxed);
        }
        m_arena.releaseNode(credit, &record);
        // 竞争失败只退还当前载荷；保留已领取缓存，避免 tryPush 重试反复清空批次。
        if (!record.m_progress.interrupted())
        {
            m_arena.releaseCache(record);
        }
        return record.m_progress.interrupted() ? LockFreeQueueBusy : pool.result();
    }
    return LockFreeQueueSuccess;
}

template <class T>
void LockFreeQueue<T>::assign(T& output, T& source, std::true_type moveTag)
{
    (void)moveTag;
    output = std::move(source);
}

template <class T>
void LockFreeQueue<T>::assign(T& output, T& source, std::false_type copyTag)
{
    (void)copyTag;
    output = static_cast<const T&>(source);
}

template <class T>
void LockFreeQueue<T>::assignEntry(T& output, const T& source)
{
    T copy(source);
    assign(output, copy, typename std::is_nothrow_move_assignable<T>::type());
}

template <class T>
typename LockFreeQueue<T>::Node* LockFreeQueue<T>::copyFront(Node* address, Block* fixed, Block*& externalOwner)
{
    if (fixed != nullptr)
    {
        // 固定外部专用池只有一个块，领取时以块地址表示额度，无需访问借用对象。
        externalOwner = fixed;
        return reinterpret_cast<Node*>(fixed);
    }
    const uintptr_t encoded = reinterpret_cast<uintptr_t>(address);
    if ((encoded & uintptr_t(2)) != 0)
    {
        LockFreeQueueEntry<T>* entry = reinterpret_cast<LockFreeQueueEntry<T>*>(encoded & ~uintptr_t(2));
        externalOwner = static_cast<Block*>(entry->m_owner);
        return m_arena.entryOnly() ? reinterpret_cast<Node*>(externalOwner) :
            reinterpret_cast<Node*>(static_cast<uintptr_t>(entry->m_cookie));
    }
    externalOwner = nullptr;
    return address;
}

template <class T>
typename LockFreeQueue<T>::Node* LockFreeQueue<T>::copyFront(Node* address, T* output, Block*& externalOwner)
{
    Node* credit = copyFront(address, m_arena.fixedEntryBlock(), externalOwner);
    if (output != nullptr)
    {
        if (externalOwner != nullptr)
        {
            const uintptr_t encoded = reinterpret_cast<uintptr_t>(address);
            assignEntry(*output, reinterpret_cast<LockFreeQueueEntry<T>*>(encoded & ~uintptr_t(2))->m_value);
        }
        else
        {
            assign(*output, *address->data(), typename std::is_nothrow_move_assignable<T>::type());
        }
    }
    return credit;
}

template <class T>
#ifdef _MSC_VER
__forceinline
#else
inline
#endif
void LockFreeQueue<T>::relaxEmpty()
{
    if (m_emptyHintBudget != 0 && --m_emptyHintBudget == 0 && m_arena.amplePublisherCapacity())
    {
        // Drain loops usually stop on their first empty result. Only repeated
        // polling after a ready item and enough spare publisher capacity reach
        // this bounded hint. Small pools skip the hint loop.
        for (size_t pause = 0; pause < 8; ++pause)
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

template <class T>
#ifdef _MSC_VER
__forceinline
#else
inline
#endif
bool LockFreeQueue<T>::pop(T* output)
{
    return popImpl(output);
}

template <class T>
template <class Output>
#ifdef _MSC_VER
__forceinline
#else
inline
#endif
bool LockFreeQueue<T>::popImpl(Output output)
{
    SegmentPool pool(m_arena, nullptr);
    Node* node = m_channel.front(pool);
    if (node == nullptr)
    {
        relaxEmpty();
        // Producers may have released their last hazards after the final item
        // was consumed. Empty polling must also make bounded reclamation progress.
        // Retry reclamation at least once per 64 retired-empty observations.
        // Repeatedly scanning an active publisher cannot clear its hazard.
        if (m_arena.hasRetiredSegments() && (m_emptyReclamation++ & 63) == 0)
        {
            m_arena.collectSegments(2);
        }
        return false;
    }
    m_emptyHintBudget = 4;
    return consumeNode(node, output);
}

template <class T>
bool LockFreeQueue<T>::popReady(T* output)
{
    SegmentPool pool(m_arena, nullptr);
    Node* node = m_channel.front(pool);
    return node != nullptr && consumeNode(node, output);
}

template <class T>
bool LockFreeQueue<T>::popReadyBatch(T* output, size_t maximum, size_t& consumed)
{
    consumed = 0;
    if (maximum == 0)
    {
        return false;
    }
    SegmentPool pool(m_arena, nullptr);
    Node* node = m_channel.front(pool);
    return node != nullptr && consumeBatch(node, output, (std::min)(maximum, size_t(16)), consumed);
}

template <class T>
#ifdef _MSC_VER
__forceinline
#else
inline
#endif
bool LockFreeQueue<T>::popReadyPrefix(T* output, size_t maximum, size_t& consumed)
{
    consumed = 0;
    if (maximum == 0)
    {
        return false;
    }
    SegmentPool pool(m_arena, nullptr);
    Node* node = m_channel.front(pool);
    if (node == nullptr)
    {
        relaxEmpty();
        return false;
    }
    m_emptyHintBudget = 4;
    if (preferSingle(maximum))
    {
        // T 的赋值或维护回调可能改写调用方的 consumed，提交数必须保存在私有变量中。
        size_t committed = 0;
        try
        {
            consumeNode(node, output, &committed);
        }
        catch (...)
        {
            consumed = committed;
            throw;
        }
        consumed = committed;
        return true;
    }
    const bool result = consumeBatch(node, output, (std::min)(maximum, size_t(64)), consumed);
    notePrefix(consumed, maximum);
    return result;
}

template <class T>
inline bool LockFreeQueue<T>::preferSingle(size_t maximum)
{
    if (m_prefixSingleBudget != 0)
    {
        --m_prefixSingleBudget;
        return true;
    }
    return maximum == 1;
}

template <class T>
inline void LockFreeQueue<T>::notePrefix(size_t taken, size_t maximum)
{
    if (taken < 4 && taken < maximum)
    {
        m_prefixSingleBudget = 7;
    }
}

template <class T>
#ifdef _MSC_VER
__forceinline
#else
inline
#endif
bool LockFreeQueue<T>::popReadyEntryPrefix(LockFreeQueueEntry<T>** output, size_t maximum, size_t& consumed)
{
    consumed = 0;
    if (maximum == 0 || !m_arena.entryOnly())
    {
        return false;
    }
    SegmentPool pool(m_arena, nullptr);
    Node* node = m_channel.front(pool);
    if (node == nullptr)
    {
        return false;
    }
    if (preferSingle(maximum))
    {
        Block* owner = m_arena.fixedEntryBlock();
        if (owner == nullptr || output != nullptr)
        {
            LockFreeQueueEntry<T>* entry = static_cast<LockFreeQueueEntry<T>*>(prefetchPayload(node));
            if (owner == nullptr)
            {
                owner = static_cast<Block*>(entry->m_owner);
            }
            if (output != nullptr)
            {
                output[0] = entry;
            }
        }
        m_channel.consume();
        releaseBatch(*owner, 1);
        consumed = 1;
        return true;
    }
    const bool result = consumeEntryPrefix(node, output, (std::min)(maximum, size_t(64)), consumed);
    notePrefix(consumed, maximum);
    return result;
}

template <class T>
bool LockFreeQueue<T>::probeReadyEntryPrefix(LockFreeQueueEntry<T>** output, size_t maximum, size_t& consumed)
{
    return probeReadyEntrySpan(output, (std::min)(maximum, size_t(64)), consumed);
}

template <class T>
bool LockFreeQueue<T>::probeReadyEntrySpan(LockFreeQueueEntry<T>** output, size_t maximum, size_t& consumed)
{
    consumed = 0;
    if (maximum == 0 || !m_arena.entryOnly())
    {
        return false;
    }
    SegmentPool pool(m_arena, nullptr);
    Node* node = m_channel.front(pool);
    if (node == nullptr)
    {
        return false;
    }
    return consumeEntryPrefix(node, output, (std::min)(maximum, size_t(256)), consumed);
}

template <class T>
inline void* LockFreeQueue<T>::prefetchPayload(Node* node)
{
    void* address = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(node) & ~uintptr_t(2));
#if defined(_MSC_VER) && (defined(_M_X64) || (defined(_M_IX86) && _M_IX86_FP >= 1))
    _mm_prefetch(static_cast<const char*>(address), _MM_HINT_T0);
#elif defined(__GNUC__) || defined(__clang__)
    __builtin_prefetch(address, 0, 3);
#endif
    return address;
}

template <class T>
bool LockFreeQueue<T>::consumeEntryPrefix(Node* node, LockFreeQueueEntry<T>** output, size_t maximum, size_t& consumed)
{
    Block* fixed = m_arena.fixedEntryBlock();
    // 交还地址时提前为调用方预取，固定池纯丢弃无需触碰外部载荷。
    if (fixed == nullptr || output != nullptr)
    {
        prefetchPayload(node);
    }
    // 维护回调也可能修改调用者捕获的输出变量，交接完成后统一回填实际数量。
    size_t taken = 0;
    if (fixed != nullptr)
    {
        // 固定外部额度不需要读取每条 Entry 的 owner；直接输出已去标记的稳定地址。
        // 在全部地址写出后才提交消费和归还额度，保持原有所有权交接点。
        taken = m_channel.readyPrefix(node, output, maximum, uintptr_t(2));
        m_channel.consume(taken);
        releaseBatch(*fixed, taken);
    }
    else
    {
        consumeVariableEntryPrefix(node, output, maximum, taken);
    }
    consumed = taken;
    return taken != 0;
}

template <class T>
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
void LockFreeQueue<T>::consumeVariableEntryPrefix(Node* node, LockFreeQueueEntry<T>** output, size_t maximum, size_t& consumed)
{
    // 每个已解码的 Entry 地址就地换成待归还的额度，无需第二张临时表。
    Node* slots[64];
    consumed = m_channel.readyPrefix(node, slots, (std::min)(maximum, size_t(64)));
    for (size_t i = 0; i < consumed; ++i)
    {
        LockFreeQueueEntry<T>* entry = reinterpret_cast<LockFreeQueueEntry<T>*>(reinterpret_cast<uintptr_t>(slots[i]) & ~uintptr_t(2));
        slots[i] = reinterpret_cast<Node*>(entry->m_owner);
        if (output != nullptr)
        {
            output[i] = entry;
        }
    }
    m_channel.consume(consumed);
    releaseBatch(slots, nullptr, consumed);
}

template <class T>
inline bool LockFreeQueue<T>::possiblyReady() const
{
    return m_channel.possiblyReady();
}

template <class T>
bool LockFreeQueue<T>::consumeBatch(Node* node, T* output, size_t maximum, size_t& consumed)
{
    if (output == nullptr && m_arena.entryOnly())
    {
        // 固定外部池丢弃时只归还额度，不预取值，也不改变值接口的前缀策略。
        return consumeEntryPrefix(node, nullptr, maximum, consumed);
    }
    // readyPrefix 与 copyFront 写满实际使用的前缀，异常路径只归还成功复制的节点。
    Node* nodes[64];
    Block* externalOwners[64];
    // T 的赋值、析构可能改写调用方的输出计数。用私有游标记录成功前缀，最后再回填。
    size_t copied = 0;
    try
    {
        const size_t available = m_channel.readyPrefix(node, nodes, maximum);
        // 只消费本次观察到的同段前缀；后续发布留给下次调用，不追赶正在前进的尾部。
        // 固定池批量丢弃平凡值时只按地址归还。借用项仍要读取元数据，不能跳过解码。
        const bool skipValues = std::is_trivially_destructible<T>::value && output == nullptr &&
            available > 1 && m_arena.fixedCapacity();
        for (size_t i = 0; i < available; ++i)
        {
            if (!skipValues || (reinterpret_cast<uintptr_t>(nodes[i]) & uintptr_t(2)) != 0)
            {
                prefetchPayload(nodes[i]);
            }
        }
        for (; copied < available; ++copied)
        {
            nodes[copied] = copyFront(nodes[copied], output != nullptr ? output + copied : nullptr,
                externalOwners[copied]);
        }
    }
    catch (...)
    {
        m_channel.consume(copied);
        releaseBatch(nodes, externalOwners, copied);
        consumed = copied;
        throw;
    }
    m_channel.consume(copied);
    releaseBatch(nodes, externalOwners, copied);
    consumed = copied;
    return copied != 0;
}

template <class T>
void LockFreeQueue<T>::releaseBatch(Node* const* nodes, Block* const* externalOwners, size_t count)
{
    if (count != 0)
    {
        m_arena.releaseNodes(nodes, count, externalOwners);
        accountMaintenance(count);
    }
}

template <class T>
void LockFreeQueue<T>::accountMaintenance(size_t count)
{
    if (m_arena.automaticMaintenanceNeeded())
    {
        const size_t remaining = m_maintenanceInterval - m_maintenance;
        if (count < remaining)
        {
            m_maintenance += count;
            return;
        }
        // 先减再计算余数，Win32 上 interval 取 UINT32_MAX 时也不会溢出。
        const size_t excess = count - remaining;
        m_maintenance = excess < m_maintenanceInterval ? excess : excess % m_maintenanceInterval;
        maintain(m_maintenanceBudget);
    }
}

template <class T>
void LockFreeQueue<T>::releaseBatch(Block& owner, size_t count)
{
    if (count != 0)
    {
        m_arena.releaseEntryCredits(owner, count);
        accountMaintenance(count);
    }
}

template <class T>
template <class Output>
bool LockFreeQueue<T>::consumeNode(Node* node, Output output, size_t* consumed)
{
    Block* externalOwner = nullptr;
    Node* credit = copyFront(node, output, externalOwner);
    m_channel.consume();
    if (consumed != nullptr)
    {
        *consumed = 1;
    }
    m_arena.releaseNode(credit, nullptr, externalOwner);
    accountMaintenance(1);
    return true;
}

template <class T>
void LockFreeQueue<T>::clear()
{
    Block* const fixed = m_arena.fixedEntryBlock();
    while (popImpl(fixed))
    {

    }
}

template <class T>
#ifdef _MSC_VER
__forceinline
#else
inline
#endif
bool LockFreeQueue<T>::empty() const
{
    return size() == 0;
}

template <class T>
#ifdef _MSC_VER
__forceinline
#else
inline
#endif
uint64_t LockFreeQueue<T>::size() const
{
    const size_t consumed = m_arena.consumed();
    return static_cast<size_t>((m_distributedCounters ? m_arena.published() : m_prepared.load(std::memory_order_relaxed)) - consumed);
}

template <class T>
LockFreeQueueMaintenanceResult LockFreeQueue<T>::maintain(size_t workBudget)
{
    if (workBudget != 0 && m_arena.initialized() && m_arena.shrinkEnabled())
    {
        typename Arena::Segment* head = m_channel.consumerSegment();
        if (head->m_owner != m_arena.initialBlock())
        {
            SegmentPool pool(m_arena, nullptr);
            m_channel.seal(pool);
        }
    }
    return m_arena.maintain(workBudget);
}

template <class T>
LockFreeQueuePoolStatistics LockFreeQueue<T>::poolStatistics() const
{
    LockFreeQueuePoolStatistics result = m_arena.statistics();
    result.retainedBytes += sizeof(LockFreeQueue) - sizeof(Arena);
    return result;
}

template <class T>
bool LockFreeQueue<T>::atomicsLockFree() const
{
    return m_arena.atomicsLockFree() && m_prepared.is_lock_free() && m_channel.shareLockFree();
}

#endif