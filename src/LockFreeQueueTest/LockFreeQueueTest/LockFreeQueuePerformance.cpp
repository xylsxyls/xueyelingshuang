#include "LockFreeQueueTestEnvironment.h"
#include "LockFreeQueueMeasurements.h"
#include "PlatformTest/PlatformTestAPI.h"
#include "LockFreeQueueThreadGroup.h"
#include "LockFreeQueueBenchmarkAffinity.h"
#include "LockFreeQueueBenchmarkControl.h"
#ifdef LOCK_FREE_QUEUE_LIST_MUTEX
#include "LockFreeQueueListMutex.h"
#else
#include "LockFreeQueue.h"
#endif
#include "LockFreeQueueBenchmarkPush.h"
#include <atomic>
#include <chrono>
#include <thread>
#include <iostream>
#include <type_traits>
#include <algorithm>
#include <cstdlib>
#include <new>
#include <cstring>
#include <memory>
#include <limits>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <Psapi.h>
#include <TlHelp32.h>
#endif

int g_lockFreeQueueBenchmarkProfile = 0;
size_t g_lockFreeQueuePreparedCapacity = 0;
uint64_t g_lockFreeQueuePreparedGrows = 0;

#include "LockFreeQueuePerformanceExtra.h"
#include "LockFreeQueuePerformancePools.h"
#include "LockFreeQueuePerformanceWave.h"
#include "LockFreeQueueMeasurements.inl"

bool LockFreeQueueMeasurements::preparePool(LockFreeQueue<uint64_t>& queue, size_t itemCount,
    uint64_t& allocationCalls)
{
    allocationCalls = 0;
    if (itemCount == (std::numeric_limits<size_t>::max)() || uint64_t(itemCount) >= INT64_MAX)
    {
        return false;
    }
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
    if (!LockFreeQueueAligned(queue))
    {
        return false;
    }
    if (g_lockFreeQueueBenchmarkProfile != 2)
    {
        LockFreeQueuePoolConfig config;
        config.initialCapacity = g_lockFreeQueueBenchmarkProfile >= 3 ? 64 : itemCount + 1;
        config.maximumCapacity = (g_lockFreeQueueBenchmarkProfile == 0 || g_lockFreeQueueBenchmarkProfile == 4) ?
            static_cast<int64_t>((std::max)(config.initialCapacity, itemCount + 1)) : -1;
        config.growThreshold = (g_lockFreeQueueBenchmarkProfile == 3 || g_lockFreeQueueBenchmarkProfile == 4) ? 8 : 0;
        if (queue.configurePool(config) != LockFreeQueueSuccess || queue.tryInit() != LockFreeQueueSuccess)
        {
            return false;
        }
    }
#endif
    const bool cold = g_lockFreeQueueBenchmarkProfile >= 2 && g_lockFreeQueueBenchmarkProfile <= 4;
    // Keep remaining free nodes strictly above a positive threshold during
    // warm-up:64 physical -1 sentinel -54 payloads =9, greater than8.
    const size_t coldLimit = g_lockFreeQueueBenchmarkProfile == 2 ? 63 : 54;
    // 即使只测单项，增长后复用模式也先跨过初始块的 63 个有效槽。
    const size_t warm = g_lockFreeQueueBenchmarkProfile == 5 ? (std::max)(itemCount, size_t(64)) :
        (cold ? (std::min)(itemCount, coldLimit) : itemCount);
    bool valid = LockFreeQueueWarmPool(queue, warm);
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
    const LockFreeQueuePoolStatistics stats = queue.poolStatistics();
    allocationCalls = stats.allocationCalls;
    g_lockFreeQueuePreparedCapacity = stats.currentCapacity;
    g_lockFreeQueuePreparedGrows = stats.successfulGrowCount;
    const size_t expected = cold ? 64 : itemCount + 1;
    const bool prepared = g_lockFreeQueueBenchmarkProfile == 5 ?
        (stats.currentCapacity >= expected && stats.successfulGrowCount > 0) :
        (stats.currentCapacity == expected && stats.successfulGrowCount == 0);
    valid = prepared && stats.usedNodes == 1 && stats.retiredNodes == 0 &&
        stats.reusableFreeCapacity == stats.currentCapacity - 1 && valid;
    std::cout << "PREPARED capacity=" << stats.currentCapacity << " warm=" << warm <<
        " allocation_calls=" << allocationCalls << " grow_count=" << stats.successfulGrowCount <<
        " retained_bytes=" << stats.retainedBytes << " valid=" << valid << std::endl;
#else
    std::cout << "PREPARED baseline_warm_items=" << warm << " valid=" << valid << std::endl;
#endif
    return valid && queue.empty();
}

bool LockFreeQueueMeasurements::verifyPool(const LockFreeQueue<uint64_t>& queue, size_t itemCount,
    uint64_t allocationCalls, size_t backlog)
{
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
    const LockFreeQueuePoolStatistics stats = queue.poolStatistics();
    bool valid = stats.activeProducers == 0;
    if (backlog != SIZE_MAX)
    {
        // 收发结束且已回收线程。仅纯生产场景在计时后还持有全部输入项。
        valid = valid && queue.size() == backlog && stats.currentCapacity > backlog &&
            stats.peakReservedCapacity >= stats.currentCapacity;
        if (backlog >= g_lockFreeQueuePreparedCapacity)
        {
            valid = valid && stats.successfulGrowCount > g_lockFreeQueuePreparedGrows &&
                stats.allocationCalls > allocationCalls;
        }
    }
    if (g_lockFreeQueueBenchmarkProfile < 2 || g_lockFreeQueueBenchmarkProfile == 5)
    {
        valid = valid && stats.currentCapacity == g_lockFreeQueuePreparedCapacity && stats.successfulGrowCount == g_lockFreeQueuePreparedGrows &&
            stats.allocationCalls == allocationCalls &&
            (g_lockFreeQueueBenchmarkProfile != 0 || stats.peakReservedCapacity == stats.currentCapacity) &&
            (g_lockFreeQueueMeasureSkipAllocations || g_lockFreeQueueMeasureCalls.load() == 0);
    }
    if (g_lockFreeQueueBenchmarkProfile == 4)
    {
        valid = stats.peakReservedCapacity <= (std::max)(size_t(64), itemCount + 1) && valid;
    }
    std::cout << "POOL_VERIFY capacity=" << stats.currentCapacity << " allocation_before=" << allocationCalls <<
        " allocation_after=" << stats.allocationCalls << " allocation_delta=" << stats.allocationCalls - allocationCalls <<
        " grow_count=" << stats.successfulGrowCount << " grow_delta=" << stats.successfulGrowCount - g_lockFreeQueuePreparedGrows << " peak_capacity=" << stats.peakReservedCapacity << " valid=" << valid << std::endl;
    LockFreeQueueReportPool(stats);
    return valid;
#else
    (void)queue;
    (void)itemCount;
    (void)backlog;
    (void)allocationCalls;
    return true;
#endif
}

#include "LockFreeQueuePerformanceExtra.inl"
#include "LockFreeQueuePerformancePools.inl"
#include "LockFreeQueuePerformanceWave.inl"

/** Execute this isolated test program and report failure through its exit code
@param [in] argc Number of command-line arguments including the program name
@param [in] argv Argument array borrowed until main returns
@return Zero on success; nonzero for invalid arguments or failed verification
*/
int main(int argc, char** argv)
{
    LockFreeQueueReportTarget();
    if (!LockFreeQueueBenchmarkAffinity::pin(0, true))
    {
        return 2;
    }
    const char* profile = std::getenv("LFQ_BENCH_PROFILE");
    if (profile != nullptr)
    {
        if (std::strcmp(profile, "fixed") == 0)
        {
            g_lockFreeQueueBenchmarkProfile = 0;
        }
        else if (std::strcmp(profile, "dynamic") == 0)
        {
            g_lockFreeQueueBenchmarkProfile = 1;
        }
        else if (std::strcmp(profile, "default") == 0)
        {
            g_lockFreeQueueBenchmarkProfile = 2;
        }
        else if (std::strcmp(profile, "positive") == 0)
        {
            g_lockFreeQueueBenchmarkProfile = 3;
        }
        else if (std::strcmp(profile, "finite_positive") == 0)
        {
            g_lockFreeQueueBenchmarkProfile = 4;
        }
        else if (std::strcmp(profile, "grown_reuse") == 0)
        {
            g_lockFreeQueueBenchmarkProfile = 5;
        }
        else
        {
            return 2;
        }
    }
#ifndef _WIN32
    std::cout << "ENV cpu_metrics_available=0" << std::endl;
#endif
    std::cout << "BENCH variant=" << LOCK_FREE_QUEUE_BENCH_VARIANT << " profile=" <<
        g_lockFreeQueueBenchmarkProfile << " pure_items=4000000 concurrent_items=1000000" << std::endl;
    try
    {
        if (argc >= 2 && (std::strcmp(argv[1], "38") == 0 || std::strcmp(argv[1], "40") == 0))
        {
            if (argc > 3 || (argc == 3 && std::strcmp(argv[2], "--no-allocation-count") != 0))
            {
                return 2;
            }
            // 峰谷场景仅实现普通 push 与加锁参照，拒绝错误的接口标签。
            if (LOCK_FREE_QUEUE_BENCH_VARIANT > 1 && std::strcmp(argv[1], "40") == 0)
            {
                return 2;
            }
            g_lockFreeQueueMeasureSkipAllocations = argc == 3;
            return (std::strcmp(argv[1], "40") == 0 ? LockFreeQueuePerformanceWave::run() : LockFreeQueuePerformancePools::run()) ? 0 : 1;
        }
        const bool payloadOnly = argc >= 2 && std::strcmp(argv[1], "extra-payload") == 0;
        const bool skipRejection = payloadOnly || (argc >= 2 && std::strcmp(argv[1], "extra-common") == 0);
        const bool variantOnly = payloadOnly || (argc >= 2 && std::strcmp(argv[1], "extra-variant") == 0);
        if (argc >= 2 && (std::strcmp(argv[1], "extra") == 0 || variantOnly || skipRejection))
        {
            const bool skipIndependent = !variantOnly && argc >= 3 && std::strcmp(argv[2], "--skip-independent") == 0;
            const bool skipProbes = skipIndependent || (!variantOnly && argc >= 3 && std::strcmp(argv[2], "--skip-probes") == 0);
            const int next = skipProbes ? 3 : 2;
            if (g_lockFreeQueueBenchmarkProfile >= 3 || argc > next + 1 ||
                (argc == next + 1 && std::strcmp(argv[next], "--no-allocation-count") != 0))
            {
                return 2;
            }
            g_lockFreeQueueMeasureSkipAllocations = argc == next + 1;
            g_lockFreeQueueMeasurePreallocated = g_lockFreeQueueBenchmarkProfile < 2;
            return LockFreeQueuePerformanceExtra::run(!variantOnly, !skipRejection, !variantOnly && !skipProbes,
                !variantOnly && !skipIndependent) ? 0 : 1;
        }
        return LockFreeQueueMeasurements::run(argc, argv);
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL exception=" << error.what() << std::endl;
        return 1;
    }
}