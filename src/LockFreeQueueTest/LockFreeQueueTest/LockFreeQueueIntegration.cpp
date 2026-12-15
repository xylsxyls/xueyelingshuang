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

/** 确认一次许可提交成功，不重试已经提交但报告系统错误的通知
@param [in] result 信号或等待的完整结果
@return 仅状态正常且许可已转移时为真
*/
static bool LockFreeQueuePermitTransferred(const SemaphoreResult& result)
{
    return result.status == SEMAPHORE_OK && result.committed;
}

/** 检查确实没有剩余许可，不能把系统错误当作超时
@param [in] result 等待返回的完整结果
@return 仅超时且未消费许可时为真
*/
static bool LockFreeQueuePermitTimedOut(const SemaphoreResult& result)
{
    return result.status == SEMAPHORE_TIMEOUT && !result.committed;
}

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
    if (permit.initializationResult().status != SEMAPHORE_OK || !LockFreeQueuePermitTransferred(permit.trySignal()))
    {
        return false;
    }
    const SemaphoreResult taken = permit.waitResult(0);
    const SemaphoreResult exhausted = permit.waitResult(0);
    return passed && sharedQueued && shared.pop(&value) && value && *value == 8 &&
        LockFreeQueuePermitTransferred(taken) && LockFreeQueuePermitTimedOut(exhausted);
}

/** 核对发布后读休眠标记与消费者写标记后复查队列的配对协议
@return 每轮至少一方看见对方的动作，且同一项只取出一次
*/
static bool LockFreeQueueFencePair()
{
    LockFreeQueue<uint64_t> queue;
    std::atomic<bool> stop(false), sleeping(false);
    std::atomic<uint32_t> start(0), finished(0);
    bool signal = false;
    const uint32_t rounds = 512;
    LockFreeQueueThreadGroup group(stop);
    group.m_threads.emplace_back([&]() {
        try
        {
            for (uint32_t i = 1; i <= rounds; ++i)
            {
                while (start.load(std::memory_order_acquire) != i)
                {
                    if (stop.load()) return;
                    std::this_thread::yield();
                }
                if (queue.tryPushAndFence(i, true, false) != LockFreeQueueSuccess)
                {
                    stop.store(true);
                    return;
                }
                signal = sleeping.load(std::memory_order_relaxed);
                finished.store(i, std::memory_order_release);
            }
        }
        catch (...)
        {
            stop.store(true);
        }
    });
    for (uint32_t i = 1; i <= rounds; ++i)
    {
        sleeping.store(false, std::memory_order_relaxed);
        start.store(i, std::memory_order_release);
        sleeping.store(true, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        uint64_t value = 0;
        const bool seen = queue.pop(&value);
        while (finished.load(std::memory_order_acquire) != i)
        {
            if (stop.load()) return false;
            std::this_thread::yield();
        }
        if ((!seen && (!signal || !queue.pop(&value))) || value != i || !queue.empty())
        {
            return false;
        }
    }
    group.join();
    return true;
}

bool LockFreeQueueIntegration::notification()
{
    if (!LockFreeQueueFencePair())
    {
        return false;
    }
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
    if (notification.initializationResult().status != SEMAPHORE_OK)
    {
        return false;
    }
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
                            if ((i % batchSize == batchSize - 1 || i + 1 == count) && !LockFreeQueuePermitTransferred(notification.trySignal(true, false)))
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
            if (!LockFreeQueuePermitTransferred(notification.trySignal(true, false)))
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
        valid = (LockFreeQueuePermitTransferred(result) || LockFreeQueuePermitTimedOut(result)) && valid;
    }
    valid = valid && std::chrono::steady_clock::now() < deadline && done.load() == producers && queue.empty();
    stop.store(true);
    group.join();
    for (size_t lane = 0; lane < producers; ++lane)
    {
        valid = next[lane] == count && valid;
    }
    // 先收齐每批和两次生产完成的许可，禁止剩余许可冒充下一次停止通知。
    while (wakes <= expectedWakes)
    {
        const SemaphoreResult pending = notification.waitResult(0);
        if (!LockFreeQueuePermitTransferred(pending))
        {
            valid = LockFreeQueuePermitTimedOut(pending) && valid;
            break;
        }
        ++wakes;
    }
    valid = valid && !error.load() && received == producers * count && wakes == expectedWakes - 1;
    // 独立等待者只接收这一次停止通知。先发布停止状态，再发许可。
    std::atomic<bool> waiting(false), shutdown(false);
    bool awakened = false;
    LockFreeQueueTestThreads waiter;
    waiter.m_threads.emplace_back([&]()
    {
        waiting.store(true);
        try
        {
            const SemaphoreResult result = notification.waitResult(3000);
            awakened = LockFreeQueuePermitTransferred(result) && shutdown.load();
        }
        catch (...)
        {
            awakened = false;
        }
    });
    const auto readyDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!waiting.load() && std::chrono::steady_clock::now() < readyDeadline)
    {
        std::this_thread::yield();
    }
    valid = waiting.load() && std::chrono::steady_clock::now() < readyDeadline && valid;
    shutdown.store(true);
    const SemaphoreResult signal = notification.trySignal(true, false);
    waiter.join();
    if (awakened)
    {
        ++wakes;
    }
    valid = valid && LockFreeQueuePermitTransferred(signal) && wakes == expectedWakes && LockFreeQueuePermitTimedOut(notification.waitResult(0));
    notification.reset();
    valid = LockFreeQueuePermitTransferred(notification.trySignal()) && valid;
    valid = LockFreeQueuePermitTransferred(notification.trySignal()) && valid;
    valid = LockFreeQueuePermitTransferred(notification.waitResult(0)) &&
        LockFreeQueuePermitTransferred(notification.waitResult(0)) &&
        LockFreeQueuePermitTimedOut(notification.waitResult(0)) && queue.empty() && valid;
    // A published item remains discoverable even if its producer has not signalled.
    valid = queue.tryPush(42) == LockFreeQueueSuccess && valid;
    const uint64_t started = LockFreeQueueRawTicks();
    const SemaphoreResult timeout = notification.waitResult(5);
    const uint64_t waited = LockFreeQueueElapsed(started);
    // 单调时间向下取整和毫秒截止点最多容许 1 毫秒误差，调度延迟由外层超时约束。
    valid = LockFreeQueuePermitTimedOut(timeout) && waited >= 4000000 && valid;
    uint64_t value = 0;
    valid = queue.pop(&value) && value == 42 && valid;
    // Failed enqueue must not manufacture a notification.
    queue.destroy();
    const LockFreeQueueResult rejected = queue.tryPush(43);
    if (rejected == LockFreeQueueSuccess)
    {
        notification.trySignal();
    }
    valid = rejected == LockFreeQueueNotInitialized && LockFreeQueuePermitTimedOut(notification.waitResult(0)) && valid;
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