#include "LockFreeMapTestThread.h"
#include "LockFreeMapTest.h"
#include "LockFreeMap/LockFreeMapAPI.h"
#include <thread>
#include <vector>

/** 大块末端持有借用，另一个退役值在首槽，验证提示回绕及解除保护后的回收
@param [in] shrink 是否启用自定义缩容策略
@return 两处退役槽的保护、回收和复用状态符合预期时为真
*/
static bool CheckProtectedBlock(bool shrink)
{
    const size_t count = 4096;
    LockFreeMapReclamation domain(2);
    LockFreeMapPoolConfig config;
    config.initialCapacity = count;
    config.maximumCapacity = count;
    config.blockRecordLimit = 1;
    if (shrink)
    {
        /** 启用可缩容路径但不请求释放初始块
        @note 未命名参数为本次缩容上下文
        @return 保持当前容量
        */
        config.shrink = [](const LockFreeMapShrinkContext&) -> LockFreeMapShrinkDecision
        {
            return LockFreeMapShrinkDecision();
        };
    }
    LockFreeMapPool<int> pool(config, domain, true);
    LockFreeMapGuard first(domain), last(domain);
    if (!first.m_record || !last.m_record || pool.initialize() != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    LockFreeMapPoolBlock<int>* block = nullptr;
    std::vector<LockFreeMapPoolSlot<int>*> slots(count, nullptr);
    for (size_t i = 0; i < count; ++i)
    {
        LockFreeMapStatus status;
        LockFreeMapPoolSlot<int>* slot = pool.emplace(i + 1, first, status, LockFreeMapTestNoIndex, static_cast<int>(i));
        if (!slot || status != LOCK_FREE_MAP_OK || !slot->m_block || (i && slot->m_block != block))
        {
            return false;
        }
        block = slot->m_block;
        const size_t position = static_cast<size_t>(slot - slot->m_block->m_slots);
        if (position >= count || slots[position])
        {
            return false;
        }
        slots[position] = slot;
    }
    const int oldValue = slots.back()->value();
    for (size_t i = 1; i + 2 < count; ++i)
    {
        pool.release(slots[i]);
    }
    // 短借用在第一次维护之前就结束，登记时应直接提示倒数第二槽。
    size_t released = 0;
    LockFreeMapPoolSlot<int>* transient = slots[count - 2];
    last.m_record->m_pointer[1].store(transient);
    pool.release(transient);
    last.m_record->m_pointer[1].store(nullptr);
    if (block->m_collectHint.load() != count - 2 || block->m_pending.load() != 1 ||
        pool.maintain(1, released) != LOCK_FREE_MAP_OK || released != 0 ||
        transient->m_references.load() != 0 || block->m_pending.load() != 0 || pool.retained() != 2)
    {
        return false;
    }
    last.m_record->m_pointer[1].store(slots.back());
    pool.release(slots.back());
    for (int pass = 0; pass < 4; ++pass)
    {
        if (pool.maintain(1, released) != LOCK_FREE_MAP_OK || released != 0 ||
            block->m_collectHint.load() != count - 1 || block->m_pending.load() != 1 ||
            pool.stats().retained != 2 || slots.back()->value() != oldValue)
        {
            return false;
        }
    }
    first.m_record->m_pointer[1].store(slots.front());
    pool.release(slots.front());
    if (pool.maintain(1, released) != LOCK_FREE_MAP_OK || released != 0 ||
        block->m_pending.load() != 2 || pool.stats().retained != 2)
    {
        return false;
    }
    first.m_record->m_pointer[1].store(nullptr);
    if (pool.maintain(1, released) != LOCK_FREE_MAP_OK || released != 0 ||
        block->m_pending.load() != 1 || pool.stats().retained != 1 ||
        slots.front()->m_references.load() != 0 || slots.back()->value() != oldValue)
    {
        return false;
    }
    last.m_record->m_pointer[1].store(nullptr);
    return pool.maintain(1, released) == LOCK_FREE_MAP_OK && released == 0 &&
        block->m_pending.load() == 0 && pool.stats().retained == 0 && pool.stats().reusable == count;
}

/** 独立于有序容器算法的池模块测试
@return 任一独立预期失败时返回非零
*/
int LockFreeMapPoolModule()
{
    // 不依赖调度与系统计时精度，覆盖采样失败、跨刻度、回退及最大读数。
    const uint64_t last = (std::numeric_limits<uint64_t>::max)();
    if (LockFreeMapClock::idleElapsed(0, 9, 1) || LockFreeMapClock::idleElapsed(9, 0, 1) ||
        LockFreeMapClock::idleElapsed(8, 9, 1) || LockFreeMapClock::idleElapsed(9, 8, 1) ||
        LockFreeMapClock::idleElapsed(8, 10, 0) || !LockFreeMapClock::idleElapsed(8, 10, 1) ||
        LockFreeMapClock::idleElapsed(1, last, last) || !LockFreeMapClock::idleElapsed(last - 2, last, 1))
    {
        return 1;
    }
    int failed = 0;
    try
    {
        if (!CheckProtectedBlock(false) || !CheckProtectedBlock(true))
        {
            return 1;
        }
        LockFreeMapReclamation domain(4);
        LockFreeMapGuard guard(domain);
        if (guard.m_record == nullptr)
        {
            return 1;
        }
        LockFreeMapPoolConfig config;
        config.initialCapacity = 2;
        config.maximumCapacity = 3;
        config.blockRecordLimit = 4;
        /** 申请超出池上限的增量，验证内部裁剪
        @note 第1个未命名参数是同步借用输入，本回调不使用其内容
        @return 返回期望新增10个槽
        */
        config.grow = [](const LockFreeMapGrowContext&) -> size_t
        {
            return 10;
        };
        /** 按当前可复用容量请求整块缩容
        @param [in] context 借用的扩缩容观察上下文，不代表容量预留
        @return 返回期望释放槽数及1毫秒连续空闲要求
        */
        config.shrink = [](const LockFreeMapShrinkContext& context) -> LockFreeMapShrinkDecision
        {
            return LockFreeMapShrinkDecision(context.reusableCapacity, 1);
        };
        LockFreeMapPool<int> pool(config, domain);
        if (pool.initialize() != LOCK_FREE_MAP_OK)
        {
            return 2;
        }
        LockFreeMapStatus status;
        LockFreeMapPoolSlot<int>* first = pool.emplace(1, guard, status, LockFreeMapTestNoIndex, 1);
        LockFreeMapPoolSlot<int>* second = pool.emplace(2, guard, status, LockFreeMapTestNoIndex, 2);
        if (first == nullptr || second == nullptr || pool.stats().capacity != 2 || pool.stats().successfulGrowCount != 0)
        {
            ++failed;
        }
        LockFreeMapPoolSlot<int>* third = pool.emplace(3, guard, status, LockFreeMapTestNoIndex, 3);
        if (third == nullptr || pool.stats().capacity != 3 || pool.stats().successfulGrowCount != 1)
        {
            ++failed;
        }
        if (pool.emplace(4, guard, status, LockFreeMapTestNoIndex, 4) != nullptr || status != LOCK_FREE_MAP_CAPACITY)
        {
            ++failed;
        }
        pool.release(second);
        second = pool.emplace(22, guard, status, LockFreeMapTestNoIndex, 22);
        if (second == nullptr || second->value() != 22 || pool.stats().capacity != 3)
        {
            ++failed;
        }
        pool.release(third);
        size_t released = 0;
        failed += pool.maintain(10, released) == LOCK_FREE_MAP_OK ? 0 : 1;
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        failed += pool.maintain(10, released) == LOCK_FREE_MAP_OK ? 0 : 1;
        failed += pool.maintain(10, released) == LOCK_FREE_MAP_OK ? 0 : 1;
        if (pool.stats().capacity != 2 || pool.stats().retained != 2 || released != 1)
        {
            ++failed;
        }
        // 已发布的块保护指针必须阻止退役后的物理释放
        LockFreeMapPoolSlot<int>* held = pool.emplace(9, guard, status, LockFreeMapTestNoIndex, 9);
        if (held == nullptr)
        {
            return 3;
        }
        LockFreeMapPoolBlock<int>* block = held->m_block;
        pool.release(held);
        LockFreeMapGuard heldGuard(domain);
        if (heldGuard.m_record == nullptr)
        {
            return 1;
        }
        heldGuard.m_record->m_pointer[2].store(block);
        failed += pool.maintain(10, released) == LOCK_FREE_MAP_OK ? 0 : 1;
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        failed += pool.maintain(10, released) == LOCK_FREE_MAP_OK ? 0 : 1;
        failed += pool.maintain(10, released) == LOCK_FREE_MAP_OK ? 0 : 1;
        if (pool.stats().capacity != 3 || pool.stats().reusable != 0)
        {
            ++failed;
        }
        if (pool.emplace(10, guard, status, LockFreeMapTestNoIndex, 10) != nullptr || status != LOCK_FREE_MAP_CAPACITY)
        {
            ++failed;
        }
        // 解除独立保护后才允许物理释放
        heldGuard.m_record->m_pointer[2].store(nullptr);
        failed += pool.maintain(10, released) == LOCK_FREE_MAP_OK ? 0 : 1;
        if (pool.stats().capacity != 2)
        {
            ++failed;
        }
        pool.release(first);
        pool.release(second);
        pool.freeMemory();
        if (pool.stats().capacity != 0 || pool.stats().bytes != 0 || pool.stats().retained != 0)
        {
            ++failed;
        }
        // 暂停的缩容回调不能把块的连续空闲起点提前
        std::atomic<int> callbackEntered(0), callbackRelease(0), pausePolicy(1);
        LockFreeMapPoolConfig timedConfig;
        timedConfig.initialCapacity = 0;
        timedConfig.maximumCapacity = 1;
        timedConfig.blockRecordLimit = 1;
        /** 给受控缩容时序逐次增长一个槽
        @note 第1个未命名参数是同步借用输入，本回调不使用其内容
        @return 返回期望新增1个槽
        */
        timedConfig.grow = [](const LockFreeMapGrowContext&)
        {
            return size_t(1);
        };
        /** 在缩容策略处受控暂停，供外部制造复用交错
        @note 第1个未命名参数是同步借用输入，本回调不使用其内容
        @return 返回本测试配置的缩容决策
        */
        timedConfig.shrink = [&](const LockFreeMapShrinkContext&)
        {
            if (pausePolicy.exchange(0) != 0)
            {
                callbackEntered.store(1);
                const uint64_t waitStart = LockFreeMapClock::milliseconds();
                while (callbackRelease.load() == 0 && LockFreeMapTestWithin(waitStart, 10000))
                {
                    std::this_thread::yield();
                }
                if (callbackRelease.load() == 0 || !LockFreeMapTestWithin(waitStart, 10000))
                {
                    LockFreeMapTestThread::m_errors.fetch_add(1);
                }
            }
            return LockFreeMapShrinkDecision(1, 50);
        };
        LockFreeMapPool<int> timed(timedConfig, domain);
        // 满池申请会触发维护，首次取得槽位后才启用暂停
        pausePolicy.store(0);
        LockFreeMapPoolSlot<int>* timedSlot = timed.emplace(1, guard, status, LockFreeMapTestNoIndex, 1);
        if (timedSlot == nullptr)
        {
            return 4;
        }
        timed.release(timedSlot);
        pausePolicy.store(1);
        LockFreeMapStatus maintenanceStatus = LOCK_FREE_MAP_INVALID;
        /** 单独执行维护，使策略暂停不阻止控制线程制造交错
        */
        LockFreeMapTestThread maintenance([&]()
        {
            size_t amount = 0;
            maintenanceStatus = timed.maintain(4, amount);
        });
        const uint64_t waitStart = LockFreeMapClock::milliseconds();
        while (callbackEntered.load() == 0 && LockFreeMapTestWithin(waitStart, 10000))
        {
            std::this_thread::yield();
        }
        if (callbackEntered.load() == 0 || !LockFreeMapTestWithin(waitStart, 10000))
        {
            ++failed;
        }
        const uint64_t reuseStart = LockFreeMapClock::milliseconds();
        while (LockFreeMapTestWithin(reuseStart, 80))
        {
            std::this_thread::yield();
        }
        timedSlot = timed.emplace(2, guard, status, LockFreeMapTestNoIndex, 2);
        if (timedSlot == nullptr)
        {
            ++failed;
        }
        const uint64_t releasedAt = LockFreeMapClock::milliseconds();
        timed.release(timedSlot);
        callbackRelease.store(1);
        if (!maintenance.join() || maintenanceStatus != LOCK_FREE_MAP_OK)
        {
            return 5;
        }
        // 首次维护只登记空闲起点。直接核对其时间，避免控制线程恢复太晚误判合法缩容。
        if (timedSlot == nullptr || releasedAt == 0 || reuseStart == 0 || releasedAt < reuseStart ||
            releasedAt - reuseStart < 80 || timed.stats().capacity != 1 || timedSlot->m_block->m_idleStart < releasedAt)
        {
            ++failed;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        // 唯一块已摘下，目录可在后续维护中复用。预检不应动用增长策略或提前释放。
        if (timed.maintain(4, released) != LOCK_FREE_MAP_OK || released != 0 || timed.stats().reusable != 0 ||
            !timed.canReachCapacity(1) || timed.canReachCapacity(2) || timed.stats().capacity != 1 ||
            timed.stats().successfulGrowCount != 1 || timed.maintain(4, released) != LOCK_FREE_MAP_OK || released != 1)
        {
            ++failed;
        }
        if (timed.stats().capacity != 0)
        {
            ++failed;
        }
        LockFreeMapPoolConfig ratioConfig;
        ratioConfig.initialCapacity = 2;
        ratioConfig.maximumCapacity = 5;
        // 向上取整的新增容量仍必须按实际剩余额度截断
        /** 按比例申请增量，检查有限上限下的裁剪
        @param [in] context 借用的扩缩容观察上下文，不代表容量预留
        @return 返回当前容量的一半加一，单位为槽
        */
        ratioConfig.grow = [](const LockFreeMapGrowContext& context) -> size_t
        {
            return context.currentCapacity / 2 + 1;
        };
        LockFreeMapPool<int> ratio(ratioConfig, domain);
        if (ratio.initialize() != LOCK_FREE_MAP_OK)
        {
            return 5;
        }
        LockFreeMapPoolSlot<int>* slots[5] = {};
        for (int index = 0; index < 5; ++index)
        {
            slots[index] = ratio.emplace(index + 1, guard, status, LockFreeMapTestNoIndex, index);
            if (slots[index] == nullptr)
            {
                ++failed;
            }
        }
        if (ratio.stats().capacity != 5 || ratio.stats().successfulGrowCount != 2)
        {
            ++failed;
        }
        for (int index = 0; index < 5; ++index)
        {
            ratio.release(slots[index]);
        }
        LockFreeMapPoolConfig recordsConfig;
        recordsConfig.initialCapacity = 0;
        recordsConfig.blockRecordLimit = 1;
        /** 每次只请求一个槽，检查块目录耗尽状态
        @note 第1个未命名参数是同步借用输入，本回调不使用其内容
        @return 返回期望新增1个槽
        */
        recordsConfig.grow = [](const LockFreeMapGrowContext&) -> size_t
        {
            return 1;
        };
        LockFreeMapPool<int> records(recordsConfig, domain);
        LockFreeMapPoolSlot<int>* original = records.emplace(1, guard, status, LockFreeMapTestNoIndex, 1);
        if (original == nullptr || records.emplace(2, guard, status, LockFreeMapTestNoIndex, 2) != nullptr || status != LOCK_FREE_MAP_RECORD_LIMIT)
        {
            ++failed;
        }
        records.release(original);
        LockFreeMapPoolSlot<int>* reused = records.emplace(3, guard, status, LockFreeMapTestNoIndex, 3);
        if (reused == nullptr || reused != original || reused->m_version != 3 || records.stats().reserved != 0)
        {
            ++failed;
        }
        records.release(reused);
        LockFreeMapPool<int> deferred(recordsConfig, domain, true);
        LockFreeMapPoolSlot<int>* borrowed = deferred.emplace(9, guard, status, LockFreeMapTestNoIndex, 9);
        if (borrowed == nullptr)
        {
            ++failed;
        }
        else
        {
            // 多个独立拥有者可并发释放
            // 原拥有者仍持有时，不允许提前析构或复用
            for (size_t index = 0; index < 8; ++index)
            {
                deferred.retain(borrowed);
            }
            LockFreeMapTestThread releases[8];
            size_t started = 0;
            try
            {
                for (; started < 8; ++started)
                {
                    /** 归还一个已取得的拥有引用，最后引用仍需受保护借用解除后回收
                    */
                    releases[started] = LockFreeMapTestThread([&deferred, borrowed]()
                    {
                        deferred.release(borrowed);
                    });
                }
            }
            catch (...)
            {
                ++failed;
                for (size_t index = started; index < 8; ++index)
                {
                    deferred.release(borrowed);
                }
            }
            for (size_t index = 0; index < started; ++index)
            {
                releases[index].join();
            }
            if (deferred.stats().retained != 1 || deferred.stats().reusable != 0 || borrowed->value() != 9)
            {
                ++failed;
            }
            if (deferred.tryRetain(borrowed))
            {
                deferred.release(borrowed);
            }
            else
            {
                ++failed;
            }
            guard.m_record->m_pointer[1].store(borrowed);
            deferred.release(borrowed);
            size_t reclaimed = 0;
            failed += deferred.maintain(4096, reclaimed) == LOCK_FREE_MAP_OK ? 0 : 1;
            if (borrowed->m_block->m_pending.load() != 1 || deferred.tryRetain(borrowed) || borrowed->value() != 9 || deferred.stats().retained != 1)
            {
                ++failed;
            }
            guard.m_record->m_pointer[1].store(nullptr);
            failed += deferred.maintain(4096, reclaimed) == LOCK_FREE_MAP_OK ? 0 : 1;
            if (borrowed->m_block->m_pending.load() != 0 || deferred.stats().retained != 0 || deferred.stats().reusable != 1)
            {
                ++failed;
            }
        }
    }
    catch (...)
    {
        ++failed;
    }

    return failed == 0 ? 0 : 1;
}