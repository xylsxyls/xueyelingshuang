#include "LockFreeQueueTest.h"
#include "PlatformTest/PlatformTestAPI.h"
#include <iostream>
#include <type_traits>
#include <sstream>
#include <algorithm>
#include <stdexcept>
#include <cstdlib>
#include <set>
#include "LockFreeQueueBenchmarkPush.h"
#include "LockFreeQueueRetryContract.h"
#ifdef _WIN32
#define NOMINMAX
#include <Windows.h>
#include <Psapi.h>
#pragma comment(lib, "Psapi.lib")
#endif
#include "LockFreeQueueTestClock.h"

// 每线程独立记录普通或预约发布点（1）和屏障入口（2）的顺序。
#ifdef _MSC_VER
static __declspec(thread) uint32_t s_publicationTrace = 0;
static __declspec(thread) int32_t s_publishPath = 0;
__declspec(thread) int32_t g_lockFreeQueueTestLane = 0;
#else
static thread_local uint32_t s_publicationTrace = 0;
static thread_local int32_t s_publishPath = 0;
thread_local int32_t g_lockFreeQueueTestLane = 0;
#endif

#define LFQ_CHECK(expression)                                                                                          \
    if (!(expression))                                                                                                 \
    {                                                                                                                  \
        std::cout << "CHECK_FAIL line=" << __LINE__ << " expression=" << #expression << std::endl;                     \
        return false;                                                                                                  \
    }

std::atomic<int32_t> LockFreeQueueTestControl::m_pausePoint(0);
std::atomic<int32_t> LockFreeQueueTestControl::m_failPoint(0);
std::atomic<bool> LockFreeQueueTestControl::m_reached(false);
std::atomic<bool> LockFreeQueueTestControl::m_release(false);
std::atomic<bool> LockFreeQueueTestControl::m_timedOut(false);
std::atomic<bool> LockFreeQueueTestControl::m_secondPause(false);
std::atomic<bool> LockFreeQueueTestControl::m_secondReached(false);
std::atomic<bool> LockFreeQueueTestControl::m_secondRelease(false);
std::atomic<uint64_t> LockFreeQueueTestControl::m_clock(UINT64_MAX);
std::atomic<size_t> LockFreeQueueTestControl::m_bitmapVisits(SIZE_MAX);
std::atomic<size_t> LockFreeQueueTestControl::m_maintenanceVisits(0);
// 第 22 号观察点在每个增长块的保护登记读取时计数，另用于交错暂停。
static std::atomic<size_t> s_blockProtectionReads(0);
std::atomic<size_t> LockFreeQueueTestControl::m_emptyCollections(0);
std::atomic<int32_t> LockFreeQueueTestControl::m_transientFailures(0);
std::atomic<size_t> LockFreeQueueTestControl::m_scheduleYields(0);
std::atomic<size_t> LockFreeQueueTestControl::m_shareYields(0);
std::atomic<size_t> LockFreeQueueTestControl::m_scheduleSleeps(0);
bool LockFreeQueueTestAligned::m_valid = true;
std::atomic<int32_t> LockFreeQueueTestValue::m_live(0);
bool LockFreeQueueTestValue::m_throwCopy = false;
bool LockFreeQueueTestValue::m_throwAssign = false;
bool LockFreeQueueTestPolicy::m_throwCopy = false;

LockFreeQueueTestFaultScope::LockFreeQueueTestFaultScope() :
m_previousPoint(LockFreeQueueTestControl::m_failPoint.load()),
m_previousFailures(LockFreeQueueTestControl::m_transientFailures.load())
{

}

LockFreeQueueTestFaultScope::~LockFreeQueueTestFaultScope()
{
    LockFreeQueueTestControl::m_failPoint.store(m_previousPoint);
    LockFreeQueueTestControl::m_transientFailures.store(m_previousFailures);
}
uint64_t LockFreeQueueTestControl::ticks()
{
    return LockFreeQueueNanoseconds(LockFreeQueueRawTicks());
}

uint64_t LockFreeQueueTestNow(uint64_t actual)
{
    const uint64_t injected = LockFreeQueueTestControl::m_clock.load();
    return injected == UINT64_MAX ? actual : injected;
}

uint32_t LockFreeQueueTestControl::handles()
{
#ifdef _WIN32
    DWORD count = 0;
    return GetProcessHandleCount(GetCurrentProcess(), &count) ? count : UINT32_MAX;
#else
    return 0;
#endif
}

uint64_t LockFreeQueueTestControl::privateBytes()
{
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX memory = {};
    memory.cb = sizeof(memory);
    return GetProcessMemoryInfo(
               GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory))
               ? memory.PrivateUsage
               : 0;
#else
    return 0;
#endif
}

uint32_t LockFreeQueueTestControl::settledHandles()
{
#ifndef _WIN32
    return 0;
#else
    // 一批线程退出后，运行库可能保留部分句柄，直到另一批线程创建后才归还。
    // 前后使用相同的空线程对照，不按队列运行前的数值选择样本。
    const uint64_t deadline = ticks() + 8000000000ULL;
    uint32_t previous = 0;
    size_t consecutive = 0;
    while (ticks() < deadline)
    {
        {
            std::atomic<bool> release(false);
            std::atomic<size_t> ready(0);
            LockFreeQueueThreadGroup warm(release);
            for (size_t i = 0; i < 8; ++i)
            {
                warm.m_threads.emplace_back(
                    [&]()
                    {
                        ready.fetch_add(1);
                        while (!release.load())
                        {
                            std::this_thread::yield();
                        }
                    });
            }
            while (ready.load() != 8 && ticks() < deadline)
            {
                std::this_thread::yield();
            }
            // 离开作用域时先由线程组置位 release，再回收全部已创建线程。
        }
        uint32_t observed = handles();
        uint64_t unchangedSince = ticks();
        for (;;)
        {
            if (!observed || observed == UINT32_MAX || ticks() >= deadline)
            {
                return UINT32_MAX;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            const uint32_t current = handles();
            const uint64_t sampled = ticks();
            if (sampled >= deadline)
            {
                return UINT32_MAX;
            }
            if (current != observed)
            {
                observed = current;
                unchangedSince = sampled;
            }
            else if (sampled - unchangedSince >= 500000000ULL)
            {
                break;
            }
        }
        consecutive = observed == previous ? consecutive + 1 : 1;
        if (consecutive == 3)
        {
            return observed;
        }
        previous = observed;
    }
    return UINT32_MAX;
#endif
}

LockFreeQueueTestAligned::LockFreeQueueTestAligned(int32_t value) : m_value(value)
{
    const volatile uintptr_t address = reinterpret_cast<uintptr_t>(this);
    m_valid = m_valid && address % 64 == 0;
}

LockFreeQueueTestAligned::LockFreeQueueTestAligned(const LockFreeQueueTestAligned& other) : m_value(other.m_value)
{
    const volatile uintptr_t address = reinterpret_cast<uintptr_t>(this);
    m_valid = m_valid && address % 64 == 0;
}

LockFreeQueueTestAligned& LockFreeQueueTestAligned::operator=(const LockFreeQueueTestAligned& other)
{
    m_value = other.m_value;
    return *this;
}

uint32_t LockFreeQueueTestControl::takePublicationTrace()
{
    const uint32_t trace = s_publicationTrace;
    s_publicationTrace = 0;
    return trace;
}

void LockFreeQueueTestControl::reset()
{
    m_pausePoint.store(0);
    m_failPoint.store(0);
    m_reached.store(false);
    m_release.store(false);
    m_secondPause.store(false);
    m_secondReached.store(false);
    m_secondRelease.store(false);
    m_clock.store(UINT64_MAX);
    m_bitmapVisits.store(SIZE_MAX);
    m_maintenanceVisits.store(0);
    m_emptyCollections.store(0);
    m_transientFailures.store(0);
    m_scheduleYields.store(0);
    m_shareYields.store(0);
    m_scheduleSleeps.store(0);
    LockFreeQueueTestValue::m_throwCopy = false;
    LockFreeQueueTestValue::m_throwAssign = false;
    LockFreeQueueTestPolicy::m_throwCopy = false;
    LockFreeQueueRetryValue::m_failCopy = false;
}

/** 仅隔离测试副本记录真实调度调用，不替换 yield/sleep
@param [in] sleeping true 表示正时长休眠，false 表示 yield
*/
void LockFreeQueueTestSchedule(bool sleeping)
{
    (sleeping ? LockFreeQueueTestControl::m_scheduleSleeps : LockFreeQueueTestControl::m_scheduleYields).fetch_add(1);
    if (sleeping && (LockFreeQueueTestControl::m_failPoint.load() == 1001 ||
        (LockFreeQueueTestControl::m_failPoint.load() == 1003 && LockFreeQueueTestControl::m_scheduleSleeps.load() == 2)))
    {
        throw std::runtime_error("injected scheduler sleep failure");
    }
}

/** 隔离测试副本在真正提交之前注入一次暂时失败
@return true本次未提交，false执行真实队列算法
*/
static bool LockFreeQueueTestTransient()
{
    int32_t remaining = LockFreeQueueTestControl::m_transientFailures.load();
    while (remaining > 0)
    {
        if (LockFreeQueueTestControl::m_transientFailures.compare_exchange_weak(remaining, remaining - 1))
        {
            return true;
        }
    }
    return false;
}

/** 按指定位置注入 CAS 失败；位图模拟失配读回，登记及辅助槽使用不可能的 expected
@param [in] point 0 为辅助槽，31 为登记，32 为节点位图
@return 是否消耗一次竞争注入
*/
bool LockFreeQueueTestCas(int32_t point)
{
    return LockFreeQueueTestControl::m_failPoint.load() == point && LockFreeQueueTestTransient();
}

bool LockFreeQueueTestControl::waitReached(bool second)
{
    const std::atomic<bool>& reached = second ? m_secondReached : m_reached;
    const uint64_t deadline = ticks() + 3000000000ULL;
    while (!reached.load() && ticks() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return reached.load() && ticks() < deadline;
}

/** 在指定发布完成点暂停单个测试线程，超时记录失败
@param [in] lane 0 至 7 的测试生产者下标
*/
static void LockFreeQueuePausePublisher(size_t lane);

/** Test-only scheduling/allocation boundary; production does not reference this symbol
@param [in] point Stable queue/pool boundary from the test-owned patch registry
@param [in,out] owner 仅 56 号注入点借用可写的增长块原子状态，其他点只标识对象
*/
void LockFreeQueueTestHook(int32_t point, const void* owner)
{
    if (point == 59)
    {
        LockFreeQueueTestControl::m_shareYields.fetch_add(1);
        return;
    }
    if (point == 56)
    {
        int32_t expected = point;
        if (LockFreeQueueTestControl::m_failPoint.compare_exchange_strong(expected, 0))
        {
            // 钩子仅接收增长块的可写状态字，模拟维护者将开放块切为关闭中。
            static_cast<LockFreeQueueAtomic<uint32_t>*>(const_cast<void*>(owner))->store(2);
        }
        return;
    }
    if (point == 2 || point == 34)
    {
        s_publishPath = point;
    }
    if (point == 3 || point == 60 || point == 35)
    {
        s_publicationTrace = (s_publicationTrace << 2) | (point == 35 ? 2u : 1u);
    }
    if (point == 3 && g_lockFreeQueueTestLane >= 100)
    {
        LockFreeQueuePausePublisher(static_cast<size_t>(g_lockFreeQueueTestLane - 100));
        g_lockFreeQueueTestLane = 0;
        return;
    }
    if (point == 20)
    {
        if (LockFreeQueueTestControl::m_bitmapVisits.load(std::memory_order_relaxed) != SIZE_MAX)
        {
            LockFreeQueueTestControl::m_bitmapVisits.fetch_add(1, std::memory_order_relaxed);
        }
        return;
    }
    if (point == 1010)
    {
        LockFreeQueueTestControl::m_emptyCollections.fetch_add(1);
        return;
    }
    if (point == 22)
    {
        s_blockProtectionReads.fetch_add(1, std::memory_order_relaxed);
    }
    if (point == 24)
    {
        LockFreeQueueTestControl::m_maintenanceVisits.fetch_add(1);
    }
    int32_t fail = point;
    if (LockFreeQueueTestControl::m_failPoint.load(std::memory_order_relaxed) == point &&
        LockFreeQueueTestControl::m_failPoint.compare_exchange_strong(fail, 0))
    {
        throw std::bad_alloc();
    }
    if (((point == 34 && g_lockFreeQueueTestLane == 2) ||
        ((point == 58 || point == 62) && g_lockFreeQueueTestLane == 1)) &&
        LockFreeQueueTestControl::m_secondPause.exchange(false))
    {
        LockFreeQueueTestControl::m_secondReached.store(true);
        const uint64_t deadline = LockFreeQueueTestControl::ticks() + 5000000000ULL;
        while (!LockFreeQueueTestControl::m_secondRelease.load() && LockFreeQueueTestControl::ticks() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!LockFreeQueueTestControl::m_secondRelease.load() || LockFreeQueueTestControl::ticks() >= deadline)
        {
            LockFreeQueueTestControl::m_timedOut.store(true);
        }
    }
    if (g_lockFreeQueueTestLane != 1)
    {
        return;
    }
    int32_t pause = point;
    if (LockFreeQueueTestControl::m_pausePoint.load(std::memory_order_relaxed) != point ||
        !LockFreeQueueTestControl::m_pausePoint.compare_exchange_strong(pause, 0))
    {
        return;
    }
    LockFreeQueueTestControl::m_reached.store(true);
    const uint64_t deadline = LockFreeQueueTestControl::ticks() + 5000000000ULL;
    while (!LockFreeQueueTestControl::m_release.load() && LockFreeQueueTestControl::ticks() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (!LockFreeQueueTestControl::m_release.load() || LockFreeQueueTestControl::ticks() >= deadline)
    {
        LockFreeQueueTestControl::m_timedOut.store(true);
    }
}

LockFreeQueueTestValue::LockFreeQueueTestValue(int32_t value) : m_value(value)
{
    ++m_live;
}

LockFreeQueueTestValue::LockFreeQueueTestValue(const LockFreeQueueTestValue& other) : m_value(other.m_value)
{
    if (m_throwCopy)
    {
        throw std::runtime_error("copy injected");
    }
    ++m_live;
}

LockFreeQueueTestValue& LockFreeQueueTestValue::operator=(const LockFreeQueueTestValue& other)
{
    m_value = -999;
    if (m_onAssign)
    {
        m_onAssign();
    }
    if (m_throwAssign)
    {
        throw std::runtime_error("assignment injected after partial output modification");
    }
    m_value = other.m_value;
    return *this;
}

LockFreeQueueTestValue::~LockFreeQueueTestValue()
{
    --m_live;
}


LockFreeQueueTestPolicy::LockFreeQueueTestPolicy()
{
}

LockFreeQueueTestPolicy::LockFreeQueueTestPolicy(const LockFreeQueueTestPolicy& other)
{
    (void)other;
    if (m_throwCopy)
    {
        throw std::bad_alloc();
    }
}

size_t LockFreeQueueTestPolicy::operator()(const LockFreeQueueGrowContext& context) const
{
    (void)context;
    return 2;
}

bool LockFreeQueueTests::configure(
    LockFreeQueue<int32_t>& queue, size_t initial, int64_t maximum, size_t threshold, size_t producers)
{
    queue.destroy();
    LockFreeQueuePoolConfig config;
    config.initialCapacity = initial;
    config.maximumCapacity = maximum;
    config.growThreshold = threshold;
    config.maximumProducers = producers;
    return queue.configurePool(config) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess;
}

bool LockFreeQueueTests::atomicValues()
{
    LockFreeQueueAtomic<uint32_t> word(UINT32_MAX);
    LockFreeQueueAtomic<uint64_t> wide(UINT64_C(0x123456789abcdef0));
    int32_t first = 1, second = 2;
    LockFreeQueueAtomic<int32_t*> pointer(&first);
    LFQ_CHECK(word.is_lock_free() && wide.is_lock_free() && pointer.is_lock_free());
    uint64_t wrong = 0;
    LFQ_CHECK(!wide.compare_exchange_strong(wrong, 9, std::memory_order_acq_rel, std::memory_order_acquire) &&
              wrong == UINT64_C(0x123456789abcdef0));
    LFQ_CHECK(wide.compare_exchange_strong(wrong, UINT64_MAX, std::memory_order_release));
    LFQ_CHECK(wide.exchange(0, std::memory_order_acquire) == UINT64_MAX && wide.load() == 0);
    int32_t* expected = &second;
    LFQ_CHECK(!pointer.compare_exchange_weak(expected, &second) && expected == &first);
    LFQ_CHECK(pointer.compare_exchange_strong(expected, &second) && pointer.load() == &second);
    pointer.store(nullptr, std::memory_order_release);
    LFQ_CHECK(pointer.load(std::memory_order_acquire) == nullptr);
    uint32_t value = 0;
    LFQ_CHECK(!word.compare_exchange_strong(value, 0) && value == UINT32_MAX && word.load() == UINT32_MAX);
    LFQ_CHECK(word.compare_exchange_strong(value, 0) && word.load() == 0);
    std::cout << "ATOMIC_VALUE checked_widths=32,64,pointer expected_update=passed" << std::endl;
    return true;
}

bool LockFreeQueueTests::initialBatches()
{
    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 2049, 2049, 1, 8));
    for (int32_t i = 0; i < 2048; ++i)
    {
        LFQ_CHECK(queue.tryPush(i) == LockFreeQueueSuccess);
    }
    for (int32_t i = 0; i < 2048; ++i)
    {
        int32_t value = -1;
        LFQ_CHECK(queue.pop(&value) && value == i);
    }
    LFQ_CHECK(queue.maintain(4096).result == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().usedNodes == 1);
    LockFreeQueueTestControl::reset();
    LockFreeQueueTestControl::m_pausePoint.store(17);
    std::atomic<int32_t> first(-1);
    std::atomic<size_t> published(0);
    LockFreeQueueTestThreads threads;
    threads.m_threads.emplace_back(
        [&]()
        {
            g_lockFreeQueueTestLane = 1;
            // Skip a possible one-bit final word; pause only on a real private batch.
            for (size_t i = 0; i < 32; ++i)
            {
                const LockFreeQueueResult result = queue.tryPush(99999 + static_cast<int32_t>(i));
                first.store(result);
                if (result != LockFreeQueueSuccess)
                {
                    break;
                }
                published.store(i + 1);
                if (LockFreeQueueTestControl::m_release.load())
                {
                    break;
                }
            }
        });
    bool valid = LockFreeQueueTestControl::waitReached();
    const size_t prefix = published.load();
    for (size_t i = 0; i < prefix; ++i)
    {
        int32_t value = -1;
        valid = queue.pop(&value) && value == 99999 + static_cast<int32_t>(i) && valid;
    }
    valid = queue.maintain(4096).result == LockFreeQueueSuccess && valid;
    const LockFreeQueuePoolStatistics paused = queue.poolStatistics();
    const size_t held = paused.usedNodes - 1;
    valid = held > 1 && held <= 32 && paused.reusableFreeCapacity + held == 2048 && valid;
    size_t accepted = 0;
    LockFreeQueueResult stopped = LockFreeQueueSuccess;
    for (; accepted < 2048; ++accepted)
    {
        stopped = queue.tryPush(static_cast<int32_t>(accepted));
        if (stopped != LockFreeQueueSuccess)
        {
            break;
        }
    }
    valid = accepted + held == 2048 && stopped == LockFreeQueueCapacityLimit && valid;
    const LockFreeQueuePoolStatistics full = queue.poolStatistics();
    std::cout << "BATCH_DIAG held=" << held << " accepted=" << accepted << " stopped=" << stopped << " valid=" << valid
              << " full_used=" << full.usedNodes << " full_free=" << full.reusableFreeCapacity
              << " allocations=" << full.allocationCalls << std::endl;
    valid = full.currentCapacity == 2049 && full.peakReservedCapacity == 2049 && full.allocationCalls == 2 &&
            full.reusableFreeCapacity == 0 && valid;
    for (size_t i = 0; i < accepted; ++i)
    {
        int32_t value = -1;
        valid = queue.pop(&value) && value == static_cast<int32_t>(i) && valid;
    }
    LockFreeQueueTestControl::m_release.store(true);
    threads.join();
    int32_t value = -1;
    LFQ_CHECK(valid && first.load() == LockFreeQueueSuccess && queue.pop(&value) &&
              value == 99999 + static_cast<int32_t>(prefix));
    LFQ_CHECK(queue.maintain(4096).result == LockFreeQueueSuccess);
    const LockFreeQueuePoolStatistics drained = queue.poolStatistics();
    LFQ_CHECK(queue.empty() && drained.usedNodes == 1 && drained.reusableFreeCapacity == 2048 &&
              drained.retiredNodes == 0 && drained.allocationCalls == 2);
    for (int32_t i = 0; i < 2048; ++i)
    {
        LFQ_CHECK(queue.tryPush(i) == LockFreeQueueSuccess);
    }
    LFQ_CHECK(queue.tryPush(-1) == LockFreeQueueCapacityLimit);
    for (int32_t i = 0; i < 2048; ++i)
    {
        LFQ_CHECK(queue.pop(&value) && value == i);
    }
    std::cout << "INITIAL_BATCH held=" << held << " other_accepted=" << accepted
              << " full_capacity_reused=2048 allocations=" << queue.poolStatistics().allocationCalls << std::endl;
    LockFreeQueueTestControl::reset();
    return true;
}

bool LockFreeQueueTests::growthTransitions()
{
    // No torn quadword is legal: high half must always complement low half.
    LockFreeQueueAtomic<uint64_t> atomic(UINT64_C(0xffffffff00000000));
    std::atomic<uint32_t> finished(0), errors(0), reads(0);
    uint32_t attempts[2] = {}, writes[2] = {};
    std::atomic<bool> stopWriters(false), inspected(false);
    std::atomic<uint32_t> startedWriters(0);
    LockFreeQueueThreadGroup atomicThreads(stopWriters);
    for (uint32_t writer = 0; writer < 2; ++writer)
    {
        atomicThreads.m_threads.emplace_back(
            [&, writer]()
            {
                while (!reads.load() && !stopWriters.load())
                {
                    std::this_thread::yield();
                }
                for (uint32_t i = 0; i < 250000 && !stopWriters.load(); ++i)
                {
                    if (i == 1)
                    {
                        startedWriters.fetch_add(1);
                        while (!inspected.load() && !stopWriters.load())
                        {
                            std::this_thread::yield();
                        }
                    }
                    ++attempts[writer];
                    ++writes[writer];
                    const uint32_t low = i * UINT32_C(2654435761) + writer;
                    const uint64_t value = (static_cast<uint64_t>(~low) << 32) | low;
                    if ((i & 3) == 0)
                    {
                        atomic.store(value, std::memory_order_release);
                    }
                    else if ((i & 3) == 1)
                    {
                        atomic.exchange(value, std::memory_order_acq_rel);
                    }
                    else
                    {
                        uint64_t expected = atomic.load(std::memory_order_acquire);
                        if (!atomic.compare_exchange_weak(
                            expected, value, std::memory_order_acq_rel, std::memory_order_acquire))
                        {
                            --writes[writer];
                        }
                        if (static_cast<uint32_t>(expected >> 32) != ~static_cast<uint32_t>(expected))
                        {
                            errors.fetch_add(1);
                        }
                    }
                }
                finished.fetch_add(1);
            });
    }
    const uint64_t atomicDeadline = LockFreeQueueTestControl::ticks() + UINT64_C(5000000000);
    while (finished.load() != 2 && LockFreeQueueTestControl::ticks() < atomicDeadline)
    {
        const bool checkpoint = !inspected.load() && startedWriters.load() == 2;
        const uint64_t observed = atomic.load(std::memory_order_relaxed);
        if (checkpoint)
        {
            inspected.store(true);
        }
        if (static_cast<uint32_t>(observed >> 32) != ~static_cast<uint32_t>(observed))
        {
            errors.fetch_add(1);
        }
        reads.fetch_add(1);
    }
    const bool completedInTime = finished.load() == 2 && LockFreeQueueTestControl::ticks() < atomicDeadline;
    stopWriters.store(true);
    atomicThreads.join();
    LFQ_CHECK(attempts[0] == 250000 && attempts[1] == 250000);
    std::cout << "ATOMIC_CONCURRENT attempts=" << attempts[0] + attempts[1]
        << " writes=" << writes[0] + writes[1] << " reads=" << reads.load() << " torn=" << errors.load()
              << " completed=" << completedInTime << std::endl;
    LFQ_CHECK(completedInTime && inspected.load() && errors.load() == 0 && reads.load() > 0);

    const int32_t points[] = {2, 3, 18, 19};
    for (size_t phase = 0; phase < 4; ++phase)
    {
        LockFreeQueueTestControl::reset();
        LockFreeQueue<int32_t> queue(false);
        LFQ_CHECK(configure(queue, 4, 8, 0, 4));
        const int32_t prefix = phase < 2 ? 2 : 3;
        for (int32_t i = 0; i < prefix; ++i)
        {
            LFQ_CHECK(queue.tryPush(10 + i, true, false) == LockFreeQueueSuccess);
        }
        LFQ_CHECK(queue.poolStatistics().currentCapacity == 4 && queue.poolStatistics().allocationCalls == 2);
        LockFreeQueueTestControl::m_pausePoint.store(points[phase]);
        std::atomic<int32_t> delayed(-1);
        LockFreeQueueTestThreads threads;
        threads.m_threads.emplace_back(
            [&]()
            {
                g_lockFreeQueueTestLane = 1;
                LockFreeQueueResult attempt = queue.tryPush(111);
                if (attempt == LockFreeQueueTemporaryUnavailable)
                {
                    attempt = queue.tryPush(111, true, false);
                }
                delayed.store(attempt);
            });
        bool valid = LockFreeQueueTestControl::waitReached();
        const uint64_t begin = LockFreeQueueTestControl::ticks();
        valid = queue.tryPush(222) == LockFreeQueueSuccess && valid;
        for (int32_t i = 0; i < prefix; ++i)
        {
            int32_t value = -1;
            valid = queue.pop(&value) && value == 10 + i && valid;
        }
        int32_t value = -1;
        if (points[phase] == 3)
        {
            valid = queue.pop(&value) && value == 111 && valid;
        }
        valid = queue.pop(&value) && value == 222 && valid;
        // Reuse every physically available node, including initial nodes,
        // while another producer is paused at publication or growth.
        const size_t available = points[phase] == 2 ? 6 : 7;
        for (size_t i = 0; i < available; ++i)
        {
            valid = queue.tryPush(300 + static_cast<int32_t>(i)) == LockFreeQueueSuccess && valid;
        }
        const LockFreeQueueResult full = queue.tryPush(-1);
        valid = full == LockFreeQueueCapacityLimit && valid;
        for (size_t i = 0; i < available; ++i)
        {
            valid = queue.pop(&value) && value == 300 + static_cast<int32_t>(i) && valid;
        }
        const uint64_t independent = LockFreeQueueTestControl::ticks() - begin;
        LockFreeQueueTestControl::m_release.store(true);
        threads.join();
        LFQ_CHECK(valid && delayed.load() == LockFreeQueueSuccess && independent < 1000000000ULL);
        if (points[phase] != 3)
        {
            LFQ_CHECK(queue.pop(&value) && value == 111);
        }
        LFQ_CHECK(queue.maintain(2048).result == LockFreeQueueSuccess);
        const LockFreeQueuePoolStatistics result = queue.poolStatistics();
        LFQ_CHECK(queue.empty() && !queue.pop(nullptr) && result.currentCapacity == 8 &&
                  result.peakReservedCapacity == 8 && result.usedNodes == 1 && result.retiredNodes == 0 &&
                  result.allocationCalls == 3 && result.successfulGrowCount == 1);
        std::cout << "GROWTH_SWITCH point=" << points[phase] << " independent_ns=" << independent
                  << " full_nodes_reused=" << available << " capacity=8 allocations=" << queue.poolStatistics().allocationCalls << std::endl;
    }
    for (size_t nearLimit = 0; nearLimit < 2; ++nearLimit)
    {
        LockFreeQueueTestControl::reset();
        LockFreeQueue<int32_t> queue(false);
        LFQ_CHECK(configure(queue, 3, -1, 0, 2));
        if (nearLimit != 0)
        {
            queue.testSeedGeneration(UINT64_MAX - 15);
        }
        LockFreeQueueTestControl::m_pausePoint.store(nearLimit != 0 ? 2 : 1);
        std::atomic<int32_t> delayed(-1);
        LockFreeQueueTestThreads threads;
        threads.m_threads.emplace_back(
            [&]()
            {
                g_lockFreeQueueTestLane = 1;
                LockFreeQueueResult attempt = queue.tryPush(99999);
                if (attempt == LockFreeQueueTemporaryUnavailable)
                {
                    attempt = queue.tryPush(99999, true, false);
                }
                delayed.store(attempt);
            });
        bool valid = LockFreeQueueTestControl::waitReached();
        const int32_t laps = nearLimit != 0 ? 40 : 10000;
        for (int32_t i = 0; i < laps; ++i)
        {
            int32_t value = -1;
            valid = queue.tryPush(i) == LockFreeQueueSuccess && valid;
            valid = queue.pop(&value) && value == i && valid;
        }
        valid = queue.size() == 1 && queue.poolStatistics().currentCapacity == 3 &&
                queue.poolStatistics().allocationCalls == 2 && valid;
        LockFreeQueueTestControl::m_release.store(true);
        threads.join();
        int32_t value = -1;
        LFQ_CHECK(
            valid && delayed.load() == LockFreeQueueSuccess && queue.pop(&value) && value == 99999 && queue.empty());
        std::cout << "GROWTH_REUSE near_limit=" << nearLimit << " laps=" << laps
                  << " stale_hint=passed capacity=3 allocations=" << queue.poolStatistics().allocationCalls << std::endl;
    }
    LockFreeQueueTestControl::reset();
    LockFreeQueueTestControl::m_clock.store(1000);
    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 4, 64, 0, 4));
    for (int32_t i = 0; i < 3; ++i)
    {
        LFQ_CHECK(queue.tryPush(i, true, false) == LockFreeQueueSuccess);
    }
    LockFreeQueueTestControl::m_failPoint.store(11);
    LFQ_CHECK(queue.tryPush(3) == LockFreeQueueAllocationFailure && queue.size() == 3 &&
              queue.poolStatistics().currentCapacity == 4 && queue.poolStatistics().reservedCapacity == 0);
    for (int32_t i = 0; i < 3; ++i)
    {
        int32_t value = -1;
        LFQ_CHECK(queue.pop(&value) && value == i);
    }
    for (int32_t i = 0; i < 31; ++i)
    {
        LFQ_CHECK(queue.tryPush(i, true, false) == LockFreeQueueSuccess);
    }
    for (int32_t i = 0; i < 31; ++i)
    {
        int32_t value = -1;
        LFQ_CHECK(queue.pop(&value) && value == i);
    }
    LFQ_CHECK(queue.setShrinkPolicy(
                  [](const LockFreeQueueShrinkContext&)
                  {
                      const LockFreeQueueShrinkDecision decision = {64, 10};
                      return decision;
                  }) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.maintain(4096).result == LockFreeQueueSuccess);
    const size_t before = queue.poolStatistics().currentCapacity;
    const size_t blocks = queue.poolStatistics().blockCount;
    LockFreeQueueTestControl::m_clock.store(1009);
    LFQ_CHECK(queue.maintain(4096).result == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().currentCapacity == before);
    LockFreeQueueTestControl::m_clock.store(1010);
    LockFreeQueueMaintenanceResult detached = {LockFreeQueueSuccess, 0, 0};
    for (size_t step = 0; step < 4096 && queue.poolStatistics().retiringBlockCapacity == 0; ++step)
    {
        detached = queue.maintain(1);
        LFQ_CHECK(detached.result == LockFreeQueueSuccess && detached.releasedCapacity == 0);
    }
    const LockFreeQueuePoolStatistics pending = queue.poolStatistics();
    std::cout << "GROWTH_SHRINK_STAGE capacity=" << pending.currentCapacity
              << " pending=" << pending.retiringBlockCapacity << " released=" << detached.releasedCapacity << std::endl;
    LFQ_CHECK(pending.blockCount == blocks && pending.currentCapacity == before && pending.retiringBlockCapacity > 0);
    // The existing budgeted scheduler closes blocks in its active-block phase;
    // their physical deletion belongs to the next retired-block phase.
    const LockFreeQueueMaintenanceResult shrunk = queue.maintain(4096);
    LFQ_CHECK(shrunk.result == LockFreeQueueSuccess && shrunk.releasedCapacity > 0 &&
              queue.poolStatistics().blockCount < blocks && queue.poolStatistics().currentCapacity >= 4 && queue.poolStatistics().currentCapacity < before);
    for (int32_t i = 0; i < 1000; ++i)
    {
        int32_t value = -1;
        LFQ_CHECK(queue.tryPush(i) == LockFreeQueueSuccess && queue.pop(&value) && value == i);
    }
    std::cout << "GROWTH_SHRINK before=" << before << " after=" << queue.poolStatistics().currentCapacity
              << " released=" << shrunk.releasedCapacity << " reuse=1000" << std::endl;
    LockFreeQueueTestControl::reset();
    {
        LockFreeQueue<LockFreeQueueTestValue> values(false);
        LockFreeQueuePoolConfig config;
        config.initialCapacity = 4;
        config.maximumCapacity = 8;
        config.maximumProducers = 2;
        LFQ_CHECK(values.configurePool(config) == LockFreeQueueSuccess && values.tryInit() == LockFreeQueueSuccess);
        LockFreeQueueTestValue source(42), output(0);
        for (size_t i = 0; i < 3; ++i)
        {
            LFQ_CHECK(values.tryPush(source, true, false) == LockFreeQueueSuccess);
        }
        LockFreeQueueTestControl::m_clock.store(1000);
        LockFreeQueueTestValue::m_throwCopy = true;
        const LockFreeQueueResult copied = values.tryPush(source);
        LockFreeQueueTestValue::m_throwCopy = false;
        LFQ_CHECK(copied == LockFreeQueueConstructionFailure && values.poolStatistics().currentCapacity == 8);
        for (size_t i = 0; i < 3; ++i)
        {
            LFQ_CHECK(values.pop(&output) && output.m_value == 42);
        }
        size_t callbacks = 0;
        LFQ_CHECK(values.setShrinkPolicy(
                      [&](const LockFreeQueueShrinkContext&)
                      {
                          ++callbacks;
                          const LockFreeQueueShrinkDecision decision = {4, 10};
                          return decision;
                      }) == LockFreeQueueSuccess);
        LFQ_CHECK(values.maintain(128).result == LockFreeQueueSuccess);
        LockFreeQueueTestControl::m_clock.store(1010);
        for (size_t step = 0; step < 128 && values.poolStatistics().retiringBlockCapacity == 0; ++step)
        {
            LFQ_CHECK(values.maintain(1).result == LockFreeQueueSuccess);
        }
        const size_t callbacksBeforeRemoval = callbacks;
        LFQ_CHECK(callbacks >= 2 && values.poolStatistics().retiringBlockCapacity == 4 &&
                  values.poolStatistics().currentCapacity == 8);
        LFQ_CHECK(values.setShrinkPolicy(LockFreeQueueShrinkPolicy()) == LockFreeQueueSuccess);
        for (size_t i = 0; i < 64; ++i)
        {
            LFQ_CHECK(values.tryPush(source, true, false) == LockFreeQueueSuccess);
            LFQ_CHECK(values.pop(&output) && output.m_value == 42);
        }
        const LockFreeQueuePoolStatistics returned = values.poolStatistics();
        LFQ_CHECK(callbacks == callbacksBeforeRemoval && returned.currentCapacity == 4 &&
                  returned.retiringBlockCapacity == 0 && returned.usedNodes == 1 && returned.successfulGrowCount == 1);
        std::cout << "GROWTH_PENDING_RELEASE after_policy_removed=4 initial_capacity=4" << std::endl;
    }
    LFQ_CHECK(configure(queue, 65, -1, 0, 2));
    size_t callbacks = 0;
    LFQ_CHECK(queue.setShrinkPolicy(
                  [&](const LockFreeQueueShrinkContext&)
                  {
                      ++callbacks;
                      const LockFreeQueueShrinkDecision decision = {0, 0};
                      return decision;
                  }) == LockFreeQueueSuccess);
    for (int32_t i = 0; i < 128; ++i)
    {
        if (i == 64)
        {
            LFQ_CHECK(callbacks == 1 && queue.setShrinkPolicy(LockFreeQueueShrinkPolicy()) == LockFreeQueueSuccess);
        }
        int32_t value = -1;
        LFQ_CHECK(queue.tryPush(i, true, false) == LockFreeQueueSuccess);
        LFQ_CHECK(queue.pop(&value) && value == i);
    }
    LFQ_CHECK(callbacks == 1 && queue.poolStatistics().successfulGrowCount == 0);
    std::cout << "GROWTH_POLICY enabled_callbacks=1 disabled_callbacks=0" << std::endl;
    LockFreeQueueTestControl::reset();
    return queue.empty();
}

LockFreeQueueCountingPolicy::LockFreeQueueCountingPolicy(int32_t& observed) : m_observed(observed), m_count(0)
{
}

size_t LockFreeQueueCountingPolicy::operator()(const LockFreeQueueGrowContext&)
{
    m_observed = ++m_count;
    return 0;
}

bool LockFreeQueueTests::fifo()
{
    // Keep a retired segment genuinely protected, then release the producer.
    // Empty polling must preserve safety and reclaim within64 further probes.
    for (size_t phase = 0; phase != 4; ++phase)
    {
        LockFreeQueue<int32_t> retiredProbe;
        for (size_t cycle = 0; cycle != 5; ++cycle)
        {
            void* token = retiredProbe.testSeedRetiredProbe();
            LFQ_CHECK(token != nullptr);
            bool valid = retiredProbe.testHasRetiredProbe();
            for (size_t call = 0; call != 129 + phase; ++call)
            {
                valid = !retiredProbe.pop(nullptr) && valid;
            }
            valid = valid && retiredProbe.testHasRetiredProbe();
            retiredProbe.testReleaseRetiredProbe(token);
            for (size_t call = 0; call != 64; ++call)
            {
                valid = !retiredProbe.pop(nullptr) && valid;
            }
            LFQ_CHECK(valid && !retiredProbe.testHasRetiredProbe());
        }
        LFQ_CHECK(retiredProbe.tryInit() == LockFreeQueueSuccess && retiredProbe.empty());
    }
    // TLS is shared by this T across queue instances; an old high hint is not an index license.
    {
        LockFreeQueue<int32_t> broad(false);
        LFQ_CHECK(configure(broad, 64, 64, 0, 16));
        LockFreeQueueProducer<int32_t> leases[8];
        for (size_t i = 0; i != 8; ++i)
        {
            LFQ_CHECK(broad.tryAcquireProducer(leases[i]) == LockFreeQueueSuccess);
        }
        LockFreeQueue<int32_t> narrow(false);
        LFQ_CHECK(configure(narrow, 64, 64, 0, 1));
        int32_t output = -1;
        LFQ_CHECK(narrow.push(73) && narrow.pop(&output) && output == 73 && narrow.empty());
    }
    LockFreeQueue<int32_t> queue;
    int32_t value = -1;
    LFQ_CHECK(queue.atomicsLockFree());
    LFQ_CHECK(!queue.possiblyReady() && !queue.pop(&value) && value == -1);
    LFQ_CHECK(queue.push(1) && queue.pop(&value) && !queue.possiblyReady());
    queue.destroy();
    LFQ_CHECK(!queue.possiblyReady() && queue.init());
    for (int32_t i = 0; i < 10000; ++i)
    {
        LFQ_CHECK(queue.tryPush(i, true, false) == LockFreeQueueSuccess);
    }
    LFQ_CHECK(queue.size() == 10000);
    for (int32_t i = 0; i < 10000; ++i)
    {
        LFQ_CHECK(queue.possiblyReady() && queue.possiblyReady() && queue.size() == size_t(10000 - i));
        LFQ_CHECK(queue.pop(&value) && value == i);
    }
    const size_t budgets[] = {0, 1, 15, 16, 17, 63, 64, 65, SIZE_MAX};
    for (size_t mode = 0; mode < 4; ++mode)
    {
        for (size_t i = 0; i < sizeof(budgets) / sizeof(budgets[0]); ++i)
        {
            LockFreeQueue<int32_t> batch(false);
            LFQ_CHECK(configure(batch, 81, 81));
            for (int32_t n = 0; n < 80; ++n)
            {
                LFQ_CHECK(batch.tryPush(n, true, false) == LockFreeQueueSuccess);
            }
            int32_t output[81];
            std::fill(output, output + 81, -1);
            int32_t* destination = (mode & 2) ? nullptr : output;
            size_t count = 999;
            const size_t limit = (std::min)(budgets[i], size_t((mode & 1) ? 64 : 16));
            const bool popped = (mode & 1) ? batch.popReadyPrefix(destination, budgets[i], count)
                : batch.popReadyBatch(destination, budgets[i], count);
            LFQ_CHECK(popped == (limit != 0) && count == limit && batch.size() == 80 - count);
            for (size_t n = 0; n < 81; ++n)
            {
                LFQ_CHECK(output[n] == (destination && n < count ? static_cast<int32_t>(n) : -1));
            }
            for (size_t n = count; n < 80; ++n)
            {
                LFQ_CHECK(batch.pop(&value) && value == static_cast<int32_t>(n));
            }
            LFQ_CHECK(batch.empty() && batch.push(81) && batch.pop(&value) && value == 81);
        }
    }
    for (int32_t i = 0; i < 1000; ++i)
    {
        LFQ_CHECK(queue.tryPush(i, true, false) == LockFreeQueueSuccess);
        LFQ_CHECK(queue.pop(nullptr) && !queue.pop(nullptr));
    }
    LFQ_CHECK(queue.empty() && queue.poolStatistics().usedNodes <= 32);
    LFQ_CHECK(queue.maintain(256).result == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().usedNodes == 1);
    return true;
}

bool LockFreeQueueTests::lifecycle()
{
    for (size_t i = 0; i < 100; ++i)
    {
        LockFreeQueue<int32_t> a;
        LockFreeQueue<int32_t> b;
        LFQ_CHECK(a.tryPush(1, true, false) == LockFreeQueueSuccess && a.size() == 1);
        LFQ_CHECK(b.tryPush(2, true, false) == LockFreeQueueSuccess);
        LFQ_CHECK(a.init());
        int32_t value = 0;
        LFQ_CHECK(a.empty() && b.pop(&value) && value == 2);
        a.destroy();
        a.destroy();
        LFQ_CHECK(a.tryPush(3) == LockFreeQueueNotInitialized);
        LFQ_CHECK(a.tryInit() == LockFreeQueueSuccess);
        LFQ_CHECK(a.tryPush(4, true, false) == LockFreeQueueSuccess);
        LFQ_CHECK(a.pop(&value) && value == 4);
    }
    return true;
}

bool LockFreeQueueTests::ownership()
{
    LockFreeQueue<std::shared_ptr<LockFreeQueueTestValue>> queue;
    std::shared_ptr<LockFreeQueueTestValue> value(new LockFreeQueueTestValue(42));
    std::weak_ptr<LockFreeQueueTestValue> weak(value);
    LFQ_CHECK(queue.tryPush(value, true, false) == LockFreeQueueSuccess);
    value.reset();
    LFQ_CHECK(!weak.expired());
    LFQ_CHECK(queue.pop(nullptr) && weak.expired());
    queue.destroy();
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 2;
    config.maximumCapacity = 2;
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueSuccess && queue.init());
    value.reset(new LockFreeQueueTestValue(7));
    weak = value;
    LFQ_CHECK(queue.push(value));
    std::shared_ptr<LockFreeQueueTestValue> rejected(new LockFreeQueueTestValue(8));
    std::weak_ptr<LockFreeQueueTestValue> refused(rejected);
    LFQ_CHECK(queue.tryPush(rejected) == LockFreeQueueCapacityLimit && rejected.use_count() == 1);
    rejected.reset();
    LFQ_CHECK(refused.expired() && queue.size() == 1);
    value.reset();
    LFQ_CHECK(queue.pop(&value) && value && value.get() == weak.lock().get() &&
        !weak.owner_before(value) && !value.owner_before(weak) && value->m_value == 7 && queue.empty());
    value.reset();
    LFQ_CHECK(weak.expired());
    LockFreeQueue<LockFreeQueueTestValue*> raw;
    std::unique_ptr<LockFreeQueueTestValue> owned(new LockFreeQueueTestValue(7));
    LFQ_CHECK(raw.tryPush(owned.get(), true, false) == LockFreeQueueSuccess && raw.size() == 1);
    raw.clear();
    LFQ_CHECK(raw.empty() && owned->m_value == 7);
    owned.reset();
    LFQ_CHECK(LockFreeQueueTestValue::m_live.load() == 0);
    return true;
}

bool LockFreeQueueTests::reuse()
{
    // One payload slot per block fills all 64 groups in a single prefix return.
    LockFreeQueue<int32_t> grouped(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 2;
    config.maximumCapacity = 65;
    config.maximumProducers = 1;
    LFQ_CHECK(grouped.configurePool(config) == LockFreeQueueSuccess);
    LFQ_CHECK(grouped.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(1); }) == LockFreeQueueSuccess);
    LFQ_CHECK(grouped.tryInit() == LockFreeQueueSuccess);
    const LockFreeQueuePoolStatistics initial = grouped.poolStatistics();
    LFQ_CHECK(initial.blockCount == 1 && initial.protectionBytes != 0 && initial.protectionBytes < initial.retainedBytes);
    for (int32_t pass = 0; pass < 2; ++pass)
    {
        for (int32_t i = 0; i < 64; ++i)
        {
            LFQ_CHECK(grouped.tryPush(pass * 64 + i) == LockFreeQueueSuccess);
        }
        LFQ_CHECK(grouped.tryPush(-1) == LockFreeQueueCapacityLimit);
        int32_t output[64] = {};
        size_t consumed = 0;
        LFQ_CHECK(grouped.popReadyPrefix(output, 64, consumed) && consumed == 64);
        for (int32_t i = 0; i < 64; ++i)
        {
            LFQ_CHECK(output[i] == pass * 64 + i);
        }
        const LockFreeQueuePoolStatistics stats = grouped.poolStatistics();
        LFQ_CHECK(grouped.empty() && stats.currentCapacity == 65 && stats.successfulGrowCount == 63 &&
            stats.blockCount == 64 && stats.protectionBytes == initial.protectionBytes &&
            stats.usedNodes == 1);
    }
    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 8, 8));
    const uint64_t allocations = queue.poolStatistics().allocationCalls;
    for (int32_t round = 0; round < 10000; ++round)
    {
        for (int32_t i = 0; i < 7; ++i)
        {
            LFQ_CHECK(queue.tryPush(i) == LockFreeQueueSuccess);
        }
        queue.clear();
    }
    LFQ_CHECK(queue.poolStatistics().allocationCalls == allocations);
    LFQ_CHECK(queue.poolStatistics().usedNodes == 1 && queue.poolStatistics().retiredNodes == 0);
    // Fill across multiple growth blocks twice. Reusing known-free storage must
    // not repeatedly inspect every occupied node in an earlier full block.
    for (size_t threshold = 0; threshold <= 1; ++threshold)
    {
        LockFreeQueue<int32_t> grown(false);
        LFQ_CHECK(configure(grown, 64, 4096, threshold));
        for (int32_t i = 0; i < 4095; ++i)
        {
            LFQ_CHECK(grown.tryPush(i) == LockFreeQueueSuccess);
        }
        for (int32_t i = 0; i < 4095; ++i)
        {
            int32_t value = -1;
            LFQ_CHECK(grown.pop(&value) && value == i);
        }
        for (size_t pass = 0; pass < 8; ++pass)
        {
            LFQ_CHECK(grown.maintain(32768).result == LockFreeQueueSuccess);
        }
        const LockFreeQueuePoolStatistics before = grown.poolStatistics();
        LFQ_CHECK(before.currentCapacity == 4096 && before.usedNodes == 1 && before.retiredNodes == 0);
        LockFreeQueueTestControl::m_bitmapVisits.store(0);
        for (int32_t i = 0; i < 4095; ++i)
        {
            LFQ_CHECK(grown.tryPush(10000 + i) == LockFreeQueueSuccess);
        }
        const size_t visits = LockFreeQueueTestControl::m_bitmapVisits.load();
        std::cout << "GROWN_REUSE threshold=" << threshold << " bitmap_visits=" << visits
                  << " payloads=4095 capacity=4096" << std::endl;
        // 每个 32 位字最多提供 32 项，既验证插桩实际命中，也限制反复扫描满块。
        LFQ_CHECK(visits >= (4095 + 31) / 32 && visits <= 4096 * 4);
        LFQ_CHECK(grown.tryPush(99999) == LockFreeQueueCapacityLimit);
        const LockFreeQueuePoolStatistics filled = grown.poolStatistics();
        LFQ_CHECK(filled.allocationCalls == before.allocationCalls &&
                  filled.successfulGrowCount == before.successfulGrowCount && filled.peakReservedCapacity == 4096);
        for (int32_t i = 0; i < 4095; ++i)
        {
            int32_t value = -1;
            LFQ_CHECK(grown.pop(&value) && value == 10000 + i);
        }
        LFQ_CHECK(grown.empty());
    }
    // 近满时每次只释放一个额度，连续归还同一位图字不应每项都绕整张表。
    {
        LockFreeQueue<int32_t> full(false);
        LFQ_CHECK(configure(full, 4096, 4096, 0, 1));
        for (int32_t i = 0; i < 4095; ++i)
        {
            LFQ_CHECK(full.tryPush(i) == LockFreeQueueSuccess);
        }
        LockFreeQueueTestControl::m_bitmapVisits.store(0);
        for (int32_t i = 0; i < 4095; ++i)
        {
            int32_t value = -1;
            LFQ_CHECK(full.pop(&value) && value == i);
            LFQ_CHECK(full.tryPush(i + 4095) == LockFreeQueueSuccess);
        }
        const size_t visits = LockFreeQueueTestControl::m_bitmapVisits.load();
        std::cout << "FULL_REUSE bitmap_visits=" << visits << " replacements=4095" << std::endl;
        LFQ_CHECK(visits >= 4095 && visits <= 2 * 4095);
        for (int32_t i = 0; i < 4095; ++i)
        {
            int32_t value = -1;
            LFQ_CHECK(full.pop(&value) && value == i + 4095);
        }
        LFQ_CHECK(full.empty());
    }
    // 申请量本就小于四项时，取满预算不能被当作积压不足。
    for (size_t batch = 2; batch <= 3; ++batch)
    {
        LockFreeQueueEntry<int32_t> input[24];
        LockFreeQueue<int32_t> values, entries(false);
        LFQ_CHECK(entries.configureEntryOnly(true) == LockFreeQueueSuccess && entries.init());
        for (int32_t i = 0; i < 24; ++i)
        {
            LFQ_CHECK(values.tryPush(i) == LockFreeQueueSuccess);
            LFQ_CHECK(entries.tryPushEntry(input[i]) == LockFreeQueueSuccess);
        }
        for (size_t i = 0; i < 24; i += batch)
        {
            size_t taken = 0;
            int32_t out[3] = {};
            LockFreeQueueEntry<int32_t>* addresses[3] = {};
            LFQ_CHECK(values.popReadyPrefix(out, batch, taken) && taken == batch);
            LFQ_CHECK(entries.popReadyEntryPrefix(addresses, batch, taken) && taken == batch);
            for (size_t j = 0; j < batch; ++j)
            {
                LFQ_CHECK(out[j] == static_cast<int32_t>(i + j) && addresses[j] == &input[i + j]);
            }
        }
        LFQ_CHECK(values.empty() && entries.empty());
    }
    return true;
}

LockFreeQueueTestMove::LockFreeQueueTestMove(int32_t value) : m_value(value)
{
}

LockFreeQueueTestMove::LockFreeQueueTestMove(const LockFreeQueueTestMove& other) : m_value(other.m_value)
{
}

LockFreeQueueTestMove& LockFreeQueueTestMove::operator=(const LockFreeQueueTestMove& other)
{
    (void)other;
    throw std::runtime_error("unexpected copy assignment");
}

LockFreeQueueTestMove& LockFreeQueueTestMove::operator=(LockFreeQueueTestMove&& other) LOCK_FREE_QUEUE_TEST_NOTHROW
{
    m_value = other.m_value;
    other.m_value = -777;
    return *this;
}

LockFreeQueueTestThrowMove::LockFreeQueueTestThrowMove(int32_t value) : m_value(value)
{
}

LockFreeQueueTestThrowMove::LockFreeQueueTestThrowMove(const LockFreeQueueTestThrowMove& other) : m_value(other.m_value)
{
}

LockFreeQueueTestThrowMove& LockFreeQueueTestThrowMove::operator=(const LockFreeQueueTestThrowMove& other)
{
    m_value = other.m_value;
    return *this;
}

LockFreeQueueTestThrowMove& LockFreeQueueTestThrowMove::operator=(LockFreeQueueTestThrowMove&& other)
{
    other.m_value = -888;
    throw std::runtime_error("unsafe throwing move selected");
}

/** 验证值和外部项在构造或输出失败时保留的状态及恢复路径
@param [in] config 可选的固定池参数，空指针使用默认构造
@return 异常、对象生存期、返回值和恢复顺序均符合约定
*/
static bool LockFreeQueueCheckRecovery(const LockFreeQueuePoolConfig* config)
{
    LockFreeQueueTestValue source(42), output(0);
    LockFreeQueueEntry<LockFreeQueueTestValue> entry(source);
    LockFreeQueue<LockFreeQueueTestValue> queue(config == nullptr);
    if (config)
    {
        LFQ_CHECK(queue.configurePool(*config) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess);
    }
    LockFreeQueueTestValue::m_throwCopy = true;
    const LockFreeQueueResult failed = queue.tryPush(source);
    const LockFreeQueueResult pushed = queue.tryPush(source, true, false);
    LockFreeQueueTestValue::m_throwCopy = false;
    LFQ_CHECK(failed == LockFreeQueueConstructionFailure && pushed == LockFreeQueueConstructionFailure && queue.empty() &&
              queue.poolStatistics().usedNodes == 1);
    LFQ_CHECK(queue.tryPush(source, true, false) == LockFreeQueueSuccess);
    LockFreeQueueTestValue::m_throwAssign = true;
    bool caught = false;
    try
    {
        queue.pop(&output);
    }
    catch (const std::runtime_error&)
    {
        caught = true;
    }
    LockFreeQueueTestValue::m_throwAssign = false;
    LFQ_CHECK(caught && output.m_value == -999 && queue.size() == 1);
    LFQ_CHECK(queue.pop(&output) && output.m_value == 42);
    output.m_value = -1;
    LFQ_CHECK(queue.tryPushEntry(entry) == LockFreeQueueSuccess);
    const int32_t live = LockFreeQueueTestValue::m_live.load();
    LockFreeQueueTestValue::m_throwCopy = true;
    caught = false;
    try
    {
        queue.pop(&output);
    }
    catch (const std::runtime_error&)
    {
        caught = true;
    }
    LockFreeQueueTestValue::m_throwCopy = false;
    LFQ_CHECK(caught && output.m_value == -1 && queue.size() == 1 && entry.m_value.m_value == 42 && LockFreeQueueTestValue::m_live.load() == live);
    LFQ_CHECK(queue.pop(&output) && output.m_value == 42 && queue.empty());
    LFQ_CHECK(queue.tryPushEntry(entry) == LockFreeQueueSuccess && queue.pop(nullptr) && queue.empty());
    return true;
}

bool LockFreeQueueTests::exceptions()
{
    static_assert(std::is_nothrow_move_assignable<LockFreeQueueTestMove>::value, "nothrow move detection");
    static_assert(!std::is_nothrow_move_assignable<LockFreeQueueTestThrowMove>::value, "throwing move detection");
    for (int32_t mode = 0; mode < 2; ++mode)
    {
        LockFreeQueuePoolConfig config;
        config.initialCapacity = 8;
        config.maximumCapacity = mode == 0 ? 8 : -1;
        LockFreeQueueTestMove input(41), output(0);
        LockFreeQueueEntry<LockFreeQueueTestMove> entry(input);
        LockFreeQueue<LockFreeQueueTestMove> movable(false);
        LockFreeQueue<LockFreeQueueTestThrowMove> fallback(false);
        LFQ_CHECK(movable.configurePool(config) == LockFreeQueueSuccess && movable.tryInit() == LockFreeQueueSuccess);
        LFQ_CHECK(fallback.configurePool(config) == LockFreeQueueSuccess && fallback.tryInit() == LockFreeQueueSuccess);
        LockFreeQueueTestThrowMove copyInput(42), copyOutput(0);
        LFQ_CHECK(movable.tryPush(input, true, false) == LockFreeQueueSuccess);
        LFQ_CHECK(fallback.tryPush(copyInput, true, false) == LockFreeQueueSuccess);
        LFQ_CHECK(input.m_value == 41 && copyInput.m_value == 42);
        LFQ_CHECK(movable.pop(&output) && output.m_value == 41 && movable.empty());
        output.m_value = -1;
        LFQ_CHECK(movable.tryPushEntry(entry) == LockFreeQueueSuccess && movable.pop(&output));
        LFQ_CHECK(output.m_value == 41 && entry.m_value.m_value == 41);
        LFQ_CHECK(fallback.pop(&copyOutput) && copyOutput.m_value == 42 && fallback.empty());
    }

    LFQ_CHECK(LockFreeQueueCheckRecovery(nullptr));
    for (size_t scenario = 0; scenario < 6; ++scenario)
    {
        const size_t mode = scenario % 3;
        const bool mixed = scenario >= 3;
        LockFreeQueueEntry<LockFreeQueueTestValue> borrowed(LockFreeQueueTestValue(2));
        LockFreeQueue<LockFreeQueueTestValue> queue(!mixed);
        if (mixed)
        {
            LockFreeQueuePoolConfig pool;
            pool.initialCapacity = 4;
            pool.maximumCapacity = 4;
            LFQ_CHECK(queue.configurePool(pool) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess);
        }
        LockFreeQueueTestValue output[] = {LockFreeQueueTestValue(0), LockFreeQueueTestValue(0), LockFreeQueueTestValue(0)};
        size_t consumed = 0;
        const size_t maximum = mode == 2 ? 1 : 3;
        const size_t failAt = maximum == 1 ? 0 : 1;
        bool inject = true;
        for (size_t i = 0; i < 3; ++i)
        {
            const LockFreeQueueResult sent = mixed && i == 1 ? queue.tryPushEntry(borrowed) :
                queue.tryPush(LockFreeQueueTestValue(static_cast<int32_t>(i + 1)));
            LFQ_CHECK(sent == LockFreeQueueSuccess);
            output[i].m_onAssign = [&, i]() {
                consumed = maximum == 1 ? 7 : 0;
                if (inject && i == failAt)
                {
                    throw std::runtime_error("batch output assignment");
                }
            };
        }
        bool caught = false;
        try
        {
            if (mode == 0)
            {
                queue.popReadyBatch(output, maximum, consumed);
            }
            else
            {
                queue.popReadyPrefix(output, maximum, consumed);
            }
        }
        catch (const std::runtime_error&)
        {
            caught = true;
        }
        LFQ_CHECK(caught && consumed == failAt && queue.size() == 3 - failAt);
        LFQ_CHECK(failAt == 0 || output[0].m_value == 1);
        inject = false;
        size_t seen = failAt;
        while (seen < 3)
        {
            if (mixed && maximum == 1 && seen == 1)
            {
                // 前一项已取走，借用项在队首，单项快路径抛出后必须仍可重试。
                inject = true;
                caught = false;
                const size_t used = queue.poolStatistics().usedNodes;
                try
                {
                    queue.popReadyPrefix(output, maximum, consumed);
                }
                catch (const std::runtime_error&)
                {
                    caught = true;
                }
                inject = false;
                LFQ_CHECK(caught && !consumed && queue.size() == 2 && borrowed.m_value.m_value == 2 &&
                    queue.poolStatistics().usedNodes == used);
            }
            const bool popped = mode == 0 ? queue.popReadyBatch(output, maximum, consumed)
                : queue.popReadyPrefix(output, maximum, consumed);
            LFQ_CHECK(popped && consumed > 0 && consumed <= maximum && consumed <= 3 - seen);
            for (size_t i = 0; i < consumed; ++i)
            {
                LFQ_CHECK(output[i].m_value == static_cast<int32_t>(++seen));
            }
        }
        LFQ_CHECK(queue.empty());
        if (mixed)
        {
            LFQ_CHECK(borrowed.m_value.m_value == 2);
            for (size_t pass = 0; pass < 2; ++pass)
            {
                LFQ_CHECK(queue.tryPush(LockFreeQueueTestValue(1)) == LockFreeQueueSuccess &&
                    queue.tryPushEntry(borrowed) == LockFreeQueueSuccess &&
                    queue.tryPush(LockFreeQueueTestValue(3)) == LockFreeQueueSuccess &&
                    queue.tryPush(LockFreeQueueTestValue(4)) == LockFreeQueueCapacityLimit);
                output[0].m_value = output[1].m_value = output[2].m_value = -1;
                size_t total = 0;
                while (total < 3)
                {
                    LockFreeQueueTestValue* destination = pass ? nullptr : output + total;
                    consumed = 0;
                    LFQ_CHECK(mode ? queue.popReadyPrefix(destination, 3 - total, consumed) :
                        queue.popReadyBatch(destination, 3 - total, consumed));
                    LFQ_CHECK(consumed && consumed <= 3 - total);
                    total += consumed;
                }
                LFQ_CHECK(borrowed.m_value.m_value == 2 && queue.empty());
                LFQ_CHECK(pass || (output[0].m_value == 1 && output[1].m_value == 2 && output[2].m_value == 3));
                LFQ_CHECK(queue.maintain(64).result == LockFreeQueueSuccess &&
                    queue.poolStatistics().reusableFreeCapacity == 3);
            }
        }
    }
    LFQ_CHECK(LockFreeQueueTestValue::m_live.load() == 0);
    return true;
}

bool LockFreeQueueTests::boundaries()
{
    LockFreeQueue<int32_t> deferred(false);
    LFQ_CHECK(deferred.poolStatistics().currentCapacity == 0 && deferred.poolStatistics().allocationCalls == 0);
    LFQ_CHECK(deferred.tryPush(3) == LockFreeQueueNotInitialized && !deferred.pop(nullptr));
    /** 检查延迟初始化和销毁后的值消费接口
    @return 无数据时不修改输出，批量返回数量为零
    */
    const auto noValues = [&deferred]() -> bool
    {
        int32_t output = -7;
        size_t count = SIZE_MAX;
        if (deferred.popReady(&output) || output != -7 ||
            deferred.popReadyBatch(&output, 1, count) || count != 0 || output != -7)
        {
            return false;
        }
        count = SIZE_MAX;
        return !deferred.popReadyPrefix(&output, 1, count) && count == 0 && output == -7;
    };
    LFQ_CHECK(noValues());
    // Boolean refusal has no library status; never cast the adapter's -1 marker to its enum.
    LFQ_CHECK(LockFreeQueueBenchmarkPush::submit(deferred, 3) == -1);
    bool refused = false;
    try
    {
        LockFreeQueueBenchmarkPush::checked(deferred, 3);
    }
    catch (const std::runtime_error& error)
    {
        refused = std::string(error.what()) == "Queue push returned false";
    }
    LFQ_CHECK(refused && deferred.empty() && deferred.poolStatistics().allocationCalls == 0);
    LockFreeQueuePoolConfig directConfig;
    directConfig.initialCapacity = 4;
    directConfig.maximumCapacity = 4;
    directConfig.maximumProducers = 2;
    LFQ_CHECK(deferred.configurePool(directConfig) == LockFreeQueueSuccess);
    LFQ_CHECK(deferred.tryInit() == LockFreeQueueSuccess && deferred.poolStatistics().currentCapacity == 4);
    LFQ_CHECK(deferred.tryPush(17) == LockFreeQueueSuccess);
    int32_t directValue = 0;
    LFQ_CHECK(deferred.pop(&directValue) && directValue == 17);
    LockFreeQueueBenchmarkPush::checked(deferred, 18);
    LFQ_CHECK(deferred.pop(&directValue) && directValue == 18 && deferred.empty());
    deferred.destroy();
    LFQ_CHECK(noValues());
    LFQ_CHECK(deferred.tryInit() == LockFreeQueueSuccess && deferred.tryPush(19) == LockFreeQueueSuccess);
    LFQ_CHECK(deferred.pop(&directValue) && directValue == 19);
    LockFreeQueue<int32_t> immediate(true);
    LFQ_CHECK(immediate.tryPush(23) == LockFreeQueueSuccess && immediate.pop(&directValue) && directValue == 23);
    LockFreeQueue<int32_t> queue(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = SIZE_MAX;
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueInvalidConfiguration);
    if (sizeof(size_t) == 4)
    {
        config.initialCapacity = 2;
        config.maximumCapacity = INT64_C(4294967298);
        LFQ_CHECK(queue.configurePool(config) == LockFreeQueueInvalidConfiguration);
    }
    config.initialCapacity = 64;
    config.maximumCapacity = -2;
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueInvalidConfiguration);
    config.maximumCapacity = 63;
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueInvalidConfiguration);
    config.initialCapacity = 0;
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueInvalidConfiguration);
    config.initialCapacity = 1;
    config.maximumCapacity = 1;
    config.maximumProducers = 0;
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueInvalidConfiguration);
    config.maximumProducers = (std::numeric_limits<size_t>::max)();
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueInvalidConfiguration);
    config.maximumProducers = 2;
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryPush(1) == LockFreeQueueNotInitialized);
    LFQ_CHECK(queue.tryInit() == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryPush(1) == LockFreeQueueCapacityLimit);
    LFQ_CHECK(queue.tryPush(1, true, false) == LockFreeQueueCapacityLimit && queue.empty());
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueInvalidState);
    return true;
}

bool LockFreeQueueTests::thresholds()
{
    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 3, 5));
    LFQ_CHECK(queue.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(2); }) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryPush(1, true, false) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryPush(2, true, false) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().currentCapacity == 3 && queue.poolStatistics().successfulGrowCount == 0);
    LFQ_CHECK(queue.tryPush(3) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().currentCapacity == 5 && queue.poolStatistics().successfulGrowCount == 1);
    LFQ_CHECK(queue.tryPush(4, true, false) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryPush(5) == LockFreeQueueCapacityLimit);
    int32_t value = 0;
    LFQ_CHECK(queue.pop(&value) && value == 1);
    LFQ_CHECK(queue.tryPush(5) == LockFreeQueueSuccess);
    for (int32_t expected = 2; expected <= 5; ++expected)
    {
        LFQ_CHECK(queue.pop(&value) && value == expected);
    }
    LFQ_CHECK(queue.empty() && configure(queue, 3, 5, 1));
    LFQ_CHECK(queue.tryPush(1, true, false) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().currentCapacity == 5);
    LFQ_CHECK(queue.pop(&value) && value == 1 && queue.empty());
    LFQ_CHECK(configure(queue, 3, 5, 1));
    LockFreeQueueTestControl::m_failPoint.store(11);
    LFQ_CHECK(queue.tryPush(1) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.size() == 1 && queue.poolStatistics().currentCapacity == 3);
    LFQ_CHECK(queue.poolStatistics().reservedCapacity == 0);
    LFQ_CHECK(LockFreeQueueTestControl::m_failPoint.load() == 0);
    LFQ_CHECK(queue.pop(&value) && value == 1 && queue.empty());
    LFQ_CHECK(queue.tryPush(2, true, false) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().currentCapacity == 5);
    LFQ_CHECK(queue.pop(&value) && value == 2 && queue.empty());
    return true;
}

bool LockFreeQueueTests::policies()
{
    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 2, 5));
    LFQ_CHECK(queue.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(0); }) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryPush(1, true, false) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryPush(2) == LockFreeQueueGrowthDeclined);
    LFQ_CHECK(queue.setGrowPolicy([](const LockFreeQueueGrowContext&) -> size_t { throw std::runtime_error("policy"); }) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryPush(2) == LockFreeQueuePolicyFailure);
    LFQ_CHECK(queue.setGrowPolicy(
        [](const LockFreeQueueGrowContext& context)
        {
            if (context.initialCapacity != 2 || context.currentCapacity != 2 || context.successfulGrowCount != 0)
            {
                return size_t(0);
            }
            return (std::numeric_limits<size_t>::max)();
        }) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryPush(2) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().currentCapacity == 5 && queue.poolStatistics().successfulGrowCount == 1);
    LFQ_CHECK(configure(queue, 2, -1));
    LFQ_CHECK(queue.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(5); }) == LockFreeQueueSuccess);
    LockFreeQueueGrowPolicy policy = LockFreeQueueTestPolicy();
    LockFreeQueueTestPolicy::m_throwCopy = true;
    const LockFreeQueueResult copied = queue.setGrowPolicy(policy);
    LockFreeQueueTestPolicy::m_throwCopy = false;
    LFQ_CHECK(copied == LockFreeQueueAllocationFailure);
    LFQ_CHECK(queue.tryPush(1) == LockFreeQueueSuccess && queue.tryPush(2) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().currentCapacity == 7);
    std::atomic<uint64_t> saturated((std::numeric_limits<uint64_t>::max)() - 1);
    LockFreeQueueArena<int32_t>::testIncrement(saturated);
    LockFreeQueueArena<int32_t>::testIncrement(saturated);
    LFQ_CHECK(saturated.load() == (std::numeric_limits<uint64_t>::max)());
    LFQ_CHECK(configure(queue, 2, -1));
    LFQ_CHECK(queue.setGrowPolicy(LockFreeQueueGrowPolicy()) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryPush(1, true, false) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryPush(2, true, false) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().currentCapacity == 4);
    LFQ_CHECK(configure(queue, 3, 10));
    LFQ_CHECK(queue.setGrowPolicy(
        [](const LockFreeQueueGrowContext& context)
        {
            return context.currentCapacity / 2; // Deliberate integer rounding: 3 / 2 == 1.
        }) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryPush(1, true, false) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryPush(2, true, false) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryPush(3, true, false) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().currentCapacity == 4);
    LFQ_CHECK(queue.tryPush(4, true, false) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().currentCapacity == 6 && queue.poolStatistics().successfulGrowCount == 2);
    LFQ_CHECK(queue.setShrinkPolicy([](const LockFreeQueueShrinkContext&) -> LockFreeQueueShrinkDecision
        { throw std::runtime_error("shrink policy"); }) == LockFreeQueueSuccess);
    LockFreeQueueTestPolicy copyGuard;
    LockFreeQueueShrinkPolicy replacement = [copyGuard](const LockFreeQueueShrinkContext&) {
        (void)copyGuard;
        return LockFreeQueueShrinkDecision{0, 0};
    };
    LockFreeQueueTestPolicy::m_throwCopy = true;
    const LockFreeQueueResult replaced = queue.setShrinkPolicy(replacement);
    LockFreeQueueTestPolicy::m_throwCopy = false;
    LFQ_CHECK(replaced == LockFreeQueueAllocationFailure);
    LFQ_CHECK(queue.maintain(32).result == LockFreeQueuePolicyFailure);
    LockFreeQueueTestControl::m_clock.store(0);
    LFQ_CHECK(queue.maintain(32).result == LockFreeQueueClockUnavailable);
    LFQ_CHECK(queue.maintain(0).result == LockFreeQueueSuccess);
    LockFreeQueueTestControl::m_clock.store(UINT64_MAX);
    return true;
}

bool LockFreeQueueTests::allocations()
{
    {
        LockFreeQueueArena<int32_t> pool;
        LockFreeQueuePoolConfig config;
        config.initialCapacity = 1;
        config.maximumCapacity = 1;
        config.maximumProducers = 1;
        LFQ_CHECK(pool.configure(config) == LockFreeQueueSuccess && pool.initialize() == LockFreeQueueSuccess);
        auto record = pool.enter();
        LFQ_CHECK(record != nullptr);
        std::vector<LockFreeQueueArena<int32_t>::Segment*> segments;
        for (size_t i = 0; i < 3; ++i)
        {
            auto segment = pool.acquireSegment(*record);
            LFQ_CHECK(segment != nullptr);
            segments.push_back(segment);
        }
        LockFreeQueueTestControl::m_failPoint.store(12);
        LockFreeQueueResult failed;
        LFQ_CHECK(pool.acquireSegment(*record, false, &failed) == nullptr && failed == LockFreeQueueAllocationFailure);
        LFQ_CHECK(pool.statistics().currentCapacity == 1 && pool.statistics().reservedCapacity == 0);
        auto recovered = pool.acquireSegment(*record, false, &failed);
        LFQ_CHECK(recovered != nullptr && failed == LockFreeQueueSuccess);
        pool.releaseSegment(recovered, record);
        for (size_t i = 0; i < segments.size(); ++i)
        {
            pool.releaseSegment(segments[i], record);
        }
        pool.leave(*record, true);
    }
    for (int32_t point = 10; point <= 11; ++point)
    {
        LockFreeQueueTestControl::m_failPoint.store(point);
        LockFreeQueue<int32_t> queue;
        LFQ_CHECK(queue.tryPush(1) == LockFreeQueueNotInitialized &&
            queue.poolStatistics().currentCapacity == 0 && queue.poolStatistics().reservedCapacity == 0);
        LockFreeQueueTestControl::m_failPoint.store(point);
        LFQ_CHECK(!queue.init() && queue.tryPush(1) == LockFreeQueueNotInitialized &&
            queue.poolStatistics().currentCapacity == 0 && queue.poolStatistics().reservedCapacity == 0);
        LFQ_CHECK(queue.init() && queue.empty());
        queue.destroy();
        LockFreeQueueTestControl::m_failPoint.store(point);
        LFQ_CHECK(queue.tryInit() == LockFreeQueueAllocationFailure);
        LFQ_CHECK(queue.poolStatistics().allocationCalls == static_cast<uint64_t>(point - 9));
        LFQ_CHECK(queue.tryPush(1) == LockFreeQueueNotInitialized);
        LFQ_CHECK(queue.poolStatistics().currentCapacity == 0 && queue.poolStatistics().reservedCapacity == 0);
        LFQ_CHECK(queue.poolStatistics().blockCount == 0 && queue.poolStatistics().protectionBytes == 0);
        LFQ_CHECK(queue.tryInit() == LockFreeQueueSuccess);
        LFQ_CHECK(queue.poolStatistics().allocationCalls == 2);
        LFQ_CHECK(configure(queue, 2, 8));
        LFQ_CHECK(queue.tryPush(1, true, false) == LockFreeQueueSuccess);
        if (point != 10)
        {
            LockFreeQueueTestControl::m_failPoint.store(point);
            LFQ_CHECK(queue.tryPush(2) == LockFreeQueueAllocationFailure);
            LFQ_CHECK(queue.size() == 1 && queue.poolStatistics().reservedCapacity == 0);
            LFQ_CHECK(queue.poolStatistics().successfulGrowCount == 0);
            LFQ_CHECK(queue.tryPush(2) == LockFreeQueueSuccess);
        }
    }
    // 旧代分别持有唯一的自有引用和调用方外借对象，两个分配失败点都必须释放正确的一方。
    for (int32_t point = 10; point <= 11; ++point)
    {
        typedef std::shared_ptr<int32_t> Value;
        LockFreeQueueEntry<Value> borrowed(std::make_shared<int32_t>(62));
        std::weak_ptr<int32_t> caller = borrowed.m_value;
        LockFreeQueue<Value> mixed(false);
        LockFreeQueuePoolConfig config;
        config.initialCapacity = 3;
        config.maximumCapacity = 3;
        config.maximumProducers = 1;
        LFQ_CHECK(mixed.configurePool(config) == LockFreeQueueSuccess && mixed.tryInit() == LockFreeQueueSuccess);
        Value owned = std::make_shared<int32_t>(61);
        std::weak_ptr<int32_t> held = owned;
        LFQ_CHECK(mixed.tryPush(owned) == LockFreeQueueSuccess && mixed.tryPushEntry(borrowed) == LockFreeQueueSuccess);
        owned.reset();
        LFQ_CHECK(!held.expired() && mixed.size() == 2);
        LockFreeQueueTestControl::m_failPoint.store(point);
        LFQ_CHECK(mixed.tryInit() == LockFreeQueueAllocationFailure);
        const LockFreeQueuePoolStatistics empty = mixed.poolStatistics();
        LFQ_CHECK(held.expired() && caller.lock() == borrowed.m_value && borrowed.m_value && *borrowed.m_value == 62 &&
            mixed.empty() && mixed.size() == 0 && empty.currentCapacity == 0 && empty.blockCount == 0 &&
            empty.protectionBytes == 0 && mixed.tryPushEntry(borrowed) == LockFreeQueueNotInitialized);
        LFQ_CHECK(mixed.tryInit() == LockFreeQueueSuccess && mixed.poolStatistics().currentCapacity == 3 &&
            mixed.tryPushEntry(borrowed) == LockFreeQueueSuccess && mixed.tryPush(Value()) == LockFreeQueueSuccess &&
            mixed.tryPush(Value()) == LockFreeQueueCapacityLimit);
        LFQ_CHECK(mixed.pop(&owned) && owned == caller.lock() && mixed.pop(&owned) && !owned && mixed.empty());
    }
    return true;
}

bool LockFreeQueueTests::mpsc(size_t producers, size_t count, bool bounded)
{
    LockFreeQueue<uint64_t> queue(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 64;
    config.maximumCapacity = bounded ? 256 : -1;
    config.maximumProducers = producers + 4;
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess);
    const size_t total = producers * count;
    std::vector<size_t> accepted(producers, 0);
    std::vector<size_t> next(producers, 0);
    std::atomic<bool> start(false);
    std::atomic<bool> stop(false);
    std::atomic<size_t> done(0);
    std::vector<uint64_t> retries(producers, 0);
    std::atomic<bool> threadError(false);
    LockFreeQueueTestThreads threads;
    try
    {
        for (size_t lane = 0; lane < producers; ++lane)
        {
            threads.m_threads.emplace_back(
                [&, lane]()
                {
                    try
                    {
                        while (!start.load() && !stop.load())
                        {
                            std::this_thread::yield();
                        }
                        uint64_t refused = 0;
                        size_t submitted = 0;
                        for (size_t seq = 0; seq < count && !stop.load(); ++seq)
                        {
                            const uint64_t id = lane * count + seq;
                            for (;;)
                            {
                                const LockFreeQueueResult result = queue.tryPush(id);
                                if (result == LockFreeQueueSuccess)
                                {
                                    ++submitted;
                                    break;
                                }
                                if ((result != LockFreeQueueCapacityLimit &&
                                        !LockFreeQueueBenchmarkPush::transient(result)) ||
                                    stop.load())
                                {
                                    threadError.store(true);
                                    break;
                                }
                                ++refused;
                                std::this_thread::yield();
                            }
                        }
                        accepted[lane] = submitted;
                        retries[lane] = refused;
                    }
                    catch (...)
                    {
                        threadError.store(true);
                    }
                    ++done;
                });
        }
    }
    catch (...)
    {
        stop.store(true);
        start.store(true);
        throw;
    }
    const uint64_t started = LockFreeQueueTestControl::ticks();
    const uint64_t deadline = started + 30000000000ULL;
    start.store(true);
    size_t received = 0;
    bool correct = true;
    uint64_t lastProgress = started;
    uint64_t reportAt = started + 1000000000ULL;
    while (done.load() != producers || !queue.empty())
    {
        const uint64_t now = LockFreeQueueTestControl::ticks();
        if (now >= deadline)
        {
            break;
        }
        if (now >= reportAt)
        {
            std::cout << "MPSC_PROGRESS producers=" << producers << " received=" << received
                      << " total=" << total << " elapsed_ns=" << now - started
                      << " since_pop_ns=" << now - lastProgress << std::endl;
            reportAt = now + 1000000000ULL;
        }
        uint64_t id = 0;
        if (!queue.pop(&id))
        {
            std::this_thread::yield();
            continue;
        }
        lastProgress = LockFreeQueueTestControl::ticks();
        ++received;
        if (id >= total)
        {
            correct = false;
            break;
        }
        // 连续编号逐项匹配，重复和跳号都会失败。结束后再独立核对每路提交总数。
        const size_t lane = static_cast<size_t>(id) / count;
        const size_t seq = static_cast<size_t>(id) % count;
        if (seq != next[lane]++)
        {
            correct = false;
            break;
        }
    }
    const uint64_t ended = LockFreeQueueTestControl::ticks();
    const bool inTime = ended < deadline;
    const bool drained = done.load() == producers && queue.empty();
    stop.store(true);
    threads.join();
    uint64_t rejected = 0;
    for (size_t lane = 0; lane < producers; ++lane)
    {
        rejected += retries[lane];
        if (next[lane] != count || accepted[lane] != count)
        {
            correct = false;
            std::cout << "MPSC_INCOMPLETE lane=" << lane << " accepted=" << accepted[lane] << " received=" << next[lane]
                      << " expected=" << count << " retries=" << retries[lane] << std::endl;
        }
    }
    const LockFreeQueuePoolStatistics stats = queue.poolStatistics();
    std::cout << "MPSC producers=" << producers << " per_producer=" << count << " received=" << received
              << " rejected_retries=" << rejected << " peak_capacity=" << stats.peakReservedCapacity
              << " allocations=" << stats.allocationCalls << " cas_retries=" << stats.casRetries
              << " in_time=" << inTime << " drained=" << drained << " order_valid=" << correct
              << " since_pop_ns=" << ended - lastProgress << " elapsed_ns=" << ended - started << std::endl;
    LFQ_CHECK(correct && inTime && drained && !threadError.load() && received == total && queue.empty());
    LFQ_CHECK(!bounded || stats.peakReservedCapacity <= 256);
    LFQ_CHECK(queue.maintain(4096).result == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().usedNodes == 1 && queue.poolStatistics().retiredNodes == 0);
    return true;
}

bool LockFreeQueueTests::concurrentClear()
{
    // 消费第一项时暂停 clear，第二项必须在恢复前提交，并由同一次 clear 移除。
    {
        LockFreeQueue<int32_t> queue;
        LFQ_CHECK(queue.tryPush(71) == LockFreeQueueSuccess);
        LockFreeQueueTestControl::m_pausePoint.store(4);
        LockFreeQueueTestThreads consumer;
        consumer.m_threads.emplace_back([&]()
        {
            g_lockFreeQueueTestLane = 1;
            queue.clear();
        });
        const bool reached = LockFreeQueueTestControl::waitReached();
        const LockFreeQueueResult pushed = queue.tryPush(72);
        LockFreeQueueTestControl::m_release.store(true);
        consumer.join();
        LFQ_CHECK(reached && pushed == LockFreeQueueSuccess && queue.empty() && !queue.pop(nullptr));
        int32_t value = 0;
        LFQ_CHECK(queue.tryPush(73) == LockFreeQueueSuccess && queue.pop(&value) && value == 73);
        LFQ_CHECK(!LockFreeQueueTestControl::m_timedOut.load());
        LockFreeQueueTestControl::reset();
    }
    for (size_t phase = 0; phase < 2; ++phase)
    {
        LockFreeQueue<LockFreeQueueTestValue> queue;
        std::atomic<size_t> finished(0);
        std::atomic<bool> stop(false), start(false);
        std::atomic<bool> failed(false);
        size_t submitted[4] = {};
        uint64_t completed[4] = {};
        std::atomic<bool> cleared(false);
        LockFreeQueueTestThreads threads;
        try
        {
            for (size_t lane = 0; lane < 4; ++lane)
            {
                threads.m_threads.emplace_back(
                    [&, lane]()
                    {
                        try
                        {
                            while (!start.load() && !stop.load())
                            {
                                std::this_thread::yield();
                            }
                            LockFreeQueueTestValue value(123);
                            for (size_t i = 0; i < 5000 && !stop.load(); ++i)
                            {
                                for (;;)
                                {
                                    const LockFreeQueueResult result = queue.tryPush(value);
                                    if (result == LockFreeQueueSuccess)
                                    {
                                        ++submitted[lane];
                                        while (i == 0 && !cleared.load() && !stop.load())
                                        {
                                            std::this_thread::yield();
                                        }
                                        break;
                                    }
                                    if (!LockFreeQueueBenchmarkPush::transient(result) || stop.load())
                                    {
                                        failed.store(true);
                                        break;
                                    }
                                    std::this_thread::yield();
                                }
                            }
                        }
                        catch (...)
                        {
                            failed.store(true);
                        }
                        completed[lane] = LockFreeQueueTestControl::ticks();
                        ++finished;
                    });
            }
        }
        catch (...)
        {
            stop.store(true);
            throw;
        }
        // Finite producers guarantee clear eventually sees an empty link.
        // The second phase proves an intentionally cancelled workload is incomplete.
        if (phase != 0)
        {
            stop.store(true);
        }
        const uint64_t deadline = LockFreeQueueTestControl::ticks() + 10000000000ULL;
        start.store(true);
        while (finished.load() != 4 && LockFreeQueueTestControl::ticks() < deadline)
        {
            if (!queue.empty())
            {
                queue.clear();
                cleared.store(true);
            }
            std::this_thread::yield();
        }
        bool completedInTime = finished.load() == 4;
        stop.store(true);
        threads.join();
        queue.clear();
        size_t total = 0;
        for (size_t lane = 0; lane < 4; ++lane)
        {
            completedInTime = submitted[lane] == 5000 && completed[lane] <= deadline && cleared.load() && completedInTime;
            total += submitted[lane];
        }
        LFQ_CHECK(!failed.load() && queue.empty() && (phase == 0 ? completedInTime : !completedInTime));
        LFQ_CHECK(phase == 0 ? total == 20000 : total == 0);
        LFQ_CHECK(queue.size() == 0 && !queue.pop(nullptr) && LockFreeQueueTestValue::m_live.load() == 0);
        LockFreeQueueTestValue probe(91);
        LockFreeQueueTestValue received(-1);
        LFQ_CHECK(queue.tryPush(probe) == LockFreeQueueSuccess && queue.pop(&received) && received.m_value == 91 && queue.empty());
        std::cout << "CLEAR_COMPLETION cancelled=" << (phase != 0) << " submitted=" << total
                  << " workload_complete=" << completedInTime << " valid=1" << std::endl;
    }
    LFQ_CHECK(LockFreeQueueTestValue::m_live.load() == 0);
    return true;
}

bool LockFreeQueueTests::publication(int32_t point)
{
    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 8, 8));
    LockFreeQueueTestControl::m_pausePoint.store(point);
    std::atomic<int32_t> result(-1);
    LockFreeQueueTestThreads threads;
    threads.m_threads.emplace_back(
        [&]()
        {
            g_lockFreeQueueTestLane = 1;
            const LockFreeQueueResult attempted = queue.tryPush(111);
            result.store(attempted == LockFreeQueueTemporaryUnavailable ? queue.tryPush(111, true, false) : attempted);
        });
    bool correct = LockFreeQueueTestControl::waitReached();
    const uint64_t begin = LockFreeQueueTestControl::ticks();
    correct = queue.tryPush(222) == LockFreeQueueSuccess && correct;
    int32_t value = 0;
    correct = queue.pop(&value) && value == (point == 3 ? 111 : 222) && correct;
    if (point == 3)
    {
        correct = queue.pop(&value) && value == 222 && correct;
    }
    correct = !queue.pop(nullptr) && correct;
    const uint64_t elapsed = LockFreeQueueTestControl::ticks() - begin;
    LockFreeQueueTestControl::m_release.store(true);
    threads.join();
    LFQ_CHECK(correct && result.load() == LockFreeQueueSuccess && elapsed < 1000000000ULL);
    if (point != 3)
    {
        LFQ_CHECK(queue.pop(&value) && value == 111);
    }
    LFQ_CHECK(queue.empty());
    std::cout << "PAUSE point=" << point << " independent_progress_ns=" << elapsed << std::endl;
    return true;
}

bool LockFreeQueueTests::publicationOrder()
{
    const int32_t points[] = {2, 3};
    for (size_t i = 0; i < 2; ++i)
    {
        LockFreeQueueTestControl::reset();
        LockFreeQueue<int32_t> queue(false);
        LFQ_CHECK(configure(queue, 8, 8));
        LockFreeQueueTestControl::m_pausePoint.store(points[i]);
        std::atomic<int32_t> firstResult(-1);
        LockFreeQueueTestThreads threads;
        threads.m_threads.emplace_back(
            [&]()
            {
                g_lockFreeQueueTestLane = 1;
                const LockFreeQueueResult attempted = queue.tryPush(111);
                firstResult.store(attempted == LockFreeQueueTemporaryUnavailable ? queue.tryPush(111, true, false) : attempted);
            });
        const bool reached = LockFreeQueueTestControl::waitReached();
        const LockFreeQueueResult secondResult = queue.tryPush(222);
        // No pop until BOTH producers have returned. A private preparation
        // ticket must not move an unpublished item ahead of a completed publish.
        LockFreeQueueTestControl::m_release.store(true);
        threads.join();
        int32_t first = -1;
        int32_t second = -1;
        const bool poppedFirst = queue.pop(&first);
        const bool poppedSecond = queue.pop(&second);
        const int32_t expectedFirst = points[i] == 2 ? 222 : 111;
        const int32_t expectedSecond = points[i] == 2 ? 111 : 222;
        std::cout << "PUBLICATION_ORDER point=" << points[i] << " first=" << first << " second=" << second
                  << " expected_first=" << expectedFirst << " expected_second=" << expectedSecond << std::endl;
        LFQ_CHECK(reached && !LockFreeQueueTestControl::m_timedOut.load() &&
                  firstResult.load() == LockFreeQueueSuccess && secondResult == LockFreeQueueSuccess && poppedFirst &&
                  poppedSecond && first == expectedFirst && second == expectedSecond && !queue.pop(nullptr) &&
                  queue.empty());
    }
    // Force one real lost publication CAS while retaining each publisher's own work.
    // A small pool must retain short backoff; ample normal push may park; try must not.
    for (size_t phase = 0; phase != 3; ++phase)
    {
        LockFreeQueueTestControl::reset();
        LockFreeQueue<int32_t> queue(false);
        const size_t capacity = phase == 0 ? 64 : 4194304;
        LFQ_CHECK(configure(queue, capacity, static_cast<int64_t>(capacity), 0, 2));
        LockFreeQueueTestControl::m_pausePoint.store(2);
        std::atomic<int32_t> firstResult(-1);
        LockFreeQueueTestThreads threads;
        threads.m_threads.emplace_back([&, phase]()
        {
            g_lockFreeQueueTestLane = 1;
            firstResult.store(queue.tryPush(111, phase != 2, false));
        });
        const bool reached = LockFreeQueueTestControl::waitReached();
        const LockFreeQueueResult secondResult = queue.tryPush(222);
        int32_t first = -1;
        const bool poppedFirst = queue.pop(&first);
        LockFreeQueueTestControl::m_release.store(true);
        threads.join();
        int32_t second = -1;
        const bool poppedSecond = queue.pop(&second);
        const size_t sleeps = LockFreeQueueTestControl::m_scheduleSleeps.load();
        std::cout << "CAPACITY_BACKOFF phase=" << phase << " capacity=" << capacity
                  << " sleeps=" << sleeps << " first=" << first << " second=" << second << std::endl;
        LFQ_CHECK(reached && !LockFreeQueueTestControl::m_timedOut.load() &&
                  firstResult.load() == LockFreeQueueSuccess && secondResult == LockFreeQueueSuccess &&
                  poppedFirst && poppedSecond && first == 222 && second == 111 &&
                  sleeps == (phase == 1 ? 1 : 0) && !queue.pop(nullptr) && queue.empty());
    }
    LockFreeQueueTestControl::reset();
    return true;
}

bool LockFreeQueueTests::reservations()
{
    for (size_t phase = 0; phase < 2; ++phase)
    {
        LockFreeQueue<int32_t> queue(false);
        LFQ_CHECK(configure(queue, 1, 9));
        LFQ_CHECK(queue.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(4); }) == LockFreeQueueSuccess);
        LockFreeQueueTestControl::reset();
        LockFreeQueueTestControl::m_pausePoint.store(phase == 0 ? 11 : 8);
        std::atomic<int32_t> result(-1);
        LockFreeQueueTestThreads threads;
        threads.m_threads.emplace_back(
            [&]()
            {
                g_lockFreeQueueTestLane = 1;
                result.store(queue.tryPush(111));
            });
        bool correct = LockFreeQueueTestControl::waitReached();
        const LockFreeQueuePoolStatistics stats = queue.poolStatistics();
        correct = stats.currentCapacity == 1 && stats.reservedCapacity == 4 &&
            stats.peakReservedCapacity == 5 && correct;
        const uint64_t started = LockFreeQueueTestControl::ticks();
        const LockFreeQueueResult second = queue.tryPush(222);
        const uint64_t elapsed = LockFreeQueueTestControl::ticks() - started;
        const LockFreeQueuePoolStatistics pending = queue.poolStatistics();
        correct = second == LockFreeQueueSuccess && pending.currentCapacity == 5 &&
            pending.reservedCapacity == 4 && pending.peakReservedCapacity == 9 && correct;
        if (second == LockFreeQueueSuccess)
        {
            int32_t value = 0;
            correct = queue.pop(&value) && value == 222 && correct;
        }
        LockFreeQueueTestControl::m_release.store(true);
        threads.join();
        LFQ_CHECK(correct && elapsed < 1000000000ULL && result.load() == LockFreeQueueSuccess);
        int32_t resumed = 0;
        LFQ_CHECK(queue.pop(&resumed) && resumed == 111 && !queue.pop(nullptr) && queue.empty());
        const LockFreeQueuePoolStatistics restored = queue.poolStatistics();
        LFQ_CHECK(restored.reservedCapacity == 0 && restored.currentCapacity == 5 &&
                  restored.peakReservedCapacity == 9 && restored.usedNodes == 1 && restored.reusableFreeCapacity == 4);
        // 不穿插出队，将回滚后的四个额度同时用满，防止计数归还但实际无法复用。
        for (int32_t i = 0; i < 4; ++i)
        {
            LFQ_CHECK(queue.tryPush(i, true, false) == LockFreeQueueSuccess);
        }
        LFQ_CHECK(queue.size() == 4 && queue.poolStatistics().currentCapacity == 5);
        for (int32_t i = 0; i < 4; ++i)
        {
            LFQ_CHECK(queue.pop(&resumed) && resumed == i);
        }
        LFQ_CHECK(queue.empty());
    }
    return mpsc(8, 2000, true);
}

bool LockFreeQueueTests::shrink()
{
    // 成功扩容但时钟不可用时，缩容策略不能把上一次的时刻当成本次增长时刻。
    {
        LockFreeQueueShrinkContext observed = {};
        LockFreeQueue<int32_t> growing(false);
        LFQ_CHECK(configure(growing, 2, 5));
        LFQ_CHECK(growing.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(1); }) == LockFreeQueueSuccess);
        LFQ_CHECK(growing.setShrinkPolicy(
            [&](const LockFreeQueueShrinkContext& context)
            {
                observed = context;
                LockFreeQueueShrinkDecision decision = {0, 0};
                return decision;
            }) == LockFreeQueueSuccess);
        LockFreeQueueTestControl::m_clock.store(1000);
        LFQ_CHECK(growing.tryPush(1) == LockFreeQueueSuccess && growing.tryPush(2) == LockFreeQueueSuccess);
        LockFreeQueueTestControl::m_clock.store(0);
        LFQ_CHECK(growing.tryPush(3) == LockFreeQueueSuccess);
        LockFreeQueueTestControl::m_clock.store(2000);
        LFQ_CHECK(growing.maintain(1).result == LockFreeQueueSuccess && observed.successfulGrowCount == 2 &&
            !observed.hasLastSuccessfulGrow && observed.millisecondsSinceLastSuccessfulGrow == 0);
        LFQ_CHECK(growing.tryPush(4) == LockFreeQueueSuccess);
        LockFreeQueueTestControl::m_clock.store(2010);
        LFQ_CHECK(growing.maintain(1).result == LockFreeQueueSuccess && observed.successfulGrowCount == 3 &&
            observed.hasLastSuccessfulGrow && observed.millisecondsSinceLastSuccessfulGrow == 10);
        for (int32_t i = 1; i <= 4; ++i)
        {
            int32_t value = 0;
            LFQ_CHECK(growing.pop(&value) && value == i);
        }
        LFQ_CHECK(growing.empty());
    }
    LockFreeQueueTestControl::m_clock.store(1000);
    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 2, 16));
    bool noGrowth = false;
    LFQ_CHECK(queue.setShrinkPolicy(
        [&](const LockFreeQueueShrinkContext& context)
        {
            noGrowth = !context.hasLastSuccessfulGrow && context.successfulGrowCount == 0 &&
                context.reusableFreeCapacity == 1;
            LockFreeQueueShrinkDecision decision = {1000, 0};
            return decision;
        }) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.maintain(1).result == LockFreeQueueSuccess && noGrowth);
    LFQ_CHECK(queue.setShrinkPolicy(LockFreeQueueShrinkPolicy()) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(2); }) == LockFreeQueueSuccess);
    for (int32_t i = 0; i < 7; ++i)
    {
        LFQ_CHECK(queue.tryPush(i, true, false) == LockFreeQueueSuccess);
    }
    LFQ_CHECK(queue.poolStatistics().currentCapacity == 8);
    for (int32_t i = 0; i < 7; ++i)
    {
        int32_t value = -1;
        LFQ_CHECK(queue.pop(&value) && value == i);
    }
    LFQ_CHECK(queue.empty());
    LFQ_CHECK(queue.setShrinkPolicy(
        [](const LockFreeQueueShrinkContext&)
        {
            // 策略耗时不能计入本轮首次观察到的连续空闲时长。
            if (LockFreeQueueTestControl::m_clock.load() == 1000)
            {
                LockFreeQueueTestControl::m_clock.store(1009);
            }
            LockFreeQueueShrinkDecision decision = {1000, 0};
            return decision;
        }) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.maintain(256).result == LockFreeQueueSuccess);
    LockFreeQueueTestControl::m_clock.store(1010);
    LFQ_CHECK(queue.maintain(256).result == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().currentCapacity == 8);
    uint64_t idle = 40;
    size_t allowance = 1000;
    size_t observations = 0;
    bool validContext = true;
    LFQ_CHECK(queue.setShrinkPolicy(
        [&](const LockFreeQueueShrinkContext& context)
        {
            validContext = validContext && context.initialCapacity == 2 && context.successfulGrowCount == 3 &&
                           context.hasLastSuccessfulGrow && context.currentCapacity >= 2 &&
                           context.millisecondsSinceLastSuccessfulGrow == LockFreeQueueTestControl::m_clock.load() - 1000;
            if (++observations <= 3)
            {
                validContext = validContext && context.currentCapacity == 8 && context.reusableFreeCapacity == 7;
            }
            LockFreeQueueShrinkDecision decision = {allowance, idle};
            return decision;
        }) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.maintain(256).result == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().currentCapacity == 8);
    idle = 5;
    LockFreeQueueTestControl::m_clock.store(1013);
    LFQ_CHECK(queue.maintain(256).result == LockFreeQueueSuccess);
    LFQ_CHECK(queue.poolStatistics().currentCapacity == 8 && queue.poolStatistics().retiringBlockCapacity == 0);
    LockFreeQueueTestControl::m_clock.store(1014);
    // 每个增长块含 2 个节点。预算不足整块时不能摘除，预算恰好够一块时不得多退。
    for (allowance = 0; allowance <= 3; ++allowance)
    {
        const LockFreeQueueMaintenanceResult result = queue.maintain(256);
        const LockFreeQueuePoolStatistics state = queue.poolStatistics();
        const size_t removed = allowance < 2 ? 0 : (allowance - 1) * 2;
        LFQ_CHECK(result.result == LockFreeQueueSuccess && state.currentCapacity - state.retiringBlockCapacity == 8 - removed &&
            state.blockCount * 2 == state.currentCapacity);
    }
    allowance = 1000;
    LFQ_CHECK(queue.maintain(256).result == LockFreeQueueSuccess);
    LFQ_CHECK(queue.maintain(256).result == LockFreeQueueSuccess);
    LFQ_CHECK(validContext && observations == 8 && queue.poolStatistics().currentCapacity == 2);
    LFQ_CHECK(queue.poolStatistics().successfulGrowCount == 3 && queue.poolStatistics().retiringBlockCapacity == 0 &&
        queue.poolStatistics().blockCount == 1);
    LFQ_CHECK(queue.setShrinkPolicy(LockFreeQueueShrinkPolicy()) == LockFreeQueueSuccess);
    for (int32_t i = 0; i < 7; ++i)
    {
        LFQ_CHECK(queue.tryPush(i, true, false) == LockFreeQueueSuccess);
    }
    LFQ_CHECK(queue.poolStatistics().currentCapacity == 8 && queue.poolStatistics().blockCount == 4 &&
        queue.poolStatistics().successfulGrowCount == 6 && queue.poolStatistics().peakReservedCapacity <= 16);
    // 使登记高水位达到 16。三个增长块都有载荷，此时无须逐个扫描保护槽。
    {
        LockFreeQueueProducer<int32_t> producers[16];
        for (size_t i = 0; i < 16; ++i)
        {
            LFQ_CHECK(queue.tryAcquireProducer(producers[i]) == LockFreeQueueSuccess);
        }
    }
    s_blockProtectionReads.store(0);
    LFQ_CHECK(queue.maintain(512).result == LockFreeQueueSuccess && s_blockProtectionReads.load() == 0);
    for (int32_t i = 0; i < 7; ++i)
    {
        int32_t value = -1;
        LFQ_CHECK(queue.pop(&value) && value == i);
    }
    LFQ_CHECK(queue.empty());
    // 先给三个空闲块建立时刻。只复用最新块，在其下一次建立空闲记录时令时钟失效。
    LockFreeQueueTestControl::m_clock.store(2000);
    LFQ_CHECK(queue.setShrinkPolicy(
        [](const LockFreeQueueShrinkContext&)
        {
            if (LockFreeQueueTestControl::m_clock.load() == 2010)
            {
                LockFreeQueueTestControl::m_clock.store(0);
            }
            LockFreeQueueShrinkDecision decision = {6, 10};
            return decision;
        }) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.maintain(512).result == LockFreeQueueSuccess && s_blockProtectionReads.load() == 48);
    int32_t payload = 0;
    LFQ_CHECK(queue.tryPush(19) == LockFreeQueueSuccess && queue.pop(&payload) && payload == 19);
    LockFreeQueueTestControl::m_clock.store(2010);
    const LockFreeQueueMaintenanceResult mixed = queue.maintain(512);
    LFQ_CHECK(mixed.result == LockFreeQueueClockUnavailable && mixed.releasedCapacity == 4 &&
        queue.poolStatistics().currentCapacity == 4 && queue.poolStatistics().retiringBlockCapacity == 0);
    LockFreeQueueTestControl::m_clock.store(2020);
    LFQ_CHECK(queue.maintain(512).result == LockFreeQueueSuccess && queue.poolStatistics().currentCapacity == 4);
    LockFreeQueueTestControl::m_clock.store(2030);
    const LockFreeQueueMaintenanceResult recovered = queue.maintain(512);
    LFQ_CHECK(recovered.result == LockFreeQueueSuccess && recovered.releasedCapacity == 2 &&
        queue.poolStatistics().currentCapacity == 2 && queue.empty());
    return true;
}

bool LockFreeQueueTests::poolInterleavings()
{
    // The preceding transfer test also uses the shared pause flags.
    // Reset them before arranging this independent protected-block pause.
    LockFreeQueueTestControl::reset();
    // Pause a producer while it protects a pool block, with no acquired slot yet.
    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 2, 16));
    LFQ_CHECK(queue.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(2); }) == LockFreeQueueSuccess);
    for (int32_t i = 0; i < 7; ++i)
    {
        LFQ_CHECK(queue.tryPush(i, true, false) == LockFreeQueueSuccess);
    }
    LFQ_CHECK(queue.size() == 7 && queue.poolStatistics().currentCapacity == 8);
    queue.clear();
    LockFreeQueueTestControl::m_clock.store(1000);
    LFQ_CHECK(queue.setShrinkPolicy(
        [](const LockFreeQueueShrinkContext&)
        {
            LockFreeQueueShrinkDecision decision = {1000, 1};
            return decision;
        }) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.maintain(256).result == LockFreeQueueSuccess && queue.empty());
    LockFreeQueueTestControl::m_pausePoint.store(6);
    std::atomic<int32_t> pushed(-1);
    std::atomic<bool> done(false), failed(false), stop(false);
    LockFreeQueueTestThreads threads;
    threads.m_threads.emplace_back(
        [&]()
        {
            g_lockFreeQueueTestLane = 1;
            pushed.store(queue.tryPush(99));
        });
    bool correct = LockFreeQueueTestControl::waitReached();
    LockFreeQueueTestControl::m_clock.store(1005);
    size_t released = 0;
    for (size_t pass = 0; pass < 3; ++pass)
    {
        const LockFreeQueueMaintenanceResult result = queue.maintain(256);
        correct = result.result == LockFreeQueueSuccess && correct;
        released += result.releasedCapacity;
    }
    // 必须实际释放两个未保护的块，并保留初始块和受保护的头块。
    correct = released == 4 && queue.poolStatistics().currentCapacity == 4 && correct;
    LockFreeQueueTestControl::m_release.store(true);
    threads.join();
    std::cout << "POOL_PROTECTION reached=" << LockFreeQueueTestControl::m_reached.load() << " capacity=" << queue.poolStatistics().currentCapacity << " pending=" << queue.poolStatistics().retiringBlockCapacity << " pushed=" << pushed.load() << " clock=" << LockFreeQueueTestControl::m_clock.load() << " correct=" << correct << std::endl;
    LFQ_CHECK(correct && pushed.load() == LockFreeQueueSuccess);
    int32_t value = 0;
    LFQ_CHECK(queue.pop(&value) && value == 99);
    LockFreeQueueTestControl::m_clock.store(UINT64_MAX);
    // Sustain consumer-side shrinking concurrently with allocation and safe slot reuse.
    threads.m_threads.emplace_back(
        [&]()
        {
            for (int32_t i = 0; i < 5000 && !stop.load(); ++i)
            {
                for (;;)
                {
                    const LockFreeQueueResult result = queue.tryPush(i);
                    if (result == LockFreeQueueSuccess)
                    {
                        break;
                    }
                    if (stop.load() ||
                        (!LockFreeQueueBenchmarkPush::transient(result) && result != LockFreeQueueCapacityLimit))
                    {
                        failed.store(true);
                        break;
                    }
                    std::this_thread::yield();
                }
            }
            done.store(true);
        });
    int32_t expected = 0;
    const uint64_t deadline = LockFreeQueueTestControl::ticks() + 10000000000ULL;
    while ((!done.load() || !queue.empty()) && LockFreeQueueTestControl::ticks() < deadline)
    {
        if (queue.pop(&value))
        {
            correct = value == expected++ && correct;
        }
        correct = queue.maintain(8).result == LockFreeQueueSuccess && correct;
    }
    correct = correct && done.load() && LockFreeQueueTestControl::ticks() < deadline;
    stop.store(true);
    threads.join();
    LFQ_CHECK(queue.empty() && !queue.pop(nullptr) && correct && !failed.load() && expected == 5000 && queue.poolStatistics().peakReservedCapacity <= 16);
    return true;
}

bool LockFreeQueueTests::alignment()
{
    LockFreeQueueTestAligned::m_valid = true;
    LockFreeQueueTestAligned value(-1);
    LockFreeQueueEntry<LockFreeQueueTestAligned> entry(value);
    LockFreeQueue<LockFreeQueueTestAligned> queue;
    for (int32_t i = 0; i < 2000; ++i)
    {
        value.m_value = i;
        LFQ_CHECK(queue.tryPush(value, true, false) == LockFreeQueueSuccess);
    }
    for (int32_t i = 0; i < 2000; ++i)
    {
        LFQ_CHECK(queue.pop(std::addressof(value)) && value.m_value == i);
    }
    LFQ_CHECK(LockFreeQueueTestAligned::m_valid && queue.empty());
    LockFreeQueueTestAligned out[2] = {LockFreeQueueTestAligned(-1), LockFreeQueueTestAligned(-2)};
    for (size_t mode = 0; mode < 2; ++mode)
    {
        LFQ_CHECK(queue.push(LockFreeQueueTestAligned(17)) && queue.push(LockFreeQueueTestAligned(18)));
        size_t consumed = 0;
        LFQ_CHECK(mode ? queue.popReadyPrefix(out, 2, consumed) : queue.popReadyBatch(out, 2, consumed));
        LFQ_CHECK(consumed == 2 && out[0].m_value == 17 && out[1].m_value == 18 && queue.empty());
        out[0].m_value = out[1].m_value = -1;
    }
    const volatile uintptr_t entryAddress = reinterpret_cast<uintptr_t>(&entry);
    LFQ_CHECK(entryAddress % 64 == 0);
    for (size_t mode = 0; mode < 2; ++mode)
    {
        queue.destroy();
        LFQ_CHECK(queue.configureEntryOnly(mode != 0) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess);
        for (int32_t i = 0; i < 128; ++i)
        {
            entry.m_value.m_value = i;
            LFQ_CHECK(queue.tryPushEntry(entry) == LockFreeQueueSuccess);
            LFQ_CHECK(queue.pop(std::addressof(value)) && value.m_value == i && queue.empty());
        }
    }
    LFQ_CHECK(LockFreeQueueTestAligned::m_valid);
    return true;
}

bool LockFreeQueueTests::pausedConsumer()
{
    const int32_t points[] = {4, 23, 7};
    for (size_t i = 0; i < 3; ++i)
    {
        LockFreeQueueTestControl::reset();
        LockFreeQueue<int32_t> queue(false);
        LFQ_CHECK(configure(queue, 2, 16));

        LFQ_CHECK(queue.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(2); }) == LockFreeQueueSuccess);
        for (int32_t value = 0; value < 7; ++value)
        {
            LFQ_CHECK(queue.tryPush(value, true, false) == LockFreeQueueSuccess);
        }
        if (points[i] == 7)
        {
            queue.clear();
            LockFreeQueueTestControl::m_clock.store(1000);
            LFQ_CHECK(queue.setShrinkPolicy(
                [](const LockFreeQueueShrinkContext&)
                {
                    LockFreeQueueShrinkDecision decision = {16, 10};
                    return decision;
                }) == LockFreeQueueSuccess);
            LFQ_CHECK(queue.maintain(128).result == LockFreeQueueSuccess);
            LockFreeQueueTestControl::m_clock.store(1009);
            LFQ_CHECK(queue.maintain(128).result == LockFreeQueueSuccess);
            LFQ_CHECK(queue.poolStatistics().currentCapacity == 8);
            LockFreeQueueTestControl::m_clock.store(1010);
        }
        LockFreeQueueTestControl::m_pausePoint.store(points[i]);
        bool consumerOK = false;
        LockFreeQueueTestThreads threads;
        threads.m_threads.emplace_back(
            [&]()
            {
                g_lockFreeQueueTestLane = 1;
                if (points[i] == 7)
                {
                    consumerOK = queue.maintain(128).result == LockFreeQueueSuccess;
                }
                else
                {
                    int32_t value = -1;
                    consumerOK = queue.pop(&value) && value == 0;
                }
            });
        const bool reached = LockFreeQueueTestControl::waitReached();
        const uint64_t start = LockFreeQueueTestControl::ticks();
        // 暂停窗口内须从其他安全槽实际发布，瞬态争用只能在时限内重试。
        const auto publish = [&](int32_t value) -> LockFreeQueueResult
        {
            LockFreeQueueResult status;
            do
            {
                status = queue.tryPush(value);
            } while (LockFreeQueueBenchmarkPush::transient(status) &&
                LockFreeQueueTestControl::ticks() - start < 1000000000ULL);
            return status;
        };
        const LockFreeQueueResult result = publish(100);
        const LockFreeQueueResult closedResult = points[i] == 7 ? publish(101) : LockFreeQueueSuccess;
        const uint64_t elapsed = LockFreeQueueTestControl::ticks() - start;
        LockFreeQueueTestControl::m_release.store(true);
        threads.join();
        std::cout << "PAUSED_CONSUMER point=" << points[i] << " producer_result=" << result
                  << " producer_ns=" << elapsed << std::endl;
        LFQ_CHECK(reached && consumerOK && elapsed < 1000000000ULL);
        LFQ_CHECK(result == LockFreeQueueSuccess && closedResult == LockFreeQueueSuccess);
        if (points[i] != 7)
        {
            int32_t value = -1;
            for (int32_t expected = 1; expected < 7; ++expected)
            {
                LFQ_CHECK(queue.pop(&value) && value == expected);
            }
        }
        int32_t received = -1;
        LFQ_CHECK(queue.pop(&received) && received == 100);
        if (points[i] == 7)
        {
            LFQ_CHECK(queue.pop(&received) && received == 101);
        }
        LFQ_CHECK(!queue.pop(nullptr) && queue.empty());
    }
    return true;
}

bool LockFreeQueueTests::steady(uint32_t seconds, bool producerSession, bool dynamicPool, bool prefixPool,
    bool prefixPop, bool* cancelled)
{
    if (cancelled)
    {
        *cancelled = false;
    }
#ifdef _WIN32
    const wchar_t* cancelPath = cancelled ? _wgetenv(L"LFQ_STRESS_CANCEL_PATH") : nullptr;
    // 记录冷启动读数供诊断，严格比较前后两次独立取得的稳定值。
    const uint32_t coldHandles = LockFreeQueueTestControl::handles();
    const uint32_t beforeHandles = LockFreeQueueTestControl::settledHandles();
    LFQ_CHECK(beforeHandles != UINT32_MAX && coldHandles != UINT32_MAX);
    std::cout << "RESOURCE_CONTROL cold_handles=" << coldHandles << " warm_settled_handles=" << beforeHandles
              << std::endl;
#else
    std::cout << "RESOURCE_CONTROL NOT_RUN=windows_handles" << std::endl;
#endif
    LockFreeQueue<uint64_t> queue(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = prefixPool ? 8192 : 256;
    config.maximumCapacity = prefixPool ? -1 : 256;
    config.growThreshold = dynamicPool ? 1 : 0;
    config.maximumProducers = 16;
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess);
    if (prefixPool)
    {
        // Keep repeated initial-cell reuse under contention, with no transition.
        // Unlimited capacity remains configured; an explicit policy declines
        // growth when all existing nodes are temporarily occupied.
        LFQ_CHECK(
            queue.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(0); }) == LockFreeQueueSuccess);
    }
    const LockFreeQueuePoolStatistics initialized = queue.poolStatistics();
    LFQ_CHECK(initialized.allocationCalls == 2);
    const size_t auxiliaryLimit = config.maximumProducers * 4 + 4;
    std::atomic<bool> start(false), stop(false), failed(false);
    std::atomic<size_t> done(0);
    std::atomic<size_t> readyProducers(0);
    uint64_t accepted[8] = {}, refused[8] = {}, consumed[8] = {};
    // 首次成功单独采时。排空期间补交的值参与守恒检查，不能证明窗口内有进展。
    uint64_t firstPush[8] = {}, firstPop = 0;
    // 工作线程退出后再区分没有尝试、额度不足和竞争失败，不在争用期间写共享计数器。
    uint64_t full[8] = {}, busy[8] = {}, declined[8] = {};
    LockFreeQueueThreadGroup group(stop, &start);
    for (size_t lane = 0; lane < 8; ++lane)
    {
        group.m_threads.emplace_back(
            [&, lane]()
            {
                LockFreeQueueProducer<uint64_t> producer;
                if (producerSession && queue.tryAcquireProducer(producer, true, false) != LockFreeQueueSuccess)
                {
                    failed.store(true);
                    stop.store(true);
                }
                readyProducers.fetch_add(1);
                while (!start.load())
                {
                    std::this_thread::yield();
                }
                uint64_t sequence = 0, rejected = 0, atCapacity = 0, contention = 0, growthDeclined = 0;
                while (!stop.load())
                {
                    const uint64_t value = (uint64_t(lane) << 56) | sequence;
                    const LockFreeQueueResult result = producerSession ? producer.tryPush(value) : queue.tryPush(value);
                    if (result == LockFreeQueueSuccess)
                    {
                        if (sequence == 0)
                        {
                            firstPush[lane] = LockFreeQueueTestControl::ticks();
                        }
                        ++sequence;
                    }
                    else if (result == LockFreeQueueCapacityLimit || LockFreeQueueBenchmarkPush::transient(result) ||
                             (prefixPool && result == LockFreeQueueGrowthDeclined))
                    {
                        ++rejected;
                        atCapacity += result == LockFreeQueueCapacityLimit;
                        contention += result == LockFreeQueueBusy;
                        growthDeclined += result == LockFreeQueueGrowthDeclined;
                        std::this_thread::yield();
                    }
                    else
                    {
                        failed.store(true);
                        stop.store(true);
                    }
                }
                accepted[lane] = sequence;
                refused[lane] = rejected;
                full[lane] = atCapacity;
                busy[lane] = contention;
                declined[lane] = growthDeclined;
                producer.release();
                done.fetch_add(1);
            });
    }
    // Start the observation window only after every worker has entered this run.
    const uint64_t readyDeadline = LockFreeQueueTestControl::ticks() + UINT64_C(10000000000);
    while (readyProducers.load() != 8 && LockFreeQueueTestControl::ticks() < readyDeadline)
    {
        std::this_thread::yield();
    }
    LFQ_CHECK(readyProducers.load() == 8 && !failed.load() && LockFreeQueueTestControl::ticks() < readyDeadline);
    const uint64_t began = LockFreeQueueTestControl::ticks();
    uint64_t deadline = began + uint64_t(seconds) * 1000000000ULL;
    uint64_t activeNs = 0;
    uint64_t nextObservation = began;
#ifdef _WIN32
    uint64_t nextCancelCheck = began;
#endif
    size_t observations = 0;
    uint64_t previousAllocations = initialized.allocationCalls;
    uint64_t prefixCalls = 0;
    uint64_t values[66] = {};
    values[0] = UINT64_MAX;
    values[65] = UINT64_MAX;
    uint64_t received = 0;
    bool valid = true;
    start.store(true);
    while (done.load() != 8 || !queue.empty())
    {
        const uint64_t current = LockFreeQueueTestControl::ticks();
        if (current >= deadline + 10000000000ULL)
        {
            break;
        }
#ifdef _WIN32
        // 取消与十秒资源采样分开。截止时再检查一次，随后只做正常排空和回收。
        if (cancelPath && (current >= nextCancelCheck || current >= deadline))
        {
            nextCancelCheck = current + 50000000ULL;
            if (GetFileAttributesW(cancelPath) != INVALID_FILE_ATTRIBUTES)
            {
                *cancelled = true;
                deadline = (std::min)(current, deadline);
            }
            if (current >= deadline)
            {
                cancelPath = nullptr;
            }
        }
#endif
        if (current >= deadline && activeNs == 0)
        {
            activeNs = current - began;
            stop.store(true);
        }
        size_t count = 0;
        if (prefixPop)
        {
            const bool popped = queue.popReadyPrefix(values + 1, 64, count);
            if (count > 64 || popped != (count != 0) || values[0] != UINT64_MAX || values[65] != UINT64_MAX)
            {
                valid = false;
                break;
            }
            if ((++prefixCalls & 1023) == 0 && queue.maintain(64).result != LockFreeQueueSuccess)
            {
                valid = false;
                break;
            }
        }
        else
        {
            count = queue.pop(values + 1) ? 1 : 0;
        }
        if (received == 0 && count != 0)
        {
            firstPop = LockFreeQueueTestControl::ticks();
        }
        for (size_t index = 1; index <= count; ++index)
        {
            const uint64_t value = values[index];
            const size_t lane = static_cast<size_t>(value >> 56);
            valid = lane < 8 && (value & 0x00ffffffffffffffULL) == consumed[lane]++ && valid;
            ++received;
        }
        if (count == 0)
        {
            std::this_thread::yield();
        }
        if (current >= nextObservation)
        {
            // 当前轮可能在出队或让步中被切走，以实际采样起点安排下一轮。
            const uint64_t sampleStart = LockFreeQueueTestControl::ticks();
            const LockFreeQueuePoolStatistics snapshot = queue.poolStatistics();
            if (sampleStart - nextObservation >= UINT64_C(10000000000))
            {
                std::cerr << "CHECK_FAIL missed_pressure_sample index=" << observations << std::endl;
                valid = false;
            }
#ifdef _WIN32
            const uint64_t privateBytes = LockFreeQueueTestControl::privateBytes();
            const uint32_t handles = LockFreeQueueTestControl::handles();
            valid = valid && privateBytes != 0 && handles != 0 && handles != UINT32_MAX;
#endif
            std::cout << "STEADY_SAMPLE index=" << observations++ << " elapsed_ns=" << (sampleStart - began) << " received=" << received
                      << " capacity=" << snapshot.currentCapacity << " retained_bytes=" << snapshot.retainedBytes
                      << " allocations=" << snapshot.allocationCalls
#ifdef _WIN32
                      << " private_bytes=" << privateBytes << " handles=" << handles
#else
                      << " resource_probe=unavailable"
#endif
                      << std::endl;
            // Payload capacity stays fixed. Publication metadata may be claimed
            // lazily when paused producers pin older segments. Account for every
            // allocation and byte against the independent, finite registry.
            valid = snapshot.peakReservedCapacity == config.initialCapacity && snapshot.successfulGrowCount == 0 &&
                    snapshot.currentCapacity == config.initialCapacity && snapshot.reservedCapacity == 0 &&
                    snapshot.allocationCalls >= previousAllocations &&
                    snapshot.allocationCalls - initialized.allocationCalls <= auxiliaryLimit &&
                    snapshot.retainedBytes >= initialized.retainedBytes &&
                    snapshot.retainedBytes <= initialized.retainedBytes +
                        auxiliaryLimit * sizeof(LockFreeQueueArena<uint64_t>::Segment) && valid;
            previousAllocations = snapshot.allocationCalls;
            nextObservation = sampleStart + 10000000000ULL;
        }
    }
    valid = activeNs >= deadline - began && done.load() == 8 && queue.empty() &&
        LockFreeQueueTestControl::ticks() <= deadline + 10000000000ULL && valid;
    stop.store(true);
    group.join();
    uint64_t retries = 0;
    uint64_t lastFirst = firstPop;
    const bool interrupted = cancelled && *cancelled;
    valid = (interrupted || (firstPop >= began && firstPop < deadline)) && valid;
    for (size_t lane = 0; lane < 8; ++lane)
    {
        retries += refused[lane];
        lastFirst = (std::max)(lastFirst, firstPush[lane]);
        if (consumed[lane] != accepted[lane] || (!interrupted &&
            (consumed[lane] == 0 || firstPush[lane] < began || firstPush[lane] >= deadline)))
        {
            std::cerr << "STEADY_LANE lane=" << lane << " accepted=" << accepted[lane]
                      << " first_push_ns=" << (firstPush[lane] >= began ? firstPush[lane] - began : UINT64_MAX)
                      << " consumed=" << consumed[lane] << " rejected=" << refused[lane]
                      << " capacity_failures=" << full[lane] << " busy=" << busy[lane]
                      << " growth_declined=" << declined[lane]
                      << " resource_unavailable=" << refused[lane] - full[lane] - busy[lane] - declined[lane] << std::endl;
            valid = false;
        }
    }
    valid = queue.maintain(2048).result == LockFreeQueueSuccess && valid;
    const LockFreeQueuePoolStatistics snapshot = queue.poolStatistics();
    // Concurrent statistics are weak snapshots. Check the exact allocation/byte
    // relationship only after joining every producer, with no outstanding claim.
    valid = snapshot.allocationCalls >= previousAllocations &&
            snapshot.allocationCalls - initialized.allocationCalls <= auxiliaryLimit &&
            snapshot.retainedBytes == initialized.retainedBytes +
                (snapshot.allocationCalls - initialized.allocationCalls) *
                    sizeof(LockFreeQueueArena<uint64_t>::Segment) && valid;
    queue.destroy();
#ifdef _WIN32
    const uint32_t immediateHandles = LockFreeQueueTestControl::handles();
    const uint32_t afterHandles = LockFreeQueueTestControl::settledHandles();
    const uint64_t finalBytes = LockFreeQueueTestControl::privateBytes();
    valid = valid && finalBytes != 0 && immediateHandles != 0 && immediateHandles != UINT32_MAX &&
        beforeHandles != 0 && afterHandles == beforeHandles;
#endif
    std::cout << "STEADY producer_context=" << producerSession << " seconds=" << seconds << " received=" << received
              << " active_ns=" << activeNs << " observations=" << observations
              << " last_first_ns=" << (lastFirst >= began ? lastFirst - began : UINT64_MAX)
              << " retry_refusals=" << retries << " cas_retries=" << snapshot.casRetries
#ifdef _WIN32
              << " before_handles=" << beforeHandles << " immediate_handles=" << immediateHandles
              << " after_handles=" << afterHandles
#endif
              << " data_and_resource_valid=" << valid << " producer_failed=" << failed.load()
              << " used_nodes=" << snapshot.usedNodes << " free_nodes=" << snapshot.reusableFreeCapacity
              << " retired_nodes=" << snapshot.retiredNodes << " active_producers=" << snapshot.activeProducers
              << " allocations=" << snapshot.allocationCalls << " retained_bytes=" << snapshot.retainedBytes
#ifdef _WIN32
              << " final_private_bytes=" << finalBytes
#else
              << " resource_probe=unavailable"
#endif
              << " positive_threshold=" << dynamicPool
              << " prefix_pool=" << prefixPool << " prefix_calls=" << prefixCalls << std::endl;
    LFQ_CHECK(valid && !failed.load() && snapshot.usedNodes == 1 && snapshot.retiredNodes == 0 &&
              snapshot.activeProducers == 0 && snapshot.reusableFreeCapacity == config.initialCapacity - 1 &&
              snapshot.reservedCapacity == 0);
    return true;
}

bool LockFreeQueueTests::cacheReuse()
{
    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 9, 9, 0, 16));
    for (int32_t round = 0; round < 2000; ++round)
    {
        for (int32_t i = 0; i < 8; ++i)
        {
            LFQ_CHECK(queue.tryPush(round * 8 + i) == LockFreeQueueSuccess);
        }
        LFQ_CHECK(queue.tryPush(-1) == LockFreeQueueCapacityLimit);
        for (int32_t i = 0; i < 8; ++i)
        {
            int32_t value = -1;
            LFQ_CHECK(queue.pop(&value) && value == round * 8 + i);
        }
        const LockFreeQueuePoolStatistics stats = queue.poolStatistics();
        LFQ_CHECK(stats.usedNodes == 1 && stats.reusableFreeCapacity == 8 && stats.currentCapacity == 9 &&
                  stats.peakReservedCapacity == 9 && stats.allocationCalls == 2);
    }
    return mpsc(16, 5000, true);
}

bool LockFreeQueueTests::cacheInterleavings()
{
    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 2, 16));

    LFQ_CHECK(queue.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(2); }) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryPush(0, true, false) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.pop(nullptr));
    LFQ_CHECK(queue.setShrinkPolicy(
                  [](const LockFreeQueueShrinkContext&)
                  {
                      LockFreeQueueShrinkDecision decision = {16, 1};
                      return decision;
                  }) == LockFreeQueueSuccess);
    LockFreeQueueTestControl::m_pausePoint.store(13);
    std::atomic<int32_t> pushed(-1);
    LockFreeQueueTestThreads threads;
    threads.m_threads.emplace_back(
        [&]()
        {
            g_lockFreeQueueTestLane = 1;
            pushed.store(queue.tryPush(99));
        });
    bool valid = LockFreeQueueTestControl::waitReached();
    for (int32_t i = 0; i < 200; ++i)
    {
        const LockFreeQueueResult result = queue.tryPush(i);
        int32_t value = -1;
        valid = result == LockFreeQueueSuccess && queue.pop(&value) && value == i && valid;
        valid = queue.maintain(8).result == LockFreeQueueSuccess && valid;
    }
    valid = queue.poolStatistics().usedNodes >= 2 && queue.poolStatistics().peakReservedCapacity <= 16 && valid;
    LockFreeQueueTestControl::m_release.store(true);
    threads.join();
    int32_t value = -1;
    LFQ_CHECK(valid && pushed.load() == LockFreeQueueSuccess && queue.pop(&value) && value == 99 && queue.empty());

    LockFreeQueueTestControl::reset();
    LockFreeQueue<int32_t> duringGrowth(false);
    LFQ_CHECK(configure(duringGrowth, 2, 3));
    LFQ_CHECK(duringGrowth.setGrowPolicy(
                  [](const LockFreeQueueGrowContext&)
                  {
                      LockFreeQueueTestHook(14, nullptr);
                      return size_t(0);
                  }) == LockFreeQueueSuccess);
    LFQ_CHECK(duringGrowth.tryPush(7, true, false) == LockFreeQueueSuccess);
    LockFreeQueueTestControl::m_pausePoint.store(14);
    std::atomic<int32_t> growthResult(-1);
    LockFreeQueueTestThreads growthThreads;
    growthThreads.m_threads.emplace_back(
        [&]()
        {
            g_lockFreeQueueTestLane = 1;
            growthResult.store(duringGrowth.tryPush(8));
        });
    valid = LockFreeQueueTestControl::waitReached();
    valid = duringGrowth.pop(&value) && value == 7 && valid;
    LockFreeQueueTestControl::m_release.store(true);
    growthThreads.join();
    LFQ_CHECK(valid && growthResult.load() == LockFreeQueueSuccess && duringGrowth.pop(&value) && value == 8 &&
              duringGrowth.empty());
    LFQ_CHECK(duringGrowth.poolStatistics().allocationCalls == 2 && duringGrowth.poolStatistics().currentCapacity == 2);
    LockFreeQueueTestControl::reset();
    LockFreeQueue<int32_t> smallBudget(false);
    LFQ_CHECK(configure(smallBudget, 2, 16));
    LFQ_CHECK(smallBudget.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(2); }) == LockFreeQueueSuccess);
    for (int32_t i = 0; i < 7; ++i)
    {
        LFQ_CHECK(smallBudget.tryPush(i, true, false) == LockFreeQueueSuccess);
    }
    LFQ_CHECK(smallBudget.size() == 7 && smallBudget.poolStatistics().currentCapacity == 8);
    smallBudget.clear();
    LFQ_CHECK(smallBudget.empty());
    LFQ_CHECK(smallBudget.setShrinkPolicy(
                  [](const LockFreeQueueShrinkContext&)
                  {
                      LockFreeQueueShrinkDecision decision = {16, 10};
                      return decision;
                  }) == LockFreeQueueSuccess);
    LockFreeQueueTestControl::m_clock.store(1000);
    for (size_t i = 0; i < 1024; ++i)
    {
        LFQ_CHECK(smallBudget.maintain(1).result == LockFreeQueueSuccess);
    }
    LFQ_CHECK(smallBudget.poolStatistics().currentCapacity == 8);
    LockFreeQueueTestControl::m_clock.store(1010);
    for (size_t i = 0; i < 1024; ++i)
    {
        LFQ_CHECK(smallBudget.maintain(1).result == LockFreeQueueSuccess);
    }
    LFQ_CHECK(smallBudget.poolStatistics().currentCapacity == 2);
    for (int32_t i = 0; i < 7; ++i)
    {
        LFQ_CHECK(smallBudget.tryPush(i, true, false) == LockFreeQueueSuccess);
    }
    LFQ_CHECK(smallBudget.size() == 7 && smallBudget.poolStatistics().currentCapacity == 8);
    for (int32_t i = 0; i < 7; ++i)
    {
        LFQ_CHECK(smallBudget.pop(&value) && value == i);
    }
    return smallBudget.empty();
}

bool LockFreeQueueTests::counters()
{
    // Independent physical oracle across size_t wrap and cross-record returns.
    // No payload publication is involved: exactly 65 bitmap nodes are available.
    for (int32_t fixed = 0; fixed < 2; ++fixed)
    {
        LockFreeQueueArena<int32_t> pool;
        LockFreeQueuePoolConfig physical;
        physical.initialCapacity = 66;
        physical.maximumCapacity = fixed ? 66 : -1;
        physical.maximumProducers = 2;
        LFQ_CHECK(pool.configure(physical) == LockFreeQueueSuccess && pool.initialize() == LockFreeQueueSuccess);
        LockFreeQueueArena<int32_t>::Record* first = pool.enter();
        LockFreeQueueArena<int32_t>::Record* second = pool.enter();
        LFQ_CHECK(first != nullptr && second != nullptr);
        const size_t nearWrap = (std::numeric_limits<size_t>::max)() - 7;
        if (fixed)
        {
            pool.testSeedConsumed(nearWrap);
        }
        else
        {
            pool.testSeedInitialAccounting(nearWrap);
        }
        LockFreeQueueArena<int32_t>::Node* nodes[65];
        for (size_t lap = 0; lap < 100; ++lap)
        {
            for (size_t i = 0; i < 65; ++i)
            {
                LockFreeQueueResult status = LockFreeQueueTemporaryUnavailable;
                nodes[i] = pool.acquireNode(i % 2 == 0 ? *first : *second, status);
                pool.releaseCache(*first);
                pool.releaseCache(*second);
                LFQ_CHECK(nodes[i] != nullptr && status == LockFreeQueueSuccess);
                LFQ_CHECK(pool.statistics().usedNodes == i + 2);
            }
            for (size_t i = 0; i < 65; ++i)
            {
                // Returns deliberately use the opposite lease or the consumer.
                pool.releaseNode(nodes[i], i % 3 == 0 ? nullptr : (i % 2 == 0 ? second : first));
                LFQ_CHECK(pool.statistics().usedNodes == 65 - i);
            }
            LFQ_CHECK(pool.statistics().reusableFreeCapacity == 65 && pool.statistics().allocationCalls == 2);
        }
        pool.leave(*first, true);
        pool.leave(*second, true);
        LFQ_CHECK(pool.statistics().activeProducers == 0);
    }
    std::cout << "POOL_COUNTER_WRAP laps=100 physical_nodes=65 cross_record_returns=passed" << std::endl;
    return counterMode(false) && counterMode(true);
}

bool LockFreeQueueTests::counterMode(bool distributed)
{
    LockFreeQueueTestControl::reset();
    LockFreeQueue<uint64_t> queue(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 256;
    config.maximumCapacity = 256;
    config.maximumProducers = 16;
    LFQ_CHECK(queue.configureProducerCounters(distributed) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess);
    // 按传入模式检查计数落点，不让播种函数替队列选择预期。
    for (size_t generation = 0; generation < 4; ++generation)
    {
        const bool expected = generation == 2 ? !distributed : distributed;
        if (generation != 0)
        {
            queue.destroy();
            if (generation >= 2)
            {
                LFQ_CHECK(queue.configureProducerCounters(expected) == LockFreeQueueSuccess);
            }
            LFQ_CHECK(queue.tryInit() == LockFreeQueueSuccess);
        }
        size_t central = 1, local = 1;
        queue.testReadCounters(central, local);
        LFQ_CHECK(central == 0 && local == 0);
        LFQ_CHECK(queue.configureProducerCounters(!expected) == LockFreeQueueInvalidState);
        LFQ_CHECK(queue.tryPush(70) == LockFreeQueueSuccess);
        queue.testReadCounters(central, local);
        LFQ_CHECK(central == (expected ? 0u : 1u) && local == (expected ? 1u : 0u));
        uint64_t value = 0;
        LFQ_CHECK(queue.pop(&value) && value == 70 && queue.empty());
    }
    queue.testSeedCounters(UINT64_MAX - 7);
    for (uint64_t i = 0; i < 32; ++i)
    {
        LFQ_CHECK(queue.tryPush(i, true, false) == LockFreeQueueSuccess);
        LFQ_CHECK(queue.size() == i + 1 && !queue.empty());
    }
    for (uint64_t i = 0; i < 32; ++i)
    {
        uint64_t value = UINT64_MAX;
        LFQ_CHECK(queue.pop(&value) && value == i && queue.size() == 31 - i);
    }
    LFQ_CHECK(queue.empty());
    queue.testSeedCounters(UINT64_MAX - 1);
    LockFreeQueueTestControl::m_pausePoint.store(2);
    std::atomic<int32_t> result(-1);
    LockFreeQueueTestThreads paused;
    paused.m_threads.emplace_back(
        [&]()
        {
            g_lockFreeQueueTestLane = 1;
            LockFreeQueueResult attempt = queue.tryPush(10);
            if (attempt == LockFreeQueueTemporaryUnavailable)
            {
                attempt = queue.tryPush(10, true, false);
            }
            result.store(attempt);
        });
    bool valid = LockFreeQueueTestControl::waitReached();
    valid = queue.tryPush(20) == LockFreeQueueSuccess && valid;
    valid = queue.size() == 2 && valid;
    uint64_t value = 0;
    valid = queue.pop(&value) && value == 20 && queue.size() == 1 && valid;
    LockFreeQueueTestControl::m_release.store(true);
    paused.join();
    LFQ_CHECK(valid && result.load() == LockFreeQueueSuccess && queue.pop(&value) && value == 10 && queue.empty());
    LockFreeQueueTestControl::reset();
    queue.testSeedCounters(UINT64_MAX - 100000);
    std::atomic<bool> start(false), stop(false), error(false);
    std::atomic<size_t> done(0);
    std::atomic<uint64_t> observations(0);
    std::atomic<size_t> firstPublished(0);
    std::atomic<bool> observedFirst(false);
    const size_t producers = 4;
    const size_t perProducer = 30000;
    LockFreeQueueThreadGroup group(stop, &start);
    for (size_t lane = 0; lane < producers; ++lane)
    {
        group.m_threads.emplace_back(
            [&, lane]()
            {
                while (!start.load())
                {
                    std::this_thread::yield();
                }
                for (size_t i = 0; i < perProducer && !stop.load(); ++i)
                {
                    const uint64_t item = (uint64_t(lane) << 32) | i;
                    while (!stop.load())
                    {
                        const LockFreeQueueResult pushed = queue.tryPush(item);
                        if (pushed == LockFreeQueueSuccess)
                        {
                            if (i == 0)
                            {
                                firstPublished.fetch_add(1);
                                while (!observedFirst.load() && !stop.load())
                                {
                                    std::this_thread::yield();
                                }
                            }
                            break;
                        }
                        if (pushed != LockFreeQueueCapacityLimit && !LockFreeQueueBenchmarkPush::transient(pushed))
                        {
                            error.store(true);
                            stop.store(true);
                        }
                        std::this_thread::yield();
                    }
                }
                done.fetch_add(1);
            });
    }
    group.m_threads.emplace_back(
        [&]()
        {
            while (!start.load())
            {
                std::this_thread::yield();
            }
            // 四路都发布首项后先读真实积压，再允许生产和消费继续。
            while (firstPublished.load() != producers && !stop.load())
            {
                std::this_thread::yield();
            }
            if (stop.load() || queue.size() != producers || queue.empty())
            {
                error.store(true);
                stop.store(true);
                return;
            }
            observedFirst.store(true);
            uint64_t sampled = 0;
            do
            {
                // This run can add at most 120000, so a larger snapshot would be
                // an underflow, mixed-epoch bug or count corruption, not valid drift.
                if (queue.size() > producers * perProducer)
                {
                    error.store(true);
                    stop.store(true);
                }
                ++sampled;
            } while (!stop.load());
            observations.store(sampled);
        });
    std::vector<uint64_t> expected(producers, 0);
    size_t received = 0;
    const uint64_t deadline = LockFreeQueueTestControl::ticks() + 15000000000ULL;
    start.store(true);
    while (!observedFirst.load() && !stop.load() && LockFreeQueueTestControl::ticks() < deadline)
    {
        std::this_thread::yield();
    }
    while (received != producers * perProducer && !stop.load() && LockFreeQueueTestControl::ticks() < deadline)
    {
        if (queue.pop(&value))
        {
            const size_t lane = static_cast<size_t>(value >> 32);
            if (lane >= producers || uint32_t(value) >= perProducer || uint32_t(value) != expected[lane]++)
            {
                error.store(true);
                stop.store(true);
            }
            ++received;
        }
        else
        {
            std::this_thread::yield();
        }
    }
    const bool inTime = LockFreeQueueTestControl::ticks() < deadline;
    stop.store(true);
    group.join();
    for (size_t lane = 0; lane < producers; ++lane)
    {
        LFQ_CHECK(expected[lane] == perProducer);
    }
    LFQ_CHECK(inTime && !queue.pop(nullptr));
    std::cout << "COUNTERS received=" << received << " observations=" << observations.load()
              << " final_size=" << queue.size() << " producer_done=" << done.load() << std::endl;
    LFQ_CHECK(!error.load() && received == producers * perProducer && done.load() == producers &&
              observations.load() != 0 && queue.size() == 0 && queue.empty());
    queue.destroy();
    LFQ_CHECK(queue.size() == 0 && queue.tryInit() == LockFreeQueueSuccess && queue.empty());
    LFQ_CHECK(queue.tryPush(123, true, false) == LockFreeQueueSuccess);
    return queue.size() == 1 && queue.pop(&value) && value == 123 && queue.empty();
}

bool LockFreeQueueTests::segmentReuse()
{
    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 3, 3, 0, 2));
    LockFreeQueueTestControl::m_pausePoint.store(1);
    std::atomic<int32_t> result(-1);
    LockFreeQueueTestThreads threads;
    threads.m_threads.emplace_back(
        [&]()
        {
            g_lockFreeQueueTestLane = 1;
            result.store(queue.tryPush(111));
        });
    bool valid = LockFreeQueueTestControl::waitReached();
    // Publisher holds an old numeric slot snapshot while the other node and
    // ring cells are repeatedly reused. It must not retain or read that T.
    for (int32_t i = 0; i < 10000; ++i)
    {
        int32_t value = -1;
        valid = queue.tryPush(i) == LockFreeQueueSuccess && valid;
        valid = queue.pop(&value) && value == i && valid;
    }
    const LockFreeQueuePoolStatistics paused = queue.poolStatistics();
    valid = paused.usedNodes == 2 && paused.retiredNodes == 0 && paused.reusableFreeCapacity == 1 &&
            paused.allocationCalls == 2 && valid;
    LockFreeQueueTestControl::m_release.store(true);
    threads.join();
    int32_t value = -1;
    LFQ_CHECK(valid && result.load() == LockFreeQueueSuccess && queue.pop(&value) && value == 111 && queue.empty());
    for (int32_t point = 10; point <= 11; ++point)
    {
        // 队列仍有旧数据，直接换代失败后必须回落到不可接纳的空状态。
        LFQ_CHECK(queue.tryPush(6) == LockFreeQueueSuccess && queue.size() == 1);
        LockFreeQueueTestControl::m_failPoint.store(point);
        LFQ_CHECK(queue.tryInit() == LockFreeQueueAllocationFailure);
        LFQ_CHECK(queue.empty() && queue.size() == 0 && !queue.pop(&value) &&
            queue.tryPush(7) == LockFreeQueueNotInitialized && queue.poolStatistics().currentCapacity == 0);
        LFQ_CHECK(queue.tryInit() == LockFreeQueueSuccess && queue.poolStatistics().currentCapacity == 3 &&
            queue.tryPush(7) == LockFreeQueueSuccess);
        LFQ_CHECK(queue.pop(&value) && value == 7 && queue.empty());
    }
    LFQ_CHECK(configure(queue, 2, 2, 0, 2));
    LockFreeQueueTestControl::reset();
    LockFreeQueueTestControl::m_pausePoint.store(3);
    threads.m_threads.emplace_back(
        [&]()
        {
            g_lockFreeQueueTestLane = 1;
            result.store(queue.tryPush(91));
        });
    valid = LockFreeQueueTestControl::waitReached();
    valid = queue.pop(&value) && value == 91 && valid;
    valid = queue.tryPush(92) == LockFreeQueueSuccess && valid;
    valid = queue.pop(&value) && value == 92 && valid;
    LockFreeQueueTestControl::m_release.store(true);
    threads.join();
    LFQ_CHECK(valid && result.load() == LockFreeQueueSuccess && queue.empty());
    LockFreeQueueTestControl::reset();
    LFQ_CHECK(queue.tryInit() == LockFreeQueueSuccess);
    queue.testSeedGeneration(UINT64_MAX - 1);
    for (int32_t index = 0; index < 512; ++index)
    {
        LFQ_CHECK(queue.tryPush(index) == LockFreeQueueSuccess && queue.pop(&value) && value == index);
    }
    LFQ_CHECK(queue.tryPush(82) == LockFreeQueueSequenceExhausted && queue.empty());
    LFQ_CHECK(queue.tryPush(83, true, false) == LockFreeQueueSequenceExhausted && queue.empty());
    LFQ_CHECK(queue.tryInit() == LockFreeQueueSuccess && queue.tryPush(84) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.pop(&value) && value == 84);
    // 在获得额度之后才经历段代次耗尽。回滚须撤销计数、清除外借身份且不发成功栅栏。
    for (size_t mode = 0; mode < 4; ++mode)
    {
        LockFreeQueueEntry<int32_t> entry(86);
        LockFreeQueue<int32_t> exhausted(false);
        LFQ_CHECK(exhausted.configureProducerCounters((mode & 1) != 0) == LockFreeQueueSuccess &&
            exhausted.configureEntryOnly((mode & 2) != 0) == LockFreeQueueSuccess &&
            configure(exhausted, 3, 3, 0, 1));
        exhausted.testSeedGeneration(UINT64_MAX - 1);
        for (int32_t i = 0; i < 512; ++i)
        {
            LFQ_CHECK(exhausted.tryPushEntry(entry) == LockFreeQueueSuccess &&
                exhausted.pop(&value) && value == 86);
        }
        s_publicationTrace = 0;
        LFQ_CHECK(exhausted.tryPushEntryAndFence(entry, true, false) == LockFreeQueueSequenceExhausted);
        LFQ_CHECK(entry.m_cookie == 0 && entry.m_owner == nullptr && s_publicationTrace == 0 &&
            exhausted.empty() && !exhausted.pop(&value) && exhausted.poolStatistics().reusableFreeCapacity == 2);
        LFQ_CHECK(exhausted.tryInit() == LockFreeQueueSuccess &&
            exhausted.tryPushEntryAndFence(entry) == LockFreeQueueSuccess && s_publicationTrace == 6 &&
            exhausted.pop(&value) && value == 86 && exhausted.empty());
    }
    // 固定 Entry 的额度计数与发布段代次独立，保留最后一次合法领取。
    LockFreeQueueEntry<int32_t> borrowed(85);
    LockFreeQueue<int32_t> entryQueue(false);
    LFQ_CHECK(entryQueue.configureEntryOnly(true) == LockFreeQueueSuccess);
    for (size_t scenario = 0; scenario < 3; ++scenario)
    {
        const size_t capacity = scenario == 0 ? 2 : 16;
        const size_t remaining = scenario == 2 ? 3 : 1;
        LFQ_CHECK(configure(entryQueue, capacity, capacity, 0, 1) && entryQueue.testSeedCredits(UINT64_MAX - remaining));
        for (size_t i = 0; i < remaining; ++i)
        {
            LFQ_CHECK(entryQueue.tryPushEntry(borrowed) == LockFreeQueueSuccess && entryQueue.pop(&value) && value == 85);
            LFQ_CHECK(borrowed.m_cookie == 0 && borrowed.m_owner == nullptr);
        }
        LFQ_CHECK(entryQueue.tryPushEntry(borrowed) == LockFreeQueueSequenceExhausted &&
            entryQueue.empty() && !entryQueue.pop(&value) && entryQueue.poolStatistics().reusableFreeCapacity == capacity - 1);
        LFQ_CHECK(entryQueue.init() && entryQueue.tryPushEntry(borrowed) == LockFreeQueueSuccess &&
            entryQueue.pop(&value) && value == 85 && entryQueue.empty());
    }
    // A paused publisher keeps a private hint while another reaches exhaustion.
    // Resumption must cancel its own unpublished payload and count, without wrap.
    LFQ_CHECK(configure(queue, 3, 3, 0, 2));
    queue.testSeedGeneration(UINT64_MAX - 1);
    LockFreeQueueTestControl::reset();
    LockFreeQueueTestControl::m_pausePoint.store(2);
    result.store(-1);
    threads.m_threads.emplace_back(
        [&]()
        {
            g_lockFreeQueueTestLane = 1;
            const LockFreeQueueResult attempted = queue.tryPush(999);
            result.store(attempted == LockFreeQueueTemporaryUnavailable ? queue.tryPush(999, true, false) : attempted);
        });
    valid = LockFreeQueueTestControl::waitReached();
    size_t accepted = 0;
    LockFreeQueueResult stopped = LockFreeQueueSuccess;
    for (; accepted < 1024; ++accepted)
    {
        stopped = queue.tryPush(static_cast<int32_t>(accepted));
        if (stopped != LockFreeQueueSuccess)
        {
            break;
        }
        valid = queue.pop(&value) && value == static_cast<int32_t>(accepted) && valid;
    }
    valid = stopped == LockFreeQueueSequenceExhausted && accepted != 0 && queue.size() == 1 && valid;
    LockFreeQueueTestControl::m_release.store(true);
    threads.join();
    LFQ_CHECK(valid && result.load() == LockFreeQueueSequenceExhausted && queue.empty() && !queue.pop(&value));
    LFQ_CHECK(queue.poolStatistics().usedNodes == 1 && queue.tryInit() == LockFreeQueueSuccess);
    std::cout << "SEGMENT_LATE_EXHAUSTION accepted=" << accepted << " unpublished_rollback=passed" << std::endl;
    std::cout << "SEGMENT_REUSE laps=10000 stale_publish=preserved sequence_exhaustion=uncommitted recovery=passed"
              << std::endl;
    return true;
}

bool LockFreeQueueTests::cachedBatches()
{
    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 2049, 2049, 0, 8));
    LockFreeQueueTestControl::m_pausePoint.store(15);
    std::atomic<int32_t> first(-1);
    LockFreeQueueTestThreads threads;
    threads.m_threads.emplace_back(
        [&]()
        {
            g_lockFreeQueueTestLane = 1;
            first.store(queue.tryPush(99999));
        });
    bool valid = LockFreeQueueTestControl::waitReached();
    size_t accepted = 0;
    LockFreeQueueResult refused = LockFreeQueueSuccess;
    for (; accepted < 2048; ++accepted)
    {
        refused = queue.tryPush(static_cast<int32_t>(accepted));
        if (refused != LockFreeQueueSuccess)
        {
            break;
        }
    }
    // Node zero removes one bit from the first native-width batch.
    const size_t heldBatch = 31;
    valid = accepted == 2048 - heldBatch && refused == LockFreeQueueCapacityLimit && valid;
    const LockFreeQueuePoolStatistics held = queue.poolStatistics();
    valid = held.currentCapacity == 2049 && held.peakReservedCapacity == 2049 && held.allocationCalls == 2 &&
            held.reusableFreeCapacity == 0 && valid;
    for (size_t index = 0; index < accepted; ++index)
    {
        int32_t value = -1;
        valid = queue.pop(&value) && value == static_cast<int32_t>(index) && valid;
    }
    LockFreeQueueTestControl::m_release.store(true);
    threads.join();
    int32_t value = -1;
    LFQ_CHECK(valid && first.load() == LockFreeQueueSuccess && queue.pop(&value) && value == 99999);
    LFQ_CHECK(queue.maintain(4096).result == LockFreeQueueSuccess);
    const LockFreeQueuePoolStatistics idle = queue.poolStatistics();
    LFQ_CHECK(idle.usedNodes == 1 && idle.reusableFreeCapacity == 2048);
    for (int32_t index = 0; index < 2048; ++index)
    {
        LFQ_CHECK(queue.tryPush(index) == LockFreeQueueSuccess);
    }
    LFQ_CHECK(queue.tryPush(-1) == LockFreeQueueCapacityLimit);
    for (int32_t index = 0; index < 2048; ++index)
    {
        LFQ_CHECK(queue.pop(&value) && value == index);
    }
    LFQ_CHECK(queue.empty() && queue.poolStatistics().allocationCalls == 2);
    // Four-node batches cross the last bit and sparse returned-node words.
    LFQ_CHECK(configure(queue, 65, 65, 0, 4));
    int32_t submitted = 0, received = 0;
    for (size_t index = 0; index < 64; ++index)
    {
        LFQ_CHECK(queue.tryPush(submitted++) == LockFreeQueueSuccess);
    }
    for (size_t round = 0; round < 1000; ++round)
    {
        for (size_t index = 0; index < 17; ++index)
        {
            LFQ_CHECK(queue.pop(&value) && value == received++);
        }
        for (size_t index = 0; index < 17; ++index)
        {
            LFQ_CHECK(queue.tryPush(submitted++) == LockFreeQueueSuccess);
        }
        LFQ_CHECK(queue.tryPush(-1) == LockFreeQueueCapacityLimit && queue.size() == 64);
    }
    while (queue.pop(&value))
    {
        LFQ_CHECK(value == received++);
    }
    LFQ_CHECK(received == submitted && queue.poolStatistics().allocationCalls == 2);
    std::cout << "SEGMENT_CACHED private_batch=" << heldBatch << " other_accepted=" << accepted
              << " full_capacity_reused=2048 allocations=" << queue.poolStatistics().allocationCalls << std::endl;
    return true;
}

bool LockFreeQueueTests::capacityContracts()
{
    // A Win32 Release stack aggregate previously had only four-byte alignment.
    // Check actual addresses: alignment_of alone did not detect that failure.
    LockFreeQueue<int32_t> alignedQueues[2];
    std::unique_ptr<LockFreeQueue<int32_t>> heapQueue(new LockFreeQueue<int32_t>());
    const size_t queueAlignment = std::alignment_of<LockFreeQueue<int32_t>>::value;
    // Read the actual addresses even in optimized builds that assume typed pointers are aligned.
    const volatile uintptr_t addresses[] = { reinterpret_cast<uintptr_t>(&alignedQueues[0]),
        reinterpret_cast<uintptr_t>(&alignedQueues[1]), reinterpret_cast<uintptr_t>(heapQueue.get()) };
    LFQ_CHECK(addresses[0] % queueAlignment == 0);
    LFQ_CHECK(addresses[1] % queueAlignment == 0);
    LFQ_CHECK(addresses[2] % queueAlignment == 0);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 8;
    config.maximumCapacity = 8;
    LFQ_CHECK(LockFreeQueueCheckRecovery(&config));
    LFQ_CHECK(LockFreeQueueTestValue::m_live.load() == 0);
    {
        LockFreeQueue<LockFreeQueueTestAligned> queue(false);
        LFQ_CHECK(queue.configurePool(config) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess);
        LockFreeQueueTestAligned::m_valid = true;
        LockFreeQueueTestAligned value(0);
        LockFreeQueueTestAligned output(-1);
        for (int32_t i = 0; i < 2000; ++i)
        {
            value.m_value = i;
            LFQ_CHECK(queue.tryPush(value, true, false) == LockFreeQueueSuccess);
            LFQ_CHECK(queue.pop(std::addressof(output)) && output.m_value == i);
        }
        LFQ_CHECK(LockFreeQueueTestAligned::m_valid);
    }
    {
        LockFreeQueue<std::shared_ptr<LockFreeQueueTestValue>> queue(false);
        LFQ_CHECK(queue.configurePool(config) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess);
        std::shared_ptr<LockFreeQueueTestValue> value(new LockFreeQueueTestValue(42));
        std::weak_ptr<LockFreeQueueTestValue> weak(value);
        LFQ_CHECK(queue.tryPush(value, true, false) == LockFreeQueueSuccess);
        value.reset();
        LFQ_CHECK(!weak.expired() && queue.pop(nullptr) && weak.expired());
    }
    std::weak_ptr<LockFreeQueueTestValue> queuedWeak;
    {
        LockFreeQueue<std::shared_ptr<LockFreeQueueTestValue>> queued(false);
        LFQ_CHECK(queued.configurePool(config) == LockFreeQueueSuccess && queued.tryInit() == LockFreeQueueSuccess);
        std::shared_ptr<LockFreeQueueTestValue> payload(new LockFreeQueueTestValue(51));
        queuedWeak = payload;
        LFQ_CHECK(queued.tryPush(payload, true, false) == LockFreeQueueSuccess);
        LFQ_CHECK(queued.tryPush(payload, true, false) == LockFreeQueueSuccess);
        payload.reset();
        LFQ_CHECK(!queuedWeak.expired() && queued.size() == 2);
        queued.destroy();
        LFQ_CHECK(queuedWeak.expired() && queued.tryInit() == LockFreeQueueSuccess);
        payload.reset(new LockFreeQueueTestValue(52));
        queuedWeak = payload;
        LFQ_CHECK(queued.tryPush(payload, true, false) == LockFreeQueueSuccess);
        payload.reset();
        LFQ_CHECK(!queuedWeak.expired());
    }
    LFQ_CHECK(queuedWeak.expired() && LockFreeQueueTestValue::m_live.load() == 0);
    int32_t observed = 0;
    LockFreeQueue<int32_t> queue;
    LFQ_CHECK(queue.setGrowPolicy(LockFreeQueueCountingPolicy(observed)) == LockFreeQueueSuccess);
    for (int32_t phase = 0; phase < 5; ++phase)
    {
        const bool canGrow = phase % 2 != 0;
        LFQ_CHECK(configure(queue, 2, canGrow ? 3 : 2));
        LFQ_CHECK(queue.tryPush(7, true, false) == LockFreeQueueSuccess);
        LFQ_CHECK(queue.tryPush(8) == (canGrow ? LockFreeQueueGrowthDeclined : LockFreeQueueCapacityLimit));
        LFQ_CHECK(observed == (phase + 1) / 2);
        queue.clear();
    }
    queue.destroy();
    config.initialCapacity = 2;
    config.maximumCapacity = INT64_MAX;
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueInvalidConfiguration);
    LFQ_CHECK(queue.tryInit() == LockFreeQueueSuccess && queue.poolStatistics().currentCapacity == 2);
    LFQ_CHECK(queue.setShrinkPolicy(
                  [](const LockFreeQueueShrinkContext&) -> LockFreeQueueShrinkDecision { throw std::runtime_error("shrink"); }) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.maintain(1).result == LockFreeQueuePolicyFailure);
    LockFreeQueueTestControl::m_clock.store(0);
    const LockFreeQueueResult clock = queue.maintain(1).result;
    LockFreeQueueTestControl::m_clock.store(UINT64_MAX);
    LFQ_CHECK(clock == LockFreeQueueClockUnavailable && queue.maintain(0).result == LockFreeQueueSuccess);
    LFQ_CHECK(LockFreeQueueTestValue::m_live.load() == 0);
    return true;
}

bool LockFreeQueueTests::scarceCredits()
{
    // 切换同一队列的预约配置。始终持有两个租约，避免单生产者捷径绕过发布路径。
    LockFreeQueue<int32_t> switching(false);
    for (size_t generation = 0; generation < 3; ++generation)
    {
        switching.destroy();
        const bool cancelable = generation == 1;
        LFQ_CHECK(switching.configureCancelableReservations(cancelable) == LockFreeQueueSuccess &&
            configure(switching, 257, 257, 0, 2));
        LockFreeQueueProducer<int32_t> first, second;
        LFQ_CHECK(switching.tryAcquireProducer(first) == LockFreeQueueSuccess &&
            switching.tryAcquireProducer(second) == LockFreeQueueSuccess);
        s_publishPath = 0;
        LFQ_CHECK(first.tryPush(71) == LockFreeQueueSuccess && s_publishPath == (cancelable ? 34 : 2));
        int32_t value = 0;
        LFQ_CHECK(switching.pop(&value) && value == 71 && switching.empty());
    }
    for (size_t mode = 0; mode < 8; ++mode)
    {
        const bool external = (mode & 1) != 0;
        const size_t threshold = (mode & 4) != 0 ? 257 : 0;
        // 借用项的地址一直有效，失败提前返回时也先销毁队列。
        LockFreeQueueEntry<int32_t> entries[259];
        LockFreeQueue<int32_t> queue(false);
        LockFreeQueueProducer<int32_t> first, second;
        LFQ_CHECK(queue.configureEntryOnly(external) == LockFreeQueueSuccess &&
            queue.configureCancelableReservations((mode & 2) != 0) == LockFreeQueueSuccess &&
            configure(queue, 257, 257, threshold, 2));
        LFQ_CHECK(queue.tryAcquireProducer(first) == LockFreeQueueSuccess &&
            queue.tryAcquireProducer(second) == LockFreeQueueSuccess);
        // 使用独立的稳定地址，按提交编号返回真实入队状态。
        const auto submit = [&](LockFreeQueueProducer<int32_t>& writer, int32_t value) -> LockFreeQueueResult
        {
            entries[value].m_value = value;
            return external ? writer.tryPushEntry(entries[value]) : writer.tryPush(value);
        };
        // 充足时应能批量领取。第二项使用已有额度，无需再次扣减公共空闲数。
        LFQ_CHECK(submit(first, 0) == LockFreeQueueSuccess);
        const size_t remaining = queue.poolStatistics().reusableFreeCapacity;
        LFQ_CHECK(remaining > 0 && remaining < 255);
        LFQ_CHECK(submit(first, 1) == LockFreeQueueSuccess && queue.poolStatistics().reusableFreeCapacity == remaining);
        for (int32_t i = 2; i < 256; ++i)
        {
            LFQ_CHECK(submit(first, i) == LockFreeQueueSuccess);
        }
        LFQ_CHECK(submit(second, 258) == LockFreeQueueCapacityLimit);
        int32_t value = -1;
        LFQ_CHECK(queue.pop(&value) && value == 0 && queue.pop(&value) && value == 1);
        LFQ_CHECK(submit(first, 256) == LockFreeQueueSuccess);
        LFQ_CHECK(submit(second, 257) == LockFreeQueueSuccess);
        LFQ_CHECK(submit(first, 258) == LockFreeQueueCapacityLimit);
        for (int32_t i = 2; i < 258; ++i)
        {
            LFQ_CHECK(queue.pop(&value) && value == i);
        }
        LFQ_CHECK(queue.empty() && queue.poolStatistics().reusableFreeCapacity == 256);
    }
    return true;
}

bool LockFreeQueueTests::reservedProducer()
{
    for (size_t mode = 0; mode < 2; ++mode)
    {
        LockFreeQueueEntry<int32_t> borrowed(76);
        LockFreeQueue<int32_t> queue(false);
        LFQ_CHECK(configure(queue, 8, mode == 0 ? 8 : -1, 0, 2));
        LockFreeQueue<int32_t> other(false);
        LockFreeQueueProducer<int32_t> first, second, extra;
        // 首次绑定前和释放后都不应发布值或改变外借对象。
        const auto detached = [&]() -> bool
        {
            return !first.attached() && !first.push(1) && first.tryPush(1) == LockFreeQueueNotInitialized &&
                first.tryPushAndFence(1) == LockFreeQueueNotInitialized &&
                first.tryPushEntry(borrowed) == LockFreeQueueNotInitialized &&
                first.tryPushEntryAndFence(borrowed) == LockFreeQueueNotInitialized &&
                borrowed.m_value == 76 && !borrowed.m_cookie && !borrowed.m_owner && queue.empty();
        };
        LFQ_CHECK(detached());
        LFQ_CHECK(first.tryPush(1, true, false) == LockFreeQueueNotInitialized);
        LFQ_CHECK(queue.tryAcquireProducer(first) == LockFreeQueueSuccess && first.attached());
        LFQ_CHECK(queue.tryAcquireProducer(first) == LockFreeQueueInvalidState && first.attached());
        LFQ_CHECK(queue.tryAcquireProducer(second) == LockFreeQueueSuccess);
        LFQ_CHECK(queue.tryAcquireProducer(extra) == LockFreeQueueCapacityLimit && !extra.attached());
        LFQ_CHECK(other.tryAcquireProducer(first, true, true) == LockFreeQueueInvalidState);
        LFQ_CHECK(other.tryInit() == LockFreeQueueSuccess);
        LFQ_CHECK(other.tryAcquireProducer(first) == LockFreeQueueInvalidState && other.empty());
        for (int32_t value = 0; value < 10000; ++value)
        {
            int32_t output = -1;
            LFQ_CHECK((value % 2 == 0 ? first : second).tryPush(value, true, false) == LockFreeQueueSuccess);
            LFQ_CHECK(queue.pop(&output) && output == value);
        }
        if (mode != 0)
        {
            // 增长和维护共用注入时钟，跨过回收延迟不依赖宿主是否支持线程休眠。
            const uint64_t savedClock = LockFreeQueueTestControl::m_clock.exchange(1000);
            for (int32_t index = 0; index < 70; ++index)
            {
                LFQ_CHECK(first.tryPush(index, true, false) == LockFreeQueueSuccess);
            }
            const size_t peak = queue.poolStatistics().currentCapacity;
            for (int32_t index = 0; index < 70; ++index)
            {
                int32_t output = -1;
                LFQ_CHECK(queue.pop(&output) && output == index);
            }
            LFQ_CHECK(queue.setShrinkPolicy(
                [](const LockFreeQueueShrinkContext&)
                {
                    const LockFreeQueueShrinkDecision decision = {1024, 1};
                    return decision;
                }) == LockFreeQueueSuccess);
            LFQ_CHECK(queue.maintain(4096).result == LockFreeQueueSuccess);
            LockFreeQueueTestControl::m_clock.store(1001);
            LFQ_CHECK(queue.maintain(4096).result == LockFreeQueueSuccess);
            LFQ_CHECK(queue.maintain(4096).result == LockFreeQueueSuccess);
            LockFreeQueueTestControl::m_clock.store(savedClock);
            LFQ_CHECK(queue.poolStatistics().currentCapacity < peak && queue.poolStatistics().activeProducers == 2);
        }
        first.release();
        first.release();
        LFQ_CHECK(detached() && queue.tryPushEntry(borrowed) == LockFreeQueueSuccess);
        int32_t value = -1;
        LFQ_CHECK(queue.pop(&value) && value == 76 && borrowed.m_value == 76);
        LFQ_CHECK(queue.tryPush(77) == LockFreeQueueSuccess && queue.pop(&value) && value == 77);
        LFQ_CHECK(other.tryAcquireProducer(first) == LockFreeQueueSuccess && first.attached());
        LFQ_CHECK(first.tryPush(78) == LockFreeQueueSuccess && queue.empty());
        LFQ_CHECK(other.pop(&value) && value == 78 && other.empty());
        first.release();
        second.release();
        LFQ_CHECK(queue.poolStatistics().activeProducers == 0);
        queue.destroy();
        LFQ_CHECK(queue.tryAcquireProducer(extra) == LockFreeQueueNotInitialized);
        LFQ_CHECK(queue.tryInit() == LockFreeQueueSuccess && queue.tryAcquireProducer(extra) == LockFreeQueueSuccess);
        extra.release();
    }
    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 2049, 2049, 0, 8));
    LockFreeQueueProducer<int32_t> first, producer;
    LFQ_CHECK(queue.tryAcquireProducer(first) == LockFreeQueueSuccess &&
              queue.tryAcquireProducer(producer) == LockFreeQueueSuccess);
    LFQ_CHECK(first.tryPush(0) == LockFreeQueueSuccess);
    first.release();
    for (int32_t value = 1; value < 2048; ++value)
    {
        LFQ_CHECK(producer.tryPush(value) == LockFreeQueueSuccess);
    }
    LFQ_CHECK(producer.tryPush(-1) == LockFreeQueueCapacityLimit && queue.poolStatistics().activeProducers == 1);
    for (int32_t expected = 0; expected < 2048; ++expected)
    {
        int32_t value = -1;
        LFQ_CHECK(queue.pop(&value) && value == expected);
    }
    producer.release();
    LFQ_CHECK(queue.poolStatistics().activeProducers == 0 && queue.poolStatistics().allocationCalls == 2);
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    LFQ_CHECK(queue.tryAcquireProducer(first) == LockFreeQueueSuccess &&
              queue.tryAcquireProducer(producer) == LockFreeQueueSuccess);
    LockFreeQueueTestControl::reset();
    LockFreeQueueTestControl::m_pausePoint.store(2);
    std::atomic<int32_t> result(-1);
    LockFreeQueueTestThreads workers;
    workers.m_threads.emplace_back(
        [&]()
        {
            g_lockFreeQueueTestLane = 1;
            const LockFreeQueueResult attempted = first.tryPush(111);
            result.store(attempted == LockFreeQueueTemporaryUnavailable ? first.tryPush(111, true, false) : attempted);
        });
    bool valid = LockFreeQueueTestControl::waitReached();
    valid = producer.tryPush(222) == LockFreeQueueSuccess && valid;
    int32_t value = 0;
    valid = queue.pop(&value) && value == 222 && valid;
    LockFreeQueueTestControl::m_release.store(true);
    workers.join();
    valid = result.load() == LockFreeQueueSuccess && queue.pop(&value) && value == 111 && valid;
    first.release();
    producer.release();
    LFQ_CHECK(valid && queue.size() == 0 && queue.poolStatistics().activeProducers == 0);
    LockFreeQueueTestControl::reset();
#endif
    for (size_t mode = 0; mode < 2; ++mode)
    {
        LockFreeQueue<LockFreeQueueTestValue> values(false);
        LockFreeQueuePoolConfig config;
        config.initialCapacity = 8;
        config.maximumCapacity = mode == 0 ? 8 : -1;
        LFQ_CHECK(values.configurePool(config) == LockFreeQueueSuccess && values.tryInit() == LockFreeQueueSuccess);
        {
            LockFreeQueueProducer<LockFreeQueueTestValue> session;
            LFQ_CHECK(values.tryAcquireProducer(session) == LockFreeQueueSuccess);
            LockFreeQueueTestValue input(42), output(0);
            LockFreeQueueTestValue::m_throwCopy = true;
            const LockFreeQueueResult rejected = session.tryPush(input);
            const LockFreeQueueResult pushed = session.tryPush(input, true, false);
            LockFreeQueueTestValue::m_throwCopy = false;
            LFQ_CHECK(rejected == LockFreeQueueConstructionFailure && pushed == LockFreeQueueConstructionFailure && session.attached());
            LFQ_CHECK(values.poolStatistics().activeProducers == 1 && values.empty());
            LFQ_CHECK(session.tryPush(input, true, false) == LockFreeQueueSuccess);
            LockFreeQueueTestValue::m_throwAssign = true;
            bool threw = false;
            try
            {
                values.pop(&output);
            }
            catch (const std::runtime_error&)
            {
                threw = true;
            }
            LockFreeQueueTestValue::m_throwAssign = false;
            LFQ_CHECK(threw && values.size() == 1 && values.pop(&output) && output.m_value == 42);
        }
        LFQ_CHECK(values.poolStatistics().activeProducers == 0);
    }
    return LockFreeQueueTestValue::m_live.load() == 0;
}

static std::atomic<bool> lockFreeQueuePaused[8], lockFreeQueueResume[8];

/** 在指定发布完成点暂停单个测试线程，超时记录失败
@param [in] lane 0 至 7 的测试生产者下标
*/
static void LockFreeQueuePausePublisher(size_t lane)
{
    if (lane >= 8)
    {
        LockFreeQueueTestControl::m_timedOut.store(true);
        return;
    }
    lockFreeQueuePaused[lane].store(true);
    const uint64_t deadline = LockFreeQueueTestControl::ticks() + UINT64_C(10000000000);
    while (!lockFreeQueueResume[lane].load() && LockFreeQueueTestControl::ticks() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (!lockFreeQueueResume[lane].load() || LockFreeQueueTestControl::ticks() >= deadline)
    {
        LockFreeQueueTestControl::m_timedOut.store(true);
    }
}

/** 八个发布者暂停时核对十万次 FIFO 推进与辅助分配上界
@return 数据及分配界限是否全部满足
*/
static bool LockFreeQueueMultiplePausedPublishers()
{
    LockFreeQueue<uint64_t> queue(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 64;
    config.maximumCapacity = 64;
    config.maximumProducers = 12;
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess);
    LockFreeQueueResult results[8];
    LockFreeQueueTestThreads threads;
    bool valid = true;
    uint64_t output = UINT64_MAX;
    for (size_t p = 0; p < 8; ++p)
    {
        lockFreeQueuePaused[p].store(false);
        lockFreeQueueResume[p].store(false);
        results[p] = LockFreeQueueTemporaryUnavailable;
    }
    for (size_t p = 0; valid && p < 8; ++p)
    {
        threads.m_threads.emplace_back(
            [&, p]()
            {
                g_lockFreeQueueTestLane = static_cast<int32_t>(100 + p);
                results[p] = queue.tryPush(900000 + p);
            });
        const uint64_t deadline = LockFreeQueueTestControl::ticks() + UINT64_C(3000000000);
        while (!lockFreeQueuePaused[p].load() && LockFreeQueueTestControl::ticks() < deadline)
        {
            std::this_thread::yield();
        }
        valid = lockFreeQueuePaused[p].load() && LockFreeQueueTestControl::ticks() < deadline &&
            queue.pop(&output) && output == 900000 + p && valid;
        for (uint64_t i = 1; valid && i < 256; ++i)
        {
            valid = queue.tryPush(i) == LockFreeQueueSuccess && queue.pop(&output) && output == i;
        }
    }
    uint64_t allocationsAfterWarmup = 0;
    size_t completed = 0;
    for (; valid && completed < 100000; ++completed)
    {
        valid = queue.tryPush(completed) == LockFreeQueueSuccess && queue.pop(&output) && output == completed;
        if (completed == 49999)
        {
            allocationsAfterWarmup = queue.poolStatistics().allocationCalls;
        }
    }
    const LockFreeQueuePoolStatistics held = queue.poolStatistics();
    // 先清理尚未扫描的普通退役段，八个暂停者各自保护的段必须全部保留。
    valid = queue.maintain(4096).result == LockFreeQueueSuccess && valid;
    const size_t protectedCount = queue.testProtectedRetired();
    std::cout << "PAUSED_SEGMENTS protected=" << protectedCount << std::endl;
    valid = protectedCount == 8 && valid;
    for (size_t p = 0; p < 8; ++p)
    {
        lockFreeQueueResume[p].store(true);
    }
    threads.join();
    for (size_t p = 0; p < 8; ++p)
    {
        valid = results[p] == LockFreeQueueSuccess && valid;
    }
    valid = held.currentCapacity == 64 && held.peakReservedCapacity == 64 && held.successfulGrowCount == 0 &&
            held.allocationCalls == allocationsAfterWarmup &&
            held.allocationCalls <= 2 + 4 * config.maximumProducers + 4 && valid;
    LFQ_CHECK(queue.maintain(4096).result == LockFreeQueueSuccess && !queue.testHasRetiredProbe());
    LFQ_CHECK(valid && completed == 100000 && queue.empty() && queue.poolStatistics().usedNodes == 1);
    std::cout << "MULTIPLE_PAUSED publishers=8 completed=" << completed << " capacity=" << held.currentCapacity
              << " allocations=" << held.allocationCalls << " allocation_plateau=passed" << std::endl;
    return true;
}

// A deterministic transfer test: the secondary slot is read, then the owner
// transfers protection to the primary slot. The scanner must still see ownership.
/** 受控验证次保护转主保护时扫描不能漏看两者
@return 交错中受保护块是否仍被识别
*/
static bool LockFreeQueueProtectionTransfer()
{
    typedef LockFreeQueueArena<int32_t> Arena;
    Arena pool;
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 2;
    // 只有可增长池的遍历会登记块保护，leave 也仅在该路径清除主保护。
    // 固定池直接取唯一块，向其手工写入主保护会构造生产代码不可达的状态。
    config.maximumCapacity = 4;
    config.maximumProducers = 1;
    LFQ_CHECK(pool.configure(config) == LockFreeQueueSuccess && pool.initialize() == LockFreeQueueSuccess);
    Arena::Record* record = pool.enter();
    Arena::Block* block = pool.initialBlock();
    LFQ_CHECK(record != nullptr && block != nullptr);
    pool.testProtectTraversal(*record, block);
    LockFreeQueueTestControl::reset();
    LockFreeQueueTestControl::m_pausePoint.store(22);
    bool protectedDuringTransfer = false;
    LockFreeQueueTestThreads threads;
    threads.m_threads.emplace_back(
        [&]()
        {
            g_lockFreeQueueTestLane = 1;
            protectedDuringTransfer = pool.testProtectedBlock(block);
        });
    const bool reached = LockFreeQueueTestControl::waitReached();
    record->m_block.store(block);
    pool.testProtectTraversal(*record, nullptr);
    LockFreeQueueTestControl::m_release.store(true);
    threads.join();
    const bool primaryOnly = pool.testProtectedBlock(block);
    pool.leave(*record, true);
    LFQ_CHECK(reached && protectedDuringTransfer && primaryOnly && !pool.testProtectedBlock(block));
    std::cout << "HAZARD_TRANSFER secondary_to_primary=protected" << std::endl;
    return true;
}
#include "LockFreeQueueArenaTests.inl"

bool LockFreeQueueTests::maintenanceBounds()
{
    LockFreeQueue<int32_t> queue(false);
    bool valid = configure(queue, 8, 128);
    for (int32_t i = 0; i < 64; ++i)
    {
        valid = queue.tryPush(i, true, false) == LockFreeQueueSuccess && valid;
    }
    for (int32_t i = 0; i < 64; ++i)
    {
        int32_t value = -1;
        valid = queue.pop(&value) && value == i && valid;
    }
    LockFreeQueueTestControl::m_maintenanceVisits.store(0);
    valid = queue.maintain(0).result == LockFreeQueueSuccess && valid;
    valid = LockFreeQueueTestControl::m_maintenanceVisits.load() == 0 && valid;
    valid = queue.maintain(1).result == LockFreeQueueSuccess && valid;
    valid = LockFreeQueueTestControl::m_maintenanceVisits.load() <= 1 && valid;
    LockFreeQueueTestControl::m_maintenanceVisits.store(0);
    valid = queue.maintain(SIZE_MAX).result == LockFreeQueueSuccess && valid;
    const size_t visits = LockFreeQueueTestControl::m_maintenanceVisits.load();
    const LockFreeQueuePoolStatistics stats = queue.poolStatistics();
    valid = visits < 1024 && stats.usedNodes == 1 && stats.retiredNodes == 0 &&
        stats.reusableFreeCapacity + 1 == stats.currentCapacity && valid;
    std::cout << "MAINTENANCE_BOUNDS visits=" << visits << " valid=" << valid << std::endl;
    queue.destroy();
    int32_t untouched = 73;
    valid = !queue.pop(&untouched) && untouched == 73 && valid;
    LockFreeQueueTestControl::m_maintenanceVisits.store(0);
    const LockFreeQueueMaintenanceResult idle = queue.maintain(1);
    LFQ_CHECK(idle.result == LockFreeQueueSuccess && idle.reclaimedNodes == 0 && idle.releasedCapacity == 0 &&
        LockFreeQueueTestControl::m_maintenanceVisits.load() == 0);
    LFQ_CHECK(queue.init());
    LockFreeQueueTestControl::m_maintenanceVisits.store(0);
    // 可增长池未增长、尚无登记和退役对象时，不为不可摘除的初始块消耗预算。
    LFQ_CHECK(queue.poolStatistics().blockCount == 1 && queue.maintain(SIZE_MAX).result == LockFreeQueueSuccess &&
        LockFreeQueueTestControl::m_maintenanceVisits.load() == 0);
    LockFreeQueueTestControl::m_bitmapVisits.store(0);
    LockFreeQueueTestControl::m_emptyCollections.store(0);
    for (size_t i = 0; i < 100000; ++i)
    {
        valid = !queue.pop(&untouched) && untouched == 73 && valid;
    }
    LFQ_CHECK(valid && LockFreeQueueTestControl::m_maintenanceVisits.load() == 0 &&
        LockFreeQueueTestControl::m_bitmapVisits.load() == 0 && LockFreeQueueTestControl::m_emptyCollections.load() == 0);
    void* token = queue.testSeedRetiredProbe();
    LFQ_CHECK(token != nullptr);
    for (size_t i = 0; i < 129; ++i)
    {
        valid = !queue.pop(&untouched) && untouched == 73 &&
            LockFreeQueueTestControl::m_emptyCollections.load() == 1 + i / 64 && valid;
    }
    // 可用前缀为空时不扫描退役段。解除保护后仍须由普通 pop 或维护回收。
    for (size_t phase = 0; phase < 2; ++phase)
    {
        for (size_t i = 0; i < 129; ++i)
        {
            valid = !queue.popReady(&untouched) && untouched == 73 &&
                LockFreeQueueTestControl::m_emptyCollections.load() == 3 && valid;
        }
        valid = queue.testHasRetiredProbe() && valid;
        if (phase == 0)
        {
            queue.testReleaseRetiredProbe(token);
        }
    }
    for (size_t i = 0; i < 64; ++i)
    {
        valid = !queue.pop(&untouched) && untouched == 73 && valid;
    }
    LFQ_CHECK(!queue.testHasRetiredProbe());
    LFQ_CHECK(valid && configure(queue, 129, 129, 0, 2) && queue.tryPush(42) == LockFreeQueueSuccess);
    const size_t used = queue.poolStatistics().usedNodes;
    LFQ_CHECK(used > 2);
    size_t reclaimed = 0;
    for (size_t pass = 0; pass < 16; ++pass)
    {
        LockFreeQueueTestControl::m_maintenanceVisits.store(0);
        const LockFreeQueueMaintenanceResult result = queue.maintain(1);
        LFQ_CHECK(result.result == LockFreeQueueSuccess && LockFreeQueueTestControl::m_maintenanceVisits.load() <= 1);
        reclaimed += result.reclaimedNodes;
    }
    return reclaimed == used - 2 && queue.poolStatistics().usedNodes == 2 &&
        queue.pop(&untouched) && untouched == 42 && queue.empty();
}

bool LockFreeQueueTests::retryContention()
{
    LockFreeQueue<int32_t> queue(false);
    LockFreeQueueTestFaultScope faultScope;
    LFQ_CHECK(configure(queue, 2, 2, 0, 1));
    LockFreeQueueTestControl::m_failPoint.store(32);
    LockFreeQueueTestControl::m_transientFailures.store(257);
    LFQ_CHECK(queue.tryPush(1) == LockFreeQueueTemporaryUnavailable);
    LFQ_CHECK(LockFreeQueueTestControl::m_transientFailures.load() == 256 && queue.empty());
    LFQ_CHECK(queue.tryPush(2, false, true) == LockFreeQueueBusy && queue.empty());
    LFQ_CHECK(queue.push(2));
    LFQ_CHECK(LockFreeQueueTestControl::m_transientFailures.load() == 0);
    int32_t value = 0;
    LFQ_CHECK(queue.pop(&value) && value == 2 && queue.empty());

    LockFreeQueueProducer<int32_t> producer;
    LFQ_CHECK(queue.tryAcquireProducer(producer) == LockFreeQueueSuccess);
    LockFreeQueueTestControl::m_transientFailures.store(1025);
    LFQ_CHECK(producer.tryPush(3) == LockFreeQueueTemporaryUnavailable);
    LFQ_CHECK(LockFreeQueueTestControl::m_transientFailures.load() == 1024 && queue.empty());
    LFQ_CHECK(producer.tryPush(4, false, true) == LockFreeQueueBusy && queue.empty());
    LFQ_CHECK(producer.push(4));
    LFQ_CHECK(LockFreeQueueTestControl::m_transientFailures.load() == 0);
    LFQ_CHECK(queue.pop(&value) && value == 4 && queue.empty());
    producer.release();

    LockFreeQueueTestControl::m_failPoint.store(0);
    // 每次只长一项。持续填满时不应反复扫描旧满块，归还旧额度后仍须复用。
    {
        typedef LockFreeQueueArena<int32_t> Arena;
        Arena pool;
        LockFreeQueuePoolConfig config;
        config.initialCapacity = 1;
        config.maximumCapacity = 130;
        config.maximumProducers = 1;
        LFQ_CHECK(pool.configure(config) == LockFreeQueueSuccess && pool.initialize() == LockFreeQueueSuccess);
        LFQ_CHECK(pool.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(1); }) == LockFreeQueueSuccess);
        Arena::Record* lease = pool.enter();
        LFQ_CHECK(lease != nullptr);
        LockFreeQueueResult code = LockFreeQueueSuccess;
        Arena::Node* held[128];
        for (size_t i = 0; i < 128; ++i)
        {
            held[i] = pool.acquireNode(*lease, code);
            LFQ_CHECK(held[i] != nullptr && code == LockFreeQueueSuccess);
        }
        LFQ_CHECK(held[0]->block()->m_activity.load() <= 2 && pool.statistics().successfulGrowCount == 128);
        pool.releaseNode(held[0]);
        LFQ_CHECK(pool.acquireNode(*lease, code) == held[0] && code == LockFreeQueueSuccess);
        LFQ_CHECK(pool.statistics().successfulGrowCount == 128);
        for (size_t i = 0; i < 128; ++i)
        {
            pool.releaseNode(held[i]);
        }
        pool.leave(*lease, true);
        LFQ_CHECK(pool.statistics().reusableFreeCapacity == 128);
    }
    // 在增长块领到段位、复查状态之前模拟缩容关闭，仍须从基础块领取成功。
    {
        typedef LockFreeQueueArena<int32_t> Arena;
        Arena growing;
        LockFreeQueuePoolConfig options;
        options.initialCapacity = 1;
        options.maximumCapacity = 2;
        options.maximumProducers = 1;
        LFQ_CHECK(growing.configure(options) == LockFreeQueueSuccess && growing.initialize() == LockFreeQueueSuccess);
        Arena::Record* lease = growing.enter();
        LFQ_CHECK(lease != nullptr);
        LockFreeQueueResult code = LockFreeQueueSuccess;
        Arena::Node* credit = growing.acquireNode(*lease, code);
        LFQ_CHECK(credit != nullptr && code == LockFreeQueueSuccess);
        Arena::Block* growth = reinterpret_cast<Arena::Block*>(credit->m_owner & ~uintptr_t(1));
        LFQ_CHECK(growth != nullptr && !growth->m_initial);
        growing.releaseNode(credit);
        const size_t freeBefore = growth->m_freeSegments.load();
        const uint32_t bitsBefore = growth->m_segmentBits[0].load();
        LockFreeQueueTestControl::m_failPoint.store(56);
        Arena::Segment* segment = growing.acquireSegment(*lease, false, &code);
        LFQ_CHECK(growth->m_state.load() == 2 && LockFreeQueueTestControl::m_failPoint.load() == 0);
        LFQ_CHECK(growth->m_freeSegments.load() == freeBefore && growth->m_segmentBits[0].load() == bitsBefore);
        LFQ_CHECK(segment != nullptr && code == LockFreeQueueSuccess && segment->m_owner != nullptr);
        LFQ_CHECK(static_cast<Arena::Block*>(segment->m_owner)->m_initial);
        growing.releaseSegment(segment, lease);
        growth->m_state.store(1);
        segment = growing.acquireSegment(*lease, false, &code);
        LFQ_CHECK(segment != nullptr && code == LockFreeQueueSuccess && segment->m_owner == growth);
        growing.releaseSegment(segment, lease);
        growing.leave(*lease, true);
    }
    // 初始发布段用尽后，完整扫描的 CAS 竞争必须与真实辅助登记满额区分。
    LockFreeQueueArena<int32_t> pool;
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 1;
    config.maximumCapacity = 1;
    config.maximumProducers = 1;
    LFQ_CHECK(pool.configure(config) == LockFreeQueueSuccess && pool.initialize() == LockFreeQueueSuccess);
    auto record = pool.enter();
    LFQ_CHECK(record != nullptr);
    std::vector<LockFreeQueueArena<int32_t>::Segment*> segments;
    for (size_t i = 0; i < 3; ++i)
    {
        auto segment = pool.acquireSegment(*record);
        LFQ_CHECK(segment != nullptr);
        segments.push_back(segment);
    }
    for (size_t mode = 0; mode < 2; ++mode)
    {
        record->m_progress.begin(mode != 0);
        LockFreeQueueTestControl::m_transientFailures.store(8);
        LockFreeQueueResult status = LockFreeQueueSuccess;
        LFQ_CHECK(pool.acquireSegment(*record, false, &status) == nullptr);
        LFQ_CHECK(status == LockFreeQueueTemporaryUnavailable && record->m_progress.interrupted());
        LFQ_CHECK(LockFreeQueueTestControl::m_transientFailures.load() == 0);
        record->m_progress.resume();
        auto recovered = pool.acquireSegment(*record, false, &status);
        LFQ_CHECK(recovered != nullptr && status == LockFreeQueueSuccess);
        pool.releaseSegment(recovered, record);
    }
    for (size_t i = 0; i < 8; ++i)
    {
        auto segment = pool.acquireSegment(*record);
        LFQ_CHECK(segment != nullptr);
        segments.push_back(segment);
    }
    LockFreeQueueResult status = LockFreeQueueSuccess;
    LFQ_CHECK(pool.acquireSegment(*record, false, &status) == nullptr);
    LFQ_CHECK(status == LockFreeQueueCapacityLimit && !record->m_progress.interrupted());
    for (size_t i = 0; i < segments.size(); ++i)
    {
        pool.releaseSegment(segments[i], record);
    }
    pool.leave(*record, true);
    return true;
}

/** 在另一线程提交，确认容量拒绝发生在释放持有者之前
@param [in,out] owner 整个观察期保持登记，超时也先释放再收回调用线程
@param [in] submit 不等待容量的提交操作
@param [in] label 输出场景名
@return 在两秒内自行返回容量不足时为真
*/
template <class Submit>
static bool LockFreeQueueRefusedWhileHeld(LockFreeQueueProducer<int32_t>& owner, Submit submit, const char* label)
{
    std::atomic<bool> finished(false);
    std::atomic<int32_t> outcome(-1);
    std::thread caller([&]() {
        try
        {
            outcome.store(submit());
        }
        catch (const LockFreeQueueError&)
        {
            outcome.store(-3);
        }
        catch (...)
        {
            outcome.store(-2);
        }
        finished.store(true);
    });
    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!finished.load() && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::yield();
    }
    const bool returnedBeforeRelease = finished.load() && std::chrono::steady_clock::now() < deadline;
    // 超时也要先释放持有者的名额并收回调用线程，再判断返回结果。
    owner.release();
    caller.join();
    std::cout << label << " returned_before_release=" << returnedBeforeRelease
              << " result=" << outcome.load() << std::endl;
    return returnedBeforeRelease && outcome.load() == LockFreeQueueCapacityLimit;
}

bool LockFreeQueueTests::registrationProgress()
{
    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 256, 256, 0, 1));
    LockFreeQueueProducer<int32_t> owner;
    LFQ_CHECK(queue.tryAcquireProducer(owner) == LockFreeQueueSuccess);
    for (int32_t index = 0; index < 64; ++index)
    {
        LFQ_CHECK(owner.tryPush(index, true, false) == LockFreeQueueSuccess);
        int32_t value = -1;
        LFQ_CHECK(queue.pop(&value) && value == index);
    }
    LFQ_CHECK(queue.poolStatistics().reusableFreeCapacity != 0);
    LFQ_CHECK(LockFreeQueueRefusedWhileHeld(owner, [&]() { return queue.tryPush(99, true, false); },
        "REGISTRATION_PROGRESS"));
    LFQ_CHECK(queue.empty());
    LFQ_CHECK(queue.tryPush(100, true, false) == LockFreeQueueSuccess);
    int32_t value = -1;
    return queue.pop(&value) && value == 100 && queue.empty();
}

bool LockFreeQueueTests::cacheResourceProgress()
{
    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 128, 128, 0, 2));
    LockFreeQueueProducer<int32_t> owner, writer;
    LFQ_CHECK(queue.tryAcquireProducer(owner) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryAcquireProducer(writer) == LockFreeQueueSuccess);
    LFQ_CHECK(owner.tryPush(0, true, false) == LockFreeQueueSuccess);
    for (int32_t index = 1; index <= 111; ++index)
    {
        LFQ_CHECK(writer.tryPush(index, true, false) == LockFreeQueueSuccess);
    }
    LFQ_CHECK(writer.tryPush(112) == LockFreeQueueCapacityLimit);
    LFQ_CHECK(LockFreeQueueRefusedWhileHeld(owner, [&]() { return writer.tryPush(112, true, false); },
        "CACHE_RESOURCE_PROGRESS"));
    // 唯一释放的资源是另一登记的缓存，原写者无需先解绑或等待出队。
    LFQ_CHECK(writer.tryPush(112, true, false) == LockFreeQueueSuccess);
    writer.release();
    for (int32_t index = 0; index <= 112; ++index)
    {
        int32_t value = -1;
        LFQ_CHECK(queue.pop(&value) && value == index);
    }
    LFQ_CHECK(queue.empty());
    LFQ_CHECK(queue.tryPush(112, true, false) == LockFreeQueueSuccess);
    int32_t value = -1;
    return queue.pop(&value) && value == 112 && queue.empty();
}

bool LockFreeQueueTests::busyContract()
{
    // Restore fault controls even when a check fails or thread creation throws.
    LockFreeQueueTestFaultScope faultScope;
    LFQ_CHECK(LockFreeQueueBusy == LockFreeQueueTemporaryUnavailable && LockFreeQueueBusy == 5);
    LockFreeQueueArena<int32_t> uninitialized;
    for (size_t mode = 0; mode < 2; ++mode)
    {
        LockFreeQueueResult status = LockFreeQueueSuccess;
        LFQ_CHECK(uninitialized.enter(mode != 0, &status) == nullptr && status == LockFreeQueueNotInitialized);
    }
    // 每次从未借出的对象开始检查拒绝副作用，失败提前返回时仍由队列先析构。
    LockFreeQueueEntry<int32_t> contended[32], full[10];
    LockFreeQueue<int32_t> queue(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 64;
    config.maximumCapacity = 64;
    config.maximumProducers = 1;
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess);
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueInvalidState);
    LFQ_CHECK(queue.configureEntryOnly(true) == LockFreeQueueInvalidState);
    LFQ_CHECK(queue.configureProducerCounters(true) == LockFreeQueueInvalidState);
    LFQ_CHECK(queue.configureCancelableReservations(true) == LockFreeQueueInvalidState);

    // 故意跳过一次登记 CAS；不改原子值，不把竞争失败模拟成容量不足。
    LockFreeQueueProducer<int32_t> producer, extra;
    LockFreeQueueTestControl::m_failPoint.store(31);
    LockFreeQueueTestControl::m_transientFailures.store(1);
    LFQ_CHECK(queue.tryAcquireProducer(producer) == LockFreeQueueBusy && !producer.attached());
    for (size_t mode = 0; mode < 4; ++mode)
    {
        const bool retry = (mode & 1) != 0;
        LockFreeQueueTestControl::m_transientFailures.store(1);
        const LockFreeQueueResult result = queue.tryAcquireProducer(producer, retry, (mode & 2) != 0);
        LFQ_CHECK(result == (retry ? LockFreeQueueSuccess : LockFreeQueueBusy) &&
            producer.attached() == retry && queue.poolStatistics().activeProducers == (retry ? 1u : 0u) &&
            LockFreeQueueTestControl::m_transientFailures.load() == 0);
        producer.release();
        LFQ_CHECK(!producer.attached() && queue.poolStatistics().activeProducers == 0);
    }
    LockFreeQueueTestControl::m_failPoint.store(0);
    LFQ_CHECK(queue.tryAcquireProducer(producer) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.tryAcquireProducer(producer) == LockFreeQueueInvalidState);
    LFQ_CHECK(queue.tryAcquireProducer(extra) == LockFreeQueueCapacityLimit && !extra.attached());
    LFQ_CHECK(queue.tryPush(1) == LockFreeQueueCapacityLimit);
    LFQ_CHECK(queue.tryPush(1, true, false) == LockFreeQueueCapacityLimit);
    LFQ_CHECK(queue.empty() && queue.poolStatistics().reusableFreeCapacity == 63);
    producer.release();

    for (int32_t point = 31; point <= 32; ++point)
    {
        LFQ_CHECK(configure(queue, 64, 64, 0, 1));
        LockFreeQueueTestControl::m_failPoint.store(point);
        LockFreeQueueTestControl::m_transientFailures.store(1);
        LFQ_CHECK(queue.tryPush(1) == LockFreeQueueBusy && queue.empty());
        LockFreeQueueTestControl::m_transientFailures.store(1);
        LFQ_CHECK(queue.tryPush(1, false, true) == LockFreeQueueBusy && queue.empty());
        LockFreeQueueTestControl::m_transientFailures.store(1025);
        LFQ_CHECK(queue.tryPush(2, true, false) == LockFreeQueueSuccess);
        LFQ_CHECK(LockFreeQueueTestControl::m_transientFailures.load() == 0);
        LockFreeQueueTestControl::m_failPoint.store(0);
        int32_t value = -1;
        LFQ_CHECK(queue.pop(&value) && value == 2 && queue.empty());
    }

    LFQ_CHECK(configure(queue, 64, 64, 0, 1));
    LFQ_CHECK(queue.tryAcquireProducer(producer) == LockFreeQueueSuccess);
    LockFreeQueueTestControl::m_failPoint.store(32);
    LockFreeQueueTestControl::m_transientFailures.store(1);
    LFQ_CHECK(producer.tryPush(3) == LockFreeQueueBusy && queue.empty());
    LockFreeQueueTestControl::m_transientFailures.store(1025);
    LFQ_CHECK(producer.tryPush(4, true, false) == LockFreeQueueSuccess);
    LFQ_CHECK(LockFreeQueueTestControl::m_transientFailures.load() == 0);
    LockFreeQueueTestControl::m_failPoint.store(0);
    int32_t value = -1;
    LFQ_CHECK(queue.pop(&value) && value == 4 && queue.empty());
    producer.release();

    // Fence 和外部 Entry 的 try 包装必须保留真实 CAS 失败，不伪装满池。
    for (size_t test = 0; test < 32; ++test)
    {
        LFQ_CHECK(configure(queue, 64, 64, 0, 1));
        const size_t mode = test % 8;
        const bool contention = (test & 8) != 0, capacity = (test & 16) != 0;
        const bool attached = mode == 2 || mode == 3 || mode >= 6;
        if (attached)
        {
            LFQ_CHECK(queue.tryAcquireProducer(producer) == LockFreeQueueSuccess);
        }
        LockFreeQueueEntry<int32_t>& entry = contended[test];
        entry.m_value = 6;
        /** Submit through the captured try variant while the queue, entry and lease remain live
        @return Exact library result; unknown mode returns InvalidConfiguration
        */
        auto submit = [&]() -> LockFreeQueueResult {
            switch (mode)
            {
            case 0: return queue.tryPush(6, contention, capacity);
            case 1: return queue.tryPushAndFence(6, contention, capacity);
            case 2: return producer.tryPush(6, contention, capacity);
            case 3: return producer.tryPushAndFence(6, contention, capacity);
            case 4: return queue.tryPushEntry(entry, contention, capacity);
            case 5: return queue.tryPushEntryAndFence(entry, contention, capacity);
            case 6: return producer.tryPushEntry(entry, contention, capacity);
            case 7: return producer.tryPushEntryAndFence(entry, contention, capacity);
            default: return LockFreeQueueInvalidConfiguration;
            }
        };
        LockFreeQueueTestControl::m_failPoint.store(32);
        LockFreeQueueTestControl::m_transientFailures.store(1);
        s_publicationTrace = 0;
        LFQ_CHECK(submit() == (contention ? LockFreeQueueSuccess : LockFreeQueueBusy));
        LFQ_CHECK(LockFreeQueueTestControl::m_transientFailures.load() == 0);
        LockFreeQueueTestControl::m_failPoint.store(0);
        if (!contention)
        {
            LFQ_CHECK(queue.empty() && entry.m_cookie == 0 && entry.m_owner == nullptr && s_publicationTrace == 0);
            LFQ_CHECK(submit() == LockFreeQueueSuccess);
        }
        LFQ_CHECK(s_publicationTrace == ((mode & 1) ? 6u : 1u) && queue.size() == 1);
        LFQ_CHECK(queue.pop(&value) && value == 6 && queue.empty());
        producer.release();
    }

    // 所有入队形式均检查真正的满池拒绝、无提交副作用及消费后的恢复。
    for (size_t mode = 0; mode < 10; ++mode)
    {
        LFQ_CHECK(configure(queue, 2, 2, 0, 2));
        const bool attached = (mode >= 3 && mode <= 5) || mode >= 8;
        if (attached)
        {
            LFQ_CHECK(queue.tryAcquireProducer(producer) == LockFreeQueueSuccess);
        }
        LFQ_CHECK((attached ? producer.tryPush(7, true, false) : queue.tryPush(7, true, false)) == LockFreeQueueSuccess);
        LockFreeQueueEntry<int32_t>& entry = full[mode];
        entry.m_value = 8;
        /** Attempt the captured full-pool variant with capacity waiting disabled
        @return Exact library result for this attempt; no caller-side retry
        */
        auto submit = [&]() -> LockFreeQueueResult {
            switch (mode)
            {
            case 0: return queue.tryPush(8, true, false);
            case 1: return queue.tryPush(8);
            case 2: return queue.tryPushAndFence(8);
            case 3: return producer.tryPush(8, true, false);
            case 4: return producer.tryPush(8);
            case 5: return producer.tryPushAndFence(8);
            case 6: return queue.tryPushEntry(entry);
            case 7: return queue.tryPushEntryAndFence(entry);
            case 8: return producer.tryPushEntry(entry);
            case 9: return producer.tryPushEntryAndFence(entry);
            default: return LockFreeQueueInvalidConfiguration;
            }
        };
        size_t policyCalls = 0;
        LFQ_CHECK(queue.setGrowPolicy([&](const LockFreeQueueGrowContext&) -> size_t {
            ++policyCalls;
            if ((mode & 1) != 0) { throw std::runtime_error("full pool policy must not run"); }
            return 0;
        }) == LockFreeQueueSuccess);
        s_publicationTrace = 0;
        LFQ_CHECK(submit() == LockFreeQueueCapacityLimit && queue.size() == 1 && policyCalls == 0);
        LFQ_CHECK(s_publicationTrace == 0);
        LFQ_CHECK(queue.pop(&value) && value == 7 && queue.empty());
        LFQ_CHECK(submit() == LockFreeQueueSuccess);
        const bool fenced = mode == 2 || mode == 5 || mode == 7 || mode == 9;
        LFQ_CHECK(s_publicationTrace == (fenced ? 6u : 1u));
        LFQ_CHECK(queue.pop(&value) && value == 8 && queue.empty());
        LFQ_CHECK(queue.setGrowPolicy(LockFreeQueueGrowPolicy()) == LockFreeQueueSuccess);
        producer.release();
    }
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    // A forced CAS failure must never become a successful 1->1 lease CAS or
    // claim another producer's bitmap bits when the observed word changes.
    for (int32_t point = 31; point <= 32; ++point)
    {
        LockFreeQueueTestControl::m_failPoint.store(point);
        LockFreeQueueTestControl::m_transientFailures.store(1025);
        const bool valid = mpsc(4, 2000, true);
        const int32_t remaining = LockFreeQueueTestControl::m_transientFailures.load();
        LockFreeQueueTestControl::m_failPoint.store(0);
        LockFreeQueueTestControl::m_transientFailures.store(0);
        std::cout << "CONCURRENT_CAS_FAILURE point=" << point << " items=8000 remaining=" << remaining
                  << " valid=" << valid << std::endl;
        LFQ_CHECK(valid && remaining == 0);
    }
#endif
    std::cout << "BUSY_CONTRACT cas_sites=2 retries=1025 try_variants=8 full_variants=10 valid=1" << std::endl;
    return true;
}

/** 分离首次提交、多人交付及消费者空闲后的预算变化，固定时钟避免依赖线程调度速度
@return 成功份额让步与周期预算分别符合预期时返回 true
*/
static bool LockFreeQueueCheckShareYields()
{
    // 此载荷类型只用于本项，避免复用其他用例的本地采样记录。
    LockFreeQueue<int16_t> queue(false);
    LockFreeQueuePoolConfig pool;
    pool.initialCapacity = 256;
    pool.maximumCapacity = 256;
    LFQ_CHECK(queue.configurePool(pool) == LockFreeQueueSuccess &&
        queue.configureConsumerYieldInterval(256) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess);
    LockFreeQueueTestControl::m_clock.store(512);
    for (int16_t value = 0; value < 128; ++value)
    {
        LFQ_CHECK(queue.tryPush(value) == LockFreeQueueSuccess);
        LFQ_CHECK(LockFreeQueueTestControl::m_shareYields.load() == 1);
    }
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    bool submitted = false;
    std::thread other([&]() { submitted = queue.tryPush(128) == LockFreeQueueSuccess; });
    other.join();
    LFQ_CHECK(submitted && LockFreeQueueTestControl::m_shareYields.load() == 2);
    LFQ_CHECK(queue.push(129) && LockFreeQueueTestControl::m_shareYields.load() == 3);
    const int16_t sent = 130;
#else
    const int16_t sent = 128;
#endif
    LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 0);
    for (int16_t i = 1; i <= 768; ++i)
    {
        if (i == 257)
        {
            LockFreeQueueTestControl::m_clock.store(1024);
        }
        if (i == 385)
        {
            LockFreeQueueTestControl::m_clock.store(1536);
        }
        int16_t output = -1;
        const bool popped = queue.pop(&output);
        LFQ_CHECK(i <= sent ? popped && output == i - 1 : !popped);
        // 256 时检测到多人，384 时前片仍有效，512 时已过期，下一次应恢复至 768。
        const size_t extra = sent == 130 && i >= 384 ? 1 : 0;
        LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == static_cast<size_t>(i / 256) + extra);
    }
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    // 恢复刚才两位生产者最后一次取样的片号，继续第一位的第 130 次提交。
    // 第二位只交付过一次。第一位在 129 时领先量为零，随后每 128 次增加一。
    LockFreeQueueTestControl::m_clock.store(512);
    LockFreeQueueTestControl::m_scheduleSleeps.store(0);
    const size_t firstPause = 129 + 1025 * 128;
    for (size_t n = 130; n <= firstPause + 256; ++n)
    {
        const int16_t input = static_cast<int16_t>(n % 32768);
        int16_t output = -1;
        LFQ_CHECK(queue.tryPush(input, true, false) == LockFreeQueueSuccess && queue.pop(&output) && output == input);
        // 达到 1024 不休眠，超过时仅休眠一次。无人跟进，冷却后不应立即再次休眠。
        LFQ_CHECK(LockFreeQueueTestControl::m_scheduleSleeps.load() == (n < firstPause ? 0u : 1u));
    }
#endif
    LockFreeQueueTestControl::reset();
    return queue.empty();
}

bool LockFreeQueueTests::cooperativeProgress()
{
    LFQ_CHECK(LockFreeQueueCheckShareYields());
    LockFreeQueueProgress progress;
    progress.begin(true);
    for (size_t i = 0; i < 4095; ++i)
    {
        progress.advance();
    }
    LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 0);
    progress.advance();
    LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 1);
    for (size_t i = 0; i < 1025; ++i)
    {
        LFQ_CHECK(progress.retry());
    }
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    LFQ_CHECK(LockFreeQueueTestControl::m_scheduleSleeps.load() == 4);
    LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 61);
#else
    // 每 256 次竞争的休眠在单线程 Wasm 上退化为让步，另计前面的一次操作让步。
    LFQ_CHECK(LockFreeQueueTestControl::m_scheduleSleeps.load() == 0);
    LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 65);
#endif
    LFQ_CHECK(!progress.interrupted());
    progress.begin(false);
    LFQ_CHECK(!progress.retry() && progress.interrupted());
    progress.resume();
    LFQ_CHECK(!progress.interrupted());
    progress.begin(false);
    LFQ_CHECK(progress.retry(2) && progress.retry(2) && !progress.retry(2) && progress.interrupted());

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    // 发布休眠和第 256 次竞争退避重叠，只允许休眠一次。下一次普通发布休眠仍须有效。
    progress.begin(true);
    LockFreeQueueTestControl::m_scheduleSleeps.store(0);
    for (size_t i = 1; i < 256; ++i)
    {
        LFQ_CHECK(progress.retry());
    }
    LFQ_CHECK(progress.retry(64, true) && LockFreeQueueTestControl::m_scheduleSleeps.load() == 1);
    LFQ_CHECK(progress.retry(64, true) && LockFreeQueueTestControl::m_scheduleSleeps.load() == 2);
    // A failing scheduler must not escape a normal contention retry or corrupt its state.
    LockFreeQueueTestControl::m_failPoint.store(1001);
    LockFreeQueueTestControl::m_scheduleSleeps.store(0);
    LockFreeQueueTestControl::m_scheduleYields.store(0);
    progress.begin(true);
    for (size_t i = 0; i < 256; ++i)
    {
        LFQ_CHECK(progress.retry());
    }
    LFQ_CHECK(LockFreeQueueTestControl::m_scheduleSleeps.load() == 1 && !progress.interrupted());
    // 15 次周期让步加 1 次休眠异常回退。
    LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 16);
    uint32_t capacityRetries = 4096;
    LFQ_CHECK(!LockFreeQueueProgress::waitCapacity(capacityRetries, 4096, 1) && capacityRetries == 4096);
    LockFreeQueueTestControl::m_failPoint.store(0);
    LFQ_CHECK(progress.retry());
#endif
    const LockFreeQueueError unknown(static_cast<LockFreeQueueResult>(15));
    const LockFreeQueueError success(LockFreeQueueSuccess);
    LFQ_CHECK(unknown.status() == static_cast<LockFreeQueueResult>(15) && success.status() == LockFreeQueueSuccess);
    LFQ_CHECK(std::string(unknown.what()) == "LockFreeQueue: unknown result" &&
        std::string(success.what()) == "LockFreeQueue: success");
    for (int32_t code = LockFreeQueueCapacityLimit; code <= LockFreeQueueInvalidState; ++code)
    {
        const LockFreeQueueError failure(static_cast<LockFreeQueueResult>(code));
        LFQ_CHECK(failure.status() == code && failure.what() != nullptr && *failure.what() &&
            std::string(failure.what()) != unknown.what() && std::string(failure.what()) != success.what());
    }

    // 满池提示只缩短本轮预算，不推迟更早的让步点，也不改下一轮的配置。
    LockFreeQueueProgress pressure;
    pressure.configureInterval(512);
    LockFreeQueueTestControl::m_scheduleYields.store(0);
    pressure.noteCapacityPressure();
    pressure.advance(15);
    pressure.noteCapacityPressure();
    LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 0);
    pressure.advance();
    pressure.advance(511);
    LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 1);
    pressure.advance();
    pressure.configureInterval(3);
    pressure.noteCapacityPressure();
    pressure.advance(2);
    LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 2);
    pressure.advance();
    LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 3);

    // 一个业务槽，先单登记，再增加一个。满池不等于 Busy，腾出额度后仍由原线程提交。
    for (size_t scenario = 1; scenario <= 3; ++scenario)
    {
        LockFreeQueue<int32_t> small(false);
        LFQ_CHECK(configure(small, 2, 2, 0, 2));
        LockFreeQueueProducer<int32_t> owner, second;
        LFQ_CHECK(small.tryAcquireProducer(owner) == LockFreeQueueSuccess);
        if (scenario > 1)
        {
            LFQ_CHECK(small.tryAcquireProducer(second) == LockFreeQueueSuccess);
            if (scenario == 3)
            {
                // 同一代曾使用过两个登记槽。释放第二个登记后仍保留高水位。
                second.release();
                LFQ_CHECK(small.poolStatistics().activeProducers == 1);
            }
        }
        const size_t pressureEnabled = scenario > 1 ? 1 : 0;
        LockFreeQueueProducer<int32_t>& writer = scenario == 2 ? second : owner;
        LFQ_CHECK(owner.tryPush(11) == LockFreeQueueSuccess);
        LockFreeQueueTestControl::m_scheduleYields.store(0);
        for (size_t i = 0; i < 128; ++i)
        {
            LFQ_CHECK(writer.tryPush(22) == LockFreeQueueCapacityLimit);
            // 首次失败只收紧预算。之后每 16 次操作让步一次，单登记维持默认预算。
            LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == pressureEnabled * (i / 16));
        }
        int32_t payload = 0;
        LFQ_CHECK(small.pop(&payload) && payload == 11);
        LFQ_CHECK(writer.tryPush(22) == LockFreeQueueSuccess);
        LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == pressureEnabled * 8);
        LFQ_CHECK(small.pop(&payload) && payload == 22 && small.empty());
    }

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    // 每次读归还数后都先消费再补一项。跨时刻的两次空闲快照均为零，实际始终有空位。
    {
        std::atomic<size_t> growthCalls(0);
        LockFreeQueue<int32_t> pool(false);
        LFQ_CHECK(configure(pool, 4, 8, 0, 2));
        // 未使用的增长上下文只用于匹配策略签名。记录意外调用，若被调用则申请一个节点。
        LFQ_CHECK(pool.setGrowPolicy([&](const LockFreeQueueGrowContext&) -> size_t {
            growthCalls.fetch_add(1);
            return 1;
        }) == LockFreeQueueSuccess);
        LockFreeQueueProducer<int32_t> owner, writer;
        LFQ_CHECK(pool.tryAcquireProducer(owner) == LockFreeQueueSuccess);
        LFQ_CHECK(pool.tryAcquireProducer(writer) == LockFreeQueueSuccess);
        LFQ_CHECK(owner.tryPush(11) == LockFreeQueueSuccess && owner.tryPush(22) == LockFreeQueueSuccess);
        LockFreeQueueTestControl::reset();
        LockFreeQueueTestControl::m_pausePoint.store(61);
        LockFreeQueueResult status = LockFreeQueueNotInitialized;
        LockFreeQueueTestThreads workers;
        workers.m_threads.emplace_back([&]()
        {
            g_lockFreeQueueTestLane = 1;
            status = writer.tryPush(55);
        });
        int32_t value = 0;
        bool valid = LockFreeQueueTestControl::waitReached() && pool.pop(&value) && value == 11 &&
            owner.tryPush(33) == LockFreeQueueSuccess;
        LockFreeQueueTestControl::m_secondPause.store(true);
        LockFreeQueueTestControl::m_release.store(true);
        valid = valid && LockFreeQueueTestControl::waitReached(true) && pool.pop(&value) && value == 22 &&
            owner.tryPush(44) == LockFreeQueueSuccess;
        LockFreeQueueTestControl::m_secondRelease.store(true);
        workers.join();
        LFQ_CHECK(valid && !LockFreeQueueTestControl::m_timedOut.load() && status == LockFreeQueueSuccess);
        LFQ_CHECK(growthCalls.load() == 0 && pool.poolStatistics().currentCapacity == 4);
        LFQ_CHECK(pool.pop(&value) && value == 33 && pool.pop(&value) && value == 44);
        LFQ_CHECK(pool.pop(&value) && value == 55 && pool.empty());
        LockFreeQueueTestControl::reset();
    }
    // 先让申请者在共享领取和缓存回收都失败之后暂停。分别让复查取得额度和被其他生产者抢先。
    for (size_t refill = 0; refill < 2; ++refill)
    {
        LockFreeQueue<int32_t> pool(false);
        LFQ_CHECK(configure(pool, 2, 2, 0, 2));
        LockFreeQueueProducer<int32_t> owner, writer;
        LFQ_CHECK(pool.tryAcquireProducer(owner) == LockFreeQueueSuccess);
        LFQ_CHECK(pool.tryAcquireProducer(writer) == LockFreeQueueSuccess);
        LFQ_CHECK(owner.tryPush(11) == LockFreeQueueSuccess);
        LockFreeQueueTestControl::reset();
        if (refill != 0)
        {
            // 第一次遇满收紧至 16，随后 14 次操作和下方线程入口各计一次，复查时恰好剩 1。
            for (size_t i = 0; i < 15; ++i)
            {
                LFQ_CHECK(writer.tryPush(22) == LockFreeQueueCapacityLimit);
            }
            LockFreeQueueTestControl::m_secondPause.store(true);
        }
        LockFreeQueueTestControl::m_pausePoint.store(57);
        uint32_t publication = 0;
        LockFreeQueueResult status = LockFreeQueueNotInitialized;
        LockFreeQueueTestThreads workers;
        workers.m_threads.emplace_back([&]()
        {
            g_lockFreeQueueTestLane = 1;
            LockFreeQueueTestControl::takePublicationTrace();
            status = writer.tryPush(22);
            publication = LockFreeQueueTestControl::takePublicationTrace();
        });
        int32_t value = 0;
        bool valid = LockFreeQueueTestControl::waitReached() && pool.pop(&value) && value == 11;
        LockFreeQueueTestControl::m_release.store(true);
        if (refill != 0 && valid)
        {
            // 已读取归还计数，此时另一个生产者占用、消费、再占用唯一额度。
            valid = LockFreeQueueTestControl::waitReached(true) &&
                owner.tryPush(33) == LockFreeQueueSuccess && pool.pop(&value) && value == 33 &&
                owner.tryPush(44) == LockFreeQueueSuccess;
        }
        LockFreeQueueTestControl::m_secondRelease.store(true);
        workers.join();
        LFQ_CHECK(valid && !LockFreeQueueTestControl::m_timedOut.load());
        LFQ_CHECK(status == (refill ? LockFreeQueueCapacityLimit : LockFreeQueueSuccess));
        LFQ_CHECK(publication == (refill ? 0u : 1u));
        LFQ_CHECK(pool.pop(&value) && value == (refill ? 44 : 22) && pool.empty());
        // 复查成功也保留首次遇满的预算。若在复查中已让步，接下来的 16 次不应再额外让步。
        LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == refill);
        for (int32_t item = 1; item <= 16; ++item)
        {
            LFQ_CHECK(writer.tryPush(item) == LockFreeQueueSuccess && pool.pop(&value) && value == item);
            LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == (item == 16 ? 1u : refill));
        }
    }
    LockFreeQueueTestControl::reset();
#endif

    // 固定 EntryOnly 的额度也要触发让步。重新初始化后，前一代的多登记历史不再生效。
    {
        LockFreeQueueEntry<int32_t> first(11), pending(22);
        LockFreeQueue<int32_t> pool(false);
        LFQ_CHECK(pool.configureEntryOnly(true) == LockFreeQueueSuccess);
        LFQ_CHECK(configure(pool, 2, 2, 0, 2));
        for (size_t generation = 0; generation < 2; ++generation)
        {
            if (generation != 0)
            {
                LFQ_CHECK(pool.tryInit() == LockFreeQueueSuccess);
            }
            LockFreeQueueProducer<int32_t> owner, other;
            LFQ_CHECK(pool.tryAcquireProducer(owner) == LockFreeQueueSuccess);
            if (generation == 0)
            {
                LFQ_CHECK(pool.tryAcquireProducer(other) == LockFreeQueueSuccess);
            }
            LFQ_CHECK(owner.tryPushEntry(first) == LockFreeQueueSuccess);
            LockFreeQueueTestControl::m_scheduleYields.store(0);
            for (size_t i = 0; i < 17; ++i)
            {
                LFQ_CHECK(owner.tryPushEntry(pending) == LockFreeQueueCapacityLimit);
            }
            LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == (generation == 0 ? 1u : 0u));
            LockFreeQueueEntry<int32_t>* out = nullptr;
            size_t copied = 0;
            LFQ_CHECK(pool.probeReadyEntrySpan(&out, 1, copied) && copied == 1 && out == &first && pool.empty());
        }
    }

    // 第 128 次重试同时达到容量退避点与登记预算。用休眠故障精确终止满池等待。
    {
        LockFreeQueue<int32_t> bounded(false);
        LFQ_CHECK(bounded.configureCapacityWait(128, 1) == LockFreeQueueSuccess);
        LFQ_CHECK(configure(bounded, 2, 2, 0, 2));
        LockFreeQueueProducer<int32_t> owner, waiting;
        LFQ_CHECK(bounded.tryAcquireProducer(owner) == LockFreeQueueSuccess);
        LFQ_CHECK(bounded.tryAcquireProducer(waiting) == LockFreeQueueSuccess);
        LFQ_CHECK(owner.tryPush(11) == LockFreeQueueSuccess);
        LockFreeQueueTestControl::m_scheduleYields.store(0);
        LockFreeQueueTestControl::m_failPoint.store(1001);
        const LockFreeQueueResult status = waiting.tryPush(22, true, true);
        LockFreeQueueTestControl::m_failPoint.store(0);
        LFQ_CHECK(status == LockFreeQueueResourceUnavailable);
        LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 8);
        int32_t payload = 0;
        LFQ_CHECK(bounded.pop(&payload) && payload == 11 && bounded.empty());
    }

    // 两次休眠请求之间只完成一次容量重试。Entry 与值路径都要结算预算且不重复让步。
    {
        LockFreeQueueEntry<int32_t> original(11), pending(22);
        LockFreeQueue<int32_t> bounded(false);
        LockFreeQueuePoolConfig pool;
        pool.initialCapacity = 2;
        pool.maximumCapacity = 2;
        pool.maximumProducers = 1;
        pool.producerYieldInterval = 1;
        LFQ_CHECK(bounded.configurePool(pool) == LockFreeQueueSuccess);
        LFQ_CHECK(bounded.configureCapacityWait(0, 1) == LockFreeQueueSuccess);
        LFQ_CHECK(bounded.tryInit() == LockFreeQueueSuccess);
        LFQ_CHECK(bounded.tryPushEntry(original) == LockFreeQueueSuccess);
        LockFreeQueueTestControl::m_scheduleYields.store(0);
        LockFreeQueueTestControl::m_scheduleSleeps.store(0);
        LockFreeQueueTestControl::m_failPoint.store(1003);
        const LockFreeQueueResult status = bounded.tryPushEntry(pending, true, true);
        LockFreeQueueTestControl::m_failPoint.store(0);
        LFQ_CHECK(status == LockFreeQueueResourceUnavailable && LockFreeQueueTestControl::m_scheduleYields.load() == 1);
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
        LFQ_CHECK(LockFreeQueueTestControl::m_scheduleSleeps.load() == 0);
#else
        LFQ_CHECK(LockFreeQueueTestControl::m_scheduleSleeps.load() == 2);
#endif
        int32_t payload = 0;
        LFQ_CHECK(bounded.pop(&payload) && payload == 11 && bounded.empty());
    }

    // 先对齐线程的登记拒绝计数，确保第 1024 次拒绝与第 1008 次容量退避重合。
    {
        LockFreeQueue<int32_t> queue(false);
        LFQ_CHECK(queue.configureCapacityWait(1008, 1) == LockFreeQueueSuccess);
        LFQ_CHECK(configure(queue, 2, 2, 0, 1));
        LockFreeQueueProducer<int32_t> holder, rejected;
        LFQ_CHECK(queue.tryAcquireProducer(holder) == LockFreeQueueSuccess);
        LockFreeQueueTestControl::m_scheduleYields.store(0);
        for (size_t i = 0; i < 1024 && !LockFreeQueueTestControl::m_scheduleYields.load(); ++i)
        {
            LFQ_CHECK(queue.tryAcquireProducer(rejected) == LockFreeQueueCapacityLimit);
        }
        LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 1);
        for (size_t i = 0; i < 15; ++i)
        {
            LFQ_CHECK(queue.tryAcquireProducer(rejected) == LockFreeQueueCapacityLimit);
        }
        LockFreeQueueTestControl::m_scheduleYields.store(0);
        LockFreeQueueTestControl::m_failPoint.store(1001);
        const LockFreeQueueResult status = queue.tryAcquireProducer(rejected, true, true);
        LockFreeQueueTestControl::m_failPoint.store(0);
        LFQ_CHECK(status == LockFreeQueueResourceUnavailable && !rejected.attached());
        LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 63);
    }

    // Independent accumulated-count oracle, including zero and narrowing boundaries.
    LockFreeQueueProgress mixed;
    const size_t counts[] = {0, 1, 2, 63, 64, 255, 256, 4094, 4095, 4096, 4097, SIZE_MAX};
    size_t accumulated = 0, expectedYields = 0;
    LockFreeQueueTestControl::m_scheduleYields.store(0);
    for (size_t index = 0; index != 1024; ++index)
    {
        const size_t count = counts[(index * 7) % (sizeof(counts) / sizeof(counts[0]))];
        mixed.begin((index & 1) != 0);
        if (count >= 4096 || accumulated + count >= 4096)
        {
            accumulated = 0;
            ++expectedYields;
        }
        else
        {
            accumulated += count;
        }
        if (count == 1 && (index & 16) != 0)
        {
            mixed.advance();
        }
        else
        {
            mixed.advance(count);
        }
        LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == expectedYields);
    }
    std::cout << "PROGRESS_BUDGET mixed_calls=1024 yields=" << expectedYields << " valid=1" << std::endl;

    LockFreeQueue<int32_t> queue(false);
    LFQ_CHECK(configure(queue, 8193, 8193, 0, 4));
    std::cout << "PROGRESS_STAGE initialized" << std::endl;
    LockFreeQueueTestControl::m_scheduleYields.store(0);
    for (int32_t i = 0; i < 4096; ++i)
    {
        LFQ_CHECK(queue.tryPush(i, true, false) == LockFreeQueueSuccess);
    }
    const size_t producerYields = LockFreeQueueTestControl::m_scheduleYields.load();
    LFQ_CHECK(producerYields != 0);
    std::cout << "PROGRESS_STAGE pushed" << std::endl;
    LockFreeQueueTestControl::m_scheduleYields.store(0);
    for (int32_t i = 0; i < 4096; ++i)
    {
        int32_t value = -1;
        LFQ_CHECK(queue.pop(&value) && value == i);
    }
    const size_t consumerYields = LockFreeQueueTestControl::m_scheduleYields.load();
    LFQ_CHECK(consumerYields != 0);
    std::cout << "PROGRESS_STAGE popped" << std::endl;
    LockFreeQueueTestControl::m_scheduleYields.store(0);
    for (size_t i = 0; i < 16384; ++i)
    {
        LFQ_CHECK(!queue.pop(nullptr));
        LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == (i + 1) / 4096);
    }
    const size_t emptyYields = LockFreeQueueTestControl::m_scheduleYields.load();
    LFQ_CHECK(emptyYields == 4);
    std::cout << "PROGRESS_STAGE empty" << std::endl;
    LFQ_CHECK(configure(queue, 1, 8, 0, 4));
    std::cout << "PROGRESS_STAGE reconfigured" << std::endl;
    LockFreeQueueTestControl::m_failPoint.store(11);
    const LockFreeQueueResult allocation = queue.tryPush(7, true, false);
    LockFreeQueueTestControl::m_failPoint.store(0);
    LFQ_CHECK(allocation == LockFreeQueueAllocationFailure && queue.empty());
    std::cout << "PROGRESS_STAGE rejected" << std::endl;
    LFQ_CHECK(queue.tryPush(7, true, false) == LockFreeQueueSuccess && queue.pop(nullptr));
    // 布尔接口开启容量等待，但实际分配失败必须返回，且不得留下增长预留。
    for (int bound = 0; bound < 2; ++bound)
    {
        LFQ_CHECK(configure(queue, 1, 8, 0, 4));
        LockFreeQueueProducer<int32_t> writer;
        LFQ_CHECK(!bound || queue.tryAcquireProducer(writer) == LockFreeQueueSuccess);
        LockFreeQueueTestControl::m_failPoint.store(11);
        const bool accepted = bound ? writer.push(9) : queue.push(9);
        LockFreeQueueTestControl::m_failPoint.store(0);
        const auto snapshot = queue.poolStatistics();
        LFQ_CHECK(!accepted && queue.empty() && snapshot.currentCapacity == 1 &&
            snapshot.reservedCapacity == 0 && snapshot.successfulGrowCount == 0);
        LFQ_CHECK(bound ? writer.push(9) : queue.push(9));
        int32_t item = 0;
        LFQ_CHECK(queue.pop(&item) && item == 9 && !queue.pop(nullptr) && queue.empty());
    }
    std::cout << "PROGRESS_STAGE recovered" << std::endl;
    typedef LockFreeQueueArenaRecord<int32_t> ProgressRecord;
    LFQ_CHECK(sizeof(ProgressRecord) == (sizeof(void*) == 4 ? 64 : 128));
    LFQ_CHECK(offsetof(ProgressRecord, m_progress) + sizeof(LockFreeQueueProgress) <= 32);
    std::cout << "COOPERATIVE_PROGRESS producer_yields=" << producerYields
              << " consumer_yields=" << consumerYields << " empty_yields=" << emptyYields
              << " record_bytes=" << sizeof(LockFreeQueueArenaRecord<int32_t>) << std::endl;
    return true;
}

bool LockFreeQueueTests::configuration()
{
    // Both live queues must keep their own copy when the caller reuses its config.
    size_t notifications = 0, addedCapacity = 0;
    uint64_t lastGrowth = 0;
    LockFreeQueue<int32_t> fixed(false), growing(false);
    LockFreeQueuePoolConfig limits;
    limits.initialCapacity = 2;
    limits.maximumCapacity = 2;
    limits.maximumProducers = 1;
    LFQ_CHECK(fixed.configurePool(limits) == LockFreeQueueSuccess);
    limits.maximumCapacity = 4;
    limits.m_onGrowth = [&](size_t amount, uint64_t serial)
    {
        ++notifications;
        addedCapacity += amount;
        lastGrowth = serial;
    };
    LFQ_CHECK(growing.configurePool(limits) == LockFreeQueueSuccess);
    limits.m_onGrowth = nullptr;
    limits.maximumCapacity = 1;
    LFQ_CHECK(growing.configurePool(limits) == LockFreeQueueInvalidConfiguration);
    for (size_t generation = 0; generation < 2; ++generation)
    {
        notifications = addedCapacity = 0;
        lastGrowth = 0;
        LFQ_CHECK(fixed.tryInit() == LockFreeQueueSuccess && growing.tryInit() == LockFreeQueueSuccess);
        LFQ_CHECK(notifications == 0);
        LFQ_CHECK(fixed.tryPush(10) == LockFreeQueueSuccess && fixed.tryPush(11) == LockFreeQueueCapacityLimit);
        LFQ_CHECK(growing.tryPush(20) == LockFreeQueueSuccess && growing.tryPush(21) == LockFreeQueueSuccess);
        LFQ_CHECK(fixed.poolStatistics().currentCapacity == 2);
        int32_t value = 0;
        LFQ_CHECK(fixed.pop(&value) && value == 10 && fixed.empty());
        fixed.destroy();
        const size_t capacity = growing.poolStatistics().currentCapacity;
        LFQ_CHECK(capacity > 2 && capacity <= 4 && notifications == 1 &&
            addedCapacity == capacity - 2 && lastGrowth == growing.poolStatistics().successfulGrowCount);
        LFQ_CHECK(growing.pop(&value) && value == 20 && growing.pop(&value) && value == 21 && growing.empty());
        growing.destroy();
    }
    // Clear the notification, force growth again and verify the old callback stays detached.
    limits.maximumCapacity = 4;
    LFQ_CHECK(growing.configurePool(limits) == LockFreeQueueSuccess && growing.tryInit() == LockFreeQueueSuccess);
    LFQ_CHECK(growing.tryPush(30) == LockFreeQueueSuccess && growing.tryPush(31) == LockFreeQueueSuccess);
    LFQ_CHECK(growing.poolStatistics().successfulGrowCount == 1 && notifications == 1);
    int32_t deliveredValue = 0;
    LFQ_CHECK(growing.pop(&deliveredValue) && deliveredValue == 30 && growing.pop(&deliveredValue) &&
        deliveredValue == 31 && growing.empty());
    // Switch the same instance from a finite limit to -1, then restore its original limit.
    limits.maximumCapacity = -1;
    LFQ_CHECK(fixed.configurePool(limits) == LockFreeQueueSuccess && fixed.tryInit() == LockFreeQueueSuccess);
    for (int32_t i = 0; i < 64; ++i)
    {
        LFQ_CHECK(fixed.tryPush(i) == LockFreeQueueSuccess);
    }
    LFQ_CHECK(fixed.poolStatistics().currentCapacity >= 65);
    for (int32_t i = 0; i < 64; ++i)
    {
        int32_t received = -1;
        LFQ_CHECK(fixed.pop(&received) && received == i);
    }
    fixed.destroy();
    limits.maximumCapacity = 2;
    LFQ_CHECK(fixed.configurePool(limits) == LockFreeQueueSuccess && fixed.tryInit() == LockFreeQueueSuccess);
    LFQ_CHECK(fixed.poolStatistics().currentCapacity == 2 && fixed.tryPush(1) == LockFreeQueueSuccess);
    LFQ_CHECK(fixed.tryPush(2) == LockFreeQueueCapacityLimit);
    // 在 32 位平台上 65536 个 64KiB 值本身就超过寻址上限，外部池无须为它们预留空间。
    // 两种位宽都让最大额度超过本机能容纳的值节点数，实际只初始化 65536 个外部额度。
    {
        LockFreeQueuePoolConfig external;
        external.maximumProducers = 1;
        external.initialCapacity = 65536;
        external.maximumCapacity = static_cast<int64_t>(SIZE_MAX / sizeof(LockFreeQueueLargePayload)) + 1;
        std::unique_ptr<LockFreeQueueLargePayload> source(new LockFreeQueueLargePayload());
        std::unique_ptr<LockFreeQueueEntry<LockFreeQueueLargePayload>> item(new LockFreeQueueEntry<LockFreeQueueLargePayload>(*source));
        LockFreeQueue<LockFreeQueueLargePayload> large(false);
        LFQ_CHECK(large.configurePool(external) == LockFreeQueueInvalidConfiguration);
        LFQ_CHECK(large.configureEntryOnly(true) == LockFreeQueueSuccess);
        LFQ_CHECK(large.configurePool(external) == LockFreeQueueSuccess);
        LFQ_CHECK(large.configureEntryOnly(false) == LockFreeQueueInvalidConfiguration);
        LFQ_CHECK(large.tryInit() == LockFreeQueueSuccess);
        LFQ_CHECK(large.poolStatistics().reusableFreeCapacity == 65535);
        LockFreeQueueEntry<LockFreeQueueLargePayload>* got = nullptr;
        size_t delivered = 0;
        LFQ_CHECK(large.tryPushEntry(*item) == LockFreeQueueSuccess);
        LFQ_CHECK(large.popReadyEntryPrefix(&got, 1, delivered) && delivered == 1 && got == item.get());
        large.destroy();
        external.initialCapacity = 2;
        external.maximumCapacity = 2;
        LFQ_CHECK(large.configurePool(external) == LockFreeQueueSuccess &&
            large.configureEntryOnly(false) == LockFreeQueueSuccess && large.tryInit() == LockFreeQueueSuccess);
        LFQ_CHECK(large.poolStatistics().reusableFreeCapacity == 1);
        source->m_bytes[0] = 71;
        source->m_bytes[sizeof(LockFreeQueueLargePayload) - 1] = 96;
        LFQ_CHECK(large.tryPush(*source) == LockFreeQueueSuccess);
        source->m_bytes[0] = source->m_bytes[sizeof(LockFreeQueueLargePayload) - 1] = 0;
        LFQ_CHECK(large.pop(source.get()) && source->m_bytes[0] == 71 &&
            source->m_bytes[sizeof(LockFreeQueueLargePayload) - 1] == 96 && large.empty());
    }
    LockFreeQueueEntry<int32_t> entry(11);
    LockFreeQueue<int32_t> entries(false);
    LFQ_CHECK(entries.configureEntryOnly(true) == LockFreeQueueSuccess);
    for (size_t generation = 0; generation < 2; ++generation)
    {
        LFQ_CHECK(entries.tryPush(7) == LockFreeQueueNotInitialized);
        LFQ_CHECK(entries.tryPushAndFence(7, true, true) == LockFreeQueueNotInitialized);
        LFQ_CHECK(entries.tryPushEntry(entry) == LockFreeQueueNotInitialized);
        LockFreeQueueEntry<int32_t>* delivered = &entry;
        size_t count = SIZE_MAX;
        LFQ_CHECK(!entries.popReadyEntryPrefix(&delivered, 1, count) && count == 0 && delivered == &entry);
        count = SIZE_MAX;
        LFQ_CHECK(!entries.probeReadyEntryPrefix(&delivered, 1, count) && count == 0 && delivered == &entry);
        count = SIZE_MAX;
        LFQ_CHECK(!entries.probeReadyEntrySpan(&delivered, 1, count) && count == 0 && delivered == &entry);
        LFQ_CHECK(entries.tryInit() == LockFreeQueueSuccess);
        LFQ_CHECK(entries.tryPush(7) == LockFreeQueueInvalidConfiguration && entries.empty());
        LFQ_CHECK(!entries.push(7) && entries.tryPushAndFence(7) == LockFreeQueueInvalidConfiguration);
        LockFreeQueueProducer<int32_t> bound;
        LFQ_CHECK(entries.tryAcquireProducer(bound) == LockFreeQueueSuccess);
        LFQ_CHECK(!bound.push(7) && bound.tryPush(7) == LockFreeQueueInvalidConfiguration);
        LFQ_CHECK(bound.tryPushAndFence(7) == LockFreeQueueInvalidConfiguration && entries.empty());
        bound.release();
        LFQ_CHECK(entries.tryPushEntry(entry) == LockFreeQueueSuccess);
        delivered = nullptr;
        LFQ_CHECK(entries.probeReadyEntryPrefix(&delivered, 1, count) && count == 1 && delivered == &entry);
        entries.destroy();
    }
    // Reconfigure the same instance: a rejected live change must not switch its storage mode.
    LFQ_CHECK(entries.configureEntryOnly(false) == LockFreeQueueSuccess && entries.tryInit() == LockFreeQueueSuccess);
    LFQ_CHECK(entries.configureEntryOnly(true) == LockFreeQueueInvalidState);
    LFQ_CHECK(entries.tryPush(73) == LockFreeQueueSuccess);
    LockFreeQueueEntry<int32_t>* observed = nullptr;
    size_t observedCount = 7;
    LFQ_CHECK(!entries.probeReadyEntrySpan(&observed, 1, observedCount) && observedCount == 0);
    int32_t restoredValue = 0;
    LFQ_CHECK(entries.pop(&restoredValue) && restoredValue == 73 && entries.empty());
    // 外部项位于混合池队首时也不得通过专用地址接口消费。
    LFQ_CHECK(entries.tryPushEntry(entry) == LockFreeQueueSuccess && entries.tryPush(73) == LockFreeQueueSuccess);
    for (size_t variant = 0; variant < 3; ++variant)
    {
        observedCount = 7;
        const bool accepted = variant == 0 ? entries.popReadyEntryPrefix(&observed, 1, observedCount) :
            variant == 1 ? entries.probeReadyEntryPrefix(&observed, 1, observedCount) :
                entries.probeReadyEntrySpan(&observed, 1, observedCount);
        LFQ_CHECK(!accepted && observedCount == 0 && observed == nullptr && entries.size() == 2);
    }
    LFQ_CHECK(entries.pop(&restoredValue) && restoredValue == 11 &&
        entries.pop(&restoredValue) && restoredValue == 73 && entries.empty());
    size_t calls = 0;
    LockFreeQueue<int32_t> queue(false);
    LockFreeQueuePoolConfig config;
    LFQ_CHECK(config.initialCapacity == 64 && config.maximumCapacity == -1 && config.growThreshold == 0 &&
        config.maximumProducers == 1024 && config.producerYieldInterval == 4096 && !config.m_onGrowth);
    config.initialCapacity = 16;
    config.maximumCapacity = 16;
    size_t protection = 0;
    for (size_t slots = 1; slots <= 4; slots *= 4)
    {
        config.maximumProducers = slots;
        LFQ_CHECK(queue.configurePool(config) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess);
        const LockFreeQueuePoolStatistics state = queue.poolStatistics();
        LFQ_CHECK(state.blockCount == 1 && state.protectionBytes > protection && state.retainedBytes > state.protectionBytes);
        protection = state.protectionBytes;
        queue.destroy();
        LFQ_CHECK(queue.poolStatistics().blockCount == 0 && queue.poolStatistics().protectionBytes == 0);
    }
    config.maximumProducers = 1;
    // 单登记只推进一次到边界前，避免跨段推进的额外计费。最后一步必须由真实入队触发。
    const uint32_t yieldLimits[] = {1, 65535};
    for (size_t i = 0; i < 2; ++i)
    {
        config.producerYieldInterval = yieldLimits[i];
        LFQ_CHECK(queue.configurePool(config) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess);
        void* token = queue.testSeedRetiredProbe();
        LFQ_CHECK(token != nullptr);
        const size_t before = LockFreeQueueTestControl::m_scheduleYields.load();
        static_cast<LockFreeQueueArena<int32_t>::Record*>(token)->m_progress.advance(yieldLimits[i] - 1);
        queue.testReleaseRetiredProbe(token);
        LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == before);
        LFQ_CHECK(queue.tryPush(97) == LockFreeQueueSuccess && LockFreeQueueTestControl::m_scheduleYields.load() == before + 1);
        int32_t output = 0;
        LFQ_CHECK(queue.pop(&output) && output == 97);
        queue.destroy();
    }
    config.producerYieldInterval = 2;
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueSuccess);
    config.producerYieldInterval = 0;
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueInvalidConfiguration);
    config.producerYieldInterval = 65536;
    LFQ_CHECK(queue.configurePool(config) == LockFreeQueueInvalidConfiguration);
    // 策略收到维护快照时计数，返回零退役量，以便独立核对维护轮数与预算。
    LFQ_CHECK(queue.setShrinkPolicy([&calls](const LockFreeQueueShrinkContext&) -> LockFreeQueueShrinkDecision
        {
            ++calls;
            const LockFreeQueueShrinkDecision keep = {0, 0};
            return keep;
        }) == LockFreeQueueSuccess);
    // 不执行四十亿次出队。把触发点放在两项之后，验证跨越 32 位边界的批量归还。
    LFQ_CHECK(queue.configureAutomaticMaintenance(UINT32_MAX, 1) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess);
    for (int32_t i = 0; i < 4; ++i)
    {
        LFQ_CHECK(queue.tryPush(i) == LockFreeQueueSuccess);
    }
    queue.testMaintenanceCount() = UINT32_MAX - 2;
    size_t crossed = 0;
    calls = 0;
    LFQ_CHECK(queue.popReadyBatch(nullptr, 4, crossed) && crossed == 4 && queue.empty());
    LFQ_CHECK(calls == 1 && queue.testMaintenanceCount() == 2);
    queue.destroy();
    LFQ_CHECK(queue.configureAutomaticMaintenance(3, 2) == LockFreeQueueSuccess);
    LFQ_CHECK(queue.configureAutomaticMaintenance(0, 1) == LockFreeQueueInvalidConfiguration);
    LFQ_CHECK(queue.configureAutomaticMaintenance(1, 0) == LockFreeQueueInvalidConfiguration);
    for (size_t generation = 0; generation < 2; ++generation)
    {
        LFQ_CHECK(queue.tryInit() == LockFreeQueueSuccess);
        LFQ_CHECK(queue.configureAutomaticMaintenance(1, 1) == LockFreeQueueInvalidState);
        LFQ_CHECK(queue.configurePool(config) == LockFreeQueueInvalidState);
        const size_t start = LockFreeQueueTestControl::m_scheduleYields.load();
        for (int32_t i = 0; i < 6; ++i)
        {
            LFQ_CHECK(queue.tryPush(i) == LockFreeQueueSuccess);
            LFQ_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == start + (i + 1) / 2);
        }
        calls = 0;
        LockFreeQueueTestControl::m_maintenanceVisits.store(0);
        int32_t out[4] = {};
        size_t consumed = 0;
        LFQ_CHECK(queue.pop(out) && out[0] == 0 && calls == 0);
        LFQ_CHECK(queue.popReadyBatch(out, 4, consumed) && consumed == 4 &&
            out[0] == 1 && out[1] == 2 && out[2] == 3 && out[3] == 4);
        LFQ_CHECK(calls == 1 && LockFreeQueueTestControl::m_maintenanceVisits.load() == 2);
        LFQ_CHECK(queue.popReady(out) && out[0] == 5 && queue.empty());
        LFQ_CHECK(calls == 2 && LockFreeQueueTestControl::m_maintenanceVisits.load() == 4);
    }
    return true;
}

bool LockFreeQueueTests::dispatch(int32_t id)
{
    switch (id)
    {
    case LockFreeQueueTestFifo:
        return atomicValues() && fifo();
    case LockFreeQueueTestMpsc:
        return mpsc(4, 10000, false);
    case LockFreeQueueTestLifecycle:
        return lifecycle();
    case LockFreeQueueTestScale:
        return mpsc(1, 20000, true) && mpsc(2, 20000, true) && mpsc(4, 20000, true) && mpsc(8, 20000, true);
    case LockFreeQueueTestOwnership:
        return ownership();
    case LockFreeQueueTestClear:
        return concurrentClear();
    case LockFreeQueueTestReuse:
        return reuse();
    case LockFreeQueueTestAlignment:
        return alignment() && LockFreeQueueArenaLazyLifetimes();
    case LockFreeQueueTestExceptions:
        return exceptions();
    case LockFreeQueueTestBoundaries:
        return boundaries();
    case LockFreeQueueTestThresholds:
        return thresholds();
    case LockFreeQueueTestPolicies:
        return LockFreeQueueArenaPolicies() && policies();
    case LockFreeQueueTestAllocation:
        return allocations() && LockFreeQueueArenaAuxiliaryBound();
    case LockFreeQueueTestBeforePublish:
        return publication(2);
    case LockFreeQueueTestAfterPublish:
        return publication(3);
    case LockFreeQueueTestProtectedNode:
        return LockFreeQueueMultiplePausedPublishers() && initialBatches() && steady(1, false, true) &&
               steady(1, true, true);
    case LockFreeQueueTestReservation:
        return LockFreeQueueGrowthPublicationRace() && reservations();
    case LockFreeQueueTestShrink:
        return LockFreeQueueArenaCapacities(0) && LockFreeQueueArenaCapacities(8) && shrink();
    case LockFreeQueueTestInterleavings:
        return LockFreeQueueProtectionTransfer() && poolInterleavings() && pausedConsumer() &&
               LockFreeQueueArenaConcurrentClaims();
    case LockFreeQueueTestSteady:
        return steady(1) && steady(1, false, false, true, true);
    case LockFreeQueueTestCache:
        return cacheReuse();
    case LockFreeQueueTestCachePause:
        return cacheInterleavings();
    case LockFreeQueueTestCounters:
        return counters();
    case LockFreeQueueTestPublicationOrder:
        return publicationOrder();
    case LockFreeQueueTestRingReuse:
        return segmentReuse();
    case LockFreeQueueTestRingCachedBatches:
        return cachedBatches();
    case LockFreeQueueTestRingContracts:
        return capacityContracts();
    case LockFreeQueueTestProducerLease:
        return reservedProducer() && scarceCredits();
    case LockFreeQueueTestBoundSteady:
        return steady(1, true) && steady(1, true, false, true, true);
    case LockFreeQueueTestGrowthTransitions:
        return growthTransitions() && steady(1, false, false, true) && steady(1, true, false, true);
    case LockFreeQueueTestMaintenanceBounds:
        return maintenanceBounds();
    case LockFreeQueueTestRetryContention:
        return retryContention();
    case LockFreeQueueTestRegistrationProgress:
        return registrationProgress();
    case LockFreeQueueTestCacheResourceProgress:
        return cacheResourceProgress();
    case LockFreeQueueTestCooperativeProgress:
        return cooperativeProgress();
    case LockFreeQueueTestBusyContract:
        return busyContract();
    case LockFreeQueueTestRetryContract:
    {
        LockFreeQueueRetryContract tests;
        return tests.run();
    }
    case LockFreeQueueTestConfiguration:
        return configuration() && LockFreeQueueRetryContract().capacitySettings();
    case LockFreeQueueTestConsumerYield:
    case LockFreeQueueTestEntrySpan:
    {
        LockFreeQueueRetryContract tests;
        return id == LockFreeQueueTestConsumerYield ? tests.consumerYield() : tests.entrySpan();
    }
    default:
        return false;
    }
}

int LockFreeQueueTests::run(int argc, char** argv)
{
#if defined(__EMSCRIPTEN_PTHREADS__)
    std::cout << "WASM_THREADS enabled=1" << std::endl;
#elif defined(__EMSCRIPTEN__)
    std::cout << "WASM_THREADS enabled=0" << std::endl;
#endif
    if (!LockFreeQueueRegistryValid())
    {
        std::cerr << "Invalid test registry" << std::endl;
        return 2;
    }
    if ((argc == 3 || argc == 4) && (std::string(argv[1]) == "25" || std::string(argv[1]) == "36"))
    {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
        return 2;
#endif
        const std::string seconds(argv[2]);
        if (seconds.empty() || seconds.find_first_not_of("0123456789") != std::string::npos)
        {
            return 2;
        }
        const long value = std::strtol(seconds.c_str(), nullptr, 10);
        if (value <= 0 || value > 86400)
        {
            return 2;
        }
        if (argc == 4 && std::string(argv[3]) != "dynamic" && std::string(argv[3]) != "prefix")
        {
            return 2;
        }
        LockFreeQueueTestControl::m_timedOut.store(false);
        LockFreeQueueTestControl::reset();
        const uint64_t started = LockFreeQueueTestControl::ticks();
        std::cout << "BEGIN id=" << argv[1] << " seconds=" << value << std::endl;
        const bool prefix = argc == 4 && std::string(argv[3]) == "prefix";
        bool cancelled = false;
        const bool passed = steady(static_cast<uint32_t>(value), std::string(argv[1]) == "36",
            argc == 4 && std::string(argv[3]) == "dynamic", prefix, prefix, &cancelled) &&
            !LockFreeQueueTestControl::m_timedOut.load();
        if (passed && cancelled)
        {
            std::cout << "CANCELLED id=" << argv[1] << " drained=1" << std::endl;
            return 3;
        }
        std::cout << (passed ? "PASS" : "FAIL") << " id=" << argv[1]
                  << " elapsed_ns=" << LockFreeQueueTestControl::ticks() - started << std::endl;
        return passed ? 0 : 1;
    }
    std::vector<int32_t> ids;
    for (const auto& item : g_lockFreeQueueCases)
    {
        if (!item.core)
        {
            continue;
        }
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
        if (!item.singleThread)
        {
            continue;
        }
#endif
        ids.push_back(item.id);
    }
    // 兼容已有的裸编号、all 和宿主生成的逗号清单。标准入口另支持范围及分类选择。
    char casesOption[] = "--cases";
    char allOption[] = "--all";
    char* args[] = {argv[0], casesOption, argc == 2 ? argv[1] : nullptr};
    if (argc == 2 && std::string(argv[1]) == "all")
    {
        args[1] = allOption;
        argv = args;
    }
    else if (argc == 2 && argv[1][0] != '-')
    {
        argv = args;
        argc = 3;
    }
    std::string active;
    char* filtered[] = {argv[0], casesOption, nullptr};
    if (argc == 3 && std::string(argv[1]) == casesOption)
    {
        const std::set<int32_t> selected = LockFreeQueueSelectCases(argv[2]);
        if (selected.empty())
        {
            return 2;
        }
        for (std::set<int32_t>::const_iterator it = selected.begin(); it != selected.end(); ++it)
        {
            if (!active.empty())
            {
                active += ',';
            }
            active += std::to_string(*it);
        }
        filtered[2] = &active[0];
        argv = filtered;
    }
    size_t failures = 0;
    std::cout << "ENV pointer_bytes=" << sizeof(void*) << " cpp=" << __cplusplus;
#ifdef _MSC_VER
    std::cout << " msc=" << _MSC_VER;
#endif

    std::cout << " seed=20261104" << std::endl;
    if (argc == 1 || (argc == 2 && std::string(argv[1]) == allOption))
    {
        std::stable_partition(ids.begin(), ids.end(), [](int32_t id) { return !LockFreeQueuePressure(id); });
    }
    size_t executed = 0;
    /** 在用例边界重置控制状态，记录结果并保留用例内部任一步超时
    @param [in] index 平台执行器选择的有效用例下标
    @return 通过返回 0，失败返回 1
    */
    const auto execute = [&](size_t index) -> int
    {
        ++executed;
        const int32_t id = ids[index];
        LockFreeQueueTestControl::m_timedOut.store(false);
        LockFreeQueueTestControl::reset();
        const uint64_t start = LockFreeQueueTestControl::ticks();
        bool passed = false;
        const LockFreeQueueTestCase& item = g_lockFreeQueueCases[id - 1];
        std::cout << "BEGIN id=" << id << " name=" << item.name << " scenario=" << item.scenario
                  << " expected=" << item.expected << std::endl;
        try
        {
            passed = dispatch(id);
        }
        catch (const std::exception& error)
        {
            std::cout << "EXCEPTION " << error.what() << std::endl;
        }
        catch (...)
        {
            std::cout << "EXCEPTION unknown" << std::endl;
        }
        passed = passed && !LockFreeQueueTestControl::m_timedOut.load();
        failures += passed ? 0 : 1;
        std::cout << (passed ? "PASS" : "FAIL") << " id=" << id
                  << " elapsed_ns=" << LockFreeQueueTestControl::ticks() - start << std::endl;
        return passed ? 0 : 1;
    };
    typedef std::pair<const std::vector<int32_t>*, decltype(execute)*> Selection;
    Selection selection(&ids, &execute);
    const int result = PlatformTest::runCases(argc, argv, ids.size(), &selection,
        [](void* context, size_t index, bool& stress) -> unsigned
        {
            const int32_t id = (*static_cast<Selection*>(context)->first)[index];
            stress = LockFreeQueuePressure(id);
            return static_cast<unsigned>(id);
        },
        [](void* context, size_t index) -> int
        {
            return (*static_cast<Selection*>(context)->second)(index);
        });
    if (executed != 0)
    {
        std::cout << "SUMMARY executed=" << executed << " failed=" << failures << std::endl;
    }
    return result;
}

/** Execute this isolated test program and report failure through its exit code
@param [in] argc Number of command-line arguments including the program name
@param [in] argv Argument array borrowed until main returns
@return Zero on success; nonzero for invalid arguments or failed verification
*/
int main(int argc, char** argv)
{
    LockFreeQueueReportTarget();
    try
    {
        return LockFreeQueueTests::run(argc, argv);
    }
    catch (const std::exception& error)
    {
        std::cerr << "HARNESS_FAIL " << error.what() << std::endl;
        return 2;
    }
}