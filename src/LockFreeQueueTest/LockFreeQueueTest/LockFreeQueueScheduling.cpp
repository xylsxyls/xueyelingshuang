#define NOMINMAX
#include <Windows.h>
#include "LockFreeQueue.h"
#include "LockFreeQueueTestEnvironment.h"
#include "LockFreeQueueBenchmarkPush.h"
#include "LockFreeQueueTestClock.h"
#include "LockFreeQueueThreadGroup.h"
#include "LockFreeQueueScheduling.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

LockFreeQueueSchedulingLane::LockFreeQueueSchedulingLane() :
m_progress(0), m_completed(0), m_count(0), m_attempts(0),
m_cycles(0), m_cpu100ns(0), m_empty(0), m_capacityFailures(0), m_busy(0), m_unavailable(0),
m_sampledGapNs(0), m_sampledCpuGapNs(0), m_priority(0)
{

}

LockFreeQueueSchedulingSlot::LockFreeQueueSchedulingSlot() :
m_free(true)
{

}

uint64_t LockFreeQueueScheduling::now()
{
    return LockFreeQueueNanoseconds(LockFreeQueueRawTicks());
}

uint64_t LockFreeQueueScheduling::cpu()
{
    FILETIME creation, exit, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &creation, &exit, &kernel, &user))
    {
        throw std::runtime_error("GetThreadTimes failed");
    }
    return ((uint64_t(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime) +
        ((uint64_t(user.dwHighDateTime) << 32) | user.dwLowDateTime);
}

uint64_t LockFreeQueueScheduling::cycles()
{
    ULONG64 value = 0;
    if (!QueryThreadCycleTime(GetCurrentThread(), &value))
    {
        throw std::runtime_error("QueryThreadCycleTime failed");
    }
    return value;
}

int LockFreeQueueScheduling::run(size_t producers, uint32_t milliseconds, int mode, bool cancelable, size_t capacity, int32_t stalledLane)
{
    if (producers < 1 || producers > 16 || milliseconds < 100 || milliseconds > 60000 || mode < 0 || mode > 9 ||
        (capacity != 256 && capacity != 65536 && capacity != 1048576 && capacity != 20000000) ||
        (stalledLane >= 0 && milliseconds < 500) || stalledLane < -1 || stalledLane > static_cast<int32_t>(producers))
    {
        return 2;
    }
    DWORD_PTR processMask = 0, systemMask = 0;
    const DWORD priorityClass = GetPriorityClass(GetCurrentProcess());
    if (!priorityClass || !GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask) || !processMask)
    {
        return 1;
    }
    LockFreeQueueReportTarget();
    const int reportedMode = mode;
    const bool useSpan = mode == 6;
    const bool extendedYield = mode == 6 || mode == 7;
    const bool fenced = mode == 8 || mode == 9;
    mode = mode == 6 || mode == 8 ? 4 : (mode == 7 ? 0 : (mode == 9 ? 5 : mode));
    // Mode 0: ordinary push; 1: bound push; 2: ordinary tryPush;
    // 3: bound tryPush; 4: external Entry with ready-prefix consumer;
    // 5: bound push, distributed counters and value-prefix consumer.
    // Entries must outlive queue cleanup, including a failed consumer.
    const size_t ringSize = 8192;
    std::vector<std::unique_ptr<Slot[]> > entries(producers);
    LockFreeQueue<uint64_t> queue(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = capacity;
    config.maximumCapacity = static_cast<int64_t>(capacity);
    config.growThreshold = 0;
    config.maximumProducers = producers + 4;
    if (extendedYield && queue.configureConsumerYieldInterval(65536) != LockFreeQueueSuccess)
    {
        throw std::runtime_error("Consumer interval configuration failed" );
    }
    if (queue.configurePool(config) != LockFreeQueueSuccess ||
        queue.configureCancelableReservations(cancelable) != LockFreeQueueSuccess ||
        queue.configureProducerCounters(mode == 5) != LockFreeQueueSuccess ||
        queue.configureEntryOnly(mode == 4) != LockFreeQueueSuccess ||
        queue.tryInit() != LockFreeQueueSuccess)
    {
        throw std::runtime_error("Queue configuration failed");
    }
    if (mode == 4)
    {
        for (size_t lane = 0; lane < producers; ++lane)
        {
            entries[lane].reset(new Slot[ringSize]);
        }
    }
    std::unique_ptr<Lane[]> lanes(new Lane[producers + 1]);
    std::atomic<bool> stop(false), start(false), failed(false);
    std::atomic<size_t> ready(0), done(0);
    // 只有消费者写，所有线程收回后按生产者分别核对，避免总量相同掩盖串路。
    std::vector<uint64_t> last(producers + 1, 0), lastChange(producers + 1), activeAttempts(producers + 1, 0);
    std::vector<uint64_t> lastCycles(producers + 1, 0), lastCpuChange(producers + 1);
    std::vector<uint64_t> expected(producers, 0);
    LockFreeQueueThreadGroup group(stop, &start);
    group.m_threads.reserve(producers + 1);
    for (size_t lane = 0; lane < producers; ++lane)
    {
        group.m_threads.emplace_back([&, lane]()
        {
            bool announced = false;
            try
            {
                LockFreeQueueProducer<uint64_t> writer;
                if ((mode == 1 || mode == 3 || mode == 4 || mode == 5) && queue.tryAcquireProducer(writer) != LockFreeQueueSuccess)
                {
                    throw std::runtime_error("Producer registration failed");
                }
                Lane& result = lanes[lane];
                result.m_priority = GetThreadPriority(GetCurrentThread());
                if (result.m_priority == THREAD_PRIORITY_ERROR_RETURN)
                {
                    throw std::runtime_error("GetThreadPriority failed");
                }
                ready.fetch_add(1);
                announced = true;
                while (!start.load()) { std::this_thread::yield(); }
                const uint64_t beginCpu = cpu(), beginCycles = cycles();
                if (stalledLane == static_cast<int32_t>(lane))
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds * 9 / 10));
                }
                while (!stop.load(std::memory_order_relaxed))
                {
                    const uint64_t value = (uint64_t(lane) << 48) | result.m_count;
                    int32_t status = LockFreeQueueTemporaryUnavailable;
                    if (mode == 4)
                    {
                        Slot& slot = entries[lane][result.m_count % ringSize];
                        if (!slot.m_free.load(std::memory_order_acquire))
                        {
                            std::this_thread::yield();
                            continue;
                        }
                        slot.m_free.store(false, std::memory_order_relaxed);
                        slot.m_entry.m_value = value;
                        status = fenced ? writer.tryPushEntryAndFence(slot.m_entry) : writer.tryPushEntry(slot.m_entry);
                        if (status != LockFreeQueueSuccess) { slot.m_free.store(true, std::memory_order_release); }
                    }
                    else if (mode == 0) { status = LockFreeQueueBenchmarkPush::submit(queue, value); }
                    else if (fenced)
                    {
                        status = writer.tryPushAndFence(value);
                    }
                    else if (mode == 1 || mode == 5) { status = LockFreeQueueBenchmarkPush::submit(writer, value); }
                    else if (mode == 2) { status = queue.tryPush(value); }
                    else { status = writer.tryPush(value); }
                    ++result.m_attempts;
                    if (result.m_attempts == 1 || (result.m_attempts & 63) == 0)
                    {
                        result.m_completed.store(result.m_attempts, std::memory_order_relaxed);
                    }
                    if (status == LockFreeQueueSuccess)
                    {
                        ++result.m_count;
                        // The first completion must be observable even if a
                        // heavily contended lane completes fewer than 64 items.
                        if (result.m_count == 1 || (result.m_count & 63) == 0)
                        {
                            result.m_progress.store(result.m_count, std::memory_order_release);
                        }
                    }
                    else
                    {
                        if (status == LockFreeQueueCapacityLimit)
                        {
                            ++result.m_capacityFailures;
                        }
                        else if (status == LockFreeQueueBusy)
                        {
                            ++result.m_busy;
                        }
                        else if (status == LockFreeQueueResourceUnavailable)
                        {
                            ++result.m_unavailable;
                        }
                        else
                        {
                            throw std::runtime_error("Unexpected producer result");
                        }
                        // Yield between unsuccessful attempts so the consumer can run.
                        std::this_thread::yield();
                    }
                }
                result.m_cycles = cycles() - beginCycles;
                result.m_cpu100ns = cpu() - beginCpu;
            }
            catch (...) { failed.store(true); stop.store(true); if (!announced) { ready.fetch_add(1); } }
            done.fetch_add(1);
        });
    }
    group.m_threads.emplace_back([&]()
    {
        bool announced = false;
        try
        {
            Lane& result = lanes[producers];
            result.m_priority = GetThreadPriority(GetCurrentThread());
            if (result.m_priority == THREAD_PRIORITY_ERROR_RETURN)
            {
                throw std::runtime_error("GetThreadPriority failed");
            }
            ready.fetch_add(1);
            announced = true;
            while (!start.load()) { std::this_thread::yield(); }
            const uint64_t beginCpu = cpu(), beginCycles = cycles();
            if (stalledLane == static_cast<int32_t>(producers))
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds * 9 / 10));
            }
            uint64_t maintenanceAt = 0;
            while (!stop.load() || done.load() != producers || !queue.empty())
            {
                uint64_t values[256];
                LockFreeQueueEntry<uint64_t>* batch[256];
                size_t count = 0;
                if (mode == 4)
                {
                    const size_t budget = useSpan ? 256 : 64;
                    const bool popped = useSpan ? queue.probeReadyEntrySpan(batch, budget, count) :
                        queue.popReadyEntryPrefix(batch, budget, count);
                    if (count > budget || popped != (count != 0))
                    {
                        throw std::runtime_error("Invalid entry prefix");
                    }
                    for (size_t i = 0; i < count; ++i)
                    {
                        if (!batch[i])
                        {
                            throw std::runtime_error("Null entry in prefix");
                        }
                        values[i] = batch[i]->m_value;
                    }
                }
                else if (mode == 5)
                {
                    const bool popped = queue.popReadyPrefix(values, 64, count);
                    if (count > 64 || popped != (count != 0))
                    {
                        throw std::runtime_error("Invalid value prefix");
                    }
                }
                else if (queue.pop(&values[0])) { count = 1; }
                ++result.m_attempts;
                if (result.m_attempts == 1 || (result.m_attempts & 63) == 0)
                {
                    result.m_completed.store(result.m_attempts, std::memory_order_relaxed);
                }
                if (count == 0) { ++result.m_empty; } // Deliberately busy consumer; library must cooperate.
                for (size_t i = 0; i < count; ++i)
                {
                    const size_t lane = static_cast<size_t>(values[i] >> 48);
                    const uint64_t sequence = values[i] & ((uint64_t(1) << 48) - 1);
                    if (lane >= producers || sequence != expected[lane]++)
                    {
                        failed.store(true);
                        stop.store(true);
                        continue;
                    }
                    if (mode == 4)
                    {
                        Slot& slot = entries[lane][sequence % ringSize];
                        if (batch[i] != &slot.m_entry)
                        {
                            failed.store(true);
                            stop.store(true);
                        }
                        slot.m_free.store(true, std::memory_order_release);
                    }
                }
                result.m_count += count;
                if (count != 0 && (result.m_count == count || (result.m_count & 63) < count))
                {
                    result.m_progress.store(result.m_count, std::memory_order_release);
                }
                if ((mode == 4 || mode == 5) && result.m_count - maintenanceAt >= 1024)
                {
                    if (queue.maintain(64).result != LockFreeQueueSuccess)
                    {
                        failed.store(true);
                        stop.store(true);
                    }
                    maintenanceAt = result.m_count;
                }
            }
            result.m_cycles = cycles() - beginCycles;
            result.m_cpu100ns = cpu() - beginCpu;
        }
        catch (...)
        {
            failed.store(true);
            stop.store(true);
            if (!announced)
            {
                ready.fetch_add(1);
            }
            // Capacity-waiting push calls must still be allowed to finish before join.
            while (done.load() != producers)
            {
                queue.pop(nullptr);
                std::this_thread::yield();
            }
        }
    });
    while (ready.load() != producers + 1) { std::this_thread::yield(); }
    // An explicit test acceptance window, not a promise of OS scheduler fairness.
    const uint64_t gapLimitNs = uint64_t((std::max)(uint32_t(100), (std::min)(uint32_t(1000), milliseconds / 4))) * 1000000;
    // 启动前已消耗的 CPU 周期不能证明窗口内有进展。采样失败也要开门并回收线程。
    for (size_t lane = 0; lane <= producers; ++lane)
    {
        ULONG64 initial = 0;
        if (!QueryThreadCycleTime(group.m_threads[lane].native_handle(), &initial))
        {
            failed.store(true);
            break;
        }
        lastCycles[lane] = initial;
    }
    const uint64_t begin = now();
    std::fill(lastChange.begin(), lastChange.end(), begin);
    std::fill(lastCpuChange.begin(), lastCpuChange.end(), begin);
    start.store(true);
    while (!failed.load() && now() - begin < uint64_t(milliseconds) * 1000000)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        for (size_t lane = 0; lane <= producers; ++lane)
        {
            // 只累计两次观测之间确定未变化的时段，排除采样线程在读取期间被抢占的时间。
            const uint64_t timestamp = now();
            ULONG64 charged = 0;
            if (!QueryThreadCycleTime(group.m_threads[lane].native_handle(), &charged))
            {
                failed.store(true);
                break;
            }
            // 两次采样间如有进展，不能把监控线程未获调度的时间记为工作线程停顿。
            if (charged == lastCycles[lane])
            {
                lanes[lane].m_sampledCpuGapNs = (std::max)(lanes[lane].m_sampledCpuGapNs, timestamp - lastCpuChange[lane]);
            }
            else
            {
                lastCycles[lane] = charged;
                lastCpuChange[lane] = now();
            }
            // 所有池都采样真实交付。反复收到容量拒绝能说明有执行机会，不能算成功入队。
            const uint64_t progress = lanes[lane].m_progress.load(std::memory_order_relaxed);
            if (progress == last[lane])
            {
                lanes[lane].m_sampledGapNs = (std::max)(lanes[lane].m_sampledGapNs, timestamp - lastChange[lane]);
            }
            else
            {
                last[lane] = progress;
                lastChange[lane] = now();
            }
        }
    }
    // Capture progress while the window is still active. Final join/drain counts
    // must not conceal a lane that ran only after the monitor requested stop.
    for (size_t lane = 0; lane <= producers; ++lane)
    {
        // 先取得成功数，再读取该次成功之前已发布的返回次数采样。
        last[lane] = lanes[lane].m_progress.load(std::memory_order_acquire);
        activeAttempts[lane] = lanes[lane].m_completed.load(std::memory_order_relaxed);
    }
    const uint64_t stopTime = now();
    stop.store(true);
    group.join();
    const uint64_t end = now();
    uint64_t total = 0;
    bool valid = !failed.load();
    bool progressed = true, samePriority = true;
    uint64_t activeTotal = 0, least = UINT64_MAX, most = 0;
    // 窗口按纳秒判定，输出毫秒须保留限值两侧相差一纳秒的采样。
    std::cout << std::setprecision(15);
    for (size_t lane = 0; lane <= producers; ++lane)
    {
        const Lane& r = lanes[lane];
        if (lane < producers)
        {
            total += r.m_count;
            activeTotal += last[lane];
            least = (std::min)(least, last[lane]);
            most = (std::max)(most, last[lane]);
            valid = expected[lane] == r.m_count && valid;
        }
        // 排空后才完成的 push 只参加总量检查，不得覆盖窗口内零成功的记录。
        progressed = progressed && activeAttempts[lane] != 0 && last[lane] != 0 &&
            r.m_cycles != 0 && r.m_sampledCpuGapNs <= gapLimitNs;
        samePriority = samePriority && r.m_priority == lanes[0].m_priority;
        std::cout << "LANE index=" << lane << " consumer=" << (lane == producers) << " count=" << r.m_count
            << " active_count=" << last[lane] << " active_attempts=" << activeAttempts[lane]
            << " busy=" << r.m_busy << " unavailable=" << r.m_unavailable
            << " capacity_failures=" << r.m_capacityFailures << " attempts=" << r.m_attempts << " empty=" << r.m_empty << " cycles=" << r.m_cycles
            << " cpu_ms=" << r.m_cpu100ns / 10000.0 << " priority=" << r.m_priority
            << " progress_basis=success"
            << " sampled_progress_gap_ms=" << r.m_sampledGapNs / 1000000.0
            << " sampled_cpu_gap_ms=" << r.m_sampledCpuGapNs / 1000000.0 << std::endl;
    }
    // 长窗口按同负载生产者的停表前成功采样比较，唯一消费者不参与均分。
    const bool balanced = activeTotal && least * producers * 5 >= activeTotal * 4 &&
        most * producers * 5 <= activeTotal * 6;
    progressed = progressed && (milliseconds < 2000 || balanced);
    valid = valid && total != 0 && total == lanes[producers].m_count && queue.empty();
    if (mode == 4)
    {
        for (size_t lane = 0; lane < producers; ++lane)
        {
            for (size_t i = 0; i < ringSize; ++i) { valid = valid && entries[lane][i].m_free.load(); }
        }
    }
    std::cout << "SCHEDULE producers=" << producers << " cpu_mask=m" << processMask << " mode=" << reportedMode << " consumer_interval=" << (extendedYield ? 65536 : 4096) << " cancelable=" << cancelable << " capacity=" << capacity
        << " items=" << total << " consumed=" << lanes[producers].m_count << " active_ms=" << (stopTime - begin) / 1000000.0
        << " drain_ms=" << (end - stopTime) / 1000000.0 << " items_per_second=" << total * 1000000000.0 / (end - begin)
        << " least_active=" << least << " most_active=" << most << " active_total=" << activeTotal
        << " process_priority=" << priorityClass << " data_valid=" << valid
        << " max_cpu_gap_ms=" << gapLimitNs / 1000000.0
        << " negative_control=" << (stalledLane >= 0)
        << " same_priority=" << samePriority << " progress_valid=" << progressed
        << " valid=" << (valid && samePriority && progressed) << std::endl;
    return !valid || !samePriority ? 1 : (progressed ? 0 : 3);
}

/** Parse a decimal command argument without overflow or accepting trailing text
@param [in] text Non-null command argument, borrowed for this call
@return Integer in 0..20000000, or -1 for invalid input
*/
static int32_t ParseSchedulingArgument(const char* text)
{
    if (!*text)
    {
        return -1;
    }
    int32_t value = 0;
    for (; *text; ++text)
    {
        if (*text < '0' || *text > '9' || value > (20000000 - (*text - '0')) / 10)
        {
            return -1;
        }
        value = value * 10 + (*text - '0');
    }
    return value;
}

/** Execute this isolated test program and report failure through its exit code
@param [in] argc Number of command-line arguments including the program name
@param [in] argv Argument array borrowed until main returns
@return Zero on success; nonzero for invalid arguments or failed verification
*/
int main(int argc, char** argv)
{
    if (argc != 5 && argc != 6 && argc != 7) { return 2; }
    const int producers = ParseSchedulingArgument(argv[1]), duration = ParseSchedulingArgument(argv[2]),
        mode = ParseSchedulingArgument(argv[3]), cancelable = ParseSchedulingArgument(argv[4]);
    if (producers < 1 || producers > 16 || duration < 100 || duration > 60000 || mode < 0 || mode > 9 || cancelable < 0 || cancelable > 1) { return 2; }
    const int capacity = argc >= 6 ? ParseSchedulingArgument(argv[5]) : 65536;
    if (capacity != 256 && capacity != 65536 && capacity != 1048576 && capacity != 20000000) { return 2; }
    int32_t stalledLane = -1;
    if (argc == 7)
    {
        const std::string control(argv[6]);
        if (control != "stall-producer" && control != "stall-consumer")
        {
            return 2;
        }
        stalledLane = control == "stall-producer" ? 0 : producers;
    }
    try { return LockFreeQueueScheduling::run(producers, duration, mode, cancelable != 0, capacity, stalledLane); }
    catch (const std::exception& error) { std::cout << "FAIL " << error.what() << std::endl; return 1; }
    catch (...) { std::cout << "FAIL unknown exception" << std::endl; return 1; }
}