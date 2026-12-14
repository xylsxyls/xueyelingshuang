#include "LockFreeHashMapRetryTests.h"
#include <chrono>
#include <cstring>
#include <iostream>
#include <vector>

bool LockFreeHashMapGrowthTestCallback::s_throwCopy = false;
int32_t LockFreeHashMapGrowthTestCallback::s_live = 0;
int32_t LockFreeHashMapGrowthTestCallback::s_copies = 0;

LockFreeHashMapGrowthTestCallback::LockFreeHashMapGrowthTestCallback()
{
    std::memset(m_data, 37, sizeof(m_data));
    ++s_live;
}

LockFreeHashMapGrowthTestCallback::LockFreeHashMapGrowthTestCallback(const LockFreeHashMapGrowthTestCallback& other)
{
    ++s_copies;
    if (s_throwCopy)
    {
        throw 7;
    }
    std::memcpy(m_data, other.m_data, sizeof(m_data));
    ++s_live;
}

LockFreeHashMapGrowthTestCallback::~LockFreeHashMapGrowthTestCallback()
{
    --s_live;
}

void LockFreeHashMapGrowthTestCallback::operator()(size_t count, uint64_t total) const
{
    LockFreeHashMapTests::check(count != 0 && total != 0 && m_data[0] == 37 && m_data[511] == 37,
        "growth callback owns a complete target");
}

int64_t LockFreeHashMapRetryTests::nanoseconds()
{
#if defined(_WIN32) && defined(_MSC_VER) && _MSC_VER < 1900
    LARGE_INTEGER now = {}, frequency = {};
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0 ||
        !QueryPerformanceCounter(&now) || now.QuadPart < 0)
    {
        throw LockFreeHashMapTestCheckFailed;
    }
    const int64_t seconds = now.QuadPart / frequency.QuadPart;
    const int64_t part = now.QuadPart % frequency.QuadPart;
    return seconds * INT64_C(1000000000) + static_cast<int64_t>(double(part) * 1e9 / frequency.QuadPart);
#else
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}

void LockFreeHashMapRetryTests::capacity()
{
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 1;
    config.maximumCapacity = 1;
    LockFreeHashMap<int32_t, int32_t> map(8, config);
    LockFreeHashMapTests::check(map.status() == LockFreeHashMapOk && map.set(1, 10), "one slot fixture");
    for (size_t mode = 0; mode < 2; ++mode)
    {
        LockFreeHashMapResult result = map.trySet(1, 20, nullptr, mode != 0, false);
        LockFreeHashMapTests::check(result.m_status == LockFreeHashMapCapacityLimit && !result.m_committed &&
            map.value(1) == 10, "nonwaiting update reports hard capacity and preserves old value");
    }
    LockFreeHashMap<int32_t, int32_t>::Snapshot snapshot;
    LockFreeHashMapTests::check(map.find(1, snapshot).m_status == LockFreeHashMapOk, "old version observed");
    LockFreeHashMapTests::check(!map.set(1, 20) && !map.insert(2, 20) &&
        map.compareExchange(1, snapshot.m_version, 20).m_status == LockFreeHashMapCapacityLimit &&
        map.insertIfAbsent(2, 20, snapshot).m_status == LockFreeHashMapCapacityLimit && map.value(1) == 10,
        "ordinary writes return resource shortage without waiting for themselves");
    bool rejected = false;
    try
    {
        map[1] = 20;
    }
    catch (const LockFreeHashMapAssignmentError& error)
    {
        rejected = error.status() == LockFreeHashMapCapacityLimit;
    }
    LockFreeHashMapTests::check(rejected && map.value(1) == 10, "subscript preserves explicit capacity failure");
    config.initialCapacity = 0;
    // 固定拒绝策略不依赖会改变的外部条件，普通接口必须正常结束。
    config.growPolicy = [](const LockFreeHashMapGrowContext&) -> size_t
    {
        return 0;
    };
    LockFreeHashMap<int32_t, int32_t> declined(8, config);
    LockFreeHashMapTests::check(!declined.set(1, 20) &&
        declined.trySet(1, 20).m_status == LockFreeHashMapGrowthDeclined, "permanent refusal is not hidden waiting");
    for (size_t mode = 0; mode < 4; ++mode)
    {
        size_t attempts = 0;
        // 单线程也能验证重试开关：第八次策略评估才允许申请真实容量。
        config.growPolicy = [&attempts](const LockFreeHashMapGrowContext&) -> size_t
        {
            return ++attempts >= 8 ? 1 : 0;
        };
        LockFreeHashMap<int32_t, int32_t> retry(8, config);
        LockFreeHashMapResult result = retry.trySet(1, 20, nullptr, (mode & 1) != 0, mode >= 2);
        LockFreeHashMapTests::check(mode >= 2 ? (result.m_committed && retry.value(1) == 20 && attempts == 8) :
            (!result.m_committed && result.m_status == LockFreeHashMapGrowthDeclined && attempts == 1 && retry.empty()),
            "capacity flag independently controls actual repeated allocation attempts");
    }
    {
        // 用户异常和系统申请失败不能被等待开关掩盖。故障仅出现一次，下一次外部调用才能成功。
        for (size_t mode = 0; mode < 2; ++mode)
        {
            size_t attempts = 0;
            LockFreeHashMapConfig failOnce;
            failOnce.setInitialCapacity(0);
            failOnce.setMaximumCapacity(1);
            failOnce.setGrowPolicy([&](const LockFreeHashMapGrowContext&) -> size_t
            {
                if (++attempts == 1 && mode == 0)
                {
                    throw 19;
                }
                return 1;
            });
            LockFreeHashMap<int32_t, int32_t> table(failOnce);
            if (mode != 0)
            {
                LockFreeHashMapTests::s_failAllocation.store(0);
            }
            const LockFreeHashMapResult failure = table.trySet(1, 20, nullptr, true, true);
            LockFreeHashMapTests::s_failAllocation.store(-1);
            const LockFreeHashMapStatus expected = mode == 0 ? LockFreeHashMapUserException : LockFreeHashMapNoMemory;
            LockFreeHashMapTests::check(failure.m_status == expected && !failure.m_committed &&
                attempts == 1 && table.empty() && !table.contains(1), "nonretryable error remains visible");
            const LockFreeHashMapResult success = table.trySet(1, 20, nullptr, true, true);
            LockFreeHashMapTests::check(success.m_status == LockFreeHashMapOk && success.m_committed &&
                attempts == 2 && table.value(1) == 20, "next public call recovers from one failure");
        }
    }
    {
        // 空表没有清理进展，每轮外层容量等待对应一次增长拒绝。验证公开入口确实走到饱和退避。
        size_t attempts = 0;
        int64_t start = 0;
        int64_t finish = 0;
        LockFreeHashMapConfig delayed;
        delayed.setBucketCount(1);
        delayed.setInitialCapacity(0);
        delayed.setMaximumCapacity(1);
        delayed.setGrowPolicy([&](const LockFreeHashMapGrowContext&) -> size_t
        {
            ++attempts;
            if (attempts == 4097)
            {
                start = nanoseconds();
            }
            if (attempts >= 4099)
            {
                finish = nanoseconds();
                return 1;
            }
            return 0;
        });
        LockFreeHashMap<int32_t, int32_t> table(delayed);
        const LockFreeHashMapResult result = table.trySet(1, 20, nullptr, false, true);
        LockFreeHashMapTests::check(result.m_status == LockFreeHashMapOk && result.m_committed &&
            attempts == 4099 && finish - start >= 2000000 && table.value(1) == 20,
            "public capacity retry performs two saturated waits before eventual publication");
    }
    // 单保护记录时，写入须先退出保护才能回收已删槽。分别覆盖跨桶和强制全碰撞。
    for (size_t combination = 0; combination < 12; ++combination)
    {
        const size_t scenario = combination % 6;
        const size_t buckets = combination < 6 ? 8 : 1;
        size_t refusals = 0;
        LockFreeHashMapConfig fixed;
        // 禁用整数副本，读回结果必须来自实际桶链。
        fixed.setLookupCacheCapacity(0);
        fixed.setBucketCount(buckets);
        fixed.setInitialCapacity(1);
        fixed.setProtectionRecordCount(1);
        fixed.setDirectoryCapacity(scenario == 2 || scenario == 3 ? 1 : 2);
        fixed.setMaximumCapacity(scenario < 2 ? 1 : -1);
        if (scenario >= 4)
        {
            // 拒绝增长仍允许复用已经安全退役的槽。
            fixed.setGrowPolicy([&refusals](const LockFreeHashMapGrowContext&) -> size_t
            {
                ++refusals;
                return 0;
            });
        }
        LockFreeHashMap<int32_t, int32_t> cold(fixed);
        LockFreeHashMapTests::check(cold.bucketCount() == buckets && cold.set(1, 10) && cold.retainedNodeCount() == 1,
            "single record and one occupied slot before retirement");
        // 旧槽仍占用时先单独确认失败原因，避免用目录已满代替策略拒绝。
        const LockFreeHashMapStatus expected = scenario < 2 ? LockFreeHashMapCapacityLimit :
            (scenario < 4 ? LockFreeHashMapDirectoryFull : LockFreeHashMapGrowthDeclined);
        const LockFreeHashMapResult full = cold.trySet(0, 20, nullptr, false, false);
        LockFreeHashMapTests::check(!full.m_committed && full.m_status == expected &&
            (scenario < 4 || refusals != 0) && cold.value(1) == 10 && !cold.contains(0),
            "occupied cold fixture reports its own distinct resource failure");
        if (scenario % 2 == 0)
        {
            LockFreeHashMapTests::check(cold.erase(1), "erase before cold bucket recovery");
        }
        else
        {
            LockFreeHashMapTests::check(cold.tryClear().m_committed, "clear before cold bucket recovery");
        }
        LockFreeHashMapResult recovered = cold.trySet(0, 20, nullptr, false, false);
        LockFreeHashMapPoolStats stats = {};
        LockFreeHashMapTests::check(recovered.m_status == LockFreeHashMapOk && recovered.m_committed &&
            cold.value(0) == 20 && !cold.contains(1) && cold.size() == 1 &&
            cold.poolStats(stats).m_status == LockFreeHashMapOk && stats.capacity == 1 &&
            cold.retainedNodeCount() == stats.occupied && stats.occupied == 1,
            "slot is reusable after erase or clear without a waiting caller");
    }
    // 八桶下键 1 和 10 同落桶 4，后插入的 10 位于头部。删除头后仍有活后继。
    // 单桶还要覆盖向原桶插入的场景。
    for (size_t variant = 0; variant < 4; ++variant)
    {
        const bool refusal = (variant & 1) != 0;
        LockFreeHashMapConfig mixed;
        mixed.setLookupCacheCapacity(0);
        mixed.setBucketCount(variant < 2 ? 8 : 1);
        mixed.setInitialCapacity(2);
        mixed.setMaximumCapacity(-1);
        mixed.setProtectionRecordCount(1);
        mixed.setDirectoryCapacity(refusal ? 2 : 1);
        if (refusal)
        {
            // 允许使用已释放的槽，禁止通过扩容绕过清理路径。
            mixed.setGrowPolicy([](const LockFreeHashMapGrowContext&) -> size_t
            {
                return 0;
            });
        }
        LockFreeHashMap<int32_t, int32_t> table(mixed);
        LockFreeHashMapTests::check(table.set(1, 11) && table.set(10, 22) && table.erase(10),
            "erase colliding bucket head and keep a live successor");
        const LockFreeHashMapResult reused = table.trySet(0, 33, nullptr, false, false);
        LockFreeHashMapPoolStats stats = {};
        LockFreeHashMapTests::check(reused.m_status == LockFreeHashMapOk && reused.m_committed &&
            table.size() == 2 && table.value(1) == 11 && table.value(0) == 33 && !table.contains(10) &&
            table.poolStats(stats).m_status == LockFreeHashMapOk && stats.capacity == 2 && stats.occupied == 2,
            "live successor does not hide pending head cleanup");
    }
    // 使用超过常规维护预算的单块。申请时唯一记录已被占用，只能在退出保护后回收。
    for (int32_t variant = 0; variant < 5; ++variant)
    {
        const int32_t slots = variant == 0 ? 12288 : 8192;
        LockFreeHashMapConfig large;
        large.setLookupCacheCapacity(0);
        large.setBucketCount(16384);
        large.setInitialCapacity(slots);
        large.setMaximumCapacity(variant == 0 ? slots : -1);
        large.setDirectoryCapacity(variant % 2 == 1 ? 1 : 2);
        large.setProtectionRecordCount(1);
        if (variant != 0 && variant % 2 == 0)
        {
            // 保留空目录，单独测试策略拒绝增长后的大块复用。
            large.setGrowPolicy([](const LockFreeHashMapGrowContext&) -> size_t
            {
                return 0;
            });
        }
        LockFreeHashMap<int32_t, int32_t> table(large);
        for (int32_t key = 0; key < slots; ++key)
        {
            LockFreeHashMapTests::check(table.set(key, key + 1), "fill the entire multi-word allocation");
        }
        // 8192 槽分别删除首字的 0 和第 65 个字的 4101。两键均在桶内有前驱，
        // 能直接退役，不能依靠头标记触发第二轮清理来掩盖首次只扫前 64 个字的问题。
        const int32_t removed = variant == 0 ? slots - 1 : (variant <= 2 ? 0 : 4101);
        LockFreeHashMapTests::check(table.erase(removed), "only one reclaimable slot in a large block");
        const LockFreeHashMapResult reused = table.trySet(slots, -2, nullptr, false, false);
        LockFreeHashMapPoolStats stats = {};
        LockFreeHashMapTests::check(reused.m_status == LockFreeHashMapOk && reused.m_committed &&
            table.value(slots) == -2 && !table.contains(removed) && table.size() == static_cast<size_t>(slots) &&
            table.poolStats(stats).m_status == LockFreeHashMapOk && stats.capacity == static_cast<size_t>(slots) &&
            stats.occupied == stats.capacity, "recover the sole free bit regardless of the prior maintenance cursor");
        // 计数与占用位都不能证明其余链路仍可达，逐键读取实际存活值。
        for (int32_t key = 0; key < slots; ++key)
        {
            if (key != removed)
            {
                int32_t value = 0;
                LockFreeHashMapTests::check(table.get(key, value) && value == key + 1, "surviving slot is reachable");
            }
        }
    }
    uint32_t retries = 0;
    for (uint32_t i = 0; i < 4096; ++i)
    {
        LockFreeHashMapTests::check(LockFreeHashMapContention::waitCapacity(retries) && retries == i + 1,
            "capacity fast retry boundary");
    }
    for (size_t i = 0; i < 8; ++i)
    {
        const int64_t begin = nanoseconds();
        bool waited = LockFreeHashMapContention::waitCapacity(retries);
        const int64_t elapsed = nanoseconds() - begin;
        // 先保存独立时钟观测再输出，日志开销不能补足被测退避时间。
        std::cout << "CAPACITY_BACKOFF sample=" << i << " elapsed_us=" << double(elapsed) / 1000 << std::endl;
        LockFreeHashMapTests::check(waited && retries == 4096 && elapsed >= 1000000,
            "each saturated backoff waits at least one millisecond");
    }
}

void LockFreeHashMapRetryTests::waiting(bool retryContention)
{
    std::atomic<bool> entered(false), resume(false), stop(false), finished(false);
    std::atomic<size_t> attempts(0);
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 1;
    config.maximumCapacity = 1;
    // 第八次评估证明已超出单次 modify 的维护尝试，暂停点位于真实增长策略内。
    config.growPolicy = [&](const LockFreeHashMapGrowContext&) -> size_t
    {
        if (stop.load())
        {
            throw 7;
        }
        if (attempts.fetch_add(1) == 7)
        {
            entered.store(true);
            if (!LockFreeHashMapTests::wait(resume))
            {
                throw 7;
            }
        }
        return 1;
    };
    LockFreeHashMap<int32_t, int32_t> map(8, config);
    LockFreeHashMapTests::check(map.set(1, 10), "waiting fixture filled");
    LockFreeHashMapResult result;
    // 夹具保持到 join，异常由线程所有者计入设施失败。
    LockFreeHashMapTestThread producer([&]()
    {
        result = map.trySet(2, 20, nullptr, retryContention, true);
        finished.store(true);
    });
    try
    {
        LockFreeHashMapTests::check(LockFreeHashMapTests::wait(entered) && !finished.load(),
            "writer has reached the real repeated capacity path");
        LockFreeHashMapTests::check(map.erase(1), "consumer frees the old logical entry");
        resume.store(true);
        LockFreeHashMapTests::check(LockFreeHashMapTests::wait(finished), "waiting writer completes after capacity recovery");
        producer.join();
        LockFreeHashMapTests::check(result.m_committed && map.value(2) == 20 && map.size() == 1,
            "capacity recovery commits exactly once");
    }
    catch (...)
    {
        stop.store(true);
        resume.store(true);
        producer.join();
        throw;
    }
}

size_t LockFreeHashMapVersionHash::operator()(const std::function<void()>* key) const
{
    (*key)();
    return 1;
}

void LockFreeHashMapRetryTests::reentrantVersions()
{
    typedef LockFreeHashMap<const std::function<void()>*, int32_t, LockFreeHashMapVersionHash> Map;
    for (size_t mode = 0; mode < 4; ++mode)
    {
        bool armed = false;
        bool updated = false;
        Map::Snapshot observed;
        std::function<void()> hook;
        Map map(8);
        // 只让外层条件操作的哈希触发一次更新，内层写入重新使用同一个快照输出。
        hook = [&]()
        {
            if (armed)
            {
                armed = false;
                updated = map.trySet(&hook, 2, &observed, true).m_committed;
            }
        };
        LockFreeHashMapTests::check(map.trySet(&hook, 1, &observed, true).m_committed &&
            observed.m_value && *observed.m_value == 1, "initial version before reentrant hash");
        armed = true;
        LockFreeHashMapResult result;
        if (mode == 0)
        {
            result = map.compareExchange(&hook, observed.m_version, 3, &observed);
        }
        else if (mode == 1)
        {
            result = map.tryCompareExchange(&hook, observed.m_version, 3, &observed, true, true);
        }
        else if (mode == 2)
        {
            result = map.eraseIf(&hook, observed.m_version);
        }
        else
        {
            result = map.tryEraseIf(&hook, observed.m_version, true, true);
        }
        LockFreeHashMapTests::check(!armed && updated && !result.m_committed &&
            result.m_status == LockFreeHashMapVersionMismatch && observed.m_value && *observed.m_value == 2 &&
            map.value(&hook) == 2 && map.eraseIf(&hook, observed.m_version).m_committed && map.empty(),
            "reentrant hash cannot change the version required by the outer call");
    }
}

void LockFreeHashMapRetryTests::versions()
{
    reentrantVersions();
    LockFreeHashMap<int32_t, int32_t> map;
    LockFreeHashMap<int32_t, int32_t>::Snapshot snapshot;
    LockFreeHashMapTests::check(map.tryInsertIfAbsent(1, 1, snapshot, true, true).m_committed &&
        map.tryCompareExchange(1, snapshot.m_version, 2, nullptr, true, true).m_committed &&
        map.tryCompareExchange(1, snapshot.m_version, 3, nullptr, true, true).m_status == LockFreeHashMapVersionMismatch &&
        map.tryEraseIf(1, snapshot.m_version, true, true).m_status == LockFreeHashMapVersionMismatch &&
        map.tryTake(1, snapshot, true, true).m_committed && snapshot.m_value && *snapshot.m_value == 2 &&
        map.empty(), "take removed the version used for absence checks");
    const LockFreeHashMap<int32_t, int32_t>::Snapshot original = snapshot;
    const LockFreeHashMapResult missing = map.tryTake(1, snapshot, true, true);
    LockFreeHashMapTests::check(missing.m_status == LockFreeHashMapNotFound && !missing.m_committed &&
        snapshot.m_value == original.m_value && snapshot.m_version.m_instance == original.m_version.m_instance &&
        snapshot.m_version.m_sequence == original.m_version.m_sequence, "missing tryTake preserves output");
    LockFreeHashMap<int32_t, int32_t>::Snapshot current;
    LockFreeHashMapTests::check(map.trySet(2, 21, &current).m_committed, "publish tryEraseIf fixture");
    LockFreeHashMap<int32_t, int32_t> foreign;
    LockFreeHashMap<int32_t, int32_t>::Snapshot output;
    LockFreeHashMapTests::check(foreign.trySet(2, 42, &output).m_committed, "seed foreign snapshot");
    const LockFreeHashMapResult exists = map.tryInsertIfAbsent(2, 19, output, true, true);
    LockFreeHashMapTests::check(exists.m_status == LockFreeHashMapExists && !exists.m_committed &&
        output.m_value && *output.m_value == 21 && output.m_version.m_instance == current.m_version.m_instance &&
        output.m_version.m_sequence == current.m_version.m_sequence, "tryInsertIfAbsent delivers winner on Exists");
    const LockFreeHashMapResult replaced = map.tryCompareExchange(2, current.m_version, 27, &output, true, true);
    LockFreeHashMapTests::check(replaced.m_status == LockFreeHashMapOk && replaced.m_committed &&
        output.m_value && *output.m_value == 27 && output.m_version.m_sequence != current.m_version.m_sequence &&
        map.find(2, current).m_status == LockFreeHashMapOk && current.m_value && *current.m_value == 27 &&
        output.m_version.m_instance == current.m_version.m_instance &&
        output.m_version.m_sequence == current.m_version.m_sequence, "tryCompareExchange delivers committed version");
    const LockFreeHashMapResult removed = map.tryEraseIf(2, current.m_version, true, true);
    const LockFreeHashMapResult again = map.tryEraseIf(2, current.m_version, false, false);
    LockFreeHashMapTests::check(removed.m_status == LockFreeHashMapOk && removed.m_committed && map.empty() &&
        !map.contains(2) && again.m_status == LockFreeHashMapNotFound && !again.m_committed,
        "tryEraseIf removes the matching version exactly once");
    LockFreeHashMapTests::check(map.set(2, 22), "reinsert removed key");
    const LockFreeHashMapResult stale = map.tryEraseIf(2, current.m_version, true, true);
    LockFreeHashMapTests::check(stale.m_status == LockFreeHashMapVersionMismatch && !stale.m_committed &&
        map.value(2) == 22 && map.erase(2), "tryEraseIf rejects the old version after reinsertion");
    // 同一凭据遇到缺键和删除后重插应分别报告缺失和版本不符，失败不能覆盖输出。
    for (size_t phase = 0; phase < 2; ++phase)
    {
        if (phase == 1)
        {
            LockFreeHashMapTests::check(map.insert(1, 9), "reinsert after conditional absence checks");
        }
        const LockFreeHashMapStatus expected = phase == 0 ? LockFreeHashMapNotFound : LockFreeHashMapVersionMismatch;
        for (size_t mode = 0; mode < 4; ++mode)
        {
            LockFreeHashMapResult attempt;
            if (mode == 0)
            {
                attempt = map.compareExchange(1, snapshot.m_version, 10, &snapshot);
            }
            else if (mode == 1)
            {
                attempt = map.tryCompareExchange(1, snapshot.m_version, 10, &snapshot, true, true);
            }
            else if (mode == 2)
            {
                attempt = map.eraseIf(1, snapshot.m_version);
            }
            else
            {
                attempt = map.tryEraseIf(1, snapshot.m_version, true, true);
            }
            LockFreeHashMapTests::check(attempt.m_status == expected && !attempt.m_committed &&
                original.m_value == snapshot.m_value && original.m_version.m_instance == snapshot.m_version.m_instance &&
                original.m_version.m_sequence == snapshot.m_version.m_sequence &&
                (phase == 0 ? map.empty() && !map.contains(1) : map.size() == 1 && map.value(1) == 9),
                "conditional absence and stale-version status preserve the table and output");
        }
    }
    LockFreeHashMapTests::check(map.erase(1) && map.tryErase(1, true, true).m_status == LockFreeHashMapNotFound &&
        map.tryInsert(2, 4, true, true).m_committed && map.tryClear(true, true).m_committed && map.empty(),
        "retry flags do not refresh a stale version or repeat committed work");
    LockFreeHashMapPoolConfig config;
    config.protectionRecordCount = 1;
    LockFreeHashMap<int32_t, int32_t> nested(8, config);
    bool rejected = false;
    // 不允许等待自己退出回调才释放的唯一保护记录。
    LockFreeHashMapTests::check(nested.set(1, 7) && nested.forEachResult([&](const int32_t&, const int32_t&)
    {
        rejected = nested.trySet(2, 8, nullptr, true, true).m_status == LockFreeHashMapProtectionUnavailable;
    }).m_status == LockFreeHashMapOk && rejected && !nested.contains(2), "nested capacity wait refuses self dependency");
}

void LockFreeHashMapRetryTests::observers()
{
    {
        typedef size_t (*Growth)(const LockFreeHashMapGrowContext&);
        Growth target = [](const LockFreeHashMapGrowContext&) -> size_t { return 1; };
        LockFreeHashMapConfig config;
        config.setInitialCapacity(0);
        config.setGrowPolicy(std::ref(target));
        LockFreeHashMap<int, int> map(config);
        target = nullptr;
        LockFreeHashMapTests::check(map.tryInsert(1, 1).m_status == LockFreeHashMapUserException && map.empty(),
            "cleared borrowed growth callback reports an execution failure before publishing");
        target = [](const LockFreeHashMapGrowContext&) -> size_t { return 2; };
        LockFreeHashMapTests::check(map.tryInsert(1, 1).m_committed,
            "restored borrowed growth callback can service a later request");
    }
    long long baseline = LockFreeHashMapTests::s_liveAllocations.load();
    {
        LockFreeHashMapGrowthTestCallback target;
        LockFreeHashMapPoolConfig config;
        config.m_onGrowth = target;
        const int32_t copies = LockFreeHashMapGrowthTestCallback::s_copies;
        LockFreeHashMapGrowthTestCallback::s_throwCopy = true;
        try
        {
            LockFreeHashMap<int32_t, int32_t> map(8, config);
            LockFreeHashMapPoolConfig copied(config);
            LockFreeHashMapTests::check(map.status() == LockFreeHashMapOk &&
                map.configurePool(copied).m_status == LockFreeHashMapOk &&
                LockFreeHashMapGrowthTestCallback::s_copies == copies, "configuration only shares callback ownership");
            long long before = LockFreeHashMapTests::s_liveAllocations.load();
            bool failed = false;
            try
            {
                config.m_onGrowth = target;
            }
            catch (int)
            {
                failed = true;
            }
            LockFreeHashMapTests::check(failed && config.m_onGrowth &&
                LockFreeHashMapTests::s_liveAllocations.load() == before,
                "throwing callback preparation frees its allocation and preserves previous target");
        }
        catch (...)
        {
            LockFreeHashMapGrowthTestCallback::s_throwCopy = false;
            throw;
        }
        LockFreeHashMapGrowthTestCallback::s_throwCopy = false;
        const long long before = LockFreeHashMapTests::s_liveAllocations.load();
        bool failed = false;
        LockFreeHashMapTests::s_failAllocation.store(0);
        try
        {
            config.m_onGrowth = target;
        }
        catch (const std::bad_alloc&)
        {
            failed = true;
        }
        catch (...)
        {
            LockFreeHashMapTests::s_failAllocation.store(-1);
            throw;
        }
        LockFreeHashMapTests::s_failAllocation.store(-1);
        LockFreeHashMapTests::check(failed && config.m_onGrowth && LockFreeHashMapTests::s_liveAllocations.load() == before,
            "observer allocation failure preserves ownership without leaks");
        std::shared_ptr<std::function<void(size_t, uint64_t)>> shared =
            std::make_shared<std::function<void(size_t, uint64_t)>>(target);
        const int32_t sharedCopies = LockFreeHashMapGrowthTestCallback::s_copies;
        config.m_onGrowth = LockFreeHashMapGrowthObserver::fromShared(shared);
        config.m_onGrowth(1, 1);
        LockFreeHashMapTests::check(LockFreeHashMapGrowthTestCallback::s_copies == sharedCopies,
            "shared std function path never copies its erased target");
        config.m_onGrowth = nullptr;
        void (*empty)(size_t, uint64_t) = nullptr;
        config.m_onGrowth = empty;
        LockFreeHashMapTests::check(!config.m_onGrowth, "null callback pointers stay empty");
        void (*mixed)(const size_t&, uint64_t) = nullptr;
        config.setGrowthObserver(mixed);
        LockFreeHashMapTests::check(!config.m_onGrowth, "mixed-signature null function pointer clears the observer");
    }
    LockFreeHashMapTests::check(LockFreeHashMapGrowthTestCallback::s_live == 0 &&
        LockFreeHashMapTests::s_liveAllocations.load() == baseline, "all observer targets and allocations released");
    size_t calls = 0, slots = 0;
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 1;
    // 一次增长一个槽，精确核对非初始化通知和异常通知后的提交事实。
    config.growPolicy = [](const LockFreeHashMapGrowContext&) -> size_t
    {
        return 1;
    };
    config.m_onGrowth = [&](size_t count, uint64_t total)
    {
        ++calls;
        slots += count;
        LockFreeHashMapTests::check(count == 1 && total == calls, "sequential growth notification identity");
        throw 7;
    };
    LockFreeHashMap<int32_t, int32_t> map(8, config);
    LockFreeHashMapTests::check(calls == 0 && map.set(0, 0), "initial capacity is not a growth notification");
    for (int32_t i = 1; i <= 8; ++i)
    {
        LockFreeHashMapTests::check(map.set(i, i), "throwing notification does not revoke a published allocation");
    }
    LockFreeHashMapPoolStats stats = {};
    LockFreeHashMapTests::check(map.poolStats(stats).m_status == LockFreeHashMapOk && calls == 8 && slots == 8 &&
        stats.successfulGrowCount == calls && stats.capacity == 9, "growth notification exactly matches published slots");
}

void LockFreeHashMapRetryTests::assignments()
{
    LockFreeHashMap<int32_t, int32_t> map(1);
    LockFreeHashMapTests::check(map.set(1, 0), "assignment contention fixture");
    std::atomic<bool> start(false);
    std::atomic<size_t> completed(0);
    std::vector<LockFreeHashMapTestThread> workers;
    workers.reserve(8);
    try
    {
        for (size_t i = 0; i < 8; ++i)
        {
            // 相同下标 API；异常由线程所有者记录，不能当作成功。
            workers.push_back(LockFreeHashMapTestThread([&]()
            {
                if (!LockFreeHashMapTests::wait(start))
                {
                    throw 7;
                }
                for (int32_t j = 0; j < 20000; ++j)
                {
                    map[1] = j;
                    completed.fetch_add(1);
                }
            }));
        }
    }
    catch (...)
    {
        start.store(true);
        throw;
    }
    start.store(true);
    for (size_t i = 0; i < workers.size(); ++i)
    {
        workers[i].join();
    }
    LockFreeHashMapTests::check(completed.load() == 160000 && map.value(1) == 19999,
        "all concurrent subscript assignments commit without contention exceptions");
}

void LockFreeHashMapRetryTests::concurrentGrowth()
{
    std::atomic<size_t> calls(0), slots(0);
    std::atomic<bool> firstBatch(false), observed(false);
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 0;
    // 固定小批次制造并发发布通知，不把首次预分配当成通知。
    config.growPolicy = [](const LockFreeHashMapGrowContext&) -> size_t
    {
        return 1;
    };
    config.m_onGrowth = [&](size_t count, uint64_t total)
    {
        LockFreeHashMapTests::check(count != 0 && total != 0, "concurrent growth publishes a real batch");
        slots.fetch_add(count);
        if (calls.fetch_add(1) == 0)
        {
            firstBatch.store(true);
            LockFreeHashMapTests::check(LockFreeHashMapTests::wait(observed, 15000),
                "first notification remains active until maintenance observes the pool");
        }
    };
    bool sawInitial = false, sawGrowth = false, consistent = true;
    // 仅唯一维护者写这三个局部状态，容量和空闲数可以弱一致，同一个增长事实需自洽。
    config.setShrinkPolicy([&](const LockFreeHashMapShrinkContext& context)
    {
        consistent = consistent && context.hasSuccessfulGrow == (context.successfulGrowCount != 0);
        sawInitial = sawInitial || !context.hasSuccessfulGrow;
        sawGrowth = sawGrowth || context.hasSuccessfulGrow;
        return LockFreeHashMapShrinkDecision();
    });
    LockFreeHashMap<int32_t, int32_t> map(8, config);
    LockFreeHashMapTests::check(map.maintain(1).m_status == LockFreeHashMapOk && sawInitial, "observe pool before first growth");
    std::atomic<bool> start(false);
    std::vector<LockFreeHashMapTestThread> workers;
    workers.reserve(8);
    try
    {
        for (int32_t i = 0; i < 8; ++i)
        {
            // 工作线程独占键区间，共享池；join 后比较通知和容量总量。
            workers.push_back(LockFreeHashMapTestThread([&, i]()
            {
                if (!LockFreeHashMapTests::wait(start))
                {
                    throw 7;
                }
                for (int32_t j = 0; j < 8; ++j)
                {
                    LockFreeHashMapTests::check(map.set(i * 8 + j, i * 8 + j), "concurrent insertion commits");
                }
            }));
        }
    }
    catch (...)
    {
        observed.store(true);
        start.store(true);
        throw;
    }
    start.store(true);
    const bool active = LockFreeHashMapTests::wait(firstBatch, 10000);
    const bool inspected = active && map.maintain(1).m_status == LockFreeHashMapOk && sawGrowth;
    observed.store(true);
    LockFreeHashMapTests::check(inspected, "observe successful growth before first notification returns");
    for (size_t i = 0; i < workers.size(); ++i)
    {
        workers[i].join();
    }
    LockFreeHashMapTests::check(map.maintain(1).m_status == LockFreeHashMapOk && sawGrowth && consistent,
        "growth flag and count agree across initial, concurrent and final observations");
    LockFreeHashMapPoolStats stats = {};
    LockFreeHashMapTests::check(map.poolStats(stats).m_status == LockFreeHashMapOk && map.size() == 64 &&
        calls.load() == stats.successfulGrowCount && slots.load() == stats.capacity,
        "concurrent notifications account for every published growth batch");
}

bool LockFreeHashMapRetryTests::run()
{
    capacity();
    versions();
    observers();
#ifndef LOCKFREEHASHMAP_TEST_SINGLE_THREAD
    waiting(false);
    waiting(true);
    assignments();
    concurrentGrowth();
#else
    std::cout << "NOT_RUN subcase=retry_threads reason=single_thread_host" << std::endl;
#endif
    return true;
}

bool LockFreeHashMapRetryTest()
{
    return LockFreeHashMapRetryTests::run();
}