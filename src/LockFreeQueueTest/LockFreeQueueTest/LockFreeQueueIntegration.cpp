#include "LockFreeQueueTestEnvironment.h"
#include "LockFreeQueueIntegration.h"
#include "LockFreeQueueInterfaceContract.h"
#include "LockFreeQueueThreadGroup.h"
#include "LockFreeQueueBenchmarkPush.h"
#include "LockFreeQueueTestClock.h"
#include <LockFreeMap/LockFreeMap.h>
#include <LockFreeHashMap/LockFreeHashMap.h>
#include <Semaphore/Semaphore.h>
#include <thread>
#include <vector>
#include <iostream>
#include <cstring>

bool LockFreeQueueIntegration::fourHeaders()
{
    LockFreeMap<int32_t, int32_t> ordered;
    LockFreeHashMap<int32_t, int32_t> hashed;
    LockFreeQueue<int32_t> queue;
    LockFreeQueue<std::shared_ptr<int32_t>> shared;
    int32_t a = 0, b = 0;
    const bool queued = queue.push(5);
    const bool passed = queued && ordered.set(1, 7) && ordered.get(1, a) && a == 7 &&
        hashed.set(2, 9) && hashed.get(2, b) && b == 9 && queue.pop(&a) && a == 5;
    const bool sharedQueued = shared.push(std::make_shared<int32_t>(8));
    std::shared_ptr<int32_t> value;
    Semaphore permit;
    if (permit.initializationResult().status != SEMAPHORE_OK || !permit.trySignal().committed)
    {
        return false;
    }
    const SemaphoreResult taken = permit.waitResult(0);
    const SemaphoreResult exhausted = permit.waitResult(0);
    return passed && sharedQueued && shared.pop(&value) && value && *value == 8 &&
        taken.committed && taken.status == SEMAPHORE_OK && !exhausted.committed && exhausted.status == SEMAPHORE_TIMEOUT;
}

bool LockFreeQueueIntegration::notification()
{
    LockFreeQueue<uint64_t> queue(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 64;
    config.maximumCapacity = 256;
    config.maximumProducers = 8;
    if (queue.configurePool(config) != LockFreeQueueSuccess || queue.tryInit() != LockFreeQueueSuccess)
    {
        return false;
    }
    Semaphore notification;
    std::atomic<bool> stop(false), error(false);
    std::atomic<size_t> done(0);
    const size_t producers = 2, count = 3000, batchSize = 32;
    const size_t expectedWakes = producers * ((count + batchSize - 1) / batchSize + 1) + 1;
    LockFreeQueueThreadGroup group(stop);
    std::vector<std::thread>& workers = group.m_threads;
    for (size_t lane = 0; lane < producers; ++lane)
    {
        workers.emplace_back([&, lane]() {
            try
            {
                for (size_t i = 0; i < count && !stop.load(); ++i)
                {
                    const uint64_t value = (uint64_t(lane) << 32) | i;
                    for (;;)
                    {
                        const LockFreeQueueResult result = queue.tryPush(value);
                        if (result == LockFreeQueueSuccess)
                        {
                            // The notification follows the queue commit. Coalesce 32 items.
                            if ((i % batchSize == batchSize - 1 || i + 1 == count) && !notification.trySignal(true, false).committed)
                            {
                                error.store(true);
                            }
                            break;
                        }
                        if (stop.load() || (!LockFreeQueueBenchmarkPush::transient(result) && result != LockFreeQueueCapacityLimit))
                        {
                            error.store(true);
                            break;
                        }
                        std::this_thread::yield();
                    }
                }
            }
            catch (...)
            {
                error.store(true);
                stop.store(true);
            }
            done.fetch_add(1);
            if (!notification.trySignal(true, false).committed)
            {
                error.store(true);
            }
        });
    }
    size_t next[2] = { 0, 0 };
    size_t received = 0, wakes = 0;
    bool valid = true;
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while ((done.load() != producers || !queue.empty()) && std::chrono::steady_clock::now() < deadline)
    {
        uint64_t value = 0;
        while (std::chrono::steady_clock::now() < deadline && queue.pop(&value))
        {
            const size_t lane = static_cast<size_t>(value >> 32);
            if (lane >= producers || uint32_t(value) != next[lane]++)
            {
                valid = false;
            }
            ++received;
        }
        if (done.load() == producers && queue.empty())
        {
            break;
        }
        if (std::chrono::steady_clock::now() >= deadline)
        {
            valid = false;
            break;
        }
        // Always recheck the real queue after a bounded wait, including timeout.
        const SemaphoreResult result = notification.waitResult(5);
        if (result.committed)
        {
            ++wakes;
        }
        valid = (result.status == SEMAPHORE_OK || result.status == SEMAPHORE_TIMEOUT) && valid;
    }
    valid = valid && std::chrono::steady_clock::now() < deadline && done.load() == producers && queue.empty();
    stop.store(true);
    valid = notification.trySignal(true, false).committed && valid;
    group.join();
    for (size_t lane = 0; lane < producers; ++lane)
    {
        valid = next[lane] == count && valid;
    }
    // A timed poll can drain items even when a notification is missing. Account
    // for each batch and the three stop signals before clearing the semaphore.
    while (wakes <= expectedWakes && notification.wait(0))
    {
        ++wakes;
    }
    valid = valid && !error.load() && received == producers * count && wakes == expectedWakes;
    notification.reset();
    valid = notification.trySignal().committed && valid;
    valid = notification.trySignal().committed && valid;
    valid = notification.wait(0) && notification.wait(0) && !notification.wait(0) && queue.empty() && valid;
    // A published item remains discoverable even if its producer has not signalled.
    valid = queue.tryPush(42) == LockFreeQueueSuccess && valid;
    const uint64_t started = LockFreeQueueRawTicks();
    const SemaphoreResult timeout = notification.waitResult(5);
    const uint64_t waited = LockFreeQueueElapsed(started);
    // 单调时间向下取整和毫秒截止点最多容许 1 毫秒误差，调度延迟由外层超时约束。
    valid = timeout.status == SEMAPHORE_TIMEOUT && !timeout.committed && waited >= 4000000 && valid;
    uint64_t value = 0;
    valid = queue.pop(&value) && value == 42 && valid;
    // Failed enqueue must not manufacture a notification.
    queue.destroy();
    const LockFreeQueueResult rejected = queue.tryPush(43);
    if (rejected == LockFreeQueueSuccess)
    {
        notification.trySignal();
    }
    valid = rejected == LockFreeQueueNotInitialized && !notification.wait(0) && valid;
    std::cout << "NOTIFICATION received=" << received << " wake_permits=" << wakes
        << " coalesced_batch=" << batchSize << " finite_wait_ms=5 waited_ns=" << waited
        << " committed=" << timeout.committed << " valid=" << valid << std::endl;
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
    if (argc != 2)
    {
        return 2;
    }
    try
    {
        const bool known = std::strcmp(argv[1], "9") == 0 || std::strcmp(argv[1], "23") == 0;
        const bool passed = known && (std::strcmp(argv[1], "9") == 0 ?
            LockFreeQueueIntegration::notification() : LockFreeQueueIntegration::fourHeaders());
        std::cout << (passed ? "PASS" : "FAIL") << " id=" << argv[1] << " scope=queue_snapshot_adapter_only" << std::endl;
        return passed ? 0 : 1;
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL exception=" << error.what() << std::endl;
        return 1;
    }
}