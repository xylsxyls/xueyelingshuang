#include "SemaphoreCount.h"
#include "SemaphoreDeadline.h"
#include "SemaphoreWake.h"
#include "SemaphoreRetry.h"

SemaphoreCount::SemaphoreCount(const SemaphorePoolConfig& config) :
SemaphoreEventPool(config)
{

}

SemaphoreResult SemaphoreCount::begin(std::atomic<uint64_t>& state, SemaphoreEventRecord*& record, bool probe,
    const SemaphoreDeadline* deadline, const SemaphoreWaitPolicy* policy)
{
    record = nullptr;
    size_t budget = m_config.m_maintenanceBudget;
    SemaphoreEventPool::reclaim(budget, SemaphoreReclaimMode::Admission);
    if (!SemaphoreEventPool::enter())
    {
        return SemaphoreResult(SEMAPHORE_CAPACITY);
    }
    SemaphoreResult result(SEMAPHORE_TIMEOUT);
    SemaphoreEventRecord* candidate = nullptr;
    uint32_t contention = 0;
    bool retry = false;
    do
    {
        // 三种竞争共用本次调用的策略和预算，零预算探测不进行退让。
        if (retry && policy != nullptr)
        {
            SemaphoreRetry::contention(contention, *policy);
            if (deadline != nullptr && deadline->remaining() == 0)
            {
                break;
            }
        }
        retry = true;
        uint64_t current = state.load();
        if (current != 0 && current <= directLimit())
        {
            if (!state.compare_exchange_strong(current, current - 1))
            {
                continue;
            }
            result = SemaphoreResult(SEMAPHORE_OK, true);
            break;
        }
        if (current > directLimit() && (current & 1) != 0)
        {
            const SemaphoreResult replaced = replaceLarge(state, current, node(current)->m_idleSince - 1, candidate);
            if (replaced.status == SEMAPHORE_BUSY)
            {
                continue;
            }
            result = replaced;
            break;
        }
        if (probe)
        {
            // 上一次大计数替换可能保留了未发布的候选，探测落空也走统一归还路径。
            break;
        }
        if (candidate == nullptr)
        {
            // 已过期的等待不能将可用槽位带入退役链，尤其在还有其他读者时。
            if (deadline != nullptr && deadline->remaining() == 0)
            {
                break;
            }
            const SemaphoreResult acquired = acquire(candidate, deadline, &budget);
            if (acquired.status != SEMAPHORE_OK)
            {
                // 登记取位失败已交还读者保护，大计数替换的取位由外层持有保护。
                return acquired;
            }
        }
        // 扩容策略可能已经用尽预算，超时的候选不能参与后续许可交付。
        if (deadline != nullptr && deadline->remaining() == 0)
        {
            break;
        }
        // 增长回调期间链头可变化。这里只暂存整数，不访问旧节点；下方 CAS 核实当前链头后才发布。
        // 即使地址已复用，接入的也是此刻的实际链头，不依赖旧代次的字段。
        candidate->m_next.store(current == 0 ? 0 : reinterpret_cast<uintptr_t>(node(current)), std::memory_order_relaxed);
        if (state.compare_exchange_weak(current, encode(candidate)))
        {
            record = candidate;
            candidate = nullptr;
            result = SemaphoreResult();
            break;
        }
    } while (deadline == nullptr || deadline->remaining() != 0);
    if (candidate != nullptr)
    {
        discard(candidate);
    }
    SemaphoreEventPool::leave();
    return result;
}

SemaphoreResult SemaphoreCount::signal(std::atomic<uint64_t>& state, SemaphoreWake& wake, bool notify)
{
    size_t budget = m_config.m_maintenanceBudget;
    SemaphoreEventPool::reclaim(budget, SemaphoreReclaimMode::Optional);
    if (!SemaphoreEventPool::enter())
    {
        return SemaphoreResult(SEMAPHORE_CAPACITY);
    }
    const SemaphoreResult result = signalProtected(state, wake, notify);
    SemaphoreEventPool::leave();
    return result;
}

bool SemaphoreCount::finish(std::atomic<uint64_t>& state, SemaphoreEventRecord* record)
{
    const bool notified = confirmDelivery(record);
    if (!notified)
    {
        // 取消时先固定后继，再尝试直接摘头。交付时由发布者标记，未完成的摘链由下方扫描接手。
        const uintptr_t next = record->markRemoved();
        if (state.load() == encode(record) && detachHead(state, record, next))
        {
            recycleHead(record);
            return false;
        }
    }
    record->m_state.store(3, std::memory_order_release);
    const uintptr_t target = reinterpret_cast<uintptr_t>(record);
    const bool detached = releaseRegistration(record, false);
    size_t budget = m_config.m_maintenanceBudget;
    if (detached)
    {
        SemaphoreEventPool::reclaim(budget, SemaphoreReclaimMode::Optional);
    }
    else if (SemaphoreEventPool::enter())
    {
        sweep(state, target);
        SemaphoreEventPool::reclaim(budget, SemaphoreReclaimMode::Protected);
    }
    return notified;
}

void SemaphoreCount::clear(std::atomic<uint64_t>& state)
{
    const uint64_t current = state.exchange(0);
    if (current <= directLimit())
    {
        return;
    }
    SemaphoreEventRecord* record = node(current);
    if ((current & 1) != 0)
    {
        // clear 只允许在外部静止时调用。大计数独占该条记录，可直接恢复空闲元数据。
        returnIdle(record);
        return;
    }
    while (record != nullptr)
    {
        SemaphoreEventRecord* next = reinterpret_cast<SemaphoreEventRecord*>(record->m_next.load() & ~uintptr_t(1));
        discard(record);
        record = next;
    }
}

uint64_t SemaphoreCount::directLimit()
{
    return UINT64_MAX >> 1;
}

SemaphoreResult SemaphoreCount::acquire(
    SemaphoreEventRecord*& record, const SemaphoreDeadline* deadline, size_t* admissionBudget)
{
    record = takeFree();
    const SemaphoreResult prepared = prepareRecord(record, deadline, admissionBudget);
    if (prepared.status != SEMAPHORE_OK)
    {
        return prepared;
    }
    const uint64_t address = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(record));
    if ((address & 3) != 0)
    {
        discard(record);
        record = nullptr;
        if (admissionBudget != nullptr)
        {
            SemaphoreEventPool::leave();
        }
        return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
    }
    return SemaphoreResult();
}

void SemaphoreCount::discard(SemaphoreEventRecord* record, bool large)
{
    record->m_state.store(large ? 5 : 3, std::memory_order_release);
    SemaphoreEventPool::retire(record);
}

SemaphoreResult SemaphoreCount::signalProtected(std::atomic<uint64_t>& state, SemaphoreWake& wake, bool notify)
{
    uint64_t current = state.load();
    if (current > directLimit() && (current & 1) == 0)
    {
        // 先帮助摘掉已经退出的前缀。全链都已结束时一次走完，不再从头重复扫描。
        SemaphoreEventRecord* first = node(current);
        while (first != nullptr && first->m_state.load() != 0)
        {
            const uintptr_t next = first->markRemoved();
            if (!detach(state, nullptr, first, next))
            {
                return SemaphoreResult(SEMAPHORE_BUSY);
            }
            first = reinterpret_cast<SemaphoreEventRecord*>(next);
        }
        if (first != nullptr)
        {
            // 首位仍在等待。只有还有后继时才向链尾查找更早的等待者。
            std::atomic<uintptr_t>* previous = nullptr;
            const uintptr_t tail = first->m_next.load() & ~uintptr_t(1);
            SemaphoreEventRecord* selected = tail == 0 ? nullptr : oldest(tail, &previous);
            if (selected == nullptr)
            {
                selected = first;
            }
            else if (previous == nullptr)
            {
                previous = &first->m_next;
            }
            uint32_t waiting = 0;
            if (!selected->m_state.compare_exchange_strong(waiting, 1))
            {
                return SemaphoreResult(SEMAPHORE_BUSY);
            }
            // 交付不可撤销。利用选取时的前驱尝试摘链，前驱已变时交由等待者或后续发布者清理。
            // 先尝试摘链，避免正常被唤醒的等待者再次扫描同一段链。读者保护保持到系统提示完成。
            detach(state, previous, selected, selected->markRemoved());
            SemaphoreResult result = notify ? wake.notify(wake.canWaitAddress() ? &selected->m_state : nullptr) : SemaphoreResult();
            result.committed = true;
            return result;
        }
        // 清完取消链后只允许从零积存，期间发生其他发布或登记则交回外层处理竞争和期限。
        current = 0;
    }
    if (current < directLimit())
    {
        if (!state.compare_exchange_strong(current, current + 1))
        {
            return SemaphoreResult(SEMAPHORE_BUSY);
        }
    }
    else
    {
        const uint64_t count = current == directLimit() ? current : node(current)->m_idleSince;
        if (count == UINT64_MAX)
        {
            return SemaphoreResult(SEMAPHORE_OVERFLOW);
        }
        SemaphoreEventRecord* candidate = nullptr;
        const SemaphoreResult result = replaceLarge(state, current, count + 1, candidate);
        if (candidate != nullptr)
        {
            discard(candidate);
        }
        if (!result.committed)
        {
            return result;
        }
    }
    SemaphoreResult result = notify ? wake.notify() : SemaphoreResult();
    result.committed = true;
    return result;
}

SemaphoreResult SemaphoreCount::replaceLarge(std::atomic<uint64_t>& state, uint64_t expected, uint64_t value,
    SemaphoreEventRecord*& replacement)
{
    uint64_t desired = value;
    if (value > directLimit())
    {
        if (replacement == nullptr)
        {
            const SemaphoreResult result = acquire(replacement);
            if (result.status != SEMAPHORE_OK)
            {
                return result;
            }
        }
        // 大计数记录发布后不再修改正文；CAS替换后再由读者静止协议回收。
        replacement->m_idleSince = value;
        desired = encode(replacement, true);
    }
    if (!state.compare_exchange_strong(expected, desired))
    {
        if (replacement != nullptr)
        {
            // 失败的候选未被任何其他线程观察，可继续用于替换或登记。先清掉复用字段中的许可数。
            replacement->m_idleSince = 0;
        }
        return SemaphoreResult(SEMAPHORE_BUSY);
    }
    if (value > directLimit())
    {
        replacement = nullptr;
    }
    if (expected > directLimit())
    {
        discard(node(expected), true);
    }
    return SemaphoreResult(SEMAPHORE_OK, true);
}

bool SemaphoreCount::detachHead(std::atomic<uint64_t>& state, SemaphoreEventRecord* item, uintptr_t successor)
{
    uint64_t expected = encode(item);
    return state.compare_exchange_strong(expected,
        successor == 0 ? 0 : encode(reinterpret_cast<SemaphoreEventRecord*>(successor)));
}

bool SemaphoreCount::detach(std::atomic<uint64_t>& state, std::atomic<uintptr_t>* previous,
    SemaphoreEventRecord* item, uintptr_t successor)
{
    if (previous == nullptr)
    {
        if (!detachHead(state, item, successor))
        {
            return false;
        }
    }
    else
    {
        uintptr_t expected = reinterpret_cast<uintptr_t>(item);
        if (!previous->compare_exchange_strong(expected, successor))
        {
            return false;
        }
    }
    releaseRegistration(item, true);
    return true;
}

void SemaphoreCount::sweep(std::atomic<uint64_t>& state, uintptr_t target)
{
    for (;;)
    {
        uint64_t root = state.load();
        if (root <= directLimit() || (root & 1) != 0)
        {
            return;
        }
        std::atomic<uintptr_t>* previous = nullptr;
        uintptr_t current = reinterpret_cast<uintptr_t>(node(root));
        bool restart = false;
        while (current != 0)
        {
            SemaphoreEventRecord* item = reinterpret_cast<SemaphoreEventRecord*>(current);
            uintptr_t next = item->m_next.load();
            if ((next & 1) == 0 && item->m_state.load() != 0)
            {
                next = item->markRemoved() | uintptr_t(1);
            }
            if ((next & 1) != 0)
            {
                const uintptr_t successor = next & ~uintptr_t(1);
                if (!detach(state, previous, item, successor))
                {
                    restart = true;
                    break;
                }
                if (current == target)
                {
                    return;
                }
                current = successor;
            }
            else
            {
                previous = &item->m_next;
                current = next;
            }
        }
        if (!restart)
        {
            return;
        }
    }
}

SemaphoreEventRecord* SemaphoreCount::node(uint64_t state)
{
    // 清除类型位后左移，最高位的记录标记自然移出，还原指针原有的全部高位。
    return reinterpret_cast<SemaphoreEventRecord*>(static_cast<uintptr_t>((state & ~uint64_t(1)) << 1));
}

uint64_t SemaphoreCount::encode(SemaphoreEventRecord* record, bool large)
{
    // 至少四字节对齐，借用地址低位保存类型，保留 ARM64 堆指针的顶字节标签。
    const uint64_t address = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(record));
    return (uint64_t(1) << 63) | (address >> 1) | (large ? 1 : 0);
}