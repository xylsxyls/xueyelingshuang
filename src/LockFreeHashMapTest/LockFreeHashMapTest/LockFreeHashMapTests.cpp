#include "LockFreeHashMapTests.h"
#if !defined(_MSC_VER)
// MSVC 动态 CRT 的非抛出重载会调用本模块的计账分配器。
#include "LockFreeHashMapTestNothrowAllocation.inl"
#endif
#include "LockFreeHashMapTestEntry.h"
#include "LockFreeHashMapMigration.h"
#include "LockFreeHashMapRetryTests.h"
#if defined(LOCKFREEHASHMAP_PLATFORM_TEST)
#include "PlatformTest/PlatformTestAPI.h"
#endif
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <Psapi.h>
#pragma comment(lib, "Psapi.lib")
#endif

#if defined(_WIN32)
LockFreeHashMapTestResources::LockFreeHashMapTestResources() :
m_handles(0), m_threads(0), m_peakWorkingSet(0), m_cpuSeconds(0)
{
    PROCESS_MEMORY_COUNTERS memory = {};
    memory.cb = sizeof(memory);
    FILETIME creation = {}, exit = {}, kernel = {}, user = {};
    HANDLE process = GetCurrentProcess();
    if (!GetProcessHandleCount(process, &m_handles) || !GetProcessMemoryInfo(process, &memory, sizeof(memory)) ||
        !GetProcessTimes(process, &creation, &exit, &kernel, &user) || !LockFreeHashMapTestThread::processThreadCount(m_threads))
    {
        throw std::runtime_error("cannot capture process resources");
    }
    m_peakWorkingSet = memory.PeakWorkingSetSize;
    const uint64_t kernelTicks = (uint64_t(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime;
    const uint64_t userTicks = (uint64_t(user.dwHighDateTime) << 32) | user.dwLowDateTime;
    m_cpuSeconds = (double(kernelTicks) + double(userTicks)) / 10000000;
}
#endif

std::atomic<int> LockFreeHashMapTests::s_failures(0);
std::atomic<int> LockFreeHashMapTests::s_checks(0);
std::atomic<bool> LockFreeHashMapTests::s_tracking = ATOMIC_VAR_INIT(false);
LOCKFREEHASHMAP_TEST_ALIGN_64 std::atomic<long long> LockFreeHashMapTests::s_failAllocation(-1);
LOCKFREEHASHMAP_TEST_ALIGN_64 std::atomic<long long> LockFreeHashMapTests::s_allocations(0);
LOCKFREEHASHMAP_TEST_ALIGN_64 std::atomic<long long> LockFreeHashMapTests::s_liveAllocations(0);
LOCKFREEHASHMAP_TEST_ALIGN_64 std::atomic<long long> LockFreeHashMapTests::s_pauseAllocation(-1);
std::atomic<size_t> LockFreeHashMapTests::s_pauseSize(0);
std::atomic<bool> LockFreeHashMapTests::s_allocationEntered(false);
std::atomic<bool> LockFreeHashMapTests::s_allocationCompleted(false);
std::atomic<bool> LockFreeHashMapTests::s_allocationResume(false);
std::atomic<int> LockFreeHashMapTestValue::s_live(0);
std::atomic<int> LockFreeHashMapTestValue::s_copies(0);
std::atomic<int> LockFreeHashMapTestValue::s_failCopy(-1);
std::atomic<int> LockFreeHashMapTestValue::s_pauseValue(-1);
std::atomic<bool> LockFreeHashMapTestValue::s_entered(false);
std::atomic<bool> LockFreeHashMapTestValue::s_resume(false);
std::atomic<int> LockFreeHashMapTestValue::s_pauseDestructor(-1);
std::atomic<bool> LockFreeHashMapTestValue::s_destructorTimedOut(false);
std::atomic<int> LockFreeHashMapTestHash::s_fail(0);
std::atomic<int> LockFreeHashMapTestEqual::s_fail(0);

/** 追踪本测试进程的实际申请，故障注入只属于测试程序
@param [in] size 请求字节数，先检查额外计账空间的溢出
@return 正确对齐的申请地址，失败抛 bad_alloc 供调用边界处理
*/
void* operator new(size_t size)
{
    const bool tracking = LockFreeHashMapTests::s_tracking.load(std::memory_order_relaxed);
    long long countdown = tracking ? LockFreeHashMapTests::s_failAllocation.load() : -1;
    if (countdown >= 0 && LockFreeHashMapTests::s_failAllocation.fetch_sub(1) == 0)
    {
        throw std::bad_alloc();
    }
    const bool pauseAllocation = tracking && LockFreeHashMapTests::s_pauseAllocation.load() >= 0 &&
        (!LockFreeHashMapTests::s_pauseSize.load() || LockFreeHashMapTests::s_pauseSize.load() == size) &&
        LockFreeHashMapTests::s_pauseAllocation.fetch_sub(1) == 0;
    if (pauseAllocation)
    {
        LockFreeHashMapTests::s_allocationEntered.store(true);
        if (!LockFreeHashMapTests::wait(LockFreeHashMapTests::s_allocationResume, 10000))
        {
            throw std::bad_alloc();
        }
    }
    if (size > (std::numeric_limits<size_t>::max)() - 32)
    {
        throw std::bad_alloc();
    }
    unsigned char* result = static_cast<unsigned char*>(std::malloc(size + 32));
    if (result == nullptr)
    {
        throw std::bad_alloc();
    }
    result[0] = tracking ? 1 : 0;
    if (result[0] != 0)
    {
        LockFreeHashMapTests::s_allocations.fetch_add(1);
        LockFreeHashMapTests::s_liveAllocations.fetch_add(1);
    }
    if (pauseAllocation)
    {
        LockFreeHashMapTests::s_allocationCompleted.store(true);
    }
    return result + 32;
}

/** 释放配对申请并精确撤销计账
@param [in] pointer 对应测试申请地址，可为空，载荷必须已析构
*/
// 计账头属于底层 malloc 块；不内联释放器，保留真实分配边界供内存检测器检查
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
void operator delete(void* pointer) throw()
{
    if (pointer != nullptr)
    {
        unsigned char* allocation = static_cast<unsigned char*>(pointer) - 32;
        if (allocation[0] != 0)
        {
            LockFreeHashMapTests::s_liveAllocations.fetch_sub(1);
        }
        std::free(allocation);
    }
}

/** 追踪本测试进程的实际申请，故障注入只属于测试程序
@param [in] size 请求字节数，先检查额外计账空间的溢出
@return 正确对齐的申请地址，失败抛 bad_alloc 供调用边界处理
*/
void* operator new[](size_t size)
{
    return ::operator new(size);
}

/** 释放配对申请并精确撤销计账
@param [in] pointer 对应测试申请地址，可为空，载荷必须已析构
*/
void operator delete[](void* pointer) throw()
{
    ::operator delete(pointer);
}

std::atomic<int> LockFreeHashMapCollisionHash::s_entered(-1);

size_t LockFreeHashMapCollisionHash::operator()(int value) const
{
    (void)value;
    const int entered = s_entered.load();
    if (entered >= 0 && entered < 3)
    {
        s_entered.fetch_add(1);
        const double deadline = LockFreeHashMapTests::timestamp() + 10;
        while (s_entered.load() < 3 && LockFreeHashMapTests::timestamp() < deadline)
        {
            LockFreeHashMapTests::yieldThread();
        }
        LockFreeHashMapTests::check(s_entered.load() == 3, "three writers reached the hash callback");
    }
    return 0;
}

LockFreeHashMapTestValue::LockFreeHashMapTestValue(int value) :
m_value(value)
{
    s_live.fetch_add(1);
}

LockFreeHashMapTestValue::LockFreeHashMapTestValue(const LockFreeHashMapTestValue& other) :
m_value(other.m_value)
{
    int index = s_copies.fetch_add(1);
    if (index == s_failCopy.load())
    {
        throw std::runtime_error("injected value copy");
    }
    int expected = other.m_value;
    if (expected != -1 && s_pauseValue.compare_exchange_strong(expected, -1))
    {
        s_entered.store(true);
        if (!LockFreeHashMapTests::wait(s_resume, 10000))
        {
            throw std::runtime_error("pause deadline");
        }
    }
    s_live.fetch_add(1);
}

LockFreeHashMapTestValue::~LockFreeHashMapTestValue()
{
    int expected = m_value;
    if (expected != -1 && s_pauseDestructor.compare_exchange_strong(expected, -1))
    {
        s_entered.store(true);
        try
        {
            if (!LockFreeHashMapTests::wait(s_resume, 10000))
            {
                s_destructorTimedOut.store(true);
            }
        }
        catch (...)
        {
            // 计时设施失败也必须记为测试失败，不能让异常逃出析构函数。
            s_destructorTimedOut.store(true);
        }
    }
    s_live.fetch_sub(1);
}

size_t LockFreeHashMapTestHash::operator()(int key) const
{
    (void)key;
    int mode = s_fail.load();
    if (mode == 2)
    {
        throw std::bad_alloc();
    }
    if (mode != 0)
    {
        throw std::runtime_error("injected hash");
    }
    return 0;
}

bool LockFreeHashMapTestEqual::operator()(int left, int right) const
{
    int mode = s_fail.load();
    if (mode == 2)
    {
        throw std::bad_alloc();
    }
    if (mode != 0)
    {
        throw std::runtime_error("injected equality");
    }
    return left == right;
}

void LockFreeHashMapTests::check(bool condition, const char* message)
{
    ++s_checks;
    if (!condition)
    {
        ++s_failures;
        s_failAllocation.store(-1);
        std::cout << "FAIL " << message << std::endl;
        // 不继续依赖已经失败的前置条件，也不以主动崩溃结束测试
        throw LockFreeHashMapTestCheckFailed;
    }
}

bool LockFreeHashMapTests::wait(const std::atomic<bool>& flag, int milliseconds)
{
    double begin = timestamp();
    while (!flag.load() && timestamp() - begin < double(milliseconds) / 1000)
    {
        LockFreeHashMapTests::pause(1);
    }
    return flag.load();
}

void LockFreeHashMapTests::pause(unsigned milliseconds)
{
#if defined(_WIN32)
    Sleep(milliseconds);
#else
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
#endif
}

void LockFreeHashMapTests::yieldThread()
{
#if defined(_WIN32)
    SwitchToThread();
#else
    std::this_thread::yield();
#endif
}

double LockFreeHashMapTests::timestamp()
{
#if defined(_WIN32)
    LARGE_INTEGER ticks = {}, frequency = {};
    if (QueryPerformanceCounter(&ticks) && QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0 && ticks.QuadPart >= 0)
    {
        return double(ticks.QuadPart) / double(frequency.QuadPart);
    }
    // 计时中途失败不能切换到另一个纪元的时钟，否则可能把负耗时或超长耗时当成通过。
    throw std::runtime_error("performance counter unavailable");
#else
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}

void LockFreeHashMapTests::warmRuntime()
{
    long long previous = s_liveAllocations.load();
    int stable = 0;
    for (int round = 0; round < 32; ++round)
    {
#if !defined(LOCKFREEHASHMAP_TEST_SINGLE_THREAD)
        {
            std::vector<LockFreeHashMapTestThread> threads;
            for (int i = 0; i < 8; ++i)
            {
                // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
                threads.push_back(LockFreeHashMapTestThread([]()
                {
                    LockFreeHashMapTests::pause(2);
                }));
            }
            for (size_t i = 0; i < threads.size(); ++i)
            {
                threads[i].join();
            }
        }
#endif
        std::cout << "RUNTIME_CONTROL round=" << round << " live_allocations=" << s_liveAllocations.load() << std::endl;
        long long current = s_liveAllocations.load();
        stable = current == previous ? stable + 1 : 0;
        previous = current;
        if (stable == 8)
        {
            return;
        }
    }
    check(false, "runtime-only allocation baseline stabilizes before container measurements");
}

/** 统计失败时每个输出字段均须保留，按成员比较以避开对齐填充
@param [in] map 处于构造失败或保护记录耗尽状态的测试表
@param [in] status 预期的失败原因
@return 状态、提交标志和全部输出均符合预期时为真
*/
static bool StatsUntouched(const LockFreeHashMap<int, int>& map, LockFreeHashMapStatus status)
{
    LockFreeHashMapPoolStats stats = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, true, 17, 18, 19, 20, 21 };
    const LockFreeHashMapResult result = map.poolStats(stats);
    return result.m_status == status && !result.m_committed &&
        stats.capacity == 1 && stats.reservedCapacity == 2 && stats.budget == 3 &&
        stats.peakBudget == 4 && stats.reusableFree == 5 && stats.cachedFree == 6 &&
        stats.occupied == 7 && stats.closedCapacity == 8 && stats.retired == 9 &&
        stats.keyNodes == 10 && stats.valueVersions == 11 && stats.blockCount == 12 &&
        stats.protectionRecords == 13 && stats.activeProtectionRecords == 14 && stats.retainedBytes == 15 &&
        stats.inlineScalarValues == true && stats.lookupCacheEntries == 17 && stats.lookupCacheBytes == 18 &&
        stats.successfulGrowCount == 19 && stats.systemAllocationCount == 20 && stats.casRetries == 21;
}

void LockFreeHashMapTests::configuration()
{
    typedef LockFreeHashMap<int, int> Map;
    LockFreeHashMapConfig config;
    LockFreeHashMapPoolStats stats = {};
    {
        Map defaults;
        check(defaults.bucketCount() == 1024 && defaults.poolStats(stats).m_status == LockFreeHashMapOk &&
            stats.capacity == 64 && stats.protectionRecords == 128 && stats.lookupCacheEntries == 4096,
            "default construction settings");
    }
    {
        LockFreeHashMapConfig restore;
        restore.setDirectoryCapacity(1);
        restore.setInitialCapacity(1024);
        restore.setMaximumCapacity(1024);
        Map restored(restore);
        check(restored.set(0, -1), "one block restoration fixture");
        restored.clearAndFreeMemory();
        check(restored.poolStats(stats).m_status == LockFreeHashMapOk && stats.capacity == 0,
            "explicit release returns all node blocks");
        for (int i = 0; i < 1024; ++i)
        {
            check(restored.tryInsert(i, i + 1).m_committed, "default growth restores the single initial block");
        }
        check(restored.size() == 1024 && restored.poolStats(stats).m_status == LockFreeHashMapOk &&
            stats.capacity == 1024 && stats.successfulGrowCount == 1 && restored.value(0) == 1 &&
            restored.value(1023) == 1024 && restored.tryInsert(1024, 0).m_status == LockFreeHashMapCapacityLimit,
            "restored capacity still respects the maximum");
        restore.setGrowPolicy([](const LockFreeHashMapGrowContext&) { return size_t(1); });
        Map custom(restore);
        custom.clearAndFreeMemory();
        check(custom.set(1, 11) && custom.tryInsert(2, 22).m_status == LockFreeHashMapDirectoryFull &&
            custom.poolStats(stats).m_status == LockFreeHashMapOk && stats.capacity == 1 && custom.value(1) == 11,
            "explicit growth policy controls the block size after release");
    }
    for (size_t scenario = 0; scenario < 3; ++scenario)
    {
        LockFreeHashMapConfig invalidConfig;
        invalidConfig.setDirectoryCapacity(scenario == 0 ? 0 : 1);
        invalidConfig.setProtectionRecordCount(scenario == 1 ? 0 : 1);
        invalidConfig.setInitialCapacity(scenario == 2 ? 65536 : 1);
        Map rejected(invalidConfig);
        check(StatsUntouched(rejected, LockFreeHashMapInvalidArgument), "failed construction preserves stats output");
        Map retained;
        check(rejected.status() == LockFreeHashMapInvalidArgument &&
            retained.configurePool(invalidConfig).m_status == LockFreeHashMapInvalidArgument &&
            retained.poolStats(stats).m_status == LockFreeHashMapOk && stats.capacity == 64 &&
            stats.protectionRecords == 128 && retained.set(1, 7) && retained.value(1) == 7,
            "reject zero directory, zero protection or oversized initial block and preserve original pool");
    }
    // 嵌套 find 需要另一条保护记录。除这一个设置外使用完全相同的默认参数。
    for (size_t records = 1; records <= 2; ++records)
    {
        LockFreeHashMapConfig nestedConfig;
        nestedConfig.setProtectionRecordCount(records);
        Map nested(nestedConfig);
        check(nested.set(7, 19), "prepare nested protection test");
        Map::Snapshot snapshot;
        LockFreeHashMapStatus status = LockFreeHashMapInvalidArgument;
        bool unchanged = false;
        LockFreeHashMapResult visit = nested.forEachResult([&](const int& key, const int&)
        {
            unchanged = records != 1 || StatsUntouched(nested, LockFreeHashMapProtectionUnavailable);
            status = nested.find(key, snapshot).m_status;
        });
        check(unchanged && nested.poolStats(stats).m_status == LockFreeHashMapOk && stats.protectionRecords == records,
            "stats preserve output during exhaustion and recover after release");
        check(visit.m_status == LockFreeHashMapOk && visit.m_count == 1 &&
            (records == 1 ? status == LockFreeHashMapProtectionUnavailable && !snapshot.m_value :
            status == LockFreeHashMapOk && snapshot.m_value && *snapshot.m_value == 19),
            "configured record count controls actual nested admission");
        check(nested.find(7, snapshot).m_status == LockFreeHashMapOk && snapshot.m_value && *snapshot.m_value == 19,
            "nested traversal returns all borrowed records");
    }
    // 单条保护记录由遍历占用，此时 get 成功只能来自已发布的整数缓存副本。
    const size_t cacheSizes[] = { 0, 2, 4, 4 };
    for (size_t scenario = 0; scenario < 4; ++scenario)
    {
        LockFreeHashMapConfig cacheConfig;
        cacheConfig.setProtectionRecordCount(1);
        cacheConfig.setLookupCacheCapacity(cacheSizes[scenario]);
        cacheConfig.setInlineScalarValues(scenario != 3);
        Map cached(cacheConfig);
        check(cached.set(1, 11) && cached.set(3, 33), "prepare public cache collision test");
        LockFreeHashMapResult visit = cached.forEachResult([&](const int& key, const int&)
        {
            int output = -1;
            // 两格时键 3 占用键 1 的格，四格时独立；关闭任一开关都走受保护读。
            const bool hit = scenario == 2 || (scenario == 1 && key == 3);
            const bool found = cached.get(key, output);
            check(found == hit && output == (hit ? key * 11 : -1),
                "cache size and enable flag control reads during nested admission");
        });
        int first = -1, second = -1;
        check(visit.m_status == LockFreeHashMapOk && visit.m_count == 2 &&
            cached.get(1, first) && cached.get(3, second) && first == 11 && second == 33,
            "cache collisions and fallback preserve both stored values");
    }
    // 一条保护记录时不能嵌套回收。未触及阈值不增长，达到阈值只调用一次策略。
    {
        LockFreeHashMapConfig single;
        size_t evaluations = 0;
        single.setInitialCapacity(3);
        single.setMaximumCapacity(5);
        single.setProtectionRecordCount(1);
        single.setGrowFreeThreshold(1);
        // context 是本次预增长前的状态，返回本次希望追加的槽数。
        single.setGrowPolicy([&evaluations](const LockFreeHashMapGrowContext& context) -> size_t
        {
            ++evaluations;
            return context.initialCapacity == 3 && context.currentCapacity == 3 && context.successfulGrowCount == 0 ? 2 : 0;
        });
        Map one(single);
        check(one.set(1, 1) && evaluations == 0 && one.set(2, 2) && evaluations == 1 &&
            one.poolStats(stats).m_status == LockFreeHashMapOk && stats.capacity == 5 &&
            stats.successfulGrowCount == 1 && stats.occupied == 2 && one.value(1) == 1 && one.value(2) == 2,
            "one-record threshold evaluates once at the boundary");
    }
    // 覆盖同一键的第二次写入会退役旧槽。第三次申请应先退出本次保护再回收。
    for (size_t records = 1; records <= 2; ++records)
    {
        LockFreeHashMapConfig two;
        two.setInitialCapacity(2);
        two.setInlineScalarValues(false);
        two.setProtectionRecordCount(records);
        Map updates(two);
        for (int i = 1; i <= 256; ++i)
        {
            const LockFreeHashMapResult written = updates.trySet(1, i);
            check(written.m_status == LockFreeHashMapOk && written.m_committed && updates.value(1) == i,
                "one-key updates commit at the initial capacity");
        }
        check(updates.poolStats(stats).m_status == LockFreeHashMapOk && stats.capacity == 2 &&
            stats.peakBudget == 2 && stats.successfulGrowCount == 0 && stats.lookupCacheEntries == 0 && updates.size() == 1,
            "retired versions are reused without unnecessary growth");
    }
    // 稀疏清空和删除后应先复用槽位。仍有活节点时才真正调用自定义增长策略。
    for (size_t records = 1; records <= 2; ++records)
    {
        size_t calls = 0, notifications = 0;
        LockFreeHashMapConfig sparse;
        sparse.setBucketCount(1024);
        sparse.setProtectionRecordCount(records);
        sparse.setInitialCapacity(1);
        sparse.setGrowFreeThreshold(0);
        sparse.setGrowPolicy([&calls](const LockFreeHashMapGrowContext&) -> size_t
        {
            ++calls;
            return 1;
        });
        sparse.setGrowthObserver([&notifications](size_t, uint64_t) { ++notifications; });
        Map table(sparse);
        check(table.set(1, 11) && table.tryClear().m_committed && table.set(0, 22) &&
            !table.contains(1) && table.value(0) == 22 && table.erase(0) && table.set(2, 33) &&
            calls == 0 && notifications == 0 && table.poolStats(stats).m_status == LockFreeHashMapOk &&
            stats.capacity == 1 && stats.occupied == 1, "reuse before invoking custom growth");
        check(table.set(3, 44) && table.value(2) == 33 && table.value(3) == 44 &&
            calls == 1 && notifications == 1 && table.poolStats(stats).m_status == LockFreeHashMapOk &&
            stats.capacity == 2 && stats.occupied == 2, "custom growth runs once on true exhaustion");
    }
    size_t observed = 0, shrinkCalls = 0;
    config.setBucketCount(7);
    config.setMaximumCapacity(3);
    config.setInitialCapacity(1);
    config.setGrowFreeThreshold(1);
    config.setDirectoryCapacity(2);
    config.setProtectionRecordCount(5);
    config.setInlineScalarValues(true);
    config.setLookupCacheCapacity(8);
    // 每次请求两槽；独立通知和公开容量统计共同验证实际增长。
    config.setGrowPolicy([](const LockFreeHashMapGrowContext&) { return size_t(2); });
    config.setGrowthObserver([&observed](size_t slots, uint64_t) { observed += slots; });
    config.setShrinkPolicy([&shrinkCalls](const LockFreeHashMapShrinkContext&)
    {
        ++shrinkCalls;
        return LockFreeHashMapShrinkDecision(2, 1);
    });
    Map map(config);
    config.setMaximumCapacity(-1);
    config.setInlineScalarValues(false);
    check(map.bucketCount() == 8 && map.poolStats(stats).m_status == LockFreeHashMapOk &&
        stats.capacity == 1 && stats.protectionRecords == 5 && stats.lookupCacheEntries == 8,
        "map copies preconstruction bucket, record and cache settings");
    check(map.set(1, 1) && observed == 2 && map.poolStats(stats).m_status == LockFreeHashMapOk &&
        stats.capacity == 3 && stats.successfulGrowCount == 1, "threshold triggers configured growth and observer");
    check(map.set(2, 2) && map.set(3, 3) && map.tryInsert(4, 4).m_status == LockFreeHashMapCapacityLimit &&
        !map.contains(4), "copied maximum limits published entries");
    Map::Snapshot kept;
    check(map.find(1, kept).m_status == LockFreeHashMapOk && kept.m_value && *kept.m_value == 1,
        "record survivor before shrink");
    check(map.erase(2) && map.erase(3), "only the grown block becomes idle");
    for (int i = 0; i < 8; ++i)
    {
        pause(2);
        check(map.maintain(64).m_status == LockFreeHashMapOk, "maintenance invokes installed shrink policy");
    }
    check(shrinkCalls != 0 && map.poolStats(stats).m_status == LockFreeHashMapOk && stats.capacity == 1,
        "configured shrink releases growth and preserves the floor");
    Map::Snapshot shrunk;
    check(map.find(1, shrunk).m_status == LockFreeHashMapOk && shrunk.m_value && *shrunk.m_value == 1 &&
        shrunk.m_version.m_instance == kept.m_version.m_instance && shrunk.m_version.m_sequence == kept.m_version.m_sequence &&
        map.size() == 1 && !map.contains(2) && !map.contains(3), "shrink preserves the survivor in the bucket");
    check(map.set(4, 40) && map.set(5, 50) && map.poolStats(stats).m_status == LockFreeHashMapOk &&
        stats.capacity == 3 && stats.occupied == 3 && stats.reservedCapacity == 0 &&
        stats.successfulGrowCount == 2 && observed == 4 && map.trySet(6, 60).m_status == LockFreeHashMapCapacityLimit,
        "same table regrows after shrink and respects the copied budget");
    Map::Snapshot again;
    check(map.find(1, again).m_status == LockFreeHashMapOk && again.m_value && *again.m_value == 1 &&
        again.m_version.m_instance == kept.m_version.m_instance && again.m_version.m_sequence == kept.m_version.m_sequence &&
        map.find(4, again).m_status == LockFreeHashMapOk && again.m_value && *again.m_value == 40 &&
        map.find(5, again).m_status == LockFreeHashMapOk && again.m_value && *again.m_value == 50,
        "post-shrink growth preserves untouched versions and publishes both new values");
    config.setGrowFreeThreshold(0);
    config.setDirectoryCapacity(1);
    Map limited(config);
    check(limited.set(1, 1) && limited.tryInsert(2, 2).m_status == LockFreeHashMapDirectoryFull &&
        limited.poolStats(stats).m_status == LockFreeHashMapOk && stats.lookupCacheEntries == 0 &&
        stats.reservedCapacity == 0, "unlimited slot budget still respects directory, disabled cache and reservation rollback");
    config.setDirectoryCapacity(4);
    Map expandable(config);
    for (int i = 0; i < 5; ++i)
    {
        check(expandable.tryInsert(i, i).m_committed, "minus one permits growth beyond previous maximum");
    }
    // 同一组设置同时覆盖零容量、撤销回调及缓存的独立开关。
    config.setInitialCapacity(0);
    config.setMaximumCapacity(0);
    config.setGrowPolicy(nullptr);
    config.setShrinkPolicy(nullptr);
    config.setGrowthObserver(nullptr);
    config.setInlineScalarValues(true);
    config.setLookupCacheCapacity(0);
    Map zero(config);
    check(zero.status() == LockFreeHashMapOk && zero.poolStats(stats).m_status == LockFreeHashMapOk &&
        stats.capacity == 0 && stats.lookupCacheEntries == 0 && zero.tryInsert(1, 1).m_status == LockFreeHashMapCapacityLimit,
        "zero maximum and disabled cache are independent settings");
    size_t oldObserved = observed, oldShrinkCalls = shrinkCalls;
    config.setMaximumCapacity(-1);
    Map lazy(config);
    check(lazy.set(1, 1) && lazy.poolStats(stats).m_status == LockFreeHashMapOk && stats.capacity == 64 &&
        lazy.maintain(1).m_status == LockFreeHashMapOk && observed == oldObserved && shrinkCalls == oldShrinkCalls,
        "cleared callbacks restore default growth and disable maintenance notifications");
    config.setInlineScalarValues(false);
    config.setProtectionRecordCount((std::numeric_limits<size_t>::max)());
    Map oversized(config);
    check(oversized.status() == LockFreeHashMapInvalidArgument, "unrepresentable protection storage is an invalid configuration");
    config.setProtectionRecordCount(5);
    config.setBucketCount(0);
    config.setMaximumCapacity(-2);
    Map invalidLimit(config);
    check(invalidLimit.status() == LockFreeHashMapInvalidArgument &&
        zero.configurePool(config).m_status == LockFreeHashMapInvalidArgument &&
        zero.tryInsert(1, 1).m_status == LockFreeHashMapCapacityLimit,
        "invalid negative budget is rejected without replacing the installed zero budget");
    config.setMaximumCapacity(2);
    Map resetBuckets(config);
    check(resetBuckets.status() == LockFreeHashMapOk && resetBuckets.bucketCount() == 1024 &&
        resetBuckets.set(1, 10) && resetBuckets.set(2, 20) &&
        resetBuckets.tryInsert(3, 30).m_status == LockFreeHashMapCapacityLimit,
        "zero bucket setting selects the default independently of a two-slot hard limit");
    config.setLookupCacheCapacity(3);
    Map invalid(config);
    check(invalid.status() == LockFreeHashMapInvalidArgument, "invalid cache size rejected even when disabled");
    for (int kind = 0; kind < 2; ++kind)
    {
        LockFreeHashMapConfig rejected;
        if (kind == 0)
        {
            rejected.setProtectionRecordCount(0);
        }
        else
        {
            rejected.setLookupCacheCapacity(size_t(1) << (sizeof(size_t) * 8 - 1));
        }
        // 首次申请就会失败。非法配置必须在申请之前返回，既有表配置不变。
        s_failAllocation.store(0);
        Map invalidTable(rejected);
        const LockFreeHashMapResult changed = zero.configurePool(rejected);
        const bool untouched = s_failAllocation.exchange(-1) == 0;
        check(untouched && invalidTable.status() == LockFreeHashMapInvalidArgument &&
            changed.m_status == LockFreeHashMapInvalidArgument && zero.trySet(42, 7).m_status == LockFreeHashMapCapacityLimit,
            "invalid protection and cache sizes rejected before allocation");
    }
    // 删除头标记尚未退役，下一次写入另一个桶时仍应优先摘除并复用。
    LockFreeHashMapConfig tiny;
    tiny.setInitialCapacity(1);
    tiny.setBucketCount(16);
    typedef LockFreeHashMap<LockFreeHashMapTestKey, int, LockFreeHashMapKeyHash, LockFreeHashMapKeyEqual> IdentityMap;
    IdentityMap erased(tiny);
    check(erased.set(LockFreeHashMapTestKey(1), 1) && erased.erase(LockFreeHashMapTestKey(1)) &&
        erased.set(LockFreeHashMapTestKey(2), 2) && erased.poolStats(stats).m_status == LockFreeHashMapOk &&
        stats.peakBudget == 1 && stats.occupied == 1 && stats.successfulGrowCount == 0 &&
        erased.value(LockFreeHashMapTestKey(2)) == 2, "erased head reused before growing on another bucket");
}

void LockFreeHashMapTests::pool()
{
    configuration();
    // 低位终态和最高地址位必须完整保留，CAS 失败必须写回实际观察值。
    LockFreeHashMapLink link;
    check(link.isLockFree() && link.load() == 0, "atomic link initial state");
    uintptr_t observed = 0;
    const uintptr_t allBits = (std::numeric_limits<uintptr_t>::max)();
    check(link.compareExchangeStrong(observed, allBits) && observed == 0 && link.load() == allBits,
        "atomic link successful publication");
    check(!link.compareExchangeStrong(observed, 7) && observed == allBits && link.load() == allBits,
        "atomic link failed CAS updates expected");
    link.store(3, std::memory_order_release);
    check(link.load(std::memory_order_acquire) == 3, "atomic link preserves terminal flags");
    typedef LockFreeHashMapPool<int> Pool;
    typedef LockFreeHashMapPoolSlot<int> Slot;
    LockFreeHashMapPoolConfig config;
    config.inlineScalarValues = false;
    config.initialCapacity = 2;
    config.maximumCapacity = 6;
    config.directoryCapacity = 8;
    // 固定请求两槽，核对成功增长计数和硬上限
    config.growPolicy = [](const LockFreeHashMapGrowContext& context)
    {
        (void)context;
        return size_t(2);
    };
    {
        LockFreeHashMap<int, int> configured(7, config);
        LockFreeHashMapPoolStats directMetrics = {};
        check(configured.status() == LockFreeHashMapOk && configured.bucketCount() == 8,
            "configured constructor preserves bucket normalization");
        check(configured.poolStats(directMetrics).m_status == LockFreeHashMapOk, "configured pool metrics available");
        check(directMetrics.capacity == 2 && directMetrics.successfulGrowCount == 0,
            "configured constructor does not allocate the default pool first");
        check(configured.set(1, 3) && configured.value(1) == 3, "configured constructor accepts operations");
        LockFreeHashMapPoolConfig invalid = config;
        invalid.maximumCapacity = -2;
        LockFreeHashMap<int, int> rejectedDirect(8, invalid);
        check(rejectedDirect.status() == LockFreeHashMapInvalidArgument, "configured constructor rejects invalid pool");
    }
    bool reachedSuccess = false;
    for (int32_t injection = 0; injection < 24; ++injection)
    {
        const long long beforeDirect = s_liveAllocations.load();
        s_failAllocation.store(injection);
        {
            LockFreeHashMap<int, int> configured(8, config);
            // 关闭可选缓存后，只要命中构造申请就必须报告失败。保留注入证据再解除故障。
            const bool injected = s_failAllocation.exchange(-1) < 0;
            check((injection != 0 || injected) && (!injected || !reachedSuccess) &&
                configured.status() == (injected ? LockFreeHashMapNoMemory : LockFreeHashMapOk),
                "configured constructor status matches each actual allocation failure");
            if (!injected)
            {
                reachedSuccess = true;
                check(configured.set(1, 5) && configured.value(1) == 5, "uninterrupted configured map is usable");
            }
        }
        check(s_liveAllocations.load() == beforeDirect, "configured constructor failure releases partial resources");
    }
    check(reachedSuccess, "allocation sweep extends beyond the last required constructor allocation");
    Pool pool;
    check(pool.initialize(config) == LockFreeHashMapOk, "bitmap pool initialized");
    Slot* slots[6] = {};
    {
        LockFreeHashMapEpochGuard guard(pool.epoch());
        check(guard.record() != nullptr, "pool operation record available");
        LockFreeHashMapStatus status;
        for (int i = 0; i < 6; ++i)
        {
            slots[i] = pool.acquire(*guard.record(), status);
            check(slots[i] != nullptr && status == LockFreeHashMapOk, "pooled payload acquired");
            ::new (static_cast<void*>(&slots[i]->m_payload)) int(i);
            slots[i]->m_kind.store(1);
            if (i == 1)
            {
                check(pool.stats().capacity == 2 && pool.stats().successfulGrowCount == 0, "zero threshold grows only after exhaustion");
            }
        }
        check(pool.stats().capacity == 6 && pool.stats().successfulGrowCount == 2, "fixed growth publishes two batches");
        check(pool.acquire(*guard.record(), status) == nullptr && status == LockFreeHashMapCapacityLimit, "full pool returns capacity status");
        pool.retire(slots[0]);
        check(pool.reclaim() == 0 && pool.acquire(*guard.record(), status) == nullptr,
            "paused epoch retains retired payload and hard budget");
    }
    check(pool.reclaim() == 1, "retirement reclaimed after operation leaves");
    {
        LockFreeHashMapEpochGuard guard(pool.epoch());
        check(guard.record() != nullptr, "reuse record available");
        LockFreeHashMapStatus status;
        Slot* reused = pool.acquire(*guard.record(), status);
        check(reused == slots[0] && status == LockFreeHashMapOk && pool.stats().capacity == 6,
            "only the retired slot may be reused at the hard maximum");
        for (int i = 1; i < 6; ++i)
        {
            check(slots[i]->m_kind.load() == 1 && *slots[i]->livePayload() == i, "other payloads survive reclamation");
        }
        ::new (static_cast<void*>(&slots[0]->m_payload)) int(8);
        slots[0]->m_kind.store(1);
        for (int i = 0; i < 6; ++i)
        {
            check(*slots[i]->livePayload() == (i ? i : 8), "slot reuse preserves independent payloads");
            pool.release(slots[i]);
        }
    }
    // 一个维护者连续观察整块空闲后释放，回收不能低于初始容量
    LockFreeHashMapShrinkPolicy shrink = [](const LockFreeHashMapShrinkContext& context)
    {
        (void)context;
        return LockFreeHashMapShrinkDecision(100, 2);
    };
    pool.setPolicies(config.growPolicy, shrink);
    check(pool.shrink().m_status == LockFreeHashMapOk && pool.stats().closedCapacity == 0,
        "first observation does not close a block");
    const double startIdle = timestamp();
    for (size_t i = 0; i < 64 && timestamp() - startIdle < 0.005; ++i)
    {
        pause(5);
    }
    check(timestamp() - startIdle >= 0.005, "idle interval elapsed on the monotonic clock");
    const LockFreeHashMapResult closing = pool.shrink();
    check(closing.m_status == LockFreeHashMapOk && closing.m_count == 0 && pool.stats().closedCapacity == 4,
        "close only the two excess blocks");
    const LockFreeHashMapResult released = pool.shrink();
    check(released.m_status == LockFreeHashMapOk && released.m_count == 4, "capacity release follows closing");
    check(pool.stats().capacity == 2 && pool.stats().budget == 2 && pool.stats().successfulGrowCount == 2,
        "multi-block shrink preserves floor and cumulative growth history");

    LockFreeHashMap<int, int> map;
    config.initialCapacity = 1;
    config.maximumCapacity = 1;
    check(map.configurePool(config).m_status == LockFreeHashMapOk && map.set(1, 2), "fixed map uses one merged key value slot");
    check(map.trySet(1, 3).m_status == LockFreeHashMapCapacityLimit && map.value(1) == 2, "full replacement preserves current version");
    check(map.erase(1) && map.empty() && map.set(2, 3), "full deletion and next allocation reclaim without a tombstone slot");
    map.clearAndFreeMemory();
    check(map.retainedNodeCount() == 0 && map.set(3, 4), "explicit free permits reuse");
    LockFreeHashMap<int, int> positive;
    config.initialCapacity = 1;
    config.maximumCapacity = 8;
    config.growFreeThreshold = 1;
    check(positive.configurePool(config).m_status == LockFreeHashMapOk && positive.set(1, 2), "positive threshold admission");
    LockFreeHashMapPoolStats metrics = {};
    check(positive.poolStats(metrics).m_status == LockFreeHashMapOk, "positive threshold metrics available");
    check(metrics.capacity > 1, "positive threshold pre-growth");
    LockFreeHashMap<int, int> rejected;
    config.maximumCapacity = -2;
    check(rejected.configurePool(config).m_status == LockFreeHashMapInvalidArgument, "negative maximum refused");
    config.maximumCapacity = 0;
    check(rejected.configurePool(config).m_status == LockFreeHashMapInvalidArgument, "maximum below initial refused");
    config.maximumCapacity = 8;
    // 策略抛出可捕获异常，不允许偷偷改用默认扩容
    config.growPolicy = [](const LockFreeHashMapGrowContext&) -> size_t { throw std::runtime_error("growth"); };
    check(rejected.configurePool(config).m_status == LockFreeHashMapOk && rejected.set(1, 2), "pre-growth failure preserves granted slot");
    check(rejected.trySet(2, 3).m_status == LockFreeHashMapUserException, "demand growth reports callback failure");
    check(rejected.setPoolPolicies([](const LockFreeHashMapGrowContext&) { return size_t(0); }, config.shrinkPolicy).m_status == LockFreeHashMapOk,
        "成功安装拒绝增长策略");
    check(rejected.trySet(2, 3).m_status == LockFreeHashMapGrowthDeclined, "zero request is an explicit refusal");
    check(rejected.setPoolPolicies([](const LockFreeHashMapGrowContext&) { return (std::numeric_limits<size_t>::max)(); }, config.shrinkPolicy).m_status == LockFreeHashMapOk,
        "成功安装极大增长策略");
    check(rejected.set(2, 3), "huge request safely clipped");
    check(rejected.poolStats(metrics).m_status == LockFreeHashMapOk, "growth reservation metrics available");
    check(metrics.capacity == 8 && metrics.reservedCapacity == 0, "growth and reservations obey maximum");
}

void LockFreeHashMapTests::model()
{
    LockFreeHashMap<int, int, LockFreeHashMapCollisionHash> map(7);
    std::map<int, int> model;
    uint32_t random = 0x5eed1234;
    check(map.bucketCount() == 8, "bucket normalization");
    LockFreeHashMap<int, int> invalid((std::numeric_limits<size_t>::max)());
    check(invalid.status() == LockFreeHashMapInvalidArgument, "bucket overflow refused");
    for (int step = 0; step < 10000; ++step)
    {
        random = random * 1664525U + 1013904223U;
        int key = int((random >> 8) % 47);
        int op = int(random % 13);
        if (op < 4)
        {
            check(map.set(key, step), "model set accepted");
            model[key] = step;
        }
        else if (op < 7)
        {
            bool expected = model.insert(std::make_pair(key, step)).second;
            check(map.insert(key, step) == expected, "model insert identity");
        }
        else if (op < 9)
        {
            bool expected = model.erase(key) != 0;
            check(map.erase(key) == expected, "model erase identity");
        }
        else if (op == 12)
        {
            map.clear();
            model.clear();
        }
        else
        {
            int actual = -1;
            bool found = map.get(key, actual);
            check(found == (model.count(key) != 0) && (found || actual == -1), "model found state and unchanged miss output");
            if (found)
            {
                check(actual == model[key], "model value");
            }
        }
        // 每次变更立即比对，避免后续清空或覆盖掩盖中间错误，最后一步也要核对。
        if (op < 9 || op == 12 || step == 9999)
        {
            std::vector<std::pair<int, int>> pairs = map.toVector();
            std::map<int, int> actual(pairs.begin(), pairs.end());
            check(actual == model && pairs.size() == model.size() && map.size() == model.size(), "full collision independent set");
        }
    }
    map.clear();
    for (int i = 0; i < 128; ++i)
    {
        check(map.maintain(256).m_status == LockFreeHashMapOk, "maintenance succeeds during model and pause checks");
    }
    check(map.retainedNodeCount() == 0, "clear recovers old generations");
    map[4] = 7;
    map[5] = map[4];
    check(int(map[5]) == 7 && map.count(4) == 1 && map.remove(4), "legacy proxies and aliases");
    // 下标是允许抛出异常的特例，容量失败不能静默成功，也不能覆盖原值。
    LockFreeHashMapPoolConfig limited;
    limited.initialCapacity = 1;
    limited.maximumCapacity = 1;
    LockFreeHashMap<int, int> limitedMap(16, limited);
    limitedMap[1] = 10;
    bool caught = false;
    try
    {
        limitedMap[1] = 20;
    }
    catch (const LockFreeHashMapAssignmentError& error)
    {
        caught = error.status() == LockFreeHashMapCapacityLimit;
    }
    check(caught && limitedMap.value(1) == 10 && limitedMap.size() == 1, "subscript capacity exception preserves old value");
    LockFreeHashMapResult refused = limitedMap.trySet(1, 20);
    check(refused.m_status == LockFreeHashMapCapacityLimit && !refused.m_committed, "ordinary setter still returns status");
    map[10] = map[9999];
    check(map.value(10, -1) == 0, "proxy missing source retains default semantics");
    LockFreeHashMap<int, int, LockFreeHashMapCollisionHash>::Snapshot beforeFailure, afterFailure;
    check(map.set(10, 53) && map.find(10, beforeFailure).m_status == LockFreeHashMapOk,
        "proxy destination starts with a non-default value");
    // 来源快照分配失败必须抛出错误，不能把默认值写入目标。
    s_failAllocation.store(0);
    caught = false;
    try
    {
        map[10] = map[5];
    }
    catch (const LockFreeHashMapAssignmentError& error)
    {
        caught = error.status() == LockFreeHashMapNoMemory;
    }
    s_failAllocation.store(-1);
    check(caught && map.find(10, afterFailure).m_status == LockFreeHashMapOk && afterFailure.m_value &&
        *afterFailure.m_value == 53 && beforeFailure.m_version.m_sequence == afterFailure.m_version.m_sequence &&
        beforeFailure.m_version.m_instance == afterFailure.m_version.m_instance, "proxy failure preserves value and version");
    auto proxy = map[10];
    const auto& same = proxy;
    proxy = same;
    check(map.find(10, afterFailure).m_status == LockFreeHashMapOk &&
        beforeFailure.m_version.m_sequence == afterFailure.m_version.m_sequence &&
        proxy.value(-2) == 53 && map[9999].value(-2) == -2, "proxy self-assignment and custom default");
    decltype(proxy) detached(nullptr, 10);
    int unchanged = 79;
    caught = false;
    try
    {
        detached = 23;
    }
    catch (const LockFreeHashMapAssignmentError& error)
    {
        caught = error.status() == LockFreeHashMapInvalidArgument;
    }
    check(caught && !detached.get(unchanged) && unchanged == 79 && detached.value(-2) == -2,
        "detached proxy reports invalid writes without changing read output");
    LockFreeHashMap<int, int, LockFreeHashMapCollisionHash> source;
    check(source.set(10, 97) && map.value(10) == 53, "distinct tables start with different values");
    LockFreeHashMapConfig only;
    only.setProtectionRecordCount(1);
    LockFreeHashMap<int, int, LockFreeHashMapCollisionHash> busy(only);
    check(busy.set(1, 10), "single-record source for detached proxy assignment");
    caught = false;
    const LockFreeHashMapResult visit = busy.forEachResult([&](const int& key, const int&)
    {
        try
        {
            detached = busy[key];
        }
        catch (const LockFreeHashMapAssignmentError& error)
        {
            caught = error.status() == LockFreeHashMapInvalidArgument;
        }
    });
    check(caught && visit.m_status == LockFreeHashMapOk && visit.m_count == 1 && busy.value(1) == 10,
        "detached destination fails before borrowing a record from the source");
    proxy = source[10];
    check(source.value(10) == 97 && map.find(10, beforeFailure).m_status == LockFreeHashMapOk &&
        beforeFailure.m_value && *beforeFailure.m_value == 97, "proxy uses its own source table");
    caught = false;
    try
    {
        proxy = detached;
    }
    catch (const LockFreeHashMapAssignmentError& error)
    {
        caught = error.status() == LockFreeHashMapInvalidArgument;
    }
    check(caught && map.find(10, afterFailure).m_status == LockFreeHashMapOk && afterFailure.m_value &&
        *afterFailure.m_value == 97 && beforeFailure.m_version.m_sequence == afterFailure.m_version.m_sequence,
        "detached source leaves destination unmodified");
}

void LockFreeHashMapTestVisitAccess::operator()(const int& key, const int& value) const
{
    (void)key;
    (void)value;
    ++m_calls[0];
}

void LockFreeHashMapTestVisitAccess::operator()(int& key, const int& value) const
{
    (void)key;
    (void)value;
    ++m_calls[1];
}

void LockFreeHashMapTestVisitAccess::operator()(const int& key, int& value) const
{
    (void)key;
    (void)value;
    ++m_calls[1];
}

void LockFreeHashMapTestVisitAccess::operator()(int& key, int& value) const
{
    (void)key;
    (void)value;
    ++m_calls[1];
}

/** 模拟用户回调所属作用域中的同名函数。内部判空应限定调用库自己的模板。
@param [in] visitor 借用的访问器
@return 若误用此重载将错误地拒绝有效回调
*/
static bool LockFreeHashMapNullCallback(const LockFreeHashMapTestVisitAccess& visitor)
{
    (void)visitor;
    return true;
}

void LockFreeHashMapTests::versions()
{
    {
        LockFreeHashMap<int, int> map;
        int calls[2] = {};
        LockFreeHashMapTestVisitAccess visitor = { calls };
        check(LockFreeHashMapNullCallback(visitor) && map.set(7, 9), "prepare a valid visitor with a same-named user overload");
        const LockFreeHashMap<int, int>& view = map;
        LockFreeHashMapResult visited = view.forEachResult(visitor);
        check(visited.m_status == LockFreeHashMapOk && visited.m_count == 1 && view.forEach(visitor) == 1 &&
            calls[0] == 2 && calls[1] == 0, "both traversal APIs expose only const published keys and values");
    }
    {
        typedef std::function<void()> Action;
        typedef void (*Visitor)(const int&, const Action&);
        Visitor target = [](const int&, const Action& action) { action(); };
        LockFreeHashMap<int, Action> map;
        int calls = 0;
        Action reset = [&target, &calls]() { ++calls; target = nullptr; };
        check(map.set(1, reset) && map.set(2, reset), "prepare two entries for borrowed callback");
        LockFreeHashMapResult result = map.forEachResult(std::ref(target));
        check(result.m_status == LockFreeHashMapInvalidArgument && result.m_count == 1 && calls == 1 &&
            map.forEachResult(std::cref(target)).m_count == 0 && map.forEachResult(std::cref(target)).m_status == LockFreeHashMapInvalidArgument,
            "borrowed function pointer cleared by first delivery stops before next invocation");
#if defined(_WIN32) && (defined(_M_IX86) || defined(__i386__))
        void (__stdcall *emptyVisitor)(const int&, const Action&) = nullptr;
        check(map.forEachResult(emptyVisitor).m_status == LockFreeHashMapInvalidArgument,
            "Win32 stdcall null callback is recognized before traversal");
#endif
    }
    {
        // 借用成员函数指针。首次回调主动清空指针后，不得再次调用空目标。
        typedef std::function<void()> Action;
        struct VisitKey
        {
            int m_id;
            bool operator==(const VisitKey& other) const { return m_id == other.m_id; }
            void accept(const Action& action) const { action(); }
        };
        struct VisitHash
        {
            size_t operator()(const VisitKey& key) const { return static_cast<size_t>(key.m_id); }
        };
        typedef void (VisitKey::*Visitor)(const Action&) const;
        Visitor target = nullptr;
        LockFreeHashMap<VisitKey, Action, VisitHash> map;
        int calls = 0;
        Action reset = [&target, &calls]() { ++calls; target = nullptr; };
        VisitKey first = { 1 };
        VisitKey second = { 2 };
        check(map.set(first, reset) && map.set(second, reset), "prepare two entries for a borrowed member callback");
        const LockFreeHashMapResult empty = map.forEachResult(std::cref(target));
        check(empty.m_status == LockFreeHashMapInvalidArgument && empty.m_count == 0 && calls == 0,
            "null borrowed member function pointer is rejected before traversal");
        target = &VisitKey::accept;
        const LockFreeHashMapResult resetResult = map.forEachResult(std::ref(target));
        check(resetResult.m_status == LockFreeHashMapInvalidArgument && resetResult.m_count == 1 && calls == 1 &&
            target == nullptr, "member pointer cleared after first delivery is never invoked again");
    }
    check(LockFreeHashMapMigration::run(), "compiled ProcessWork caches and registry migration");
    typedef LockFreeHashMap<int, int> Map;
    Map map;
    Map other;
    Map::Snapshot old;
    Map::Snapshot actual;
    check(map.insertIfAbsent(1, 10, old).m_committed, "first publication");
    check(map.insertIfAbsent(1, 20, actual).m_status == LockFreeHashMapExists && actual.m_value && *actual.m_value == 10, "loser sees winner");
    check(other.set(1, 10) && other.eraseIf(1, old.m_version).m_status == LockFreeHashMapVersionMismatch, "cross-instance refusal");
    check(map.compareExchange(1, old.m_version, 10, &actual).m_committed, "same value gets new version");
    check(map.eraseIf(1, old.m_version).m_status == LockFreeHashMapVersionMismatch, "old equal value token refused");
    check(map.eraseIf(1, actual.m_version).m_committed && map.set(1, 10), "delete and reinsert");
    check(!map.compareExchange(1, actual.m_version, 20).m_committed, "reinsertion invalidates old identity");
    check(map.find(1, old).m_status == LockFreeHashMapOk && old.m_value, "clear前成功取得独立快照");
    map.clear();
    check(map.set(1, 20) && !map.eraseIf(1, old.m_version).m_committed, "clear separates identities");
    check(*old.m_value == 10, "snapshot independent after clear");
    for (int i = 0; i < 5000; ++i)
    {
        check(map.set(1, i), "version churn accepted");
    }
    check(!map.eraseIf(1, old.m_version).m_committed && map.retainedNodeCount() < 128, "address reuse no old token and bounded history");
    // 非空输出反复接收新快照，旧引用仍独立存活；版本输入允许与输出为同一对象。
    Map::Snapshot reused;
    check(map.find(1, reused).m_status == LockFreeHashMapOk && reused.m_value, "snapshot reuse fixture");
    Map::Snapshot held = reused;
    check(map.trySet(1, 6000, &reused).m_committed && reused.m_value && *reused.m_value == 6000 && *held.m_value == 4999,
        "snapshot handoff keeps escaped old value");
    check(reused.m_value.use_count() == 1 && held.m_value.use_count() == 1, "snapshot handoff retains no temporary owners");
    check(map.compareExchange(1, reused.m_version, 6001, &reused).m_committed && reused.m_value && *reused.m_value == 6001,
        "snapshot version input aliases output");
    const LockFreeHashMapVersion expectedTake = reused.m_version;
    // 用异表且不同序号的值作哨兵，能辨认值未变但身份字段被提前改写。
    check(other.trySet(1, 88, &reused).m_committed && reused.m_value &&
        reused.m_version.m_instance != expectedTake.m_instance && reused.m_version.m_sequence != expectedTake.m_sequence,
        "snapshot failure sentinel differs in both identity fields");
    const Map::Snapshot preserved = reused;
    s_failAllocation.store(0);
    LockFreeHashMapResult failedCopy = map.find(1, reused);
    s_failAllocation.store(-1);
    check(failedCopy.m_status == LockFreeHashMapNoMemory && !failedCopy.m_committed &&
        reused.m_version.m_instance == preserved.m_version.m_instance && reused.m_value == preserved.m_value &&
        reused.m_version.m_sequence == preserved.m_version.m_sequence, "snapshot allocation failure preserves both output fields");
    // 改用与当前条目不同的已有快照，删除却未交付输出也必须失败。
    reused = held;
    const LockFreeHashMapResult taken = map.take(1, reused);
    check(taken.m_status == LockFreeHashMapOk && taken.m_committed && reused.m_value && *reused.m_value == 6001 &&
        reused.m_version.m_instance == expectedTake.m_instance && reused.m_version.m_sequence == expectedTake.m_sequence &&
        *held.m_value == 4999 && !map.contains(1), "take replaces populated output");
    check(map.set(1, 4999), "restore traversal fixture");
    // 布尔向量在 v120 没有 emplace_back，导出仍须保留这类合法模板实例。
    LockFreeHashMap<bool, bool> booleanMap;
    check(booleanMap.set(false, true) && booleanMap.set(true, false), "boolean export fixture");
    std::vector<bool> booleanKeys = booleanMap.keys();
    std::vector<bool> booleanValues = booleanMap.values();
    check(booleanKeys.size() == 2 && std::count(booleanKeys.begin(), booleanKeys.end(), true) == 1 &&
        booleanValues.size() == 2 && std::count(booleanValues.begin(), booleanValues.end(), true) == 1,
        "boolean key and value export remains supported");
    Map::Snapshot escaped;
    {
        Map temporary;
        check(temporary.insertIfAbsent(2, 77, escaped).m_committed && escaped.m_value, "临时实例成功发布拥有式快照");
    }
    check(*escaped.m_value == 77 && other.eraseIf(1, escaped.m_version).m_status == LockFreeHashMapVersionMismatch, "snapshot outlives instance");
    int callbacks = 0;
    bool reentered = true;
    // key、value 只在回调内借用；回调执行本场景校验或异常注入，无返回值
    LockFreeHashMapResult walked = map.forEachResult([&](const int& key, const int& value)
    {
        (void)value;
        ++callbacks;
        bool removed = map.erase(key);
        bool written = map.set(key, 44);
        reentered = reentered && removed && written;
    });
    check(walked.m_status == LockFreeHashMapOk && callbacks == 1 && reentered,
        "callback reentry commits erase and replacement without duplicate replay");
}

void LockFreeHashMapTests::exceptions()
{
    // -1 是关闭暂停的控制值，合法的负载荷不能把关闭状态当作命中的暂停点。
    const int beforeFixture = LockFreeHashMapTestValue::s_live.load();
    LockFreeHashMapTestValue::s_pauseValue.store(-1);
    LockFreeHashMapTestValue::s_pauseDestructor.store(-1);
    LockFreeHashMapTestValue::s_entered.store(false);
    LockFreeHashMapTestValue::s_resume.store(true);
    {
        LockFreeHashMapTestValue negative(-1);
        LockFreeHashMapTestValue copied(negative);
        check(copied.m_value == -1, "negative fixture payload copied intact");
    }
    LockFreeHashMapTestValue::s_resume.store(false);
    check(!LockFreeHashMapTestValue::s_entered.load() && LockFreeHashMapTestValue::s_live.load() == beforeFixture,
        "disabled fixture pause never triggers for negative payload");
    typedef LockFreeHashMap<int, LockFreeHashMapTestValue, LockFreeHashMapTestHash, LockFreeHashMapTestEqual> Map;
    {
        Map map;
        LockFreeHashMapTestValue a(10);
        LockFreeHashMapTestValue b(20);
        Map::Snapshot before;
        check(map.insertIfAbsent(1, a, before).m_committed, "exception fixture");
        Map foreign;
        Map::Snapshot marker;
        check(foreign.set(1, a) && foreign.trySet(1, b, &marker).m_committed && marker.m_value &&
            marker.m_version.m_instance != before.m_version.m_instance && marker.m_version.m_sequence != before.m_version.m_sequence,
            "failure output uses an unrelated complete snapshot");
        for (int kind = 0; kind < 2; ++kind)
        {
            std::atomic<int>& fault = kind == 0 ? LockFreeHashMapTestHash::s_fail : LockFreeHashMapTestEqual::s_fail;
            Map::Snapshot output = marker;
            Map::Snapshot writeOutput = marker;
            fault.store(2);
            const LockFreeHashMapResult found = map.find(1, output);
            const LockFreeHashMapResult written = map.trySet(1, b, &writeOutput);
            const LockFreeHashMapResult removed = map.tryErase(1);
            fault.store(0);
            check(found.m_status == LockFreeHashMapNoMemory && !found.m_committed &&
                written.m_status == LockFreeHashMapNoMemory && !written.m_committed &&
                removed.m_status == LockFreeHashMapNoMemory && !removed.m_committed &&
                output.m_value == marker.m_value && output.m_version.m_instance == marker.m_version.m_instance &&
                output.m_version.m_sequence == marker.m_version.m_sequence &&
                writeOutput.m_value == marker.m_value && writeOutput.m_version.m_instance == marker.m_version.m_instance &&
                writeOutput.m_version.m_sequence == marker.m_version.m_sequence,
                "allocation failures in hash and equality preserve outputs for reads and writes");
        }
        LockFreeHashMapTestHash::s_fail.store(true);
        const LockFreeHashMapResult hashFailure = map.trySet(1, b);
        LockFreeHashMapTestHash::s_fail.store(false);
        check(hashFailure.m_status == LockFreeHashMapUserException && !hashFailure.m_committed, "hash failure is explicit");
        LockFreeHashMapTestEqual::s_fail.store(true);
        const LockFreeHashMapResult setFailure = map.trySet(1, b);
        const LockFreeHashMapResult eraseFailure = map.tryErase(1);
        LockFreeHashMapTestEqual::s_fail.store(false);
        check(setFailure.m_status == LockFreeHashMapUserException && !setFailure.m_committed &&
            eraseFailure.m_status == LockFreeHashMapUserException && !eraseFailure.m_committed,
            "comparison failure cannot report absence or commit a mutation");
        const Map::Snapshot saved = before;
        LockFreeHashMapTestValue::s_failCopy.store(LockFreeHashMapTestValue::s_copies.load());
        const LockFreeHashMapResult replaceFailure = map.compareExchange(1, before.m_version, b);
        LockFreeHashMapTestValue::s_failCopy.store(LockFreeHashMapTestValue::s_copies.load());
        const LockFreeHashMapResult takeFailure = map.take(1, before);
        LockFreeHashMapTestValue::s_failCopy.store(-1);
        Map::Snapshot actual;
        check(replaceFailure.m_status == LockFreeHashMapUserException && !replaceFailure.m_committed &&
            takeFailure.m_status == LockFreeHashMapUserException && !takeFailure.m_committed &&
            before.m_value == saved.m_value && before.m_version.m_instance == saved.m_version.m_instance &&
            before.m_version.m_sequence == saved.m_version.m_sequence &&
            map.find(1, actual).m_status == LockFreeHashMapOk && actual.m_value && actual.m_value->m_value == 10 &&
            actual.m_version.m_instance == saved.m_version.m_instance && actual.m_version.m_sequence == saved.m_version.m_sequence,
            "failed replace and take preserve output and published version");
        // key、value 只在回调内借用；回调执行本场景校验或异常注入，无返回值
        check(map.forEachResult([](const int& key, const LockFreeHashMapTestValue& value)
        {
            (void)key;
            (void)value;
            throw std::runtime_error("callback");
        }).m_status == LockFreeHashMapUserException, "callback exception reported");
        check(map.eraseIf(1, before.m_version).m_committed, "exception paths release protections");
        // 第二次复制失败仍须销毁第一份副本，不能留下部分导出结果。
        check(map.set(1, a) && map.set(2, b) && map.set(3, a), "partial export fixture initialized");
        int live = LockFreeHashMapTestValue::s_live.load();
        LockFreeHashMapTestValue::s_failCopy.store(LockFreeHashMapTestValue::s_copies.load() + 1);
        bool emptyValues = map.values().empty();
        LockFreeHashMapTestValue::s_failCopy.store(-1);
        check(emptyValues && LockFreeHashMapTestValue::s_live.load() == live && map.size() == 3,
            "partial value export failure releases constructed elements and preserves source");
        LockFreeHashMapTestValue::s_failCopy.store(LockFreeHashMapTestValue::s_copies.load() + 1);
        bool emptyPairs = map.toVector().empty();
        LockFreeHashMapTestValue::s_failCopy.store(-1);
        check(emptyPairs && LockFreeHashMapTestValue::s_live.load() == live && map.keys().size() == 3,
            "partial pair export failure releases constructed elements and preserves source");
        int calls = 0;
        // 对外遍历在第二次回调失败时仍须精确报告第一次正常完成，失败回调不能计入完成数。
        LockFreeHashMapResult partial = map.forEachResult([&calls](const int& key, const LockFreeHashMapTestValue& value)
        {
            (void)key;
            (void)value;
            if (++calls == 2)
            {
                throw 77;
            }
        });
        check(partial.m_status == LockFreeHashMapUserException && partial.m_count == 1 && calls == 2 &&
            map.values().size() == 3 && map.toVector().size() == 3,
            "public traversal retains completed count and exports recover after partial failures");
    }
    check(LockFreeHashMapTestValue::s_live.load() == 0, "all payloads destroyed exactly once");
    // 逐点覆盖构造、配置、更新及拥有式 take 到达的每次申请
    const std::string stable("stable");
    const std::string next("next");
    const std::string capture(300, 'x');
    // context 为本次池状态快照；返回该场景要求的增长数量或收缩决策
    const LockFreeHashMapGrowPolicy policy = [capture](const LockFreeHashMapGrowContext& context)
    {
        (void)context;
        return capture.empty() ? size_t(0) : size_t(8);
    };
    size_t rejectedPolicies = 0;
    bool completedPolicy = false;
    for (int injection = 0; injection < 8; ++injection)
    {
        bool caught = false;
        size_t requested = 0;
        long long beforePolicy = s_liveAllocations.load();
        s_failAllocation.store(injection);
        try
        {
            // context 为本次池状态快照；返回该场景要求的增长数量或收缩决策
            LockFreeHashMapGrowPolicy prepared = [capture](const LockFreeHashMapGrowContext& context)
            {
                (void)context;
                return capture.size() == 300 && capture.find_first_not_of('x') == std::string::npos ? size_t(8) : size_t(0);
            };
            const LockFreeHashMapGrowContext context = {};
            requested = prepared(context);
        }
        catch (const std::bad_alloc&)
        {
            caught = true;
            ++rejectedPolicies;
        }
        const bool injected = s_failAllocation.exchange(-1) < 0;
        // v120 字符串扩大容量失败后会按精确长度重试，单次注入也允许完整恢复。
        check(caught ? injected && requested == 0 : requested == 8,
            "policy preparation either propagates the injection or preserves the complete capture");
        completedPolicy = completedPolicy || (!caught && !injected);
        check(s_liveAllocations.load() == beforePolicy, "policy preparation failure releases holder and partial callable");
    }
    check(rejectedPolicies != 0 && completedPolicy, "policy allocation fixture covers rejection and success");
    // 只有空返回容器本身需要分配时，才允许其构造或移动向调用方传播分配异常。
    const long long beforeEmpty = s_allocations.load();
    {
        std::vector<int> keys;
        std::vector<std::string> values;
        std::vector<std::pair<int, std::string>> pairs;
        check(keys.empty() && values.empty() && pairs.empty(), "empty export objects");
    }
    const bool proxyAllocates = s_allocations.load() > beforeEmpty;
    long long observedAllocations = 0;
    long long beforeLive = s_liveAllocations.load();
    for (int injection = -1; injection < 128; ++injection)
    {
        long long beforeAlloc = s_allocations.load();
        long long beforeIteration = s_liveAllocations.load();
        s_failAllocation.store(injection);
        bool completed = false;
        {
            typedef LockFreeHashMap<int, std::string> StringMap;
            // 故障只触发一次。后续操作不得把之前的失败当成本次失败的依据。
            const auto failedHere = [](long long before) -> bool
            {
                return before >= 0 && LockFreeHashMapTests::s_failAllocation.load() < 0;
            };
            StringMap map(1);
            check(map.status() == LockFreeHashMapOk || (failedHere(injection) && map.status() == LockFreeHashMapNoMemory),
                "allocation failure during initialization has an explicit status");
            if (map.status() == LockFreeHashMapOk)
            {
                LockFreeHashMapPoolConfig config;
                config.initialCapacity = 0;
                config.maximumCapacity = 8;
                config.directoryCapacity = 4;
                LockFreeHashMapPoolStats oldPool = {};
                check(map.poolStats(oldPool).m_status == LockFreeHashMapOk && oldPool.capacity != 0,
                    "observe original pool before reconfiguration");
                const long long beforeConfig = s_failAllocation.load();
                const LockFreeHashMapResult configured = map.configurePool(config);
                check(!configured.m_committed && (configured.m_status == LockFreeHashMapOk ||
                    (failedHere(beforeConfig) && configured.m_status == LockFreeHashMapNoMemory)), "configuration succeeds or rolls back");
                if (configured.m_status == LockFreeHashMapOk)
                {
                    LockFreeHashMapPoolStats newPool = {};
                    check(map.poolStats(newPool).m_status == LockFreeHashMapOk && newPool.capacity == 0 && newPool.budget == 0,
                        "successful configuration installs the requested empty pool");
                    check(map.setPoolPolicies(policy, LockFreeHashMapShrinkPolicy()).m_status == LockFreeHashMapOk,
                        "install prepared callbacks without copying the target");
                    StringMap::Snapshot snapshot;
                    const long long beforeWrite = s_failAllocation.load();
                    const LockFreeHashMapResult write = map.insertIfAbsent(1, stable, snapshot);
                    if (write.m_committed)
                    {
                        check(write.m_status == LockFreeHashMapOk && snapshot.m_value && *snapshot.m_value == stable &&
                            snapshot.m_version.m_instance && snapshot.m_version.m_sequence, "insert snapshot matches publication");
                        bool visited = false;
                        // 借用本次条目的键值，只有与独立输入完全相同才标记已访问。
                        const LockFreeHashMapResult walk = map.forEachResult([&](const int& key, const std::string& value)
                        {
                            visited = key == 1 && value == stable;
                        });
                        check(walk.m_status == LockFreeHashMapOk && walk.m_count == 1 && visited,
                            "allocation path visits the published value");
                        bool exported = true;
                        for (size_t operation = 0; operation < 3; ++operation)
                        {
                            const long long beforeExport = s_failAllocation.load();
                            bool present = false;
                            try
                            {
                                if (operation == 0)
                                {
                                    const std::vector<int> keys = map.keys();
                                    present = !keys.empty();
                                    check(!present || (keys.size() == 1 && keys[0] == 1), "keys returns the only key");
                                }
                                else if (operation == 1)
                                {
                                    const std::vector<std::string> values = map.values();
                                    present = !values.empty();
                                    check(!present || (values.size() == 1 && values[0] == stable), "values returns the only value");
                                }
                                else
                                {
                                    const std::vector<std::pair<int, std::string>> pairs = map.toVector();
                                    present = !pairs.empty();
                                    check(!present || (pairs.size() == 1 && pairs[0].first == 1 && pairs[0].second == stable),
                                        "toVector returns the only key and value together");
                                }
                            }
                            catch (const std::bad_alloc&)
                            {
                                // 独立的整表专项按载荷字节数强制拒绝三种数组申请。
                                check(proxyAllocates && failedHere(beforeExport), "only allocating vector wrappers may throw");
                                present = false;
                            }
                            check(present || failedHere(beforeExport), "each missing export requires its own allocation failure");
                            exported = exported && present;
                        }
                        const StringMap::Snapshot previous = snapshot;
                        const long long beforeChange = s_failAllocation.load();
                        const LockFreeHashMapResult changed = map.compareExchange(1, previous.m_version, next, &snapshot);
                        check(changed.m_committed ? changed.m_status == LockFreeHashMapOk && snapshot.m_value &&
                            *snapshot.m_value == next && snapshot.m_version.m_instance == previous.m_version.m_instance &&
                            snapshot.m_version.m_sequence != 0 && snapshot.m_version.m_sequence != previous.m_version.m_sequence :
                            failedHere(beforeChange) && changed.m_status == LockFreeHashMapNoMemory && snapshot.m_value == previous.m_value &&
                            snapshot.m_version.m_instance == previous.m_version.m_instance &&
                            snapshot.m_version.m_sequence == previous.m_version.m_sequence, "replace commits or preserves output");
                        const StringMap::Snapshot expected = snapshot;
                        // 成功替换时用旧版本作输出哨兵，否则用初始空快照，不能让未写输出误通过。
                        StringMap::Snapshot taken;
                        if (changed.m_committed)
                        {
                            taken = previous;
                        }
                        const StringMap::Snapshot sentinel = taken;
                        const long long beforeTake = s_failAllocation.load();
                        const LockFreeHashMapResult removed = map.take(1, taken);
                        if (removed.m_committed)
                        {
                            check(removed.m_status == LockFreeHashMapOk && map.empty() && !map.contains(1) &&
                                taken.m_version.m_sequence == expected.m_version.m_sequence &&
                                taken.m_version.m_instance == expected.m_version.m_instance &&
                                taken.m_value && *taken.m_value == (changed.m_committed ? next : stable),
                                "take delivers the final version and removes the only entry");
                            completed = changed.m_committed && exported;
                        }
                        else
                        {
                            StringMap::Snapshot actual;
                            check(failedHere(beforeTake) && removed.m_status == LockFreeHashMapNoMemory &&
                                taken.m_value == sentinel.m_value && taken.m_version.m_instance == sentinel.m_version.m_instance &&
                                taken.m_version.m_sequence == sentinel.m_version.m_sequence &&
                                map.find(1, actual).m_status == LockFreeHashMapOk && actual.m_value &&
                                *actual.m_value == *expected.m_value && actual.m_version.m_instance == expected.m_version.m_instance &&
                                actual.m_version.m_sequence == expected.m_version.m_sequence,
                                "failed take preserves output and leaves the original entry readable");
                        }
                    }
                    else
                    {
                        check(failedHere(beforeWrite) && write.m_status == LockFreeHashMapNoMemory && !snapshot.m_value &&
                            !snapshot.m_version.m_instance && snapshot.m_version.m_sequence == 0 && map.empty() && !map.contains(1),
                            "rejected insert preserves table and output");
                    }
                }
                else
                {
                    LockFreeHashMapPoolStats kept = {};
                    check(map.poolStats(kept).m_status == LockFreeHashMapOk && kept.capacity == oldPool.capacity &&
                        kept.budget == oldPool.budget && kept.blockCount == oldPool.blockCount && map.empty() &&
                        map.set(1, stable) && map.value(1) == stable, "failed configuration leaves the original pool usable");
                }
            }
        }
        const bool injected = injection >= 0 && s_failAllocation.load() < 0;
        s_failAllocation.store(-1);
        check(completed || injected, "uninterrupted allocation path must reach take");
        check(injection < 0 || injection >= observedAllocations || injected, "all observed allocation points reached");
        if (s_liveAllocations.load() != beforeIteration)
        {
            std::cout << "ALLOCATION_DELTA injection=" << injection << " delta=" << s_liveAllocations.load() - beforeIteration << std::endl;
        }
        long long calls = s_allocations.load() - beforeAlloc;
        if (injection == -1)
        {
            observedAllocations = calls;
        }
        check(s_liveAllocations.load() == beforeLive, "allocation failure rollback has no leaked allocations");
    }
    std::cout << "ALLOC_PATH points=" << observedAllocations << " injected=0..127" << std::endl;
    check(observedAllocations > 0 && observedAllocations < 128, "every observed allocation point injected");
}

void LockFreeHashMapTests::contention()
{
    typedef LockFreeHashMap<int, int, LockFreeHashMapCollisionHash> Map;
    Map map(1);
    std::atomic<bool> start(false);
    std::atomic<int> wins(0);
    std::atomic<int> ready(0);
    Map::Snapshot observations[8];
    Map::Snapshot winner;
    Map::Snapshot finalVersion;
    std::atomic<int> failures(0);
    std::vector<LockFreeHashMapTestThread> threads;
    threads.reserve(8);
    // 八个工作者全部到达后统一放行，超时仍释放已就绪的线程。
    const auto releaseWorkers = [&]()
    {
        const double deadline = timestamp() + 10;
        while (ready.load() < 8 && timestamp() < deadline)
        {
            pause(1);
        }
        const bool arrived = ready.load() == 8;
        start.store(true);
        for (size_t i = 0; i < threads.size(); ++i)
        {
            threads[i].join();
        }
        check(arrived, "all eight contenders reached the start gate");
    };
    try
    {
        for (int t = 0; t < 8; ++t)
        {
            // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
            threads.push_back(LockFreeHashMapTestThread([&, t]()
            {
                ready.fetch_add(1);
                if (!wait(start, 15000))
                {
                    failures.fetch_add(1);
                    return;
                }
                Map::Snapshot& result = observations[t];
                LockFreeHashMapResult r = map.insertIfAbsent(1, t, result);
                if (r.m_committed)
                {
                    wins.fetch_add(1);
                }
                if (r.m_status != (r.m_committed ? LockFreeHashMapOk : LockFreeHashMapExists) ||
                    !result.m_value || (r.m_committed && *result.m_value != t))
                {
                    failures.fetch_add(1);
                }
            }));
        }
        releaseWorkers();
        check(wins.load() == 1 && failures.load() == 0 && map.size() == 1, "same-key exactly one publisher");
        check(map.find(1, winner).m_status == LockFreeHashMapOk && winner.m_value && winner.m_version.m_instance &&
            winner.m_version.m_sequence, "published value exists");
        for (int i = 0; i < 8; ++i)
        {
            check(observations[i].m_value && *observations[i].m_value == *winner.m_value &&
                observations[i].m_version.m_instance == winner.m_version.m_instance &&
                observations[i].m_version.m_sequence == winner.m_version.m_sequence, "all insertions observe the published value and version");
        }
        check(map.set(1, 0), "条件累加前成功初始化计数器");
        threads.clear();
        ready.store(0);
        start.store(false);
        for (int t = 0; t < 8; ++t)
        {
            // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
            threads.push_back(LockFreeHashMapTestThread([&]()
            {
                ready.fetch_add(1);
                check(wait(start, 15000), "CAS worker receives start signal");
                for (int i = 0; i < 1500; ++i)
                {
                    bool done = false;
                    for (int retry = 0; retry < 200000 && !done; ++retry)
                    {
                        Map::Snapshot current;
                        LockFreeHashMapResult read = map.find(1, current);
                        if (read.m_status != LockFreeHashMapOk || !current.m_value)
                        {
                            failures.fetch_add(1);
                            break;
                        }
                        LockFreeHashMapResult write = map.compareExchange(1, current.m_version, *current.m_value + 1);
                        done = write.m_committed && write.m_status == LockFreeHashMapOk;
                        if (!done && (write.m_committed || write.m_status != LockFreeHashMapVersionMismatch))
                        {
                            failures.fetch_add(1);
                            break;
                        }
                    }
                    if (!done)
                    {
                        failures.fetch_add(1);
                    }
                }
            }));
        }
        releaseWorkers();
        check(failures.load() == 0 && map.value(1) == 12000, "version CAS increments have no lost updates");
        check(map.find(1, finalVersion).m_status == LockFreeHashMapOk && finalVersion.m_value &&
            *finalVersion.m_value == 12000 && finalVersion.m_version.m_instance == winner.m_version.m_instance &&
            finalVersion.m_version.m_sequence && finalVersion.m_version.m_sequence != winner.m_version.m_sequence,
            "capture the committed version immediately before the take race");
        wins.store(0);
        threads.clear();
        ready.store(0);
        start.store(false);
        for (int t = 0; t < 8; ++t)
        {
            // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
            threads.push_back(LockFreeHashMapTestThread([&]()
            {
                ready.fetch_add(1);
                check(wait(start, 15000), "take worker receives start signal");
                Map::Snapshot result = winner;
                const LockFreeHashMapResult taken = map.take(1, result);
                if (!taken.m_committed)
                {
                    check(taken.m_status == LockFreeHashMapNotFound && result.m_value == winner.m_value &&
                        result.m_version.m_instance == winner.m_version.m_instance &&
                        result.m_version.m_sequence == winner.m_version.m_sequence, "losing take preserves output");
                }
                else
                {
                    wins.fetch_add(1);
                    if (taken.m_status != LockFreeHashMapOk || !result.m_value || *result.m_value != 12000 ||
                        result.m_version.m_instance != finalVersion.m_version.m_instance ||
                        result.m_version.m_sequence != finalVersion.m_version.m_sequence)
                    {
                        failures.fetch_add(1);
                    }
                }
            }));
        }
        releaseWorkers();
    }
    catch (...)
    {
        // 创建中断或主线程等待失败时立即放行，在夹具销毁前收拢工作线程。
        start.store(true);
        throw;
    }
    check(wins.load() == 1 && map.empty() && failures.load() == 0, "request cancel/complete unique terminal take");
}

void LockFreeHashMapTests::paused()
{
    typedef LockFreeHashMap<int, LockFreeHashMapTestValue> Map;
    {
        Map map(1);
        LockFreeHashMapPoolConfig config;
        // 给暂停记录可能暂占的四槽申请缓存以及新旧载荷都留出明确预算
        config.initialCapacity = 8;
        config.maximumCapacity = 8;
        config.protectionRecordCount = 4;
        config.directoryCapacity = 4;
        check(map.configurePool(config).m_status == LockFreeHashMapOk, "暂停读取夹具采用指定有限池");
        Map::Snapshot initial;
        check(map.trySet(1, LockFreeHashMapTestValue(10), &initial).m_committed && initial.m_value, "paused reader initial value published");
        LockFreeHashMapTestValue::s_entered.store(false);
        LockFreeHashMapTestValue::s_resume.store(false);
        LockFreeHashMapTestValue::s_pauseValue.store(10);
        Map::Snapshot captured;
        LockFreeHashMapResult reader;
        // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
        LockFreeHashMapTestThread paused([&]()
        {
            reader = map.find(1, captured);
        });
        LockFreeHashMapTestResume resumeOnExit(LockFreeHashMapTestValue::s_resume, paused);
        bool entered = wait(LockFreeHashMapTestValue::s_entered);
        check(entered, "reader paused after protected pointer validation");
        check(map.trySet(1, LockFreeHashMapTestValue(20)).m_committed, "writer progresses while reader paused");
        check(map.erase(1), "delete progresses while reader paused");
        for (int i = 0; i < 100; ++i)
        {
            check(map.maintain(64).m_status == LockFreeHashMapOk, "maintenance succeeds during model and pause checks");
        }
        LockFreeHashMapPoolStats observed = {};
        check(map.poolStats(observed).m_status == LockFreeHashMapOk, "paused reader metrics available");
        check(observed.retired >= 1 && observed.capacity <= 8, "paused value remains retired within budget");
        check(map.set(2, LockFreeHashMapTestValue(30)), "unrelated entry progresses with paused reader");
        LockFreeHashMapTestValue::s_resume.store(true);
        paused.join();
        check(reader.m_status == LockFreeHashMapOk && captured.m_value && captured.m_value->m_value == 10 &&
            captured.m_version.m_instance == initial.m_version.m_instance && captured.m_version.m_sequence == initial.m_version.m_sequence,
            "paused copy remains valid after deletion");
        map.clear();
        for (int i = 0; i < 100; ++i)
        {
            check(map.maintain(64).m_status == LockFreeHashMapOk, "maintenance succeeds during model and pause checks");
        }
        check(map.retainedNodeCount() == 0, "paused reader release permits full reclamation");
    }
    // 扫描确认空表后才发布旧代候选。后续写入另一个桶时必须处理迟到请求。
    {
        typedef LockFreeHashMap<LockFreeHashMapTestKey, LockFreeHashMapTestValue, LockFreeHashMapKeyHash, LockFreeHashMapKeyEqual> LateMap;
        LockFreeHashMapConfig config;
        config.setInitialCapacity(1);
        config.setBucketCount(16);
        LateMap late(config);
        LockFreeHashMapTestValue::s_entered.store(false);
        LockFreeHashMapTestValue::s_resume.store(false);
        LockFreeHashMapTestValue::s_pauseValue.store(99);
        LockFreeHashMapResult delayed;
        LockFreeHashMapTestThread creator([&]()
        {
            delayed = late.trySet(LockFreeHashMapTestKey(1), LockFreeHashMapTestValue(99));
        });
        LockFreeHashMapTestResume resumeOnExit(LockFreeHashMapTestValue::s_resume, creator);
        check(wait(LockFreeHashMapTestValue::s_entered) && late.tryClear().m_committed &&
            late.maintain(16).m_status == LockFreeHashMapOk, "old candidate paused across a full sweep");
        LockFreeHashMapTestValue::s_resume.store(true);
        creator.join();
        LockFreeHashMapPoolStats state = {};
        check(delayed.m_committed && delayed.m_status == LockFreeHashMapOk && late.empty() &&
            late.poolStats(state).m_status == LockFreeHashMapOk && state.occupied == 1 && state.capacity == 1,
            "late publication is physically present but logically cleared");
        const LockFreeHashMapResult written = late.trySet(LockFreeHashMapTestKey(2), LockFreeHashMapTestValue(77));
        LateMap::Snapshot actual;
        check(written.m_committed && written.m_status == LockFreeHashMapOk &&
            late.poolStats(state).m_status == LockFreeHashMapOk && state.peakBudget == 1 && state.successfulGrowCount == 0 &&
            state.occupied == 1 && !late.contains(LockFreeHashMapTestKey(1)) &&
            late.find(LockFreeHashMapTestKey(2), actual).m_status == LockFreeHashMapOk &&
            actual.m_value && actual.m_value->m_value == 77, "late publication is reused before growing");
    }
    for (size_t mode = 0; mode < 3; ++mode)
    {
        Map map(1);
        LockFreeHashMapTestValue::s_entered.store(false);
        LockFreeHashMapTestValue::s_resume.store(false);
        LockFreeHashMapTestValue::s_pauseValue.store(99);
        LockFreeHashMapResult delayed;
        // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
        LockFreeHashMapTestThread creator([&]()
        {
            if (mode == 2)
            {
                bool committed = map.set(1, LockFreeHashMapTestValue(99));
                delayed = LockFreeHashMapResult(LockFreeHashMapOk, committed);
            }
            else
            {
                delayed = map.trySet(1, LockFreeHashMapTestValue(99), nullptr, mode != 0, false);
            }
        });
        LockFreeHashMapTestResume resumeOnExit(LockFreeHashMapTestValue::s_resume, creator);
        check(wait(LockFreeHashMapTestValue::s_entered), "candidate paused before publication");
        map.clear();
        check(map.set(1, LockFreeHashMapTestValue(77)), "new generation publishes past paused candidate");
        LockFreeHashMapTestValue::s_resume.store(true);
        creator.join();
        Map::Snapshot actual;
        check(mode == 0 ? (!delayed.m_committed && delayed.m_status == LockFreeHashMapReservationBusy) : delayed.m_committed,
            "clear and competing publication obey the requested retry policy");
        check(map.find(1, actual).m_status == LockFreeHashMapOk && actual.m_value &&
            actual.m_value->m_value == (mode == 0 ? 77 : 99) && map.size() == 1,
            "nonretrying old candidate is refused; retrying write publishes once in the current generation");
    }
    {
        LockFreeHashMap<int, int, LockFreeHashMapCollisionHash> map(1);
        for (int i = 1; i <= 6; ++i)
        {
            check(map.set(i, i), "paused traversal initial chain published");
        }
        std::atomic<bool> entered(false);
        std::atomic<bool> resume(false);
        std::atomic<int> errors(0);
        LockFreeHashMapResult walked;
        // 仅遍历线程写入，连接后逐键核对，防止删除项与遗漏项互相抵消。
        size_t visits[7] = {};
        // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
        LockFreeHashMapTestThread reader([&]()
        {
            // key、value 只在回调内借用；回调执行本场景校验或异常注入，无返回值
            walked = map.forEachResult([&](const int& key, const int& value)
            {
                if (key >= 1 && key <= 6)
                {
                    ++visits[key];
                }
                else
                {
                    errors.fetch_add(1);
                }
                if (key == 3)
                {
                    entered.store(true);
                    if (!wait(resume, 10000))
                    {
                        errors.fetch_add(1);
                    }
                }
                if (key != value)
                {
                    errors.fetch_add(1);
                }
            });
        });
        LockFreeHashMapTestResume resumeOnExit(resume, reader);
        check(wait(entered), "traversal paused inside a protected interior-node callback");
        check(map.erase(4) && map.erase(3) && map.erase(2), "unlink predecessor current and successor during callback");
        for (int i = 0; i < 2000; ++i)
        {
            check(map.set(8, 8) && map.erase(8), "paused traversal churn commits both operations");
            check(map.maintain(64).m_status == LockFreeHashMapOk, "maintenance succeeds during model and pause checks");
        }
        resume.store(true);
        reader.join();
        check(walked.m_status == LockFreeHashMapOk && errors.load() == 0 && walked.m_count == 5 &&
            visits[1] == 1 && visits[2] == 0 && visits[3] == 1 && visits[4] == 1 && visits[5] == 1 && visits[6] == 1,
            "whole-operation protection permits surviving successor after concurrent interior removal");
        map.clear();
        // 本夹具在暂停期间积累两千个退役值，位图预算必须覆盖这些值，不能依赖缩容偷偷全量回收
        check(map.maintain(64).m_status == LockFreeHashMapOk, "maintenance succeeds during model and pause checks");
        check(map.maintain(64).m_status == LockFreeHashMapOk, "maintenance succeeds during model and pause checks");
        check(map.retainedNodeCount() == 0, "all interior protections leave after traversal");
    }
    // 旧值或候选完成复制前，同键由另一线程抢先换版。失败路径不得覆盖调用方的原快照。
    for (int scenario = 0; scenario < 4; ++scenario)
    {
        const bool takeValue = (scenario & 1) == 0;
        const bool retry = scenario >= 2;
        Map map(1);
        Map::Snapshot original;
        check(map.trySet(1, LockFreeHashMapTestValue(10), &original).m_committed && original.m_value,
            "publish original version before racing update");
        Map::Snapshot output = original;
        LockFreeHashMapTestValue::s_entered.store(false);
        LockFreeHashMapTestValue::s_resume.store(false);
        LockFreeHashMapTestValue::s_pauseValue.store(takeValue ? 10 : 99);
        LockFreeHashMapResult delayed;
        // 线程只写 delayed 和 output，主线程等待连接后读取。
        LockFreeHashMapTestThread worker([&]()
        {
            delayed = takeValue ? map.tryTake(1, output, retry, false) :
                map.tryCompareExchange(1, original.m_version, LockFreeHashMapTestValue(99), &output, retry, false);
        });
        LockFreeHashMapTestResume resumeOnExit(LockFreeHashMapTestValue::s_resume, worker);
        check(wait(LockFreeHashMapTestValue::s_entered), "pause take or replace during copy");
        Map::Snapshot winner;
        check(map.trySet(1, LockFreeHashMapTestValue(20), &winner).m_committed && winner.m_value &&
            winner.m_version.m_sequence != original.m_version.m_sequence, "competitor publishes a new version");
        LockFreeHashMapTestValue::s_resume.store(true);
        worker.join();
        Map::Snapshot actual;
        if (takeValue && retry)
        {
            check(delayed.m_committed && delayed.m_status == LockFreeHashMapOk && output.m_value &&
                output.m_value->m_value == 20 && output.m_version.m_instance == winner.m_version.m_instance &&
                output.m_version.m_sequence == winner.m_version.m_sequence &&
                map.find(1, actual).m_status == LockFreeHashMapNotFound && map.empty(),
                "retrying take removes the winning version and returns precisely that version");
        }
        else
        {
            check(!delayed.m_committed && delayed.m_status == (retry ? LockFreeHashMapVersionMismatch : LockFreeHashMapReservationBusy) &&
                output.m_value && output.m_value == original.m_value && output.m_version.m_instance == original.m_version.m_instance &&
                output.m_version.m_sequence == original.m_version.m_sequence &&
                map.find(1, actual).m_status == LockFreeHashMapOk && actual.m_value && actual.m_value->m_value == 20 &&
                actual.m_version.m_instance == winner.m_version.m_instance && actual.m_version.m_sequence == winner.m_version.m_sequence,
                "failed take or conditional replace preserves the input snapshot and the winner");
        }
    }
    for (int scenario = 0; scenario < 4; ++scenario)
    {
        const int initialKeys = scenario & 1;
        const bool retryContention = scenario >= 2;
        Map map(1);
        if (initialKeys != 0)
        {
            check(map.set(0, LockFreeHashMapTestValue(0)), "paused insert nonempty prefix published");
        }
        LockFreeHashMapTestValue::s_entered.store(false);
        LockFreeHashMapTestValue::s_resume.store(false);
        LockFreeHashMapTestValue::s_pauseValue.store(99);
        LockFreeHashMapResult delayed;
        Map sentinelMap(1);
        Map::Snapshot sentinel;
        check(sentinelMap.trySet(2, LockFreeHashMapTestValue(51), &sentinel).m_committed && sentinel.m_value,
            "seed unrelated output before competing insert");
        Map::Snapshot lateOutput = sentinel;
        // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
        LockFreeHashMapTestThread creator([&]()
        {
            delayed = retryContention ? map.insertIfAbsent(1, LockFreeHashMapTestValue(99), lateOutput) :
                map.tryInsertIfAbsent(1, LockFreeHashMapTestValue(99), lateOutput, false, false);
        });
        LockFreeHashMapTestResume resumeOnExit(LockFreeHashMapTestValue::s_resume, creator);
        check(wait(LockFreeHashMapTestValue::s_entered), "candidate paused before a competing absent-insert");
        Map::Snapshot winner;
        check(map.insertIfAbsent(1, LockFreeHashMapTestValue(77), winner).m_committed,
            "competing absent-insert published");
        check(map.tryClear().m_committed,
            "clear completes or pauses after generation CAS with a nonempty original tail");
        check(map.maintain(1).m_status == LockFreeHashMapOk, "maintenance succeeds during model and pause checks");
        LockFreeHashMapTestValue::s_resume.store(true);
        creator.join();
        std::cout << "PAUSED_INSERT initial_keys=" << initialKeys << " retry=" << retryContention <<
            " committed=" << delayed.m_committed << " status=" << delayed.m_status << std::endl;
        if (retryContention)
        {
            // 普通接口从未提交的旧代竞争恢复后，必须在 clear 之后的新代中发布一次。
            Map::Snapshot actual;
            check(delayed.m_committed && delayed.m_status == LockFreeHashMapOk && lateOutput.m_value &&
                lateOutput.m_value->m_value == 99 && map.find(1, actual).m_status == LockFreeHashMapOk &&
                actual.m_value && actual.m_value->m_value == 99 && actual.m_version.m_instance == lateOutput.m_version.m_instance &&
                actual.m_version.m_sequence == lateOutput.m_version.m_sequence,
                "ordinary insert retries after clear and reports exactly the new publication");
        }
        else
        {
            check(!delayed.m_committed && delayed.m_status == LockFreeHashMapReservationBusy && !map.contains(1) &&
                lateOutput.m_value == sentinel.m_value && lateOutput.m_value->m_value == 51 &&
                lateOutput.m_version.m_instance == sentinel.m_version.m_instance &&
                lateOutput.m_version.m_sequence == sentinel.m_version.m_sequence,
                "nonretrying old-generation insertion cannot publish past clear");
        }
    }
    {
        Map map(1);
        LockFreeHashMapPoolConfig config;
        config.initialCapacity = 5;
        config.maximumCapacity = 5;
        config.protectionRecordCount = 4;
        check(map.configurePool(config).m_status == LockFreeHashMapOk, "暂停析构夹具采用指定有限池");
        check(map.set(1, LockFreeHashMapTestValue(10)), "paused destructor initial value published");
        LockFreeHashMapTestValue::s_entered.store(false);
        LockFreeHashMapTestValue::s_resume.store(false);
        LockFreeHashMapTestValue::s_pauseDestructor.store(10);
        LockFreeHashMapResult published;
        // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
        LockFreeHashMapTestThread reclaimer([&]()
        {
            published = map.trySet(1, LockFreeHashMapTestValue(20));
            check(map.maintain(1).m_status == LockFreeHashMapOk, "maintenance succeeds during model and pause checks");
        });
        LockFreeHashMapTestResume resumeOnExit(LockFreeHashMapTestValue::s_resume, reclaimer);
        check(wait(LockFreeHashMapTestValue::s_entered), "writer paused after publication while destroying detached old value");
        Map::Snapshot visible;
        check(map.find(1, visible).m_status == LockFreeHashMapOk && visible.m_value && visible.m_value->m_value == 20,
            "published replacement visible before paused writer returns");
        check(map.erase(1) && map.set(2, LockFreeHashMapTestValue(30)), "other operations pass a paused reclamation owner");
        LockFreeHashMapTestValue::s_resume.store(true);
        reclaimer.join();
        check(published.m_committed && !LockFreeHashMapTestValue::s_destructorTimedOut.load(), "reclaimer resumes and frees its private retired slot");
    }
    check(LockFreeHashMapTestValue::s_live.load() == 0, "paused scenarios release payloads");
}

bool LockFreeHashMapTests::linearize(const std::vector<LockFreeHashMapHistory>& history, unsigned used, std::map<int, int> state)
{
    if (history.size() > 14 || (used & ~((1U << history.size()) - 1)) != 0)
    {
        return false;
    }
    if (used == 0 && state.empty())
    {
        // 初始空表没有待清理的节点。首次发布前，只有与本次调用交叠的清空能解释代次变化。
        for (size_t i = 0; i < history.size(); ++i)
        {
            if (history[i].m_status != LockFreeHashMapReservationBusy)
            {
                continue;
            }
            bool possible = false;
            for (size_t j = 0; j < history.size(); ++j)
            {
                const LockFreeHashMapHistory& cause = history[j];
                if (cause.m_committed && cause.m_begin < history[i].m_end &&
                    (cause.m_operation == 0 || cause.m_operation == 1 ||
                    (cause.m_operation == 4 && cause.m_end > history[i].m_begin)))
                {
                    possible = true;
                    break;
                }
            }
            if (!possible)
            {
                return false;
            }
        }
    }
    if (used == (1U << history.size()) - 1)
    {
        return true;
    }
    for (size_t i = 0; i < history.size(); ++i)
    {
        if (used & (1U << i))
        {
            continue;
        }
        bool blocked = false;
        for (size_t j = 0; j < history.size(); ++j)
        {
            if (!(used & (1U << j)) && history[j].m_end < history[i].m_begin)
            {
                blocked = true;
            }
        }
        if (blocked)
        {
            continue;
        }
        const LockFreeHashMapHistory& operation = history[i];
        std::map<int, int> next = state;
        bool valid = false;
        bool exists = state.count(operation.m_key) != 0;
        if (operation.m_begin >= operation.m_end || operation.m_operation < 0 || operation.m_operation > 4)
        {
            return false;
        }
        if (operation.m_operation == 0)
        {
            valid = operation.m_committed && operation.m_status == LockFreeHashMapOk;
            next[operation.m_key] = operation.m_input;
        }
        else if (operation.m_operation == 1)
        {
            valid = exists ? (!operation.m_committed && operation.m_status == LockFreeHashMapExists && operation.m_output == state[operation.m_key]) :
                (operation.m_committed && operation.m_status == LockFreeHashMapOk && operation.m_output == operation.m_input);
            if (!exists)
            {
                next[operation.m_key] = operation.m_input;
            }
        }
        else if (operation.m_operation == 2)
        {
            valid = operation.m_committed == exists && operation.m_status == (exists ? LockFreeHashMapOk : LockFreeHashMapNotFound);
            next.erase(operation.m_key);
        }
        else if (operation.m_operation == 3)
        {
            valid = !operation.m_committed && operation.m_status == (exists ? LockFreeHashMapOk : LockFreeHashMapNotFound) &&
                (exists ? operation.m_output == state[operation.m_key] : operation.m_output == -1);
        }
        else
        {
            valid = operation.m_committed && operation.m_status == LockFreeHashMapOk;
            next.clear();
        }
        // 默认 try 写入允许在真实重叠的修改竞争后未提交返回 Busy，不改变参考表。
        if (operation.m_status == LockFreeHashMapReservationBusy)
        {
            bool overlapsCommit = false, overlapsHelper = false, mayHaveCleanup = false;
            unsigned publishedKeys = 0;
            int firstPublication = (std::numeric_limits<int>::max)();
            int lastClear = -1;
            for (size_t j = 0; j < history.size(); ++j)
            {
                const LockFreeHashMapHistory& other = history[j];
                if (j == i || other.m_begin >= operation.m_end)
                {
                    continue;
                }
                if (other.m_end > operation.m_begin)
                {
                    overlapsCommit = overlapsCommit || other.m_committed;
                    // find 和 get 只读链，不能改变 CAS 的比较目标。
                    overlapsHelper = overlapsHelper || (other.m_operation >= 0 && other.m_operation <= 2);
                }
                if (other.m_committed)
                {
                    if (other.m_operation == 0 || other.m_operation == 1)
                    {
                        if (other.m_key < 0 || other.m_key > 1)
                        {
                            return false;
                        }
                        firstPublication = (std::min)(firstPublication, other.m_begin);
                        const unsigned keyBit = 1U << other.m_key;
                        mayHaveCleanup = mayHaveCleanup || (publishedKeys & keyBit) != 0;
                        publishedKeys |= keyBit;
                    }
                    else if (other.m_operation == 4)
                    {
                        lastClear = (std::max)(lastClear, other.m_end);
                    }
                    else
                    {
                        mayHaveCleanup = true;
                    }
                }
            }
            // 仅有首次发布前已结束的空清表，不会留下可帮助摘除的旧节点。
            mayHaveCleanup = mayHaveCleanup || firstPublication < lastClear;
            valid = !operation.m_committed && (operation.m_operation == 0 || operation.m_operation == 2) &&
                (overlapsCommit || (overlapsHelper && mayHaveCleanup));
            next = state;
        }
        if (valid && linearize(history, used | (1U << i), next))
        {
            return true;
        }
    }
    return false;
}

void LockFreeHashMapTests::histories()
{
    // 独立负例先证明模型能拒绝错误的成功输出与最后状态，再校验真实历史。
    LockFreeHashMapHistory inserted = { 1, 0, 7, 8, 0, 1, LockFreeHashMapOk, true };
    std::vector<LockFreeHashMapHistory> negative(1, inserted);
    check(!linearize(negative, 0, std::map<int, int>()), "history rejects a wrong successful insertion snapshot");
    negative[0].m_output = 7;
    check(linearize(negative, 0, std::map<int, int>()), "history accepts the corrected insertion snapshot");
    LockFreeHashMapHistory observed = { 3, 0, 0, -1, 2, 3, LockFreeHashMapNotFound, false };
    negative.push_back(observed);
    check(!linearize(negative, 0, std::map<int, int>()), "history rejects a lost final publication");
    negative.back().m_status = LockFreeHashMapOk;
    negative.back().m_output = 7;
    check(linearize(negative, 0, std::map<int, int>()), "history accepts the exact final publication");
    negative.erase(negative.begin());
    negative.front().m_status = LockFreeHashMapNotFound;
    check(!linearize(negative, 0, std::map<int, int>()), "missing entry cannot return a stale value");
    negative.front().m_output = -1;
    negative.front().m_end = negative.front().m_begin;
    check(!linearize(negative, 0, std::map<int, int>()), "unfinished operations cannot satisfy a history");
    LockFreeHashMapHistory busy = { 0, 0, 7, -1, 0, 3, LockFreeHashMapReservationBusy, false };
    negative.assign(2, busy);
    negative[1].m_begin = 1;
    negative[1].m_end = 2;
    check(!linearize(negative, 0, std::map<int, int>()), "empty-table contenders cannot all lose publication");
    LockFreeHashMapHistory lateClear = { 4, 0, 0, -1, 4, 5, LockFreeHashMapOk, true };
    negative.push_back(lateClear);
    check(!linearize(negative, 0, std::map<int, int>()), "later clear cannot explain earlier failed publications");
    negative[0].m_begin = 2;
    negative[0].m_end = 5;
    negative[1].m_begin = 3;
    negative[1].m_end = 4;
    negative[2].m_begin = 0;
    negative[2].m_end = 1;
    check(!linearize(negative, 0, std::map<int, int>()), "completed empty clear cannot explain two later busy writes");
    negative[2].m_end = 6;
    check(linearize(negative, 0, std::map<int, int>()), "overlapping generation change can explain both busy writes");
    LockFreeHashMapHistory clean = { 0, 0, 7, -1, 0, 1, LockFreeHashMapOk, true };
    LockFreeHashMapHistory hit = { 1, 0, 9, 7, 3, 4, LockFreeHashMapExists, false };
    negative[1] = hit;
    negative[2] = clean;
    check(!linearize(negative, 0, std::map<int, int>()), "existing-key lookup cannot interfere with one clean publication");
    std::vector<LockFreeHashMapHistory> prefixed = negative;
    for (size_t i = 0; i < prefixed.size(); ++i)
    {
        prefixed[i].m_begin += 2;
        prefixed[i].m_end += 2;
    }
    LockFreeHashMapHistory emptyClear = { 4, 0, 0, -1, 0, 1, LockFreeHashMapOk, true };
    prefixed.push_back(emptyClear);
    check(!linearize(prefixed, 0, std::map<int, int>()), "clear before first insertion leaves no work for a later lookup");
    LockFreeHashMapHistory second = { 0, 1, 8, -1, 2, 3, LockFreeHashMapOk, true };
    negative.push_back(second);
    negative[0].m_begin = 4;
    negative[0].m_end = 7;
    negative[1].m_begin = 5;
    negative[1].m_end = 6;
    check(!linearize(negative, 0, std::map<int, int>()), "independent clean publications leave no cleanup to help");
    negative[1].m_operation = 3;
    negative[1].m_status = LockFreeHashMapOk;
    check(!linearize(negative, 0, std::map<int, int>()), "a read cannot cause write contention");
    negative[3].m_key = 0;
    negative[1].m_output = 8;
    check(!linearize(negative, 0, std::map<int, int>()), "a read still cannot help after same-key replacement");
    uint32_t random = 0x1234abcd;
    for (int round = 0; round <= 600; ++round)
    {
        LockFreeHashMap<int, int, LockFreeHashMapCollisionHash> map(1);
        if (round >= 200 && round < 400)
        {
            LockFreeHashMapTestAccess::historySequence(map, round % 2 == 0 ? UINT64_C(0x7ffffffd) : UINT64_C(0xfffffffd));
        }
        if (round >= 400)
        {
            LockFreeHashMapPoolConfig config;
            config.inlineScalarValues = round < 500;
            config.lookupCacheCapacity = round % 2 == 0 ? 1 : 256;
            check(map.configurePool(config).m_status == LockFreeHashMapOk, "并发历史确实使用指定缓存和标量配置");
        }
        std::vector<LockFreeHashMapHistory> history(12);
        // 每个输入唯一。按操作序号保存快照，收尾时反查对应的发布者。
        LockFreeHashMapSnapshot<int> snapshots[14];
        for (size_t i = 0; i < history.size(); ++i)
        {
            random = random * 1664525U + 1013904223U;
            history[i].m_operation = int((random >> 12) % 5);
            history[i].m_key = int(random % 2);
            history[i].m_input = int(i + 1);
        }
        // 保留全部随机历史，再用一轮同键写入验证真实调用区间交叠。
        const bool overlap = round == 600;
        if (overlap)
        {
            for (int i = 0; i < 12; i += 4)
            {
                history[i].m_operation = 0;
                history[i].m_key = 0;
            }
        }
        std::atomic<int> clock(0);
        std::atomic<int> ready(0);
        std::atomic<bool> start(false);
        std::vector<LockFreeHashMapTestThread> threads;
        try
        {
            for (int t = 0; t < 3; ++t)
            {
                // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
                threads.push_back(LockFreeHashMapTestThread([&, t]()
                {
                    ready.fetch_add(1);
                    const double deadline = timestamp() + 15;
                    while (!start.load() && timestamp() < deadline)
                    {
                        yieldThread();
                    }
                    check(start.load(), "history worker receives start signal");
                    for (int j = 0; j < 4; ++j)
                    {
                        LockFreeHashMapHistory& item = history[t * 4 + j];
                        item.m_begin = clock.fetch_add(1);
                        LockFreeHashMapSnapshot<int>& output = snapshots[t * 4 + j];
                        LockFreeHashMapResult result;
                        int directOutput = -1;
                        bool directRead = round >= 400 && item.m_operation == 3;
                        if (item.m_operation == 0)
                        {
                            result = map.trySet(item.m_key, item.m_input, &output);
                        }
                        if (item.m_operation == 1)
                        {
                            result = map.insertIfAbsent(item.m_key, item.m_input, output);
                        }
                        if (item.m_operation == 2)
                        {
                            result = map.tryErase(item.m_key);
                        }
                        if (item.m_operation == 3)
                        {
                            if (directRead)
                            {
                                result = LockFreeHashMapResult(map.get(item.m_key, directOutput) ? LockFreeHashMapOk : LockFreeHashMapNotFound);
                            }
                            else
                            {
                                result = map.find(item.m_key, output);
                            }
                        }
                        if (item.m_operation == 4)
                        {
                            result = map.tryClear();
                        }
                        item.m_status = result.m_status;
                        item.m_committed = result.m_committed;
                        item.m_output = directRead ? directOutput : (output.m_value ? *output.m_value : -1);
                        item.m_end = clock.fetch_add(1);
                    }
                }));
            }
            const double deadline = timestamp() + 10;
            while (ready.load() < 3 && timestamp() < deadline)
            {
                yieldThread();
            }
            check(ready.load() == 3, "all history workers ready");
            if (overlap)
            {
                LockFreeHashMapCollisionHash::s_entered.store(0);
            }
        }
        catch (...)
        {
            start.store(true);
            throw;
        }
        start.store(true);
        for (size_t i = 0; i < threads.size(); ++i)
        {
            threads[i].join();
        }
        if (overlap)
        {
            const int entered = LockFreeHashMapCollisionHash::s_entered.exchange(-1);
            const int lastStart = (std::max)(history[0].m_begin, (std::max)(history[4].m_begin, history[8].m_begin));
            const int firstEnd = (std::min)(history[0].m_end, (std::min)(history[4].m_end, history[8].m_end));
            check(entered == 3 && lastStart < firstEnd, "three real same-key writes overlap");
        }
        // 静止后的真实查询属于历史末尾，不能只在模型中假定最后写入已经生效。
        size_t finalCount = 0;
        for (int key = 0; key < 2; ++key)
        {
            LockFreeHashMapHistory finalRead = { 3, key, 0, -1, clock.fetch_add(1), 0, LockFreeHashMapNotFound, false };
            LockFreeHashMapSnapshot<int>& output = snapshots[12 + key];
            LockFreeHashMapResult result = map.find(key, output);
            finalRead.m_status = result.m_status;
            finalRead.m_committed = result.m_committed;
            finalRead.m_output = output.m_value ? *output.m_value : -1;
            finalRead.m_end = clock.fetch_add(1);
            int direct = -1;
            const bool hit = map.get(key, direct);
            check(hit == (result.m_status == LockFreeHashMapOk) && direct == finalRead.m_output,
                "final direct lookup and owning snapshot agree on presence and value");
            finalCount += result.m_status == LockFreeHashMapOk ? 1 : 0;
            history.push_back(finalRead);
        }
        bool valid = linearize(history, 0, std::map<int, int>()) && map.size() == finalCount;
        const void* instance = nullptr;
        for (size_t i = 0; i < history.size(); ++i)
        {
            const LockFreeHashMapHistory& item = history[i];
            const LockFreeHashMapSnapshot<int>& snapshot = snapshots[i];
            const bool published = item.m_committed && item.m_operation <= 1;
            const bool direct = i < 12 && round >= 400 && item.m_operation == 3;
            const bool delivered = published || item.m_status == LockFreeHashMapExists ||
                (item.m_operation == 3 && !direct && item.m_status == LockFreeHashMapOk);
            if (!delivered)
            {
                valid = valid && !snapshot.m_value && !snapshot.m_version.m_instance && !snapshot.m_version.m_sequence;
                continue;
            }
            if (instance == nullptr)
            {
                instance = snapshot.m_version.m_instance.get();
            }
            const int writer = item.m_output;
            valid = valid && snapshot.m_value && *snapshot.m_value == item.m_output && instance &&
                snapshot.m_version.m_instance.get() == instance &&
                snapshot.m_version.m_sequence && writer > 0 && writer <= 12 &&
                history[writer - 1].m_committed && history[writer - 1].m_operation <= 1 &&
                history[writer - 1].m_key == item.m_key && snapshots[writer - 1].m_version.m_sequence == snapshot.m_version.m_sequence;
            if (published)
            {
                valid = valid && writer == item.m_input;
                for (size_t j = 0; j < i; ++j)
                {
                    if (history[j].m_committed && history[j].m_operation <= 1)
                    {
                        valid = valid && snapshots[j].m_version.m_sequence != snapshot.m_version.m_sequence;
                    }
                }
            }
        }
        if (!valid)
        {
            for (size_t i = 0; i < history.size(); ++i)
            {
                const LockFreeHashMapHistory& h = history[i];
                std::cout << "HISTORY " << round << ' ' << i << ' ' << h.m_operation << ' ' << h.m_key << ' ' << h.m_input << ' '
                    << h.m_begin << ' ' << h.m_end << ' ' << h.m_status << ' ' << h.m_committed << ' ' << h.m_output << std::endl;
            }
        }
        check(valid, "history has a legal real-time sequential order");
    }
}

void LockFreeHashMapTests::stress()
{
    LockFreeHashMap<int, int, LockFreeHashMapCollisionHash> map(1);
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 512;
    config.maximumCapacity = 2048;
    config.directoryCapacity = 16;
    // context 为本次池状态快照；返回该场景要求的增长数量或收缩决策
    config.growPolicy = [](const LockFreeHashMapGrowContext& context)
    {
        (void)context;
        return size_t(128);
    };
    // context 为本次池状态快照；返回该场景要求的增长数量或收缩决策
    config.shrinkPolicy = [](const LockFreeHashMapShrinkContext& context)
    {
        (void)context;
        return LockFreeHashMapShrinkDecision(128, 2);
    };
    check(map.configurePool(config).m_status == LockFreeHashMapOk, "压力夹具成功安装容量上限和增长缩容策略");
    std::atomic<int> failures(0);
    std::atomic<bool> finished(false);
    // 各工作者只在错误路径写自己的诊断格，避免在正常路径增加共享计数而掩盖交错
    uint64_t refused[6][16] = {};
    uint64_t readMissing[6] = {}, readWrong[6] = {}, eraseFailed[6] = {};
    uint64_t completed[6] = {}, refusedChanged[6] = {};
    uint64_t maintenanceFailed[3] = {};
    // 写者先各自完成删除和一次保留写入，再等维护者在同一次遍历中看到六个分区。
    std::atomic<int> writersReady(0);
    std::atomic<bool> observed(false);
    // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
    LockFreeHashMapTestThread maintenance([&]()
    {
        while (!finished.load())
        {
            LockFreeHashMapPoolStats metrics = {};
            if (map.maintain(64).m_status != LockFreeHashMapOk || map.poolStats(metrics).m_status != LockFreeHashMapOk ||
                metrics.budget > 2048 || metrics.peakBudget > 2048)
            {
                ++maintenanceFailed[0];
                failures.fetch_add(1);
            }
            // key、value 只在回调内借用；回调执行本场景校验或异常注入，无返回值
            const bool ready = writersReady.load() == 6 && !observed.load();
            unsigned owners = 0;
            size_t visited = 0;
            LockFreeHashMapResult walk = map.forEachResult([&](const int& key, const int& value)
            {
                ++visited;
                if (key < 0 || key >= 96 || value < 0 || value >= 60000 || key / 16 != value / 10000 || key % 16 != value % 16)
                {
                    ++maintenanceFailed[1];
                    failures.fetch_add(1);
                }
                else if (ready && key % 16 == 1 && value % 10000 == 1)
                {
                    owners |= 1U << (key / 16);
                }
            });
            if (walk.m_status != LockFreeHashMapOk || walk.m_count != visited)
            {
                ++maintenanceFailed[2];
                failures.fetch_add(1);
            }
            else if (ready)
            {
                if (visited != 6 || owners != 63)
                {
                    failures.fetch_add(1);
                }
                observed.store(true);
            }
            LockFreeHashMapTests::yieldThread();
        }
    });
    std::vector<LockFreeHashMapTestThread> threads;
    try
    {
        for (int t = 0; t < 6; ++t)
        {
            // 无参数工作函数借用本用例夹具，只写自身键区间，并累计失败次数
            threads.push_back(LockFreeHashMapTestThread([&, t]()
            {
                uint64_t committed = 0;
                for (int i = 0; i < 10000; ++i)
                {
                    int key = t * 16 + i % 16;
                    // 值同时携带工作者编号和迭代号，防止不同分区的同余键串值却通过验证。
                    const int written = t * 10000 + i;
                    LockFreeHashMapResult r;
                    size_t attempts = 0;
                    do
                    {
                        r = map.trySet(key, written);
                        if (r.m_committed)
                        {
                            break;
                        }
                        int32_t status = static_cast<int32_t>(r.m_status);
                        if (status >= 0 && status < 16)
                        {
                            ++refused[t][status];
                        }
                        // 有限池允许暂时拒绝；拒绝必须不改旧值，并且不能吞掉本次逻辑写入
                        int oldValue = -1;
                        bool oldFound = map.get(key, oldValue);
                        bool expectedFound = i >= 16 && (i - 16) % 3 != 0;
                        if (oldFound != expectedFound || oldValue != (expectedFound ? written - 16 : -1))
                        {
                            ++refusedChanged[t];
                            break;
                        }
                        if (r.m_status != LockFreeHashMapCapacityLimit && r.m_status != LockFreeHashMapReservationBusy)
                        {
                            break;
                        }
                        LockFreeHashMapTests::yieldThread();
                    } while (++attempts < 10000);
                    if (!r.m_committed)
                    {
                        failures.fetch_add(1);
                        break;
                    }
                    if (r.m_status != LockFreeHashMapOk)
                    {
                        failures.fetch_add(1);
                        break;
                    }
                    ++committed;
                    if (i == 1)
                    {
                        writersReady.fetch_add(1);
                        if (!wait(observed, 15000))
                        {
                            failures.fetch_add(1);
                            break;
                        }
                    }
                    int value = -1;
                    bool found = map.get(key, value);
                    if (!found || value != written)
                    {
                        ++(found ? readWrong[t] : readMissing[t]);
                        failures.fetch_add(1);
                    }
                    if (i % 3 == 0)
                    {
                        // 同一键只归一个写者，下一轮覆盖前即可核对真实删除及未命中的输出。
                        int missing = -1;
                        if (!map.erase(key) || map.get(key, missing) || missing != -1 || map.contains(key))
                        {
                            ++eraseFailed[t];
                            failures.fetch_add(1);
                        }
                    }
                }
                completed[t] = committed;
            }));
        }
    }
    catch (...)
    {
        // 后续工作线程创建失败也先停止维护者，再由作用域线程所有者收拢已启动线程
        finished.store(true);
        observed.store(true);
        throw;
    }
    for (size_t i = 0; i < threads.size(); ++i)
    {
        threads[i].join();
    }
    finished.store(true);
    maintenance.join();
    uint64_t committed = 0;
    for (size_t thread = 0; thread < 6; ++thread)
    {
        for (size_t status = 0; status < 16; ++status)
        {
            if (refused[thread][status] != 0)
            {
                std::cout << "STRESS_REFUSED thread=" << thread << " status=" << status << " count=" << refused[thread][status] << std::endl;
            }
        }
        std::cout << "STRESS_DATA thread=" << thread << " missing=" << readMissing[thread] << " wrong=" << readWrong[thread]
            << " erase_failed=" << eraseFailed[thread] << " refused_changed=" << refusedChanged[thread]
            << " completed=" << completed[thread] << std::endl;
        committed += completed[thread];
    }
    std::cout << "STRESS_MAINTENANCE budget=" << maintenanceFailed[0] << " range=" << maintenanceFailed[1]
        << " status=" << maintenanceFailed[2] << std::endl;
    check(failures.load() == 0, "full collision concurrent churn exact per-owner values");
    check(observed.load(), "maintenance verified all six live partitions before releasing the writers");
    // get 可能走整数缓存。静止后另从实际桶链收集，核对重复、缺失及每个分区的最后一次写入。
    std::map<int, int> linked;
    bool unique = true;
    const LockFreeHashMapResult walked = map.forEachResult([&](const int& key, const int& value)
    {
        unique = linked.insert(std::make_pair(key, value)).second && unique;
    });
    check(walked.m_status == LockFreeHashMapOk && !walked.m_committed && unique && walked.m_count == 60 && linked.size() == 60,
        "quiescent bucket traversal delivers all sixty distinct survivors");
    size_t expectedCount = 0;
    for (int key = 0; key < 96; ++key)
    {
        const int last = 9984 + key % 16;
        const bool present = last % 3 != 0;
        int value = -1;
        check(map.get(key, value) == present && value == (present ? (key / 16) * 10000 + last : -1),
            "quiescent keys match the last write or erase of each owner");
        const std::map<int, int>::const_iterator it = linked.find(key);
        check(present ? it != linked.end() && it->second == value : it == linked.end(),
            "bucket traversal and point reads match the independent owner model");
        expectedCount += present ? 1 : 0;
    }
    check(expectedCount == 60 && map.size() == expectedCount, "final collision table size before clear");
    check(committed == 60000, "finite pool refusals preserve all sixty thousand logical writes");
    map.clear();
    for (int i = 0; i < 300; ++i)
    {
        check(map.maintain(512).m_status == LockFreeHashMapOk, "quiescent maintenance succeeds");
    }
    check(map.retainedNodeCount() == 0 && map.empty(), "stress complete resource reclamation");
    LockFreeHashMapPoolStats metrics = {};
    check(map.poolStats(metrics).m_status == LockFreeHashMapOk, "stress final metrics available");
    check(metrics.occupied == 0 && metrics.retired == 0 && metrics.keyNodes == 0 && metrics.valueVersions == 0 &&
        metrics.reservedCapacity == 0, "stress leaves no occupied payloads, retirement marks or growth reservations");
    std::cout << "STRESS operations=60000 threads=6 collision=all capacity=" << metrics.capacity
        << " retained=" << metrics.occupied << " bytes=" << metrics.retainedBytes << " cas_retries=NOT_MEASURED" << std::endl;
}

void LockFreeHashMapTests::performance()
{
    for (int mode = 0; mode < 3; ++mode)
    {
        size_t buckets = mode == 0 ? 1024 : (mode == 1 ? 8 : 1);
        LockFreeHashMap<int, int> map(buckets);
        std::vector<double> latency;
        latency.reserve(10000);
        // 预填后单独观测更新，冷启动分配和断言不计入每对操作的延迟。
        for (int i = 0; i < 64; ++i)
        {
            check(map.set(i, -1), "preload timing table");
        }
#if defined(LOCKFREEHASHMAP_PLATFORM_TEST)
        // count 是本批读写对数，返回实际读取值的校验和。错误在计时结束后统一报告。
        bool valid = true;
        LibraryBenchmark::run(mode == 0 ? "set_get_1024" : (mode == 1 ? "set_get_8" : "set_get_1"),
            [&](uint32_t count) -> uint64_t
        {
            uint64_t sum = 0;
            for (uint32_t i = 0; i < count; ++i)
            {
                const int key = static_cast<int>(i % 64);
                int value = -1;
                const bool wrote = map.set(key, static_cast<int>(i));
                const bool read = map.get(key, value);
                valid = valid && wrote && read && value == static_cast<int>(i);
                sum += static_cast<uint32_t>(value);
            }
            return sum;
        }, 2);
        check(valid, "calibrated set/get batches return exact values");
#endif
        for (int i = 0; i < 10000; ++i)
        {
            double begin = timestamp();
            bool ok = map.set(i % 64, i);
            int value = -1;
            ok = ok && map.get(i % 64, value) && value == i;
            latency.push_back((timestamp() - begin) * 1000000);
            check(ok, "benchmark data correctness");
        }
        std::sort(latency.begin(), latency.end());
        check(latency.back() > 0 && latency.front() >= 0, "smoke timing has positive duration and monotone samples");
        LockFreeHashMapPoolStats metrics = {};
        check(map.poolStats(metrics).m_status == LockFreeHashMapOk, "timing smoke metrics available");
        std::cout << "SMOKE buckets=" << buckets << " pairs=10000 p50_us=" << latency[4999]
            << " p95_us=" << latency[9499] << " p99_us=" << latency[9899] << " capacity=" << metrics.capacity
            << " retained=" << metrics.occupied << " bytes=" << metrics.retainedBytes << " system_allocations=" << metrics.systemAllocationCount << std::endl;
    }
}

/** 用例异常退出且工作线程收尾后解除注入，不清除实际存活计数和失败证据
*/
static void ResetFaults()
{
    LockFreeHashMapTests::s_failAllocation.store(-1);
    LockFreeHashMapTests::s_pauseAllocation.store(-1);
    LockFreeHashMapTests::s_pauseSize.store(0);
    LockFreeHashMapTests::s_allocationEntered.store(false);
    LockFreeHashMapTests::s_allocationCompleted.store(false);
    LockFreeHashMapTests::s_allocationResume.store(false);
    LockFreeHashMapTestHash::s_fail.store(false);
    LockFreeHashMapTestEqual::s_fail.store(false);
    LockFreeHashMapTestKey::s_fail = false;
    LockFreeHashMapTestValue::s_failCopy.store(-1);
    LockFreeHashMapTestValue::s_pauseValue.store(-1);
    LockFreeHashMapTestValue::s_pauseDestructor.store(-1);
    LockFreeHashMapTestValue::s_entered.store(false);
    LockFreeHashMapTestValue::s_resume.store(false);
    LockFreeHashMapTestValue::s_destructorTimedOut.store(false);
    LockFreeHashMapCollisionHash::s_entered.store(-1);
    LockFreeHashMapStringTestEqual::s_throw.store(false);
    LockFreeHashMapOnceEqual::s_throw.store(false);
    LockFreeHashMapReadPayload::s_throwCopy.store(false);
    LockFreeHashMapReadPayload::s_throw.store(false);
    LockFreeHashMapReadPayload::s_pause.store(false);
    LockFreeHashMapReadPayload::s_entered.store(false);
    LockFreeHashMapReadPayload::s_resume.store(false);
}

int LockFreeHashMapRunTests(int argc, char** argv)
{
    if (argc == 1 && argv && argv[0])
    {
        // 每个编号使用独立的异常边界，先瞬时后压力，失败不取消其他独立场景。
        const int order[] = { 1, 3, 4, 6, 9, 2, 5, 7, 8, 10, 11 };
        int result = 0;
        for (size_t i = 0; i < sizeof(order) / sizeof(order[0]); ++i)
        {
            const int id = order[i];
            char number[] = { char('0' + id / 10), char('0' + id % 10), 0 };
            char* arguments[] = { argv[0], number + (id < 10 ? 1 : 0), nullptr };
            const int status = LockFreeHashMapRunTests(2, arguments);
            if (status != 0 && status != 77)
            {
                result = 1;
            }
        }
        return result;
    }
    // 同一宿主可以串行选择多个编号，各次检查数和失败数相互独立。
    LockFreeHashMapTests::s_checks.store(0);
    LockFreeHashMapTests::s_failures.store(0);
    LockFreeHashMapTests::s_tracking.store(true, std::memory_order_relaxed);
    int runningId = 0;
    try
    {
        int selected = 0;
        if (argc == 2 && argv != nullptr && argv[1] != nullptr && argv[1][0] != '0')
        {
            // 限定无前导零的十进制编号，拒绝空白、正负号和越界输入；先检查再乘十以免溢出。
            for (const char* digit = argv[1]; *digit != 0; ++digit)
            {
                if (*digit < '0' || *digit > '9' || selected > 1)
                {
                    selected = -1;
                    break;
                }
                selected = 10 * selected + (*digit - '0');
            }
        }
        if (argc != 2 || !argv || !argv[0] || selected < 1 || selected > 11)
        {
            std::cerr << "invalid test ID; choose 1..11 or omit for all" << std::endl;
            return 2;
        }
        const int beforeWarmup = LockFreeHashMapTestThread::failures();
        LockFreeHashMapTests::warmRuntime();
        LockFreeHashMapTests::check(LockFreeHashMapTestThread::failures() == beforeWarmup,
            "runtime warmup worker exceptions are not ignored");
        {
            const int id = selected;
#if defined(LOCKFREEHASHMAP_TEST_SINGLE_THREAD)
            if (id != 1 && id != 2 && id != 3 && id != 4 && id != 9 && id != 10 && id != 11)
            {
                std::cout << "NOT_RUN id=" << id << " reason=single_thread_host" << std::endl;
                return 77;
            }
#endif
            int before = LockFreeHashMapTests::s_failures;
            int threadFailuresBefore = LockFreeHashMapTestThread::failures();
            runningId = id;
            std::cout << "BEGIN id=" << id << std::endl;
            long long allocationsBefore = LockFreeHashMapTests::s_liveAllocations.load();
#if defined(_WIN32)
            LockFreeHashMapTestResources resourcesBefore;
#endif
            if (id == 1)
            {
                LockFreeHashMapTests::pool();
            }
            if (id == 2)
            {
                LockFreeHashMapTests::model();
            }
            if (id == 3)
            {
                LockFreeHashMapTests::versions();
            }
            if (id == 4)
            {
                LockFreeHashMapTests::exceptions();
            }
            if (id == 5)
            {
                LockFreeHashMapTests::contention();
            }
            if (id == 6)
            {
                LockFreeHashMapTests::paused();
            }
            if (id == 7)
            {
                LockFreeHashMapTests::histories();
            }
            if (id == 8)
            {
                LockFreeHashMapTests::stress();
            }
            if (id == 9)
            {
                LockFreeHashMapTests::performance();
            }
            if (id == 10)
            {
                LockFreeHashMapTests::boundaries();
            }
            if (id == 11)
            {
                LockFreeHashMapTests::check(LockFreeHashMapRetryTest(), "retry flags and capacity backoff");
            }
#if defined(_WIN32)
            LockFreeHashMapTestResources resourcesAfter;
#endif
            LockFreeHashMapTests::check(LockFreeHashMapTestThread::failures() == threadFailuresBefore,
                "all worker functions and thread joins completed without hidden exceptions");
            LockFreeHashMapTests::check(LockFreeHashMapTests::s_liveAllocations.load() == allocationsBefore,
                "test releases every tracked allocation");
#if defined(_WIN32)
            LockFreeHashMapTests::check(resourcesAfter.m_handles != 0 && resourcesAfter.m_threads != 0,
                "native process observations available; compare with independent runtime control");
            std::cout << "RESOURCES handles_before=" << resourcesBefore.m_handles << " handles_after=" << resourcesAfter.m_handles
                << " threads_before=" << resourcesBefore.m_threads << " threads_after=" << resourcesAfter.m_threads
                << " peak_working_set=" << resourcesAfter.m_peakWorkingSet
                << " cpu_seconds=" << resourcesAfter.m_cpuSeconds - resourcesBefore.m_cpuSeconds;
#else
            std::cout << "RESOURCES process_metrics=NOT_MEASURED";
#endif
            std::cout << " allocation_delta=" << LockFreeHashMapTests::s_liveAllocations.load() - allocationsBefore << std::endl;
            std::cout << "END id=" << id << " result=" << (before == LockFreeHashMapTests::s_failures ? "PASS" : "FAIL") << std::endl;
        }
        std::cout << "RESULT checks=" << LockFreeHashMapTests::s_checks << " failed=" << LockFreeHashMapTests::s_failures << std::endl;
        return LockFreeHashMapTests::s_failures == 0 && std::cout.good() ? 0 : 1;
    }
    catch (LockFreeHashMapTestFailure)
    {
        ResetFaults();
        // 白盒绑定前提也可直接抛出此状态，不能留下failed=0却退出失败的矛盾汇总。
        if (LockFreeHashMapTests::s_failures.load() == 0)
        {
            LockFreeHashMapTests::s_failures.fetch_add(1);
        }
        std::cerr << "END id=" << runningId << " result=FAIL" << std::endl;
        std::cerr << "RESULT checks=" << LockFreeHashMapTests::s_checks.load()
            << " failed=" << LockFreeHashMapTests::s_failures.load() << std::endl;
        return 1;
    }
    catch (const std::exception& error)
    {
        ResetFaults();
        std::cerr << "UNEXPECTED " << error.what() << std::endl;
    }
    catch (...)
    {
        ResetFaults();
        std::cerr << "UNEXPECTED nonstandard exception" << std::endl;
    }
    return 3;
}