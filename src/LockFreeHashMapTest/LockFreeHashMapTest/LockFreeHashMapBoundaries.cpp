#include "LockFreeHashMapTests.h"
#include "LockFreeHashMapTestState.h"
#include <stdexcept>
#include <iostream>

bool LockFreeHashMapTestKey::s_fail = false;

LockFreeHashMapTestKey::LockFreeHashMapTestKey(int value) :
m_value(value)
{

}

LockFreeHashMapTestKey::LockFreeHashMapTestKey(const LockFreeHashMapTestKey& other) :
m_value(other.m_value)
{
    if (s_fail)
    {
        throw std::runtime_error("key copy");
    }
}

size_t LockFreeHashMapKeyHash::operator()(const LockFreeHashMapTestKey& key) const
{
    return static_cast<size_t>(key.m_value);
}

bool LockFreeHashMapKeyEqual::operator()(const LockFreeHashMapTestKey& left, const LockFreeHashMapTestKey& right) const
{
    return left.m_value == right.m_value;
}

bool LockFreeHashMapTestAccess::exhaustion()
{
    LockFreeHashMap<int, int> map;
    LockFreeHashMapTestState::sequence(map).store((std::numeric_limits<uint64_t>::max)() - 1);
    LockFreeHashMap<int, int>::Snapshot snapshot;
    if (!map.insertIfAbsent(1, 10, snapshot).m_committed ||
        snapshot.m_version.m_sequence != (std::numeric_limits<uint64_t>::max)())
    {
        return false;
    }
    const LockFreeHashMapResult full = map.trySet(1, 20);
    if (full.m_committed || full.m_status != LockFreeHashMapVersionExhausted ||
        map.value(1) != 10 || !map.eraseIf(1, snapshot.m_version).m_committed)
    {
        return false;
    }
    map.clearAndFreeMemory();
    const LockFreeHashMapResult afterRelease = map.trySet(1, 30);
    if (afterRelease.m_committed || afterRelease.m_status != LockFreeHashMapVersionExhausted ||
        !map.empty() || map.retainedNodeCount() != 0 || !snapshot.m_value || *snapshot.m_value != 10)
    {
        return false;
    }
    // 独立于版本序号耗尽，验证最后一代有内容时仍能清空，且此后禁止写入。
    LockFreeHashMap<int, int> last;
    LockFreeHashMapTestState::generation(last).store((std::numeric_limits<uint64_t>::max)());
    LockFreeHashMap<int, int>::Snapshot lastValue;
    if (!last.set(1, 10) || last.value(1) != 10 || last.find(1, lastValue).m_status != LockFreeHashMapOk)
    {
        return false;
    }
    const LockFreeHashMapResult cleared = last.tryClear();
    const LockFreeHashMapResult rejected = last.trySet(2, 20);
    const LockFreeHashMapResult repeated = last.tryClear();
    if (!last.empty() || last.contains(1) || last.contains(2))
    {
        return false;
    }
    last.clearAndFreeMemory();
    const LockFreeHashMapResult afterClear = last.trySet(1, 30);
    return !afterClear.m_committed && afterClear.m_status == LockFreeHashMapVersionExhausted &&
        last.retainedNodeCount() == 0 && lastValue.m_value && *lastValue.m_value == 10 &&
        cleared.m_committed && cleared.m_status == LockFreeHashMapVersionExhausted &&
        last.empty() && !last.contains(1) && !last.contains(2) && !rejected.m_committed &&
        rejected.m_status == LockFreeHashMapVersionExhausted && !repeated.m_committed &&
        repeated.m_status == LockFreeHashMapVersionExhausted &&
        LockFreeHashMapTestState::generation(last).load() == 0;
}

void LockFreeHashMapTests::sharedExportCounts()
{
    typedef std::shared_ptr<int> Value;
    const int targets[] = { 32, 3, 0 };
    for (size_t scenario = 0; scenario < 3; ++scenario)
    {
        LockFreeHashMap<int, Value> map(64);
        std::vector<Value> expected;
        for (int key = 0; key < 32; ++key)
        {
            expected.push_back(std::make_shared<int>(key + 1));
            if (key < 8)
            {
                check(map.set(key, std::make_shared<int>(-1 - key)), "export count fixture initialized");
            }
        }
        std::vector<Value> actual;
        std::atomic<bool> start(false);
        s_allocationEntered.store(false);
        s_allocationCompleted.store(false);
        s_allocationResume.store(false);
        // 等待主线程布置真实分配暂停，再调用公开values；结果只在join后观察。
        LockFreeHashMapTestThread worker([&]()
        {
            if (wait(start))
            {
                actual = map.values();
            }
        });
        LockFreeHashMapTestResume resumeOnExit(s_allocationResume, worker);
        try
        {
            // 只暂停八项载荷的预留，跳过调试标准库为空向量申请的代理。
            s_pauseSize.store(8 * sizeof(Value));
            s_pauseAllocation.store(0);
            start.store(true);
            bool entered = wait(s_allocationEntered);
            s_pauseAllocation.store(-1);
            s_pauseSize.store(0);
            check(entered, "export paused during payload reservation with eight initial entries");
            map.clear();
            for (int key = 0; key < targets[scenario]; ++key)
            {
                check(map.set(key, expected[key]), "publish final entries before export traverses");
            }
            s_allocationResume.store(true);
            worker.join();
            check(s_allocationCompleted.load(), "paused reservation resumed and obtained memory before export");
        check(actual.size() == size_t(targets[scenario]), "export follows actual entries after growth shrink or clear");
            bool seen[32] = {};
            for (size_t index = 0; index < actual.size(); ++index)
            {
                check(actual[index] && *actual[index] >= 1 && *actual[index] <= targets[scenario],
                    "export contains no default padding or stale value");
                size_t key = size_t(*actual[index] - 1);
                check(!seen[key] && actual[index] == expected[key], "export contains each final owned value exactly once");
                seen[key] = true;
            }
        }
        catch (...)
        {
            s_pauseAllocation.store(-1);
            s_pauseSize.store(0);
            start.store(true);
            throw;
        }
    }
}

void LockFreeHashMapTests::boundaries()
{
#ifndef LOCKFREEHASHMAP_TEST_SINGLE_THREAD
    sharedExportCounts();
#else
    std::cout << "NOT_RUN subcase=parallel_boundaries reason=single_thread_host" << std::endl;
#endif
    LockFreeHashMapTestAccess::optimizations();
    check(LockFreeHashMapTestAccess::exhaustion(), "map identity exhaustion never wraps");
    LockFreeHashMap<int, int> cold(1024);
    LockFreeHashMapPoolConfig config;
    config.inlineScalarValues = false;
    config.initialCapacity = 2;
    config.maximumCapacity = 2;
    config.directoryCapacity = 2;
    check(cold.configurePool(config).m_status == LockFreeHashMapOk, "cold clear fixture");
    for (int i = 0; i < 200; ++i)
    {
        check(cold.set((i * 73) % 1024, i) && cold.tryClear().m_committed, "cold clear commits at fixed capacity");
        check(cold.maintain(1024).m_status == LockFreeHashMapOk &&
            cold.maintain(1024).m_status == LockFreeHashMapOk, "cold bucket maintenance succeeds");
        check(cold.retainedNodeCount() == 0, "maintenance recovers cold old-generation buckets at fixed capacity");
    }
    typedef LockFreeHashMap<LockFreeHashMapTestKey, int, LockFreeHashMapKeyHash, LockFreeHashMapKeyEqual> KeyMap;
    // 暂停保护者使旧代不能回收。容量未受限制时不能因为优先复用而拒绝新写入。
    {
        LockFreeHashMapConfig tiny;
        tiny.setInitialCapacity(1);
        tiny.setBucketCount(16);
        KeyMap held(tiny);
        LockFreeHashMapPoolStats initial = {};
        check(held.set(LockFreeHashMapTestKey(1), 20) && held.poolStats(initial).m_status == LockFreeHashMapOk &&
            initial.capacity == 1 && initial.occupied == 1 && initial.successfulGrowCount == 0, "protected clear setup");
        bool preserved = false;
        const LockFreeHashMapResult visited = held.forEachResult([&](const LockFreeHashMapTestKey& key, const int& previous)
        {
            const LockFreeHashMapResult cleared = held.tryClear();
            const LockFreeHashMapResult inserted = held.trySet(LockFreeHashMapTestKey(2), 21);
            preserved = cleared.m_status == LockFreeHashMapOk && cleared.m_committed &&
                inserted.m_status == LockFreeHashMapOk && inserted.m_committed && key.m_value == 1 && previous == 20;
        });
        LockFreeHashMapPoolStats state = {};
        check(visited.m_status == LockFreeHashMapOk && visited.m_count == 1 && preserved &&
            held.poolStats(state).m_status == LockFreeHashMapOk && state.successfulGrowCount == 1 &&
            held.value(LockFreeHashMapTestKey(2)) == 21 && !held.contains(LockFreeHashMapTestKey(1)),
            "deferred cleanup falls back to growth when the original node is protected");
        check(held.maintain(16).m_status == LockFreeHashMapOk && held.maintain(16).m_status == LockFreeHashMapOk &&
            held.poolStats(state).m_status == LockFreeHashMapOk && state.retired == 0 && state.occupied == 1,
            "reentrant clear releases the borrowed generation");
#ifndef LOCKFREEHASHMAP_TEST_SINGLE_THREAD
        // 另一线程借用原节点，写者必须在读者恢复之前完成。异常路径也要先放行再连接。
        KeyMap paused(tiny);
        check(paused.set(LockFreeHashMapTestKey(3), 30) && paused.poolStats(state).m_status == LockFreeHashMapOk &&
            state.capacity == 1 && state.occupied == 1 && state.successfulGrowCount == 0, "independent clear setup");
        std::atomic<bool> entered(false), resume(false);
        bool intact = false;
        LockFreeHashMapResult read;
        LockFreeHashMapTestThread observer([&]()
        {
            read = paused.forEachResult([&](const LockFreeHashMapTestKey& key, const int& previous)
            {
                entered.store(true);
                intact = wait(resume, 15000) && key.m_value == 3 && previous == 30;
            });
        });
        LockFreeHashMapTestResume resumeOnExit(resume, observer);
        check(wait(entered), "independent visitor borrowed the only slot");
        const LockFreeHashMapResult cleared = paused.tryClear();
        const LockFreeHashMapResult inserted = paused.trySet(LockFreeHashMapTestKey(4), 31);
        check(cleared.m_status == LockFreeHashMapOk && cleared.m_committed &&
            inserted.m_status == LockFreeHashMapOk && inserted.m_committed &&
            paused.poolStats(state).m_status == LockFreeHashMapOk && state.successfulGrowCount == 1 &&
            state.occupied == 2 && paused.value(LockFreeHashMapTestKey(4)) == 31 &&
            !paused.contains(LockFreeHashMapTestKey(3)), "growth succeeds before the independent visitor resumes");
        resume.store(true);
        observer.join();
        check(intact && read.m_status == LockFreeHashMapOk && read.m_count == 1 &&
            paused.maintain(16).m_status == LockFreeHashMapOk && paused.maintain(16).m_status == LockFreeHashMapOk &&
            paused.poolStats(state).m_status == LockFreeHashMapOk && state.retired == 0 && state.occupied == 1 &&
            state.keyNodes == 1 && paused.value(LockFreeHashMapTestKey(4)) == 31, "visitor release permits old generation reclamation");
#endif
    }
    KeyMap keys;
    LockFreeHashMapTestKey first(1);
    LockFreeHashMapTestKey second(2);
    check(keys.set(first, 10), "key fixture");
    LockFreeHashMapTestKey::s_fail = true;
    try
    {
        check(keys.trySet(second, 20).m_status == LockFreeHashMapUserException && !keys.contains(second), "key copy fails before publication");
        check(keys.configurePool(config).m_status == LockFreeHashMapNotEmpty && keys.value(first) == 10,
            "configuration cannot erase a live map when key copy throws");
    }
    catch (...)
    {
        LockFreeHashMapTestKey::s_fail = false;
        throw;
    }
    LockFreeHashMapTestKey::s_fail = false;
    check(keys.set(second, 20), "key copy failure retry");

    // 键复制失败时，已经准备的拥有型值也必须归还；反复失败不能消耗固定池容量。
    {
        typedef LockFreeHashMap<LockFreeHashMapTestKey, std::shared_ptr<int>, LockFreeHashMapKeyHash, LockFreeHashMapKeyEqual> OwnedKeyMap;
        std::shared_ptr<int> value = std::make_shared<int>(37);
        OwnedKeyMap owned(2, config);
        check(owned.status() == LockFreeHashMapOk, "owned value and throwing key fixture");
        for (size_t attempt = 0; attempt < 4; ++attempt)
        {
            LockFreeHashMapResult result;
            LockFreeHashMapTestKey::s_fail = true;
            try
            {
                result = owned.trySet(first, value);
            }
            catch (...)
            {
                LockFreeHashMapTestKey::s_fail = false;
                throw;
            }
            LockFreeHashMapTestKey::s_fail = false;
            check(result.m_status == LockFreeHashMapUserException && !result.m_committed &&
                owned.empty() && value.use_count() == 1, "key failure releases prepared value and unpublished slot");
        }
        check(owned.set(first, value) && owned.set(second, value) && value.use_count() == 3,
            "both fixed capacity slots remain available after key failures");
        owned.clearAndFreeMemory();
        check(value.use_count() == 1, "owned values release after quiescent cleanup");
    }

    LockFreeHashMap<int, int> single;
    config.initialCapacity = 4;
    config.maximumCapacity = 4;
    config.protectionRecordCount = 1;
    check(single.configurePool(config).m_status == LockFreeHashMapOk && single.set(1, 10), "单保护记录夹具成功配置并填充");
    LockFreeHashMapResult nested;
    // key、value 只在回调内借用；回调执行本场景校验或异常注入，无返回值
    LockFreeHashMapResult outer = single.forEachResult([&](const int& key, const int& value)
    {
        (void)key;
        (void)value;
        LockFreeHashMap<int, int>::Snapshot output;
        nested = single.find(1, output);
        single.clear();
    });
    check(outer.m_status == LockFreeHashMapOk && nested.m_status == LockFreeHashMapProtectionUnavailable &&
        single.empty() && single.set(2, 20), "guard exhaustion returns without waiting and clear still commits");

#ifndef LOCKFREEHASHMAP_TEST_SINGLE_THREAD
    LockFreeHashMap<int, int> allocating;
    config.initialCapacity = 0;
    config.maximumCapacity = 2;
    config.protectionRecordCount = 4;
    // context 为本次池状态快照；返回该场景要求的增长数量或收缩决策
    config.growPolicy = [](const LockFreeHashMapGrowContext& context)
    {
        (void)context;
        return size_t(2);
    };
    check(allocating.configurePool(config).m_status == LockFreeHashMapOk, "暂停预留夹具采用指定容量");
    std::atomic<bool> start(false);
    LockFreeHashMapResult creator;
    s_allocationEntered.store(false);
    s_allocationResume.store(false);
    // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
    LockFreeHashMapTestThread pending([&]()
    {
        check(wait(start), "reservation worker receives start signal");
        creator = allocating.trySet(1, 10);
    });
    LockFreeHashMapTestResume resumeOnExit(s_allocationResume, pending);
    s_pauseAllocation.store(0);
    start.store(true);
    bool entered = wait(s_allocationEntered);
    check(entered, "allocator paused after hard budget reservation");
    LockFreeHashMapPoolStats metrics = {};
    check(allocating.poolStats(metrics).m_status == LockFreeHashMapOk, "pending allocation metrics available");
    LockFreeHashMapResult competitor = allocating.trySet(2, 20);
    check(metrics.budget == 2 && metrics.peakBudget == 2 && metrics.reservedCapacity == 2 &&
        metrics.capacity == 0 && competitor.m_status == LockFreeHashMapCapacityLimit && !competitor.m_committed,
        "paused allocation owns bounded reservation; competitor reports capacity limit promptly");
    s_allocationResume.store(true);
    pending.join();
    check(creator.m_committed && allocating.value(1) == 10 && !allocating.contains(2), "reservation owner publishes after resume");
    check(allocating.poolStats(metrics).m_status == LockFreeHashMapOk, "completed allocation metrics available");
    check(metrics.peakBudget == 2 && metrics.budget == 2 && metrics.reservedCapacity == 0, "reservation returned on publication");

    LockFreeHashMap<int, int> growing;
    config.initialCapacity = 0;
    config.maximumCapacity = 128;
    config.directoryCapacity = 64;
    config.protectionRecordCount = 16;
    config.growFreeThreshold = 1;
    // context 为本次池状态快照；返回该场景要求的增长数量或收缩决策
    config.growPolicy = [](const LockFreeHashMapGrowContext& context)
    {
        return (std::max)(size_t(2), context.currentCapacity / 3);
    };
    check(growing.configurePool(config).m_status == LockFreeHashMapOk, "并发增长夹具采用指定策略和上限");
    std::atomic<int> growthFailures(0);
    std::vector<LockFreeHashMapTestThread> writers;
    for (int worker = 0; worker < 8; ++worker)
    {
        // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
        writers.push_back(LockFreeHashMapTestThread([&, worker]()
        {
            for (int i = 0; i < 8; ++i)
            {
                bool committed = false;
                for (int retry = 0; retry < 100000 && !committed; ++retry)
                {
                    // 本场景验证增长预算，显式重试竞争；仅真实容量暂满交给外层有限重试。
                    LockFreeHashMapResult result = growing.trySet(worker * 8 + i, i, nullptr, true, false);
                    committed = result.m_committed;
                    if (!committed && result.m_status != LockFreeHashMapCapacityLimit)
                    {
                        break;
                    }
                }
                if (!committed)
                {
                    growthFailures.fetch_add(1);
                }
            }
        }));
    }
    for (size_t i = 0; i < writers.size(); ++i)
    {
        writers[i].join();
    }
    check(growing.poolStats(metrics).m_status == LockFreeHashMapOk, "concurrent growth metrics available");
    check(growthFailures.load() == 0 && growing.size() == 64 && metrics.peakBudget <= 128 && metrics.reservedCapacity == 0,
        "concurrent proportional growth obeys combined budget and preserves all keys");
    for (int key = 0; key < 64; ++key)
    {
        check(growing.value(key, -1) == key % 8, "concurrent growth preserves each key and value");
    }
#endif
    bool capacityOk = false;
    // 每次清空后写另一个桶，不靠碰撞访问旧桶，也不主动维护。默认增长前应优先复用。
    {
        KeyMap sparse(65536);
        LockFreeHashMapPoolStats state = {};
        check(sparse.status() == LockFreeHashMapOk && sparse.bucketCount() == 65536 &&
            sparse.poolStats(state).m_status == LockFreeHashMapOk && state.capacity == 64, "sparse default pool initialized");
        for (int i = 1; i <= 4096; ++i)
        {
            const LockFreeHashMapResult cleared = sparse.tryClear();
            const LockFreeHashMapResult written = sparse.trySet(LockFreeHashMapTestKey(i), i);
            int value = -1;
            check(cleared.m_status == LockFreeHashMapOk && cleared.m_committed &&
                written.m_status == LockFreeHashMapOk && written.m_committed &&
                sparse.get(LockFreeHashMapTestKey(i), value) && value == i &&
                !sparse.contains(LockFreeHashMapTestKey(i - 1)), "sparse clear keeps only the newest generation visible");
        }
        capacityOk = sparse.size() == 1 && sparse.poolStats(state).m_status == LockFreeHashMapOk &&
            state.capacity == 64 && state.peakBudget == 64 && state.successfulGrowCount == 0;
        check(sparse.maintain(65536).m_status == LockFreeHashMapOk && sparse.maintain(65536).m_status == LockFreeHashMapOk &&
            sparse.poolStats(state).m_status == LockFreeHashMapOk && state.occupied == 1 && state.retired == 0 &&
            state.keyNodes == 1 && sparse.value(LockFreeHashMapTestKey(4096)) == 4096, "sparse maintenance retains one live value");
    }
    // 纯写阶段不访问任何旧桶，先记录峰值，再查旧键，防止读路径回收掩盖写入缺陷。
    {
        KeyMap writes(65536);
        for (int i = 1; i <= 4096; ++i)
        {
            check(writes.tryClear().m_committed && writes.trySet(LockFreeHashMapTestKey(i), i).m_committed,
                "sparse write-only clear commits");
        }
        LockFreeHashMapPoolStats state = {};
        check(writes.poolStats(state).m_status == LockFreeHashMapOk && state.capacity == 64 &&
            state.peakBudget == 64 && state.successfulGrowCount == 0 && writes.size() == 1 &&
            !writes.contains(LockFreeHashMapTestKey(4095)) && writes.value(LockFreeHashMapTestKey(4096)) == 4096,
            "write-only clear reuses old slots without read-side assistance");
    }
    check(capacityOk, "sparse clear reuses the initial pool without transient growth");
}