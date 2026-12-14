#include "LockFreeQueueTestEnvironment.h"
#include "LockFreeQueueMeasurements.h"
#include "LockFreeQueueThreadGroup.h"
#include "LockFreeQueueBenchmarkAffinity.h"
#include "LockFreeQueue.h"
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

#include "LockFreeQueueBenchmarkControl.h"
#define LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
#include "LockFreeQueueMeasurements.inl"

bool LockFreeQueueMeasurements::preparePool(LockFreeQueue<uint64_t>& queue, size_t itemCount,
    uint64_t& allocationCalls)
{
    allocationCalls = 0;
    if (itemCount == (std::numeric_limits<size_t>::max)() ||
        uint64_t(itemCount) >= uint64_t((std::numeric_limits<int64_t>::max)()))
    {
        return false;
    }
    const size_t queueAlignment = std::alignment_of<LockFreeQueue<uint64_t>>::value;
    const volatile uintptr_t address = reinterpret_cast<uintptr_t>(&queue);
    if (address % queueAlignment != 0)
    {
        std::cout << "FAIL queue_atomic_alignment address=" << address << " required=" << queueAlignment << std::endl;
        return false;
    }
    LockFreeQueuePoolConfig config;
    config.initialCapacity = itemCount + 1;
    config.maximumCapacity = static_cast<int64_t>(itemCount + 1);
    // Keep the normal protection-record budget; only remove growth from this test.
    if (queue.configurePool(config) != LockFreeQueueSuccess || queue.tryInit() != LockFreeQueueSuccess)
    {
        return false;
    }
    for (size_t i = 0; i < itemCount; ++i)
    {
        LockFreeQueueBenchmarkPush::checked(queue, static_cast<uint64_t>(i));
    }
    bool valid = true;
    for (size_t i = 0; i < itemCount; ++i)
    {
        uint64_t value = UINT64_MAX;
        valid = queue.pop(&value) && value == i && valid;
    }
    // Recover the warmed nodes before timing. No shrink callback is installed.
    for (size_t pass = 0; pass < 4; ++pass)
    {
        valid = queue.maintain(itemCount + 1).result == LockFreeQueueSuccess && valid;
    }
    const LockFreeQueuePoolStatistics stats = queue.poolStatistics();
    allocationCalls = stats.allocationCalls;
    valid = stats.currentCapacity == itemCount + 1 && stats.successfulGrowCount == 0 &&
        stats.usedNodes == 1 && stats.retiredNodes == 0 && stats.reusableFreeCapacity == itemCount && valid;
    std::cout << "PREPARED capacity=" << stats.currentCapacity << " reusable=" << stats.reusableFreeCapacity <<
        " allocation_calls=" << allocationCalls << " grow_count=" << stats.successfulGrowCount <<
        " retained_bytes=" << stats.retainedBytes << " valid=" << valid << std::endl;
    return valid && queue.empty();
}

bool LockFreeQueueMeasurements::verifyPool(const LockFreeQueue<uint64_t>& queue, size_t itemCount,
    uint64_t allocationCalls, size_t backlog)
{
    const LockFreeQueuePoolStatistics stats = queue.poolStatistics();
    const bool valid = (backlog == SIZE_MAX || (queue.size() == backlog && stats.currentCapacity > backlog)) &&
        stats.currentCapacity == itemCount + 1 && stats.successfulGrowCount == 0 &&
        stats.allocationCalls == allocationCalls &&
        (g_lockFreeQueueMeasureSkipAllocations || g_lockFreeQueueMeasureCalls.load() == 0);
    std::cout << "PREALLOC_VERIFY capacity=" << stats.currentCapacity <<
        " allocation_before=" << allocationCalls << " allocation_after=" << stats.allocationCalls <<
        " allocation_delta=" << stats.allocationCalls - allocationCalls <<
        " grow_count=" << stats.successfulGrowCount << " valid=" << valid << std::endl;
    return valid;
}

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
    try
    {
        return LockFreeQueueMeasurements::run(argc, argv);
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL exception=" << error.what() << std::endl;
        return 1;
    }
}