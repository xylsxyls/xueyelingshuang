#include "SemaphoreEventPool.h"
#include "SemaphoreWake.h"
#include "SemaphoreDeadline.h"
#include <algorithm>
#include <limits>
#include <new>

// 最高位表示等待另一方交还登记或待重新入栈，调用方不等待其清零。
static const uint32_t kSemaphoreRetiredPending = uint32_t(1) << 31;
static const uint32_t kSemaphoreRetiredReferences = kSemaphoreRetiredPending - 1;

SemaphorePoolConfig::SemaphorePoolConfig() :
initialCapacity(16),
freeThreshold(0),
maxCapacity(-1),
m_maintenanceBudget(64)
{

}

bool SemaphorePoolConfig::valid() const
{
    const size_t addressLimit = ((std::numeric_limits<size_t>::max)() - sizeof(SemaphoreEventPool)) / sizeof(SemaphoreEventRecord);
    return m_maintenanceBudget > 0 && m_maintenanceBudget <= 64 && maxCapacity >= -1 && initialCapacity <= addressLimit &&
        (maxCapacity == -1 || static_cast<uint64_t>(maxCapacity) >= initialCapacity);
}

SemaphoreEventRecord::SemaphoreEventRecord() :
m_next(0),
m_state(3),
m_retiredReferences(0),
m_freeNext(nullptr),
m_retiredNext(nullptr),
m_idleSince(0)
{

}

uintptr_t SemaphoreEventRecord::markRemoved()
{
    const uintptr_t next = m_next.load();
    if ((next & 1) != 0)
    {
        return next & ~uintptr_t(1);
    }
    if (next == 0)
    {
        // 活跃代次的空尾不会再增长；其他帮手至多也把0改为1，不会丢失后继更新。
        // 后续摘链CAS及读者静止检查不变；非空后继仍须原子读改写以协调帮手摘链。
        m_next.store(uintptr_t(1), std::memory_order_release);
        return 0;
    }
    return m_next.fetch_or(uintptr_t(1)) & ~uintptr_t(1);
}

SemaphoreEventPool::SemaphoreEventPool(const SemaphorePoolConfig& config) :
m_config(config),
m_head(0),
m_recent(0),
m_lastGrowStatus(SEMAPHORE_OK),
m_retired(nullptr),
m_readers(0),
m_allocated(0),
m_capacity(0),
m_freeCount(0),
m_retiredCount(0),
m_unreservedCapacity(0),
m_exiting(0),
m_grows(0),
m_lastGrow(0)
{
    // C++11 的原子数组默认构造后尚需初始化，普通原子操作只能在初始化之后使用。
    for (size_t index = 0; index < 2; ++index)
    {
        std::atomic_init(&m_free[index], static_cast<SemaphoreEventRecord*>(nullptr));
    }
    if (!config.valid())
    {
        m_initialization = SemaphoreResult(SEMAPHORE_INVALID);
        return;
    }
    SemaphoreEventRecord probe;
    if (!m_head.is_lock_free() || !m_free[0].is_lock_free() || !m_readers.is_lock_free() || !m_capacity.is_lock_free() ||
        !probe.m_state.is_lock_free())
    {
        m_initialization = SemaphoreResult(SEMAPHORE_UNSUPPORTED);
        return;
    }
    const SemaphoreResult result = allocate(config.initialCapacity, true);
    if (result.status != SEMAPHORE_OK)
    {
        m_initialization = result;
    }
}

SemaphoreResult SemaphoreEventPool::initializationResult() const
{
    return m_initialization;
}

SemaphoreEventPool::~SemaphoreEventPool()
{
    if (m_initialization.status != SEMAPHORE_OK)
    {
        return;
    }
    // 外部静止且没有未结束等待；已结束记录都已从登记链摘除。
    sweep();
    // 已无读者或借用者，退役链与空闲链互斥。直接销毁，避免把退役记录重新发布再逐个删除。
    SemaphoreEventRecord* retired = m_retired.load(std::memory_order_relaxed);
    while (retired != nullptr)
    {
        SemaphoreEventRecord* next = retired->m_retiredNext;
        delete retired;
        retired = next;
    }
    for (size_t index = 0; index < 2; ++index)
    {
        SemaphoreEventRecord* node = m_free[index].load(std::memory_order_relaxed);
        while (node != nullptr)
        {
            SemaphoreEventRecord* next = node->m_freeNext;
            delete node;
            node = next;
        }
    }
}

bool SemaphoreEventPool::enter()
{
    uint64_t readers = m_readers.load();
    do
    {
        if (readers == UINT64_MAX)
        {
            return false;
        }
    } while (!m_readers.compare_exchange_weak(readers, readers + 1));
    return true;
}

void SemaphoreEventPool::leave()
{
    m_readers.fetch_sub(1);
}

SemaphoreEventRecord* SemaphoreEventPool::takeFree(bool maintenance)
{
    const bool rotating = static_cast<bool>(m_config.shrink);
    uint32_t recent = rotating ? m_recent.load() : 0;
    uint32_t index = maintenance ? 1 - recent : recent;
    for (uint32_t pass = 0; pass < (rotating ? 2U : 1U); ++pass)
    {
        SemaphoreEventRecord* node = m_free[index].load();
        while (node != nullptr)
        {
            SemaphoreEventRecord* next = node->m_freeNext;
            if (m_free[index].compare_exchange_weak(node, next))
            {
                m_freeCount.fetch_sub(1);
                return node;
            }
        }
        if (maintenance && pass == 0)
        {
            // 仅切换后续归还的目标。竞争者已经轮换时仍可按原快照检查另一批。
            m_recent.compare_exchange_strong(recent, index);
        }
        index = 1 - index;
    }
    return nullptr;
}

void SemaphoreEventPool::putFree(SemaphoreEventRecord* first, SemaphoreEventRecord* last)
{
    const uint32_t index = m_config.shrink ? m_recent.load() : 0;
    SemaphoreEventRecord* head = m_free[index].load();
    do
    {
        last->m_freeNext = head;
    } while (!m_free[index].compare_exchange_weak(head, first));
}

bool SemaphoreEventPool::releaseRegistration(SemaphoreEventRecord* record, bool detached)
{
    if (detached)
    {
        m_retiredCount.fetch_add(1);
    }
    // 安全复用时栈引用已经归零。双方都结束前不占回收预算，避免暂停者反复挡在栈顶。
    if (record->m_retiredReferences.exchange(kSemaphoreRetiredPending) == 0)
    {
        return false;
    }
    // 摘链方先交还、等待方最后到达且旧读者已全部离开时，记录从未进入退役栈。
    // 必须在确认摘链交还之后再读读者数，新读者已经无法通过原登记链取得它。
    if (!detached && m_readers.load() == 0)
    {
        record->m_retiredReferences.store(0, std::memory_order_relaxed);
        m_retiredCount.fetch_sub(1);
        returnIdle(record);
    }
    else
    {
        publishRetired(record);
    }
    return true;
}

void SemaphoreEventPool::returnIdle(SemaphoreEventRecord* record)
{
    record->m_idleSince = m_config.shrink ? SemaphoreDeadline::nanoseconds() : 0;
    m_freeCount.fetch_add(1);
    putFree(record, record);
}

void SemaphoreEventPool::recycleHead(SemaphoreEventRecord* record)
{
    record->m_state.store(3, std::memory_order_release);
    if (m_readers.load() == 0)
    {
        returnIdle(record);
    }
    else
    {
        retire(record);
    }
}

void SemaphoreEventPool::retire(SemaphoreEventRecord* record)
{
    m_retiredCount.fetch_add(1);
    // 新退役记录尚未发布，上一轮栈借用在安全复用前已归零；直接初始化栈引用。
    record->m_retiredReferences.store(1, std::memory_order_relaxed);
    SemaphoreEventRecord* head = m_retired.load();
    do
    {
        record->m_retiredNext = head;
    } while (!m_retired.compare_exchange_weak(head, record));
}

void SemaphoreEventPool::queueRetired(SemaphoreEventRecord* record)
{
    if (record->m_retiredReferences.fetch_add(kSemaphoreRetiredPending) == 0)
    {
        publishRetired(record);
    }
}

void SemaphoreEventPool::publishRetired(SemaphoreEventRecord* record)
{
    SemaphoreEventRecord* head = m_retired.load();
    for (;;)
    {
        // 引用为零才可改next。发布自身的一份引用后，旧的头快照也能安全借用它。
        record->m_retiredNext = head;
        record->m_retiredReferences.store(1, std::memory_order_release);
        if (m_retired.compare_exchange_strong(head, record))
        {
            return;
        }
        // 发布失败先恢复入栈责任并撤销自身引用；仍有借用者时由最后离开者接手。
        if (record->m_retiredReferences.fetch_add(kSemaphoreRetiredPending - 1) != 1)
        {
            return;
        }
    }
}

SemaphoreEventRecord* SemaphoreEventPool::takeRetired(size_t& budget)
{
    SemaphoreEventRecord* head = m_retired.load();
    while (head != nullptr && budget != 0)
    {
        --budget;
        uint32_t references = head->m_retiredReferences.load();
        if ((references & kSemaphoreRetiredReferences) == kSemaphoreRetiredReferences)
        {
            return nullptr;
        }
        if ((references & kSemaphoreRetiredReferences) == 0 ||
            !head->m_retiredReferences.compare_exchange_strong(references, references + 1))
        {
            head = m_retired.load();
            continue;
        }
        SemaphoreEventRecord* borrowed = head;
        SemaphoreEventRecord* next = borrowed->m_retiredNext;
        if (m_retired.compare_exchange_strong(head, next))
        {
            // 同时撤销栈引用和本次借用；剩余旧借用者仍由全池读者保护覆盖。
            borrowed->m_retiredReferences.fetch_sub(2);
            return borrowed;
        }
        if (borrowed->m_retiredReferences.fetch_sub(1) == kSemaphoreRetiredPending + 1)
        {
            publishRetired(borrowed);
        }
    }
    return nullptr;
}

void SemaphoreEventPool::sweep(uintptr_t target)
{
    for (;;)
    {
        std::atomic<uintptr_t>* previous = &m_head;
        uintptr_t current = previous->load();
        bool restart = false;
        while (current != 0)
        {
            SemaphoreEventRecord* node = reinterpret_cast<SemaphoreEventRecord*>(current);
            const uintptr_t next = node->m_next.load();
            if ((next & 1) != 0)
            {
                if (!previous->compare_exchange_strong(current, next & ~uintptr_t(1)))
                {
                    restart = true;
                    break;
                }
                releaseRegistration(node, true);
                if (current == target)
                {
                    return;
                }
                current = next & ~uintptr_t(1);
            }
            else
            {
                previous = &node->m_next;
                current = next;
            }
        }
        // 借位时只帮助一轮。发生竞争由正在退出的等待者继续摘链，不能让新登记者无界重扫。
        if (!restart || target == 0)
        {
            return;
        }
    }
}

size_t SemaphoreEventPool::reclaim(size_t& budget, SemaphoreReclaimMode mode)
{
    const bool entered = mode == SemaphoreReclaimMode::Protected;
    if (budget == 0 || m_retired.load() == nullptr)
    {
        if (entered)
        {
            leave();
        }
        return 0;
    }
    // 仍有其他读者时，反复摘取又压回不能让记录更早复用。需要借位且空闲不足时仍尝试回收。
    if ((mode == SemaphoreReclaimMode::Optional || mode == SemaphoreReclaimMode::Admission) && m_readers.load() != 0)
    {
        if (mode == SemaphoreReclaimMode::Optional)
        {
            return 0;
        }
        const size_t available = m_freeCount.load();
        if (available != 0 && (m_config.freeThreshold == 0 || available - 1 > m_config.freeThreshold))
        {
            return 0;
        }
    }
    if (!entered && !enter())
    {
        return 0;
    }
    SemaphoreEventRecord* batch[64];
    // 还有其他读者时只探测一条，避免反复搬运整批。摘取后仍核对静止，允许最后离开的读者推进回收。
    const size_t limit = m_readers.load() == 1 ? 64 : 1;
    size_t count = 0;
    while (count < limit && budget != 0)
    {
        SemaphoreEventRecord* record = takeRetired(budget);
        if (record == nullptr)
        {
            break;
        }
        batch[count++] = record;
    }
    leave();
    if (count == 0)
    {
        return 0;
    }
    // 先摘除，再观察读者为零；新的读者只能从不包含本批记录的入口开始。
    if (m_readers.load() != 0)
    {
        for (size_t index = 0; index < count; ++index)
        {
            queueRetired(batch[index]);
        }
        return 0;
    }
    size_t released = 0;
    SemaphoreEventRecord* firstFree = nullptr;
    SemaphoreEventRecord* lastFree = nullptr;
    uint64_t timestamp = 0;
    bool needTimestamp = static_cast<bool>(m_config.shrink);
    for (size_t index = 0; index < count; ++index)
    {
        SemaphoreEventRecord* record = batch[index];
        const uint32_t state = record->m_state.load(std::memory_order_acquire);
        if (state == 4)
        {
            delete record;
            ++released;
        }
        else
        {
            // 大计数必须清掉正文。默认不缩容的普通记录始终保持零时间戳。
            if (state == 5 || (m_config.shrink && record->m_idleSince == 0))
            {
                // 只删除或保持既有空闲起点的批次无需读钟，其余批次共用一次读数。
                if (needTimestamp)
                {
                    timestamp = SemaphoreDeadline::nanoseconds();
                    needTimestamp = false;
                }
                record->m_idleSince = timestamp;
            }
            record->m_freeNext = firstFree;
            firstFree = record;
            if (lastFree == nullptr)
            {
                lastFree = record;
            }
        }
    }
    m_retiredCount.fetch_sub(count);
    if (released != 0)
    {
        m_capacity.fetch_sub(released);
        m_allocated.fetch_sub(released);
    }
    if (firstFree != nullptr)
    {
        // 安全批次统一入账并发布，其他线程不能读到尚在重连的freeNext。
        m_freeCount.fetch_add(count - released);
        putFree(firstFree, lastFree);
    }
    return released;
}

SemaphoreResult SemaphoreEventPool::allocate(size_t count, bool initial)
{
    if (count == 0)
    {
        // 策略拒绝新增记录时仍可等待旧记录归还，不等同于策略抛出异常。
        return SemaphoreResult(initial ? SEMAPHORE_OK : SEMAPHORE_CAPACITY);
    }
    // 构造时配置已验证且池尚未发布，只有并发增长需要预留共享容量。
    size_t reserved = count;
    if (!initial)
    {
        size_t limit = ((std::numeric_limits<size_t>::max)() - sizeof(*this)) / sizeof(SemaphoreEventRecord);
        if (m_config.maxCapacity != -1)
        {
            limit = static_cast<size_t>((std::min)(uint64_t(limit), static_cast<uint64_t>(m_config.maxCapacity)));
        }
        size_t allocated = m_allocated.load();
        do
        {
            if (allocated >= limit)
            {
                return SemaphoreResult(m_capacity.load() < limit ? SEMAPHORE_RETRY : SEMAPHORE_CAPACITY);
            }
            reserved = (std::min)(count, limit - allocated);
        } while (!m_allocated.compare_exchange_weak(allocated, allocated + reserved));
    }
    SemaphoreEventRecord* first = nullptr;
    SemaphoreEventRecord* last = nullptr;
    for (size_t index = 0; index < reserved; ++index)
    {
        // 单条申请失败时，整批尚未发布，可直接回滚。
        SemaphoreEventRecord* node = new (std::nothrow) SemaphoreEventRecord;
        if (node == nullptr)
        {
            while (first != nullptr)
            {
                SemaphoreEventRecord* next = first->m_freeNext;
                delete first;
                first = next;
            }
            if (!initial)
            {
                m_allocated.fetch_sub(reserved);
            }
            return SemaphoreResult(SEMAPHORE_NO_MEMORY);
        }
        node->m_freeNext = first;
        first = node;
        if (last == nullptr)
        {
            last = node;
        }
    }
    if (m_config.shrink)
    {
        // 整批申请成功后才开始计算空闲时间，避免分配耗时使新记录立即满足缩容条件。
        const uint64_t timestamp = SemaphoreDeadline::nanoseconds();
        for (SemaphoreEventRecord* node = first; node != nullptr; node = node->m_freeNext)
        {
            node->m_idleSince = timestamp;
        }
    }
    if (initial)
    {
        // 整批完成后才建立初值。外层发布池对象时一并发布记录和容量。
        m_free[0].store(first, std::memory_order_relaxed);
        m_freeCount.store(reserved, std::memory_order_relaxed);
        m_allocated.store(reserved, std::memory_order_relaxed);
        m_capacity.store(reserved, std::memory_order_relaxed);
        if (m_config.shrink)
        {
            m_unreservedCapacity.store(reserved, std::memory_order_relaxed);
        }
        return SemaphoreResult();
    }
    m_freeCount.fetch_add(reserved);
    putFree(first, last);
    // 批次接入可用链之后才转为已发布容量，暂停发布者不能提前耗尽可用额度
    // 运行期调用者持有读者保护，新增容量入账前不会物理缩容
    m_capacity.fetch_add(reserved);
    if (m_config.shrink)
    {
        // 只有启用缩容的池才会预留释放额度，策略在池存活期间不变。
        m_unreservedCapacity.fetch_add(reserved);
        const uint64_t timestamp = SemaphoreDeadline::nanoseconds();
        uint64_t previous = m_lastGrow.load();
        while (previous < timestamp && !m_lastGrow.compare_exchange_weak(previous, timestamp))
        {

        }
    }
    uint64_t grows = m_grows.load();
    while (grows != UINT64_MAX && !m_grows.compare_exchange_weak(grows, grows + 1))
    {

    }
    return SemaphoreResult();
}

SemaphoreResult SemaphoreEventPool::requestGrowth(size_t& count, const SemaphoreDeadline* deadline)
{
    // 耗尽和提前增长共用这一检查。已到期不再调用上层，也不将超时记作策略失败。
    if (deadline != nullptr && deadline->remaining() == 0)
    {
        return SemaphoreResult(SEMAPHORE_TIMEOUT);
    }
    if (m_config.grow)
    {
        const SemaphoreGrowContext context = {m_config.initialCapacity, m_grows.load(), m_capacity.load()};
        try
        {
            count = m_config.grow(context);
        }
        catch (...)
        {
            m_lastGrowStatus.store(SEMAPHORE_POLICY);
            return SemaphoreResult(SEMAPHORE_POLICY);
        }
        // 回调无法中断，但返回时预算已用尽就不再开始新的批量申请。
        if (deadline != nullptr && deadline->remaining() == 0)
        {
            return SemaphoreResult(SEMAPHORE_TIMEOUT);
        }
    }
    else
    {
        count = (std::max)(size_t(16), m_capacity.load() / 2);
    }
    return SemaphoreResult();
}

SemaphoreResult SemaphoreEventPool::grow(SemaphoreEventRecord*& record, size_t count)
{
    // 自定义回调和默认计算期间，其他申请者都可能已补足空位。明确拒绝增长时保留原判定。
    if (count != 0)
    {
        const size_t available = m_freeCount.load();
        if (record == nullptr && available != 0)
        {
            record = takeFree();
            if (record != nullptr)
            {
                return SemaphoreResult();
            }
        }
        else if (record != nullptr && available > m_config.freeThreshold)
        {
            return SemaphoreResult();
        }
    }
    const SemaphoreResult result = allocate(count, false);
    m_lastGrowStatus.store(result.status);
    return result;
}

SemaphoreResult SemaphoreEventPool::prepareRecord(
    SemaphoreEventRecord*& record, const SemaphoreDeadline* deadline, size_t* admissionBudget)
{
    if (record == nullptr || (m_config.freeThreshold != 0 && m_freeCount.load() <= m_config.freeThreshold))
    {
        // 登记耗尽且未借到记录时可在回调期间离开。大计数替换仍须保护正文，不能中途退出。
        const bool outside = admissionBudget != nullptr && record == nullptr && m_config.grow;
        if (outside)
        {
            leave();
        }
        size_t count = 0;
        SemaphoreResult result = requestGrowth(count, deadline);
        if (outside)
        {
            if (result.status == SEMAPHORE_TIMEOUT)
            {
                return result;
            }
            if (m_freeCount.load() == 0)
            {
                reclaim(*admissionBudget, SemaphoreReclaimMode::Admission);
            }
            if (!enter())
            {
                return SemaphoreResult(SEMAPHORE_CAPACITY);
            }
            if (deadline != nullptr && deadline->remaining() == 0)
            {
                leave();
                return SemaphoreResult(SEMAPHORE_TIMEOUT);
            }
        }
        if (result.status == SEMAPHORE_OK)
        {
            result = grow(record, count);
        }
        // 提前增长失败不撤销已取得的记录，未取得时允许复查并发归还的空位。
        if (record == nullptr && result.status != SEMAPHORE_TIMEOUT)
        {
            record = takeFree();
        }
        if (record == nullptr)
        {
            if (admissionBudget != nullptr)
            {
                leave();
            }
            return result.status == SEMAPHORE_OK ? SemaphoreResult(SEMAPHORE_RETRY) : result;
        }
    }
    if (m_config.shrink)
    {
        record->m_idleSince = 0;
    }
    record->m_state.store(0, std::memory_order_relaxed);
    return SemaphoreResult();
}

SemaphoreResult SemaphoreEventPool::begin(SemaphoreEventRecord*& record, const SemaphoreDeadline* deadline)
{
    record = nullptr;
    size_t budget = m_config.m_maintenanceBudget;
    reclaim(budget, SemaphoreReclaimMode::Admission);
    // 建池或回收已耗尽预算时不再借走空闲记录，避免并发读者令其滞留在退役链中。
    if (deadline != nullptr && deadline->remaining() == 0)
    {
        return SemaphoreResult(SEMAPHORE_TIMEOUT);
    }
    if (!enter())
    {
        return SemaphoreResult(SEMAPHORE_CAPACITY);
    }
    record = takeFree();
    if (record == nullptr)
    {
        // 仅有尚在退出的等待者时才帮助摘链，不能清除另一位等待者的提示。
        if (m_exiting.load(std::memory_order_acquire) != 0)
        {
            sweep();
        }
        // 本次已试过回收且仍有其他读者时，不把刚压回的退役记录再次取出。
        // 首轮没有候选或当前只剩本读者时，仍可回收刚摘下的记录。
        if (budget != 0 && m_retired.load() != nullptr &&
            (budget == m_config.m_maintenanceBudget || m_readers.load() == 1))
        {
            reclaim(budget, SemaphoreReclaimMode::Protected);
            if (!enter())
            {
                return SemaphoreResult(SEMAPHORE_CAPACITY);
            }
        }
        // 保留自定义策略和提前增长的取位顺序。仅在耗尽时增长的默认策略会自行复查空闲量。
        if ((m_config.grow || m_config.freeThreshold != 0) && m_freeCount.load() != 0)
        {
            record = takeFree();
        }
    }
    const SemaphoreResult prepared = prepareRecord(record, deadline, &budget);
    if (prepared.status != SEMAPHORE_OK)
    {
        return prepared;
    }
    uintptr_t head = m_head.load();
    do
    {
        record->m_next.store(head, std::memory_order_relaxed);
        // 扩容回调和插链重试都占用原预算。超时后不得把候选发布给后来的事件。
        if (deadline != nullptr && deadline->remaining() == 0)
        {
            record->m_state.store(3, std::memory_order_release);
            retire(record);
            record = nullptr;
            reclaim(budget, SemaphoreReclaimMode::Protected);
            return SemaphoreResult(SEMAPHORE_TIMEOUT);
        }
    } while (!m_head.compare_exchange_weak(head, reinterpret_cast<uintptr_t>(record)));
    leave();
    return SemaphoreResult();
}

bool SemaphoreEventPool::confirmDelivery(SemaphoreEventRecord* record)
{
    // 只有本等待者能发布状态3；帮手可以先摘链，但在此之前不能回收记录。
    uint32_t waiting = record->m_state.load();
    if (waiting == 0)
    {
        record->m_state.compare_exchange_strong(waiting, 2);
    }
    // 已提交的状态1只由本等待者结束；读取同样取得发布可见性，不必再做失败的取消CAS。
    return waiting == 1;
}

bool SemaphoreEventPool::finish(SemaphoreEventRecord* record)
{
    const bool notified = confirmDelivery(record);
    // 本等待者仍持有访问权。此时非零引用只可能是对方已摘链并交还了访问权。
    const bool pending = record->m_retiredReferences.load() == 0;
    const uintptr_t target = reinterpret_cast<uintptr_t>(record);
    if (pending)
    {
        const uintptr_t next = record->markRemoved();
        uintptr_t expected = target;
        if (m_head.compare_exchange_strong(expected, next))
        {
            // 标记后后继不再变化，成功摘头者独占回收权，无须再发布帮助提示。
            recycleHead(record);
            return notified;
        }
        // 只有未能直接摘头时，才需要提示缺少空位的登记者协助扫描。
        m_exiting.fetch_add(1, std::memory_order_release);
    }
    record->m_state.store(3, std::memory_order_release);
    const bool detached = releaseRegistration(record, false);
    size_t budget = m_config.m_maintenanceBudget;
    if (detached)
    {
        reclaim(budget, SemaphoreReclaimMode::Optional);
    }
    else if (enter())
    {
        sweep(target);
        reclaim(budget, SemaphoreReclaimMode::Protected);
    }
    if (pending)
    {
        m_exiting.fetch_sub(1, std::memory_order_release);
    }
    return notified;
}

SemaphoreEventRecord* SemaphoreEventPool::oldest(
    uintptr_t head, std::atomic<uintptr_t>** previous, bool probe) const
{
    std::atomic<uintptr_t>* link = nullptr;
    std::atomic<uintptr_t>* selectedLink = nullptr;
    SemaphoreEventRecord* selected = nullptr;
    while (head != 0)
    {
        SemaphoreEventRecord* node = reinterpret_cast<SemaphoreEventRecord*>(head);
        if (node->m_state.load() == 0)
        {
            if (probe)
            {
                return node;
            }
            selected = node;
            selectedLink = link;
        }
        link = &node->m_next;
        head = node->m_next.load() & ~uintptr_t(1);
    }
    if (previous != nullptr)
    {
        *previous = selectedLink;
    }
    return selected;
}

SemaphoreResult SemaphoreEventPool::notify(bool all, SemaphoreWake* wake)
{
    // 无登记者时只读判空，不取得读者引用。非空时必须进入保护后重新取快照。
    if (m_head.load() == 0)
    {
        return SemaphoreResult();
    }
    if (!enter())
    {
        return SemaphoreResult(SEMAPHORE_CAPACITY);
    }
    // 这一head快照固定广播集合；并发新登记者只能链接在它之前。
    uintptr_t current = m_head.load();
    bool delivered = false;
    SemaphoreResult result;
    bool canDetach = true;
    while (current != 0)
    {
        std::atomic<uintptr_t>* previous = nullptr;
        SemaphoreEventRecord* node = all ? reinterpret_cast<SemaphoreEventRecord*>(current) : oldest(current, &previous);
        uint32_t waiting = 0;
        if (node == nullptr || !node->m_state.compare_exchange_strong(waiting, 1))
        {
            if (!all)
            {
                // 旧候选被抢先交付时，新的合格登记者可能已在旧快照之前，须让外层按策略重试。
                const uintptr_t head = m_head.load();
                if ((node != nullptr || head != current) && oldest(head, nullptr, true) != nullptr)
                {
                    result.status = SEMAPHORE_BUSY;
                }
                break;
            }
            current = node->m_next.load() & ~uintptr_t(1);
            canDetach = false;
            continue;
        }
        delivered = true;
        // 单发复用查找时的前驱。广播只沿原快照交付，链头变化时留到本轮交付结束再协助摘链。
        const uintptr_t next = node->markRemoved();
        if (canDetach)
        {
            uintptr_t expected = reinterpret_cast<uintptr_t>(node);
            std::atomic<uintptr_t>& link = previous == nullptr ? m_head : *previous;
            canDetach = link.compare_exchange_strong(expected, next);
            if (canDetach)
            {
                releaseRegistration(node, true);
            }
        }
        if (wake != nullptr)
        {
            // 读者保护持续到系统唤醒返回，等待者退出也不能提前回收或复用这个地址
            const SemaphoreResult woke = wake->notify(&node->m_state);
            if (result.status == SEMAPHORE_OK && woke.status != SEMAPHORE_OK)
            {
                result = woke;
            }
        }
        if (!all)
        {
            break;
        }
        current = next;
    }
    if (all && delivered && !canDetach)
    {
        // 新登记改变链头或其他发布者先行交付时，尝试一次集中摘链，避免每个旧等待者各自重扫。
        // 只处理已标记的记录，不重新交付，不能把并发的新登记加入广播集合。
        sweep();
    }
    leave();
    result.committed = delivered;
    return result;
}

SemaphoreResult SemaphoreEventPool::maintain(size_t& released)
{
    size_t reclaimBudget = m_config.m_maintenanceBudget;
    released = reclaim(reclaimBudget, SemaphoreReclaimMode::Maintenance);
    // 没有回收预算时不再取走刚恢复的空闲记录，避免连续维护却始终无法复用。
    if (!m_config.shrink || reclaimBudget == 0)
    {
        return SemaphoreResult();
    }
    // 策略只接收数值快照，调用期间没有借用节点，慢回调不应阻止已退出记录复用。
    const uint64_t grows = m_grows.load();
    const uint64_t timestamp = SemaphoreDeadline::nanoseconds();
    const uint64_t last = m_lastGrow.load();
    const SemaphoreShrinkContext context = {m_config.initialCapacity, grows, m_capacity.load(), m_freeCount.load(),
        grows == 0 ? 0 : SemaphoreDeadline::elapsedMilliseconds(last, timestamp), grows != 0};
    SemaphoreShrinkDecision decision = {};
    try
    {
        decision = m_config.shrink(context);
    }
    catch (...)
    {
        return SemaphoreResult(SEMAPHORE_POLICY);
    }
    if (decision.idleMilliseconds == 0 || decision.shrinkCount == 0 ||
        m_unreservedCapacity.load() <= m_config.initialCapacity)
    {
        return SemaphoreResult();
    }
    if (!enter())
    {
        return SemaphoreResult(SEMAPHORE_CAPACITY);
    }
    const size_t budget = (std::min)(reclaimBudget, decision.shrinkCount);
    for (size_t index = 0; index < budget; ++index)
    {
        size_t available = m_unreservedCapacity.load();
        if (available <= m_config.initialCapacity)
        {
            break;
        }
        SemaphoreEventRecord* node = takeFree(true);
        if (node == nullptr)
        {
            break;
        }
        // 尚未达空闲期的候选仍走退役链，避免直接push造成空闲栈ABA。
        bool shrink = SemaphoreDeadline::elapsedMilliseconds(node->m_idleSince, timestamp) >= decision.idleMilliseconds;
        while (shrink)
        {
            if (available <= m_config.initialCapacity)
            {
                shrink = false;
                break;
            }
            if (m_unreservedCapacity.compare_exchange_weak(available, available - 1))
            {
                break;
            }
        }
        node->m_state.store(shrink ? 4 : 3, std::memory_order_relaxed);
        retire(node);
    }
    released += reclaim(reclaimBudget, SemaphoreReclaimMode::Protected);
    return SemaphoreResult();
}

SemaphorePoolStats SemaphoreEventPool::statistics() const
{
    SemaphorePoolStats result = {};
    result.capacity = m_capacity.load();
    result.freeCapacity = m_freeCount.load();
    result.retiredCapacity = m_retiredCount.load();
    const size_t allocated = m_allocated.load();
    result.reservedCapacity = allocated > result.capacity ? allocated - result.capacity : 0;
    result.retainedBytes = sizeof(*this) + allocated * sizeof(SemaphoreEventRecord);
    result.successfulGrowCount = m_grows.load();
    result.lastGrowStatus = static_cast<SemaphoreStatus>(m_lastGrowStatus.load());
    return result;
}