#include "LockFreeHashMapTests.h"
#include "LockFreeHashMapTestState.h"
#include <array>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>

std::atomic<bool> LockFreeHashMapOnceEqual::s_throw(false);
std::atomic<int> LockFreeHashMapOnceEqual::s_calls(0);
std::atomic<size_t> LockFreeHashMapStringTestHash::s_calls(0);
std::atomic<bool> LockFreeHashMapStringTestEqual::s_throw(false);

size_t LockFreeHashMapStringTestHash::operator()(const std::string& key) const
{
    (void)key;
    s_calls.fetch_add(1);
    return 0;
}

bool LockFreeHashMapStringTestEqual::operator()(const std::string& left, const std::string& right) const
{
    if (s_throw.load())
    {
        throw 72;
    }
    return left == right;
}

bool LockFreeHashMapOnceEqual::operator()(int left, int right) const
{
    s_calls.fetch_add(1);
    if (s_throw.exchange(false))
    {
        throw std::runtime_error("one equality failure");
    }
    return left == right;
}

void LockFreeHashMapTestAccess::sequence(LockFreeHashMap<int, int>& map, uint64_t value)
{
    LockFreeHashMapTestState::sequence(map).store(value);
    LockFreeHashMap<int, int>::Storage& storage = LockFreeHashMapTestState::storage(map);
    for (size_t i = 0; i < storage.epoch()->count(); ++i)
    {
        LockFreeHashMapEpochRecord* record = storage.epoch()->record(i);
        record->m_versionNext = 0;
        record->m_versionEnd = 0;
    }
}

void LockFreeHashMapTestAccess::historySequence(LockFreeHashMap<int, int, LockFreeHashMapCollisionHash>& map, uint64_t value)
{
    LockFreeHashMapTestState::historySequence(map).store(value);
}

void LockFreeHashMapTestAccess::countOptimizations()
{
    // 新代第一笔可能是本记录替其他记录删除条目，旧代极值不能进入新代的加减或触发溢出回退。
    LockFreeHashMapConfig counter;
    counter.setProtectionRecordCount(2);
    LockFreeHashMap<int, int> fresh(counter);
    if (fresh.status() != LockFreeHashMapOk)
    {
        LockFreeHashMapTests::check(false, "counter fixture initialization");
        return;
    }
    LockFreeHashMapEpoch* domain = LockFreeHashMapTestState::storage(fresh).epoch();
    LockFreeHashMapEpochRecord& plus = *domain->record(0);
    LockFreeHashMapEpochRecord& minus = *domain->record(1);
    plus.m_countDelta.store((std::numeric_limits<int64_t>::max)());
    minus.m_countDelta.store((std::numeric_limits<int64_t>::min)());
    const uint64_t active = LockFreeHashMapTestState::generation(fresh).load();
    LockFreeHashMapTestState::account(fresh, plus, active, 1);
    LockFreeHashMapTests::check(plus.m_countGeneration.load() == active && plus.m_countDelta.load() == 1 &&
        fresh.count() == 1, "first positive delta ignores the preceding generation");
    LockFreeHashMapTestState::account(fresh, minus, active, -1);
    LockFreeHashMapTests::check(minus.m_countGeneration.load() == active && minus.m_countDelta.load() == -1 &&
        LockFreeHashMapTestState::countValid(fresh).load() && fresh.count() == 0,
        "first negative delta ignores the preceding generation");

    LockFreeHashMap<int, int> map;
    LockFreeHashMapTests::check(map.set(1, 10), "sharded count fixture");
    LockFreeHashMapEpochRecord& record = *LockFreeHashMapTestState::storage(map).epoch()->record(0);
    record.m_countGeneration.store(LockFreeHashMapTestState::generation(map).load());
    record.m_countDelta.store((std::numeric_limits<int64_t>::max)());
    LockFreeHashMapTestState::account(map, record, LockFreeHashMapTestState::generation(map).load(), 1);
    LockFreeHashMapTests::check(!LockFreeHashMapTestState::countValid(map).load() && map.count() == 1,
        "sharded count overflow falls back to protected traversal");
    // 外部静止时覆盖两个分片，故意制造相加越界，回退值必须来自真实键。
    LockFreeHashMapConfig sumConfig;
    sumConfig.setProtectionRecordCount(2);
    LockFreeHashMap<int, int> sums(sumConfig);
    LockFreeHashMapTests::check(sums.set(2, 7), "combined count fixture");
    LockFreeHashMapEpochRecord& low = *LockFreeHashMapTestState::storage(sums).epoch()->record(0);
    LockFreeHashMapEpochRecord& high = *LockFreeHashMapTestState::storage(sums).epoch()->record(1);
    const uint64_t generation = LockFreeHashMapTestState::generation(sums).load();
    low.m_countGeneration.store(generation);
    high.m_countGeneration.store(generation);
    // 模拟分片跨过多轮插删造成的高估，三种导出都只能按预算预留并交付真实条目。
    low.m_countDelta.store(65536);
    high.m_countDelta.store(0);
    LockFreeHashMapPoolStats stats = {};
    LockFreeHashMapTests::check(sums.poolStats(stats).m_status == LockFreeHashMapOk && stats.budget == 64,
        "single entry export fixture uses the default budget");
    // 标准库允许 reserve 向上取整，使用相同元素类型和预算创建独立参照。
    std::vector<int> singles;
    std::vector<std::pair<int, int>> tuples;
    singles.reserve(stats.budget);
    tuples.reserve(stats.budget);
    const std::vector<int> keys = sums.keys();
    const std::vector<int> values = sums.values();
    const std::vector<std::pair<int, int>> pairs = sums.toVector();
    LockFreeHashMapTests::check(sums.count() == 65536 && keys.size() == 1 && keys.front() == 2 &&
        values.size() == 1 && values.front() == 7 && pairs.size() == 1 && pairs.front() == std::make_pair(2, 7) &&
        keys.capacity() == singles.capacity() && values.capacity() == singles.capacity() &&
        pairs.capacity() == tuples.capacity(),
        "export reservation is bounded despite inflated accounting");
    low.m_countDelta.store(0);
    LockFreeHashMapTests::check(sums.count() == 0 && sums.keys() == keys && sums.values() == values && sums.toVector() == pairs,
        "small reservation never truncates an export");
    low.m_countDelta.store((std::numeric_limits<int64_t>::max)());
    high.m_countDelta.store(1);
    LockFreeHashMapTests::check(sums.count() == 1, "positive aggregate overflow uses traversal");
    low.m_countDelta.store((std::numeric_limits<int64_t>::min)());
    high.m_countDelta.store(-1);
    LockFreeHashMapTests::check(sums.count() == 1, "negative aggregate overflow uses traversal");
    if (sizeof(size_t) == 4)
    {
        low.m_countDelta.store(INT64_C(4294967296));
        high.m_countDelta.store(0);
        LockFreeHashMapTests::check(LockFreeHashMapTestState::countValid(sums).load() && sums.count() == 1, "narrow size overflow uses traversal");
    }
    low.m_countDelta.store((std::numeric_limits<int64_t>::min)());
    LockFreeHashMapTestState::account(sums, low, generation, -1);
    LockFreeHashMapTests::check(!LockFreeHashMapTestState::countValid(sums).load() && sums.count() == 1,
        "negative shard overflow invalidates compact accounting");
    // 保持分片有效，用独立记录模拟旧代写者迟到的计数，避免遍历回退掩盖错误。
    LockFreeHashMap<int, int> live;
    const uint64_t previous = LockFreeHashMapTestState::generation(live).load();
    LockFreeHashMapEpochGuard writer(LockFreeHashMapTestState::storage(live).epoch());
    LockFreeHashMapTests::check(writer.record() != nullptr, "late writer owns a separate record");
    live.clear();
    LockFreeHashMapTests::check(live.set(2, 20) && live.count() == 1, "publish in new generation");
    LockFreeHashMapTestState::account(live, *writer.record(), previous, -1);
    LockFreeHashMapTests::check(LockFreeHashMapTestState::countValid(live).load() &&
        live.count() == 1 && live.value(2) == 20, "late old-generation accounting leaves new keys unchanged");
    map.clearAndFreeMemory();
    LockFreeHashMapPoolConfig config;
    LockFreeHashMapTests::check(map.configurePool(config).m_status == LockFreeHashMapOk &&
        LockFreeHashMapTestState::countValid(map).load() && map.count() == 0,
        "quiescent pool reconfiguration restores compact accounting");
}

void LockFreeHashMapTestAccess::staggeredSweep()
{
    LockFreeHashMapConfig config;
    config.setBucketCount(8);
    config.setProtectionRecordCount(8);
    LockFreeHashMap<int, int> map(config);
    LockFreeHashMapTests::check(map.status() == LockFreeHashMapOk && map.bucketCount() == 8,
        "staggered sweep fixture");
    LockFreeHashMapEpoch* domain = LockFreeHashMapTestState::storage(map).epoch();
    const size_t previous = LockFreeHashMapEpoch::hint();
    size_t tail = 0;
    unsigned int starts = 0;
    for (size_t i = 0; i < domain->count(); ++i)
    {
        const size_t offset = domain->record(i)->m_sweepOffset & 7;
        starts |= 1u << offset;
        if (offset == 7)
        {
            tail = i;
        }
    }
    LockFreeHashMapTests::check(starts == 255 && tail != 0, "eight records have eight distinct starting buckets");

    // 默认整数散列下，键 11、0、5 分别占桶 7、0、6。键 1 留在桶 4，重复插入不会顺路摘除标记。
    LockFreeHashMapEpoch::remember(0);
    LockFreeHashMapTests::check(map.set(1, 10) && map.set(11, 110) && map.set(0, 0) && map.set(5, 50) &&
        map.erase(11) && map.erase(0) && map.erase(5) && map.retainedNodeCount() == 4,
        "three marked heads await a safe epoch");
    domain->advance();
    LockFreeHashMapEpoch::remember(tail);
    uint64_t token = LockFreeHashMapTestState::sweepToken(map);
    LockFreeHashMapTests::check(token != 0, "pending deletion before the first sweep");
    for (size_t step = 1; step <= 16; ++step)
    {
        for (size_t i = 0; i < 64; ++i)
        {
            LockFreeHashMapTests::check(map.tryInsert(1, 20).m_status == LockFreeHashMapExists,
                "only duplicate insertions advance the selected record");
        }
        const size_t retained = (step == 1 ? 3 : (step < 8 ? 2 : 1)) + (step > 2 && step < 10 ? 1 : 0);
        LockFreeHashMapTests::check(map.retainedNodeCount() == retained &&
            domain->record(tail)->m_sweep.m_bucket == (step & 7),
            "physical wrap does not restart the logical sweep");
        if (step == 2)
        {
            // 另一条记录在已扫过的桶 0 发出新请求。第一轮不能确认它，下一轮才会再次访问桶 0。
            LockFreeHashMapEpoch::remember(0);
            LockFreeHashMapTests::check(map.set(0, 100) && map.erase(0), "newer deletion in a visited bucket");
            const uint64_t newer = LockFreeHashMapTestState::sweepToken(map);
            LockFreeHashMapTests::check(newer != 0 && newer != token, "new deletion has its own request");
            token = newer;
            LockFreeHashMapEpoch::remember(tail);
        }
        LockFreeHashMapTests::check(LockFreeHashMapTestState::sweepToken(map) == (step == 16 ? 0 : token),
            "only the matching full round confirms the current request");
    }
    LockFreeHashMapTests::check(map.size() == 1 && map.value(1) == 10 && !map.contains(11) &&
        !map.contains(0) && !map.contains(5), "only the original live key survives both rounds");

    // 显式维护先扫六个桶，接着一次扫四个桶，剩余预算必须从首桶开始新一轮。
    LockFreeHashMapTests::check(map.set(11, 110) && map.erase(11), "mark last bucket for a partial maintenance pass");
    domain->advance();
    LockFreeHashMapTests::check(map.maintain(6).m_status == LockFreeHashMapOk && map.retainedNodeCount() == 2,
        "partial maintenance preserves an unvisited marked head");
    LockFreeHashMapTests::check(map.set(0, 100) && map.erase(0), "mark first bucket after partial maintenance");
    domain->advance();
    token = LockFreeHashMapTestState::sweepToken(map);
    LockFreeHashMapTests::check(token != 0 && map.maintain(4).m_status == LockFreeHashMapOk &&
        map.retainedNodeCount() == 1 && LockFreeHashMapTestState::sweepToken(map) == token,
        "cross-boundary maintenance reclaims both heads without confirming a partial round");
    LockFreeHashMapTests::check(map.maintain(5).m_status == LockFreeHashMapOk &&
        LockFreeHashMapTestState::sweepToken(map) == token && map.maintain(1).m_status == LockFreeHashMapOk &&
        LockFreeHashMapTestState::sweepToken(map) == 0 && map.value(1) == 10,
        "remaining budget was applied to the start of the next round");
    LockFreeHashMapEpoch::remember(previous);
}

void LockFreeHashMapTestAccess::recoveryHints()
{
    // 满池同桶复用只摘本桶，换桶必须回退到整表。读者退出前不能复用旧值。
    LockFreeHashMapConfig tiny;
    tiny.setBucketCount(8);
    tiny.setProtectionRecordCount(2);
    tiny.setInitialCapacity(1);
    tiny.setMaximumCapacity(1);
    LockFreeHashMap<int, int> reuse(tiny);
    LockFreeHashMapTests::check(reuse.set(1, 10) && reuse.erase(1), "fill and mark the sole slot");
    const uint64_t pending = LockFreeHashMapTestState::sweepToken(reuse);
    LockFreeHashMapTests::check(pending != 0 && reuse.set(1, 11) && reuse.value(1) == 11 &&
        LockFreeHashMapTestState::sweepToken(reuse) == pending && reuse.retainedNodeCount() == 1,
        "local recovery does not confirm a global sweep");
    LockFreeHashMapTests::check(reuse.erase(1) && reuse.set(0, 13) && !reuse.contains(1) &&
        reuse.value(0) == 13 && LockFreeHashMapTestState::sweepToken(reuse) == 0,
        "a different bucket recovers through a complete sweep");
    {
        LockFreeHashMapEpochGuard pinned(LockFreeHashMapTestState::storage(reuse).epoch());
        LockFreeHashMapTests::check(pinned.record() != nullptr && reuse.erase(0), "pin before deleting the sole slot");
        const LockFreeHashMapResult denied = reuse.trySet(0, 14);
        LockFreeHashMapTests::check(denied.m_status == LockFreeHashMapCapacityLimit && !denied.m_committed &&
            !reuse.contains(0), "local recovery respects a protected retirement");
    }
    LockFreeHashMapTests::check(reuse.set(0, 15) && reuse.maintain(8).m_status == LockFreeHashMapOk &&
        reuse.value(0) == 15 && reuse.retainedNodeCount() == 1, "reuse after the protected reader leaves");

    // 清空后本桶重写也应先尝试局部回收，保留另一个桶尚未处理的删除请求。
    LockFreeHashMapConfig twoSlots = tiny;
    twoSlots.setMaximumCapacity(2);
    twoSlots.setInitialCapacity(2);
    LockFreeHashMap<int, int> cleared(twoSlots);
    LockFreeHashMapTests::check(cleared.set(0, 10) && cleared.set(1, 11) && cleared.erase(0) &&
        cleared.tryClear().m_committed, "clear two full buckets after marking the other one");
    const uint64_t other = LockFreeHashMapTestState::sweepToken(cleared);
    LockFreeHashMapTests::check(other != 0 && cleared.set(1, 21) && cleared.retainedNodeCount() == 2 &&
        LockFreeHashMapTestState::sweepToken(cleared) == other && cleared.value(1) == 21 && !cleared.contains(0),
        "local recovery following clear leaves the other bucket pending");
    LockFreeHashMapTests::check(cleared.maintain(8).m_status == LockFreeHashMapOk &&
        LockFreeHashMapTestState::sweepToken(cleared) == 0 && cleared.retainedNodeCount() == 1 &&
        cleared.value(1) == 21 && cleared.size() == 1, "full sweep confirms cross-generation cleanup");

    // 无已分配容量时清空并维护，再按需增长，不能误删新代节点。
    tiny.setInitialCapacity(0);
    LockFreeHashMap<int, int> vacant(tiny);
    LockFreeHashMapTests::check(vacant.tryClear().m_committed && vacant.maintain(8).m_status == LockFreeHashMapOk &&
        vacant.retainedNodeCount() == 0 && vacant.set(0, 71) && vacant.maintain(1).m_status == LockFreeHashMapOk &&
        vacant.value(0) == 71, "an empty sweep leaves subsequent growth visible");

    // 单条保护记录下没有并发借槽，保留最后一槽作为写候选，交替覆盖首尾位图字。
    LockFreeHashMapConfig config;
    config.setProtectionRecordCount(1);
    config.setInitialCapacity(2049);
    config.setMaximumCapacity(2049);
    config.setDirectoryCapacity(1);
    config.setBucketCount(4096);
    LockFreeHashMap<int, int> map(config);
    for (int i = 0; i < 2048; ++i)
    {
        LockFreeHashMapTests::check(map.insert(i, i), "populate all but one slot of a large block");
    }
    for (int i = 0; i < 128; ++i)
    {
        const int key = (i & 1) == 0 ? 0 : 2047;
        LockFreeHashMapTests::check(map.set(key, i + 1) && map.value(key) == i + 1,
            "reuse the latest safe retirement without exceeding capacity");
    }
    LockFreeHashMapPoolStats stats;
    LockFreeHashMapTests::check(map.maintain(4096).m_status == LockFreeHashMapOk &&
        map.poolStats(stats).m_status == LockFreeHashMapOk && stats.occupied == 2048 && stats.retired == 0 &&
        stats.capacity == 2049 && stats.successfulGrowCount == 0 && map.size() == 2048 && map.value(1024) == 1024,
        "single-record pressure leaves no retired slots or unexpected growth");

    // 空表重配不能消耗最后的有效代次，显式清空才会关闭后续写入。
    LockFreeHashMap<int, int> edge;
    const uint64_t last = (std::numeric_limits<uint64_t>::max)();
    LockFreeHashMapTestState::generation(edge).store(last);
    LockFreeHashMapPoolConfig replacement;
    LockFreeHashMapTests::check(edge.configurePool(replacement).m_status == LockFreeHashMapOk &&
        LockFreeHashMapTestState::generation(edge).load() == last && edge.set(2, 7) && edge.value(2) == 7,
        "empty pool replacement preserves the last writable generation");
    const LockFreeHashMapResult finalClear = edge.tryClear();
    LockFreeHashMapTests::check(finalClear.m_committed && finalClear.m_status == LockFreeHashMapVersionExhausted &&
        edge.empty() && !edge.set(2, 9), "explicit clear exhausts the last generation exactly once");

    // 每批一个槽，强制目录连续增长并检查策略只看已发布容量。
    LockFreeHashMapConfig unit;
    unit.setProtectionRecordCount(1);
    unit.setDirectoryCapacity(257);
    unit.setInitialCapacity(1);
    unit.setMaximumCapacity(257);
    size_t calls = 0;
    bool exact = true;
    unit.setGrowPolicy([&](const LockFreeHashMapGrowContext& context) -> size_t
    {
        exact = exact && context.currentCapacity == calls + 1 && context.successfulGrowCount == calls;
        ++calls;
        return 1;
    });
    LockFreeHashMap<int, int> growing(unit);
    for (int i = 0; i < 257; ++i)
    {
        LockFreeHashMapTests::check(growing.set(i, i + 1) && growing.value(i) == i + 1,
            "continuous one-slot growth retains every published value");
    }
    LockFreeHashMapTests::check(exact && calls == 256 && growing.poolStats(stats).m_status == LockFreeHashMapOk &&
        stats.blockCount == 257 && stats.capacity == 257 && stats.occupied == 257 && growing.size() == 257,
        "growth reuses a complete directory observation without counting unpublished capacity");

    // 全碰撞下查找第二个键只需一次相等比较，不应为没有退役历史的扩容重复比较。
    LockFreeHashMapConfig grow;
    grow.setInitialCapacity(1);
    grow.setMaximumCapacity(2);
    grow.setBucketCount(1);
    LockFreeHashMap<int, int, LockFreeHashMapCollisionHash, LockFreeHashMapOnceEqual> pair(grow);
    LockFreeHashMapTests::check(pair.insert(1, 10), "fill first slot before growth");
    LockFreeHashMapOnceEqual::s_calls.store(0);
    LockFreeHashMapTests::check(pair.insert(2, 20) && LockFreeHashMapOnceEqual::s_calls.load() == 1 &&
        pair.value(1) == 10 && pair.value(2) == 20, "no duplicate search on first growth");

    // 退役历史不能代替真实退役位，清空位图后扩容只允许发生一次完整定位。
    grow.setInitialCapacity(2);
    grow.setMaximumCapacity(3);
    grow.setProtectionRecordCount(1);
    LockFreeHashMap<int, int, LockFreeHashMapCollisionHash, LockFreeHashMapOnceEqual> reused(grow);
    LockFreeHashMapTests::check(reused.set(1, 10) && reused.set(1, 11) && reused.maintain(1).m_status == LockFreeHashMapOk &&
        reused.set(2, 22) && reused.poolStats(stats).m_status == LockFreeHashMapOk && stats.retired == 0 &&
        stats.occupied == 2 && stats.capacity == 2, "fill a block with retirement history but no pending bit");
    LockFreeHashMapOnceEqual::s_calls.store(0);
    LockFreeHashMapTests::check(reused.insert(3, 33) && LockFreeHashMapOnceEqual::s_calls.load() == 2 &&
        reused.value(1) == 11 && reused.value(2) == 22 && reused.value(3) == 33,
        "empty retirement bitmap does not cause a redundant growth lookup");

    // 硬上限且无清理请求，不应为了空扫而推进代际。
    grow.setMaximumCapacity(2);
    LockFreeHashMap<int, int> full(grow);
    LockFreeHashMapTests::check(full.set(1, 1) && full.set(2, 2), "fill a hard limited table");
    LockFreeHashMapEpoch* epoch = LockFreeHashMapTestState::storage(full).epoch();
    const uint64_t before = epoch->current();
    const LockFreeHashMapResult refused = full.tryInsert(3, 3);
    LockFreeHashMapTests::check(refused.m_status == LockFreeHashMapCapacityLimit && !refused.m_committed &&
        epoch->current() == before && full.size() == 2, "no empty pressure pass at the hard limit");

    // 最后一字仅有一位有效。分别检查全空、密集、稀疏和末尾单槽的统计。
    LockFreeHashMapConfig tail;
    tail.setInitialCapacity(129);
    tail.setMaximumCapacity(129);
    tail.setBucketCount(256);
    LockFreeHashMap<int, int> sparse(tail);
    LockFreeHashMapTests::check(sparse.poolStats(stats).m_status == LockFreeHashMapOk && stats.capacity == 129 &&
        stats.occupied == 0 && stats.keyNodes == 0 && stats.retired == 0, "skip empty words and sealed tail bits");
    for (int i = 0; i < 129; ++i)
    {
        LockFreeHashMapTests::check(sparse.set(i, i + 1), "fill two full words and the last valid bit");
    }
    LockFreeHashMapTests::check(sparse.poolStats(stats).m_status == LockFreeHashMapOk && stats.keyNodes == 129 &&
        stats.occupied == 129 && stats.retired == 0 && stats.valueVersions == 0, "dense statistics include the valid tail");
    for (int i = 0; i < 128; ++i)
    {
        if (i != 31 && i != 66)
        {
            LockFreeHashMapTests::check(sparse.erase(i), "make sparse occupied words");
        }
    }
    LockFreeHashMapTests::check(sparse.maintain(256).m_status == LockFreeHashMapOk && sparse.maintain(256).m_status == LockFreeHashMapOk &&
        sparse.poolStats(stats).m_status == LockFreeHashMapOk && stats.keyNodes == 3 && stats.occupied == 3 &&
        stats.retired == 0 && stats.reusableFree == 126 && sparse.value(31) == 32 && sparse.value(66) == 67 && sparse.value(128) == 129,
        "sparse statistics exclude empty cached slots and invalid tail bits");

    // 在回调中保持旧读者，删除全碰撞桶头，然后反复替换第一条活记录。
    LockFreeHashMapConfig single;
    single.setBucketCount(1);
    single.setLookupCacheCapacity(0);
    single.setInitialCapacity(192);
    LockFreeHashMap<int, int> chain(single);
    LockFreeHashMapTests::check(chain.set(1, 11) && chain.set(2, 22), "prepare a pinned prefix");
    bool entered = false;
    const LockFreeHashMapResult visit = chain.forEachResult([&](const int& key, const int& value)
    {
        if (key != 2)
        {
            return;
        }
        entered = true;
        LockFreeHashMapTests::check(chain.erase(2), "mark head under an earlier reader");
        for (int i = 0; i < 128; ++i)
        {
            LockFreeHashMapTests::check(chain.set(1, 100 + i), "replace successor while reader remains pinned");
        }
        LockFreeHashMapTests::check(key == 2 && value == 22 && chain.poolStats(stats).m_status == LockFreeHashMapOk &&
            stats.retired == 129 && stats.occupied == 130 && chain.value(1) == 227 && !chain.contains(2),
            "all replaced nodes retire without invalidating a pinned reference");
    });
    LockFreeHashMapTests::check(entered && visit.m_status == LockFreeHashMapOk && chain.size() == 1 &&
        chain.maintain(3).m_status == LockFreeHashMapOk && chain.retainedNodeCount() == 1 && chain.value(1) == 227,
        "a single maintenance pass reclaims the retired prefix after reader exit");
}

void LockFreeHashMapTestAccess::cachePatterns()
{
    // 仅禁止复制默认构造的对象。命中时下标转换应直接给默认对象赋值。
    struct ProxyValue
    {
        int m_value;
        explicit ProxyValue(int value = 0) : m_value(value) {}
        ProxyValue(const ProxyValue& other) : m_value(other.m_value)
        {
            if (m_value == 0)
            {
                throw 70;
            }
        }
        ProxyValue& operator=(const ProxyValue& other) = default;
    };
    LockFreeHashMap<int, ProxyValue> proxies;
    LockFreeHashMapTests::check(proxies.set(1, ProxyValue(19)), "prepare a proxy value with a noncopyable default");
    const ProxyValue converted = proxies[1];
    LockFreeHashMapTests::check(converted.m_value == 19 && proxies[2].value(ProxyValue(31)).m_value == 31,
        "implicit proxy conversion avoids copying a default and preserves explicit fallback");

    // 不允许通过 memcpy 丢弃 volatile，回表读取时仍须保留限定类型的赋值语义。
    LockFreeHashMap<int, volatile int> qualified;
    volatile int source = 37;
    volatile int result = 0;
    LockFreeHashMapPoolStats stats;
    LockFreeHashMapTests::check(qualified.set(1, source) && qualified.get(1, result) && result == 37 &&
        qualified.poolStats(stats).m_status == LockFreeHashMapOk && stats.lookupCacheEntries == 0,
        "volatile value bypasses integer snapshot storage");
    LockFreeHashMap<int, volatile int>::Snapshot owned;
    LockFreeHashMapTests::check(qualified.take(1, owned).m_committed && owned.m_value && *owned.m_value == 37 &&
        qualified.empty(), "qualified snapshot owns the removed value");
    LockFreeHashMapConfig tiny;
    tiny.setLookupCacheCapacity(2);
    LockFreeHashMap<bool, int> flags(tiny);
    tiny.setLookupCacheCapacity(256);
    LockFreeHashMap<unsigned char, int> bytes(tiny);
    LockFreeHashMapTests::check(flags.poolStats(stats).m_status == LockFreeHashMapOk && stats.lookupCacheEntries == 2 &&
        bytes.poolStats(stats).m_status == LockFreeHashMapOk && stats.lookupCacheEntries == 256,
        "right-size integer caches for small key domains");

    LockFreeHashMapValueCache<uint32_t, int, std::equal_to<uint32_t>> pages;
    LockFreeHashMapValueCache<uint64_t, int, std::equal_to<uint64_t>> halves;
    std::atomic<uint64_t> generation(1);
    LockFreeHashMapTests::check(pages.initialize(4096) == LockFreeHashMapOk && halves.initialize(4096) == LockFreeHashMapOk,
        "create independent stride fixtures");
    for (int i = 0; i < 256; ++i)
    {
        const uint32_t page = static_cast<uint32_t>(i) * 4096;
        const uint64_t wide = static_cast<uint64_t>(i) * UINT64_C(0x100000001);
        pages.invalidate(page, i + 1);
        pages.publish(page, i, 1, i + 1);
        halves.invalidate(wide, i + 1);
        halves.publish(wide, i, 1, i + 1);
    }
    for (int i = 0; i < 256; ++i)
    {
        int first = -1;
        int second = -1;
        LockFreeHashMapTests::check(pages.lookup(static_cast<uint32_t>(i) * 4096, generation, &first) && first == i &&
            halves.lookup(static_cast<uint64_t>(i) * UINT64_C(0x100000001), generation, &second) && second == i,
            "stride and repeated-half keys retain distinct complete cache entries");
    }
}

void LockFreeHashMapTestAccess::optimizations()
{
    staggeredSweep();
    recoveryHints();
    cachePatterns();
    countOptimizations();
    readOptimizations();
    {
        LockFreeHashMapConfig one;
        one.setBucketCount(1);
        one.setProtectionRecordCount(1);
        LockFreeHashMap<int, int> chain(one);
        LockFreeHashMapTests::check(chain.set(1, 11) && chain.set(2, 22) && chain.erase(2) &&
            LockFreeHashMapTestState::sweepToken(chain) != 0 && chain.set(3, 33),
            "single bucket delete schedules a sweep before new head publication");
        for (size_t i = 0; i < 64; ++i)
        {
            LockFreeHashMapTests::check(chain.tryInsert(3, 44).m_status == LockFreeHashMapExists, "existing head is retained");
        }
        LockFreeHashMapTests::check(LockFreeHashMapTestState::sweepToken(chain) == 0 &&
            chain.size() == 2 && chain.value(1) == 11 && chain.value(3) == 33 && !chain.contains(2),
            "complete single bucket sweep confirms the old request");
    }
    {
        LockFreeHashMapConfig two;
        two.setBucketCount(2);
        two.setProtectionRecordCount(1);
        LockFreeHashMap<int, int> chain(two);
        LockFreeHashMapTests::check(chain.set(1, 11) && chain.set(3, 33) && chain.erase(3) && chain.set(5, 55),
            "two bucket maintenance fixture");
        const uint64_t request = LockFreeHashMapTestState::sweepToken(chain);
        LockFreeHashMapTests::check(request != 0, "two bucket request registered");
        for (size_t i = 0; i < 124; ++i)
        {
            LockFreeHashMapTests::check(chain.tryInsert(5, 66).m_status == LockFreeHashMapExists,
                "duplicate insert preserves new head during segmented sweep");
            if (i == 59)
            {
                LockFreeHashMapTests::check(LockFreeHashMapTestState::sweepToken(chain) == request,
                    "first bucket alone cannot confirm the whole table");
            }
        }
        LockFreeHashMapTests::check(LockFreeHashMapTestState::sweepToken(chain) == 0 &&
            chain.size() == 2 && chain.value(1) == 11 && chain.value(5) == 55 && !chain.contains(3),
            "two bucket sweep confirms after the second segment");
    }
    {
        LockFreeHashMapConfig limited;
        limited.setProtectionRecordCount(1);
        limited.setInitialCapacity(1);
        limited.setMaximumCapacity(1);
        LockFreeHashMap<int, int> last(limited);
        LockFreeHashMapTests::check(last.set(1, 10), "version reservation pressure fixture");
        sequence(last, (std::numeric_limits<uint64_t>::max)() - 1);
        for (size_t i = 0; i < 257; ++i)
        {
            const LockFreeHashMapResult full = last.tryInsert(2, 20);
            LockFreeHashMapTests::check(!full.m_committed && full.m_status == LockFreeHashMapCapacityLimit,
                "no slot means no issued version");
        }
        last.clearAndFreeMemory();
        LockFreeHashMap<int, int>::Snapshot snapshot;
        LockFreeHashMapTests::check(last.insertIfAbsent(2, 20, snapshot).m_committed && snapshot.m_value &&
            *snapshot.m_value == 20 && snapshot.m_version.m_sequence == (std::numeric_limits<uint64_t>::max)() &&
            last.tryInsert(3, 30).m_status == LockFreeHashMapVersionExhausted,
            "final unused version is issued once after capacity becomes available");
    }
    LockFreeHashMap<bool, bool> flags;
    LockFreeHashMap<unsigned char, unsigned short> subword;
    // 让初值与期望相反，并双向验证覆盖，不能沿用上次输出蒙混过关。
    bool flag = true;
    unsigned short shortValue = 0;
    LockFreeHashMapTests::check(flags.set(true, false) && flags.get(true, flag) && !flag &&
        flags.set(true, true) && flags.get(true, flag) && flag &&
        subword.set(0xa5, 0xc3d2) && subword.get(0xa5, shortValue) && shortValue == 0xc3d2,
        "boolean and subword copies preserve complete values");
    LockFreeHashMap<int, int, LockFreeHashMapCollisionHash, LockFreeHashMapModuloEqual> equivalent(1);
    LockFreeHashMapTests::check(equivalent.set(1, 10) && equivalent.set(11, 20) &&
        equivalent.size() == 1 && equivalent.value(21) == 20,
        "custom equivalent keys remain one entry without scalar cache bypass");
    LockFreeHashMap<int, int, LockFreeHashMapCollisionHash, LockFreeHashMapOnceEqual> throwing(1);
    bool prepared = throwing.set(1, 10) && throwing.set(2, 20);
    LockFreeHashMapTests::check(prepared, "one-shot equality fixture contains both colliding keys");
    LockFreeHashMapOnceEqual::s_calls.store(0);
    LockFreeHashMapOnceEqual::s_throw.store(true);
    LockFreeHashMapResult failed = throwing.trySet(1, 99);
    bool stopped = LockFreeHashMapOnceEqual::s_calls.load() == 1;
    LockFreeHashMapTests::check(stopped && failed.m_status == LockFreeHashMapUserException && !failed.m_committed &&
        throwing.value(1) == 10, "one-shot search exception is propagated without hidden retry");
#ifndef LOCKFREEHASHMAP_TEST_SINGLE_THREAD
    pausedGet();
    sharedContention();
#endif
}

std::atomic<int> LockFreeHashMapReadPayload::s_live(0);
std::atomic<int> LockFreeHashMapReadPayload::s_copies(0);
std::atomic<bool> LockFreeHashMapReadPayload::s_throwCopy(false);
std::atomic<int> LockFreeHashMapReadPayload::s_assignments(0);
std::atomic<bool> LockFreeHashMapReadPayload::s_pause(false);
std::atomic<bool> LockFreeHashMapReadPayload::s_throw(false);
std::atomic<bool> LockFreeHashMapReadPayload::s_entered(false);
std::atomic<bool> LockFreeHashMapReadPayload::s_resume(false);

LockFreeHashMapReadPayload::LockFreeHashMapReadPayload(int value) :
m_value(value)
{
    s_live.fetch_add(1);
}

LockFreeHashMapReadPayload::LockFreeHashMapReadPayload(const LockFreeHashMapReadPayload& other) :
m_value(other.m_value)
{
    s_copies.fetch_add(1);
    if (s_throwCopy.load())
    {
        throw std::runtime_error("injected read payload copy");
    }
    s_live.fetch_add(1);
}

LockFreeHashMapReadPayload& LockFreeHashMapReadPayload::operator=(const LockFreeHashMapReadPayload& other)
{
    s_assignments.fetch_add(1);
    if (s_throw.exchange(false))
    {
        throw std::runtime_error("one output assignment failure");
    }
    if (s_pause.exchange(false))
    {
        s_entered.store(true);
        if (!LockFreeHashMapTests::wait(s_resume, 10000))
        {
            throw std::runtime_error("paused output assignment timeout");
        }
    }
    m_value = other.m_value;
    return *this;
}

LockFreeHashMapReadPayload::~LockFreeHashMapReadPayload()
{
    s_live.fetch_sub(1);
}

LockFreeHashMapMoveCallback::LockFreeHashMapMoveCallback(int& calls, bool throwOnMove) :
m_calls(&calls), m_throwOnMove(throwOnMove)
{

}

LockFreeHashMapMoveCallback::LockFreeHashMapMoveCallback(LockFreeHashMapMoveCallback&& other) :
m_calls(other.m_calls), m_throwOnMove(other.m_throwOnMove)
{
    if (m_throwOnMove)
    {
        throw std::runtime_error("injected callback move");
    }
    other.m_calls = nullptr;
}

void LockFreeHashMapMoveCallback::operator()(const int& key, const LockFreeHashMapReadPayload& value) const
{
    (void)key;
    (void)value;
    if (m_calls != nullptr)
    {
        ++*m_calls;
    }
}

bool LockFreeHashMapModuloEqual::operator()(int left, int right) const
{
    return left % 10 == right % 10;
}

void LockFreeHashMapTestAccess::ignoreReadPayload(const int& key, const LockFreeHashMapReadPayload& value)
{
    (void)key;
    (void)value;
}

void LockFreeHashMapTestAccess::readOptimizations()
{
    {
        // 即使整数副本已存在，每次查询仍须执行用户哈希并报告其失败，不能静默绕过用户代码。
        LockFreeHashMap<int, int, LockFreeHashMapTestHash> cached;
        int output = -7;
        LockFreeHashMapTests::check(cached.set(7, 42) && cached.get(7, output) && output == 42,
            "custom hash cached read fixture");
        output = -7;
        bool found = false, present = false;
        LockFreeHashMapTestHash::s_fail.store(true);
        try
        {
            found = cached.get(7, output);
            present = cached.contains(7);
        }
        catch (...)
        {
            LockFreeHashMapTestHash::s_fail.store(false);
            throw;
        }
        LockFreeHashMapTestHash::s_fail.store(false);
        LockFreeHashMapTests::check(!found && !present && output == -7 &&
            cached.get(7, output) && output == 42,
            "cached get and contains retain the custom hash exception boundary");
    }
    typedef LockFreeHashMap<int, LockFreeHashMapReadPayload> Map;
    {
        // 独立字符串模型覆盖每个八字节分块及尾部；相同长度逐字节扰动，包含零和高位字节。
        std::map<std::string, int> reference;
        int marker = 1;
        for (size_t length = 0; length <= 80; ++length)
        {
            std::string key(length, '\0');
            for (size_t index = 0; index < length; ++index)
            {
                key[index] = static_cast<char>((length * 13 + index * 29) & 255);
            }
            reference.insert(std::make_pair(key, marker++));
            for (size_t index = 0; index < length; ++index)
            {
                std::string changed(key);
                changed[index] = static_cast<char>(static_cast<unsigned char>(changed[index]) ^ 128);
                reference.insert(std::make_pair(changed, marker++));
            }
        }
        LockFreeHashMapTests::check(reference.size() == 3321, "binary string generator has no unintended duplicate keys");
        LockFreeHashMap<std::string, int> strings;
        for (std::map<std::string, int>::const_iterator item = reference.begin(); item != reference.end(); ++item)
        {
            LockFreeHashMapTests::check(strings.set(item->first, item->second), "binary string model insert");
        }
        for (std::map<std::string, int>::const_iterator item = reference.begin(); item != reference.end(); ++item)
        {
            int output = -1;
            LockFreeHashMapTests::check(strings.get(item->first, output) && output == item->second,
                "binary string model preserves each complete key");
        }
        LockFreeHashMapTests::check(strings.size() == reference.size(), "binary string model exact size");
        LockFreeHashMap<std::string, int>::Snapshot original, taken;
        LockFreeHashMapTests::check(strings.find(std::string(), original).m_status == LockFreeHashMapOk &&
            original.m_value && *original.m_value == 1 &&
            strings.compareExchange(std::string(), original.m_version, 99).m_committed &&
            strings.eraseIf(std::string(), original.m_version).m_status == LockFreeHashMapVersionMismatch &&
            strings.take(std::string(), taken).m_committed && taken.m_value && *taken.m_value == 99,
            "empty string key version replacement and owned take");
        strings.clear();
        int unchanged = -7;
        LockFreeHashMapTests::check(strings.empty() && !strings.get(reference.rbegin()->first, unchanged) && unchanged == -7,
            "binary string clear preserves missed output");
        LockFreeHashMap<std::string, int, LockFreeHashMapStringTestHash> collisions(1);
        LockFreeHashMapStringTestHash::s_calls.store(0);
        for (size_t length = 0; length <= 16; ++length)
        {
            std::string key(length, '\0');
            LockFreeHashMapTests::check(collisions.set(key, static_cast<int>(length)), "custom string collision insertion");
        }
        LockFreeHashMapTests::check(collisions.size() == 17, "custom string collisions retain every key");
        for (size_t length = 0; length <= 16; ++length)
        {
            std::string key(length, '\0');
            int output = -1;
            size_t before = LockFreeHashMapStringTestHash::s_calls.load();
            LockFreeHashMapTests::check(collisions.get(key, output) && output == static_cast<int>(length) &&
                LockFreeHashMapStringTestHash::s_calls.load() == before + 1,
                "custom string hash is invoked exactly once per read");
        }
        LockFreeHashMap<std::string, int, std::hash<std::string>, LockFreeHashMapStringTestEqual> customEqual;
        const std::string key("a\0b", 3);
        LockFreeHashMapTests::check(customEqual.set(key, 17), "custom string equality fixture");
        LockFreeHashMapStringTestEqual::s_throw.store(true);
        bool found = false;
        try
        {
            found = customEqual.get(key, unchanged);
        }
        catch (...)
        {
            LockFreeHashMapStringTestEqual::s_throw.store(false);
            throw;
        }
        LockFreeHashMapStringTestEqual::s_throw.store(false);
        LockFreeHashMapTests::check(!found && unchanged == -7 && customEqual.get(key, unchanged) && unchanged == 17,
            "custom string equality failure preserves output and later recovers");
    }
    {
        LockFreeHashMap<std::string, std::shared_ptr<int>> strings;
        const std::string embedded("a\0b", 3);
        const std::string large(4096, 'x');
        std::shared_ptr<int> expected(new int(37)), output;
        LockFreeHashMapTests::check(strings.set(std::string(), expected) && strings.set(embedded, expected) &&
            strings.set(large, std::shared_ptr<int>()), "standard string hash read fixtures");
        LockFreeHashMapTests::check(strings.get(std::string(), output) && output == expected &&
            strings.get(embedded, output) && output == expected && strings.contains(large) &&
            strings.get(large, output) && !output && !strings.contains("a"),
            "standard string hash preserves empty, embedded-null and long-key identities");
        output = expected;
        strings.clear();
        LockFreeHashMapTests::check(!strings.get(embedded, output) && output == expected && !strings.contains(large),
            "standard string read observes clear and preserves missed output");
    }
    {
        typedef std::array<uint64_t, 64> Payload;
        LockFreeHashMapPoolConfig config;
        config.protectionRecordCount = 1;
        config.lookupCacheCapacity = 0;
        LockFreeHashMap<int, Payload> trivial(8, config);
        Payload input, output;
        for (size_t i = 0; i < input.size(); ++i)
        {
            input[i] = UINT64_C(0x1020304050607080) + i;
        }
        output.fill(17);
        const Payload untouched = output;
        LockFreeHashMapTests::check(trivial.set(1, input), "trivial assignment read fixture");
        bool refused = false;
        // 遍历占住唯一保护记录；只复制字节的读取也必须真实取得保护，不能访问未保护节点。
        LockFreeHashMapResult walked = trivial.forEachResult([&](const int&, const Payload&)
        {
            refused = !trivial.get(1, output) && output == untouched;
        });
        LockFreeHashMapTests::check(walked.m_status == LockFreeHashMapOk && refused,
            "trivial read refuses exhausted protection and preserves every output byte");
        LockFreeHashMapTests::check(trivial.get(1, output) && output == input &&
            !trivial.get(2, output) && output == input,
            "trivial read copies the complete payload and miss preserves it");
        trivial.clear();
        LockFreeHashMapTests::check(trivial.maintain(64).m_status == LockFreeHashMapOk, "payload maintenance succeeds");
        LockFreeHashMapTests::check(output == input && !trivial.contains(1),
            "trivial output owns its bytes after clear and reclamation");
    }
    {
        LockFreeHashMapPoolConfig config;
        config.initialCapacity = 8;
        config.protectionRecordCount = 1;
        config.lookupCacheCapacity = 0;
        LockFreeHashMap<int, std::shared_ptr<int>> shared(8, config);
        std::shared_ptr<int> published(new int(42));
        bool deleted = false, reentered = false;
        LockFreeHashMapTests::check(shared.set(1, published), "shared read reentry fixture");
        // 旧输出的删除器借用本地状态；get 完成旧值释放后它们仍然存活。
        std::shared_ptr<int> output(new int(9), [&](int* old)
        {
            delete old;
            deleted = true;
            reentered = shared.set(2, published) && shared.erase(1);
        });
        LockFreeHashMapTests::check(!shared.get(99, output) && !deleted && *output == 9,
            "missing shared read leaves old ownership untouched");
        LockFreeHashMapTests::check(shared.get(1, output) && output == published && deleted && reentered &&
            !shared.contains(1) && shared.value(2) == published,
            "old shared output releases outside protection and can reenter with one record");
        LockFreeHashMapTests::check(shared.set(3, std::shared_ptr<int>()) && shared.get(3, output) && !output,
            "present null shared value is a successful read");
        LockFreeHashMap<int, std::shared_ptr<int>, std::hash<int>, LockFreeHashMapTestEqual> custom(8, config);
        LockFreeHashMapTests::check(custom.set(1, published), "custom shared comparator fixture");
        output = published;
        bool found = false;
        LockFreeHashMapTestEqual::s_fail.store(true);
        try
        {
            found = custom.get(1, output);
        }
        catch (...)
        {
            LockFreeHashMapTestEqual::s_fail.store(false);
            throw;
        }
        LockFreeHashMapTestEqual::s_fail.store(false);
        LockFreeHashMapTests::check(!found && output == published && custom.contains(1),
            "shared value with custom comparator keeps the generic exception boundary");
    }
    {
        Map map(1);
        LockFreeHashMapPoolConfig config;
        config.lookupCacheCapacity = 0;
        LockFreeHashMapTests::check(map.configurePool(config).m_status == LockFreeHashMapOk &&
            map.set(1, LockFreeHashMapReadPayload(42)), "uncached read fixture ready");
        LockFreeHashMapReadPayload output;
        int copies = LockFreeHashMapReadPayload::s_copies.load();
        int assignments = LockFreeHashMapReadPayload::s_assignments.load();
        LockFreeHashMapReadPayload::s_throwCopy.store(true);
        bool read = map.get(1, output);
        LockFreeHashMapReadPayload::s_throwCopy.store(false);
        LockFreeHashMapTests::check(read && output.m_value == 42 &&
            LockFreeHashMapReadPayload::s_copies.load() == copies &&
            LockFreeHashMapReadPayload::s_assignments.load() == assignments + 1,
            "uncached get assigns once without constructing a temporary value");
        LockFreeHashMapReadPayload::s_throw.store(true);
        LockFreeHashMapTests::check(!map.get(1, output) &&
            LockFreeHashMapReadPayload::s_assignments.load() == assignments + 2 && map.contains(1),
            "uncached get reports assignment failure once and preserves the entry");
        // key、value 为调用期借用，捕获对象只用于注入回调复制失败，不执行输出修改
        auto callback = [output](const int& key, const LockFreeHashMapReadPayload& value)
        {
            (void)key;
            (void)value;
            (void)output;
        };
        LockFreeHashMapReadPayload::s_throwCopy.store(true);
        LockFreeHashMapResult walked = map.forEachResult(callback);
        size_t completed = map.forEach(callback);
        LockFreeHashMapReadPayload::s_throwCopy.store(false);
        LockFreeHashMapTests::check(walked.m_status == LockFreeHashMapUserException &&
            walked.m_count == 0 && completed == 0 && map.contains(1),
            "traversal catches callback copy failure before any invocation");
        // 借用已有 std::function，避免旧标准库复制目标失败时丢失内部申请的内存。
        // 开启目标复制故障后仍应成功，证明引用包装没有偷偷复制目标。
        std::function<void(const int&, const LockFreeHashMapReadPayload&)> ownedCallback(callback);
        copies = LockFreeHashMapReadPayload::s_copies.load();
        LockFreeHashMapReadPayload::s_throwCopy.store(true);
        walked = map.forEachResult(std::ref(ownedCallback));
        completed = map.forEach(std::cref(ownedCallback));
        LockFreeHashMapReadPayload::s_throwCopy.store(false);
        LockFreeHashMapTests::check(walked.m_status == LockFreeHashMapOk && walked.m_count == 1 &&
            completed == 1 && LockFreeHashMapReadPayload::s_copies.load() == copies,
            "reference-wrapped std::function traverses without copying its throwing target");
        int calls = 0;
        LockFreeHashMapMoveCallback movable(calls, false);
        walked = map.forEachResult(std::move(movable));
        LockFreeHashMapMoveCallback legacy(calls, false);
        completed = map.forEach(std::move(legacy));
        LockFreeHashMapTests::check(walked.m_status == LockFreeHashMapOk && walked.m_count == 1 &&
            completed == 1 && calls == 2, "move-only callback works through status and legacy traversal");
        LockFreeHashMapMoveCallback throwing(calls, true);
        walked = map.forEachResult(std::move(throwing));
        LockFreeHashMapMoveCallback throwingLegacy(calls, true);
        completed = map.forEach(std::move(throwingLegacy));
        LockFreeHashMapTests::check(walked.m_status == LockFreeHashMapUserException && walked.m_count == 0 &&
            completed == 0 && calls == 2 && map.contains(1), "callback move failure is caught without invoking or modifying the entry");
        void (*emptyCallback)(const int&, const LockFreeHashMapReadPayload&) = nullptr;
        walked = map.forEachResult(emptyCallback);
        LockFreeHashMapTests::check(walked.m_status == LockFreeHashMapInvalidArgument && !walked.m_committed &&
            walked.m_count == 0 && map.forEach(emptyCallback) == 0 && map.contains(1),
            "typed null traversal reports invalid input and leaves entries intact");
        walked = map.forEachResult(ignoreReadPayload);
        LockFreeHashMapTests::check(walked.m_status == LockFreeHashMapOk && walked.m_count == 1 &&
            map.forEach(ignoreReadPayload) == 1 && map.forEachResult<decltype(callback)>(callback).m_count == 1,
            "function references and explicitly selected lvalue callback templates retain their calling contract");
    }
}

void LockFreeHashMapTestAccess::pausedGet()
{
    typedef LockFreeHashMapReadPayload Value;
    const int before = Value::s_live.load();
    {
        LockFreeHashMap<int, Value> map(1);
        Value output(-1), latest(-2);
        LockFreeHashMapTests::check(map.set(1, Value(71)), "paused get fixture ready");
        Value::s_entered.store(false);
        Value::s_resume.store(false);
        Value::s_pause.store(true);
        bool read = false;
        // 输出和状态均由工作线程独占，连接后再读取。
        LockFreeHashMapTestThread reader([&]()
        {
            read = map.get(1, output);
        });
        bool preserved = false;
        try
        {
            if (LockFreeHashMapTests::wait(Value::s_entered) && map.set(1, Value(92)))
            {
                LockFreeHashMapPoolStats stats = {};
                preserved = map.maintain(1).m_status == LockFreeHashMapOk &&
                    map.poolStats(stats).m_status == LockFreeHashMapOk && stats.retired == 1 &&
                    map.get(1, latest) && latest.m_value == 92 && Value::s_live.load() == before + 4;
            }
        }
        catch (...)
        {
            Value::s_pause.store(false);
            Value::s_resume.store(true);
            reader.join();
            throw;
        }
        Value::s_pause.store(false);
        Value::s_resume.store(true);
        reader.join();
        LockFreeHashMapTests::check(preserved && read && output.m_value == 71, "get protects the paused source through assignment");
        LockFreeHashMapPoolStats stats = {};
        LockFreeHashMapTests::check(map.maintain(1).m_status == LockFreeHashMapOk && map.poolStats(stats).m_status == LockFreeHashMapOk &&
            stats.retired == 0 && stats.occupied == 1 && Value::s_live.load() == before + 3, "get releases the old source on return");
    }
    LockFreeHashMapTests::check(Value::s_live.load() == before, "get fixture releases all values");
}

void LockFreeHashMapTestAccess::sharedContention()
{
    typedef LockFreeHashMap<int, std::shared_ptr<int>, LockFreeHashMapCollisionHash> Map;
    Map map(1);
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 512;
    config.maximumCapacity = 512;
    config.protectionRecordCount = 16;
    config.lookupCacheCapacity = 4;
    LockFreeHashMapTests::check(map.configurePool(config).m_status == LockFreeHashMapOk,
        "shared same-key batch contention configuration");
    std::vector<std::shared_ptr<int>> values;
    std::vector<std::weak_ptr<int>> weak;
    values.reserve(64);
    weak.reserve(64);
    for (int i = 0; i < 64; ++i)
    {
        values.push_back(std::make_shared<int>(i));
        weak.push_back(values.back());
    }
    for (int i = 0; i < 4; ++i)
    {
        LockFreeHashMapTests::check(map.set(i, values[i]), "shared contention fixture publishes each initial key");
    }
    std::atomic<int> errors(0);
    std::atomic<int> writers(0);
    std::atomic<bool> inspected(false);
    uint64_t statuses[4][16] = {};
    uint32_t operations[4] = {};
    std::atomic<int> verified(0);
    std::atomic<bool> allVerified(false);
    std::atomic<bool> start(false);
    std::atomic<bool> finished(false);
    std::vector<LockFreeHashMapTestThread> threads;
    threads.reserve(4);
    LockFreeHashMapTestThread maintenance;
    try
    {
        // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
        maintenance = LockFreeHashMapTestThread([&]()
        {
            try
            {
                while (!finished.load())
                {
                    if (map.maintain(17).m_status != LockFreeHashMapOk)
                    {
                        errors.fetch_add(1);
                    }
                    const bool afterWrite = writers.load() == 4;
                    LockFreeHashMapPoolStats stats = {};
                    if (map.poolStats(stats).m_status != LockFreeHashMapOk || stats.budget > 512 || stats.peakBudget > 512)
                    {
                        errors.fetch_add(1);
                    }
                    // key、value 只在回调内借用；回调执行本场景校验或异常注入，无返回值
                    size_t delivered = 0;
                    LockFreeHashMapResult walked = map.forEachResult([&](const int& key, const std::shared_ptr<int>& value)
                    {
                        ++delivered;
                        if (key < 0 || key >= 4 || !value || *value < 0 || *value >= 64 || *value % 4 != key)
                        {
                            errors.fetch_add(1);
                        }
                    });
                    if (walked.m_status != LockFreeHashMapOk || walked.m_count != delivered)
                    {
                        errors.fetch_add(1);
                    }
                    else if (afterWrite && delivered && !inspected.load())
                    {
                        inspected.store(true);
                    }
                    LockFreeHashMapTests::yieldThread();
                }
            }
            catch (...)
            {
                errors.fetch_add(1);
            }
        });
        for (int t = 0; t < 4; ++t)
        {
            // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
            threads.push_back(LockFreeHashMapTestThread([&, t]()
            {
                try
                {
                    LockFreeHashMapTests::check(LockFreeHashMapTests::wait(start), "shared worker receives start signal");
                    // 四个线程先各自使用一个稳定键，全部确认条件替换后才允许清表。
                    {
                        Map::Snapshot before, after;
                        LockFreeHashMapResult found = map.find(t, before);
                        LockFreeHashMapTests::check(!found.m_committed && found.m_status == LockFreeHashMapOk &&
                            before.m_value && *before.m_value == values[t] && before.m_version.m_instance && before.m_version.m_sequence,
                            "shared lookup returns the exact prefilled owner and version");
                        LockFreeHashMapResult changed = map.compareExchange(t, before.m_version, values[t + 4], &after);
                        LockFreeHashMapTests::check(changed.m_committed && changed.m_status == LockFreeHashMapOk && after.m_value &&
                            *after.m_value == values[t + 4] && after.m_version.m_instance == before.m_version.m_instance &&
                            after.m_version.m_sequence && after.m_version.m_sequence != before.m_version.m_sequence,
                            "shared replacement publishes one distinct version");
                        std::shared_ptr<int> witness;
                        LockFreeHashMapTests::check(map.get(t, witness) && witness == values[t + 4],
                            "shared replacement is visible before contention");
                    }
                    if (verified.fetch_add(1) == 3)
                    {
                        allVerified.store(true);
                    }
                    LockFreeHashMapTests::check(LockFreeHashMapTests::wait(allVerified, 15000), "shared witnesses complete");
                    uint32_t random = UINT32_C(0x51a7c00d) + t;
                    for (int i = 0; i < 20000; ++i)
                    {
                        ++operations[t];
                        random = random * UINT32_C(1664525) + UINT32_C(1013904223);
                        int key = int((random >> 8) & 3);
                        const std::shared_ptr<int>& candidate = values[int((random >> 16) & 15) * 4 + key];
                        LockFreeHashMapResult result;
                        if (i == 3)
                        {
                            // 所有线程完成见证写入并经维护遍历观察后才能进入压力循环。
                            LockFreeHashMapTests::check(map.set(t, values[t]), "publish shared traversal witness");
                            writers.fetch_add(1);
                            LockFreeHashMapTests::check(LockFreeHashMapTests::wait(inspected, 15000),
                                "maintenance observes a live shared entry during writes");
                        }
                        if (i % 257 == 0)
                        {
                            result = map.tryClear();
                            if (result.m_status != LockFreeHashMapOk || !result.m_committed)
                            {
                                errors.fetch_add(1);
                            }
                        }
                        else if (i % 13 == 0)
                        {
                            Map::Snapshot observed;
                            result = map.find(key, observed);
                            if (result.m_committed)
                            {
                                errors.fetch_add(1);
                            }
                            if (result.m_status == LockFreeHashMapOk)
                            {
                                if (!observed.m_value || !*observed.m_value || !observed.m_version.m_instance || !observed.m_version.m_sequence ||
                                    **observed.m_value < 0 || **observed.m_value >= 64 || **observed.m_value % 4 != key ||
                                    *observed.m_value != values[**observed.m_value])
                                {
                                    errors.fetch_add(1);
                                }
                                result = map.compareExchange(key, observed.m_version, candidate);
                                if (!result.m_committed && result.m_status != LockFreeHashMapNotFound &&
                                    result.m_status != LockFreeHashMapVersionMismatch && result.m_status != LockFreeHashMapCapacityLimit)
                                {
                                    errors.fetch_add(1);
                                }
                            }
                            else if (result.m_status != LockFreeHashMapNotFound || observed.m_value ||
                                observed.m_version.m_instance || observed.m_version.m_sequence)
                            {
                                errors.fetch_add(1);
                            }
                        }
                        else if (i % 11 == 0)
                        {
                            Map::Snapshot actual;
                            result = map.insertIfAbsent(key, candidate, actual);
                            if (result.m_status == LockFreeHashMapOk || result.m_status == LockFreeHashMapExists)
                            {
                                if (!actual.m_value || !*actual.m_value || !actual.m_version.m_instance || !actual.m_version.m_sequence ||
                                    **actual.m_value < 0 || **actual.m_value >= 64 || **actual.m_value % 4 != key ||
                                    *actual.m_value != values[**actual.m_value] ||
                                    (result.m_committed && *actual.m_value != candidate) ||
                                    result.m_committed != (result.m_status == LockFreeHashMapOk))
                                {
                                    errors.fetch_add(1);
                                }
                            }
                            else if (result.m_status != LockFreeHashMapCapacityLimit || result.m_committed || actual.m_value ||
                                actual.m_version.m_instance || actual.m_version.m_sequence)
                            {
                                errors.fetch_add(1);
                            }
                        }
                        else if (i % 7 == 0)
                        {
                            result = map.tryErase(key);
                            if (result.m_status != LockFreeHashMapOk && result.m_status != LockFreeHashMapNotFound &&
                                result.m_status != LockFreeHashMapReservationBusy)
                            {
                                errors.fetch_add(1);
                            }
                        }
                        else if (i % 3 == 0)
                        {
                            std::shared_ptr<int> got;
                            const bool found = map.get(key, got);
                            if (found ? (!got || *got < 0 || *got >= 64 || *got % 4 != key || got != values[*got]) : got != nullptr)
                            {
                                errors.fetch_add(1);
                            }
                            // 布尔读取没有状态码；不能把未命中计入默认构造的 Ok。
                            continue;
                        }
                        else
                        {
                            result = map.trySet(key, candidate);
                            if ((!result.m_committed || result.m_status != LockFreeHashMapOk) &&
                                (result.m_committed || (result.m_status != LockFreeHashMapCapacityLimit && result.m_status != LockFreeHashMapReservationBusy)))
                            {
                                errors.fetch_add(1);
                            }
                        }
                        if (result.m_committed != (result.m_status == LockFreeHashMapOk))
                        {
                            errors.fetch_add(1);
                        }
                        if (static_cast<unsigned>(result.m_status) < 16)
                        {
                            // 每个工作线程只写自己的统计行，避免诊断的共享原子争用掩盖交错
                            ++statuses[t][result.m_status];
                        }
                    }
                }
                catch (...)
                {
                    errors.fetch_add(1);
                }
            }));
        }
    }
    catch (...)
    {
        errors.fetch_add(1);
    }
    start.store(true);
    for (size_t i = 0; i < threads.size(); ++i)
    {
        threads[i].join();
    }
    finished.store(true);
    if (maintenance.joinable())
    {
        maintenance.join();
    }
    map.clear();
    for (size_t i = 0; i < 8; ++i)
    {
        if (map.maintain(64).m_status != LockFreeHashMapOk)
        {
            errors.fetch_add(1);
        }
    }
    LockFreeHashMapPoolStats reclaimed = {};
    bool reclaimedAll = map.poolStats(reclaimed).m_status == LockFreeHashMapOk && reclaimed.occupied == 0 && reclaimed.retired == 0;
    map.clearAndFreeMemory();
    values.clear();
    bool expired = true;
    for (size_t i = 0; i < weak.size(); ++i)
    {
        expired = expired && weak[i].expired();
    }
    std::cout << "SHARED_STRESS workers=" << threads.size() << " operations=" << (operations[0] + operations[1] + operations[2] + operations[3]) << " errors=" << errors.load()
        << " all_expired=" << expired << std::endl;
    for (size_t i = 0; i < 16; ++i)
    {
        uint64_t count = 0;
        for (size_t t = 0; t < 4; ++t)
        {
            count += statuses[t][i];
        }
        std::cout << "SHARED_STATUS status=" << i << " count=" << count << std::endl;
    }
    LockFreeHashMapPoolStats finalStats = {};
    LockFreeHashMapTests::check(threads.size() == 4 && verified.load() == 4 && operations[0] == 20000 && operations[1] == 20000 &&
        operations[2] == 20000 && operations[3] == 20000 && errors.load() == 0 && expired && reclaimedAll &&
        map.poolStats(finalStats).m_status == LockFreeHashMapOk && finalStats.capacity == 0,
        "80000 shared same-key operations with clear conditional writes and concurrent maintenance preserve ownership and budgets");
}