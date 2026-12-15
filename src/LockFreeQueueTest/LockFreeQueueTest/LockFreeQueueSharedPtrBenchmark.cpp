#include "LockFreeQueueTestEnvironment.h"
#include "LockFreeQueueSharedPtrBenchmark.h"
#include "LockFreeQueue.h"
#include "LockFreeQueueBenchmarkPush.h"
#include "LockFreeQueueTestClock.h"
#include "LockFreeQueueThreadGroup.h"
#include "LockFreeQueueBenchmarkAffinity.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#if defined(_WIN32)
#include <Windows.h>
#include <Psapi.h>
#endif

double LockFreeQueueSharedPtrBenchmark::now()
{
    return static_cast<double>(LockFreeQueueNanoseconds(LockFreeQueueRawTicks())) / 1e9;
}

uint32_t LockFreeQueueSharedPtrBenchmark::processor()
{
#if defined(_WIN32)
    return GetCurrentProcessorNumber();
#else
    return 0;
#endif
}

uint64_t LockFreeQueueSharedPtrBenchmark::cpuTicks()
{
#if defined(_WIN32)
    FILETIME created, exited, kernel, user;
    if (GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user))
    {
        return (static_cast<uint64_t>(kernel.dwHighDateTime) << 32) + kernel.dwLowDateTime +
            (static_cast<uint64_t>(user.dwHighDateTime) << 32) + user.dwLowDateTime;
    }
#endif
    return UINT64_MAX;
}

int LockFreeQueueSharedPtrBenchmark::run(size_t producers, size_t items, bool bound, bool prefix, bool distributed, bool reserved)
{
    if (!LockFreeQueueBenchmarkAffinity::pin(0, true))
    {
        return 5;
    }
    typedef std::shared_ptr<LockFreeQueueSharedPtrNode> Value;
    typedef LockFreeQueue<Value> Queue;
    const size_t perProducer = items / producers;
    std::vector<Value> owners;
    owners.reserve(items);
    for (size_t lane = 0; lane < producers; ++lane)
    {
        for (size_t sequence = 0; sequence < perProducer; ++sequence)
        {
            owners.push_back(std::make_shared<LockFreeQueueSharedPtrNode>());
            owners.back()->m_identity = (static_cast<uint64_t>(lane) << 48) | sequence;
        }
    }
    // All 20 million objects remain distinct and owned throughout both phases.
    Queue queue(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = items + 64 * producers + 1;
    config.maximumCapacity = static_cast<int64_t>(config.initialCapacity);
    config.growThreshold = 0;
    config.maximumProducers = producers + 4;
    if (queue.configurePool(config) != LockFreeQueueSuccess)
    {
        throw std::runtime_error("Fixed pool configuration failed");
    }
    if (queue.configureProducerCounters(distributed) != LockFreeQueueSuccess)
    {
        throw std::runtime_error("Counter configuration failed");
    }
    if (queue.configureCancelableReservations(reserved) != LockFreeQueueSuccess)
    {
        throw std::runtime_error("Publication configuration failed");
    }
    const LockFreeQueueResult initialized = queue.tryInit();
    if (initialized != LockFreeQueueSuccess)
    {
        std::cout << "INIT_FAILURE status=" << initialized << std::endl;
        return 4;
    }
    const LockFreeQueuePoolStatistics initial = queue.poolStatistics();
#ifndef _WIN32
    std::cout << "ENV cpu_metrics_available=0" << std::endl;
#endif
    std::cout << std::setprecision(12) << "SETUP case=46 items=" << items << " producers=" << producers
        << " node_bytes=" << sizeof(LockFreeQueueSharedPtrNode) << " shared_ptr_bytes=" << sizeof(Value)
        << " queue_object_bytes=" << sizeof(Queue)
        << " capacity=" << initial.currentCapacity << " retained_bytes=" << initial.retainedBytes
        << " initial_allocations=" << initial.allocationCalls << " bound=" << bound << " prefix=" << prefix
        << " distributed=" << distributed << " reserved=" << reserved
        << " move_noexcept=" << std::is_nothrow_move_assignable<Value>::value << std::endl;
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX memory = {};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)))
    {
        std::cout << "MEMORY private_bytes=" << memory.PrivateUsage << " working_set_bytes=" << memory.WorkingSetSize << std::endl;
    }
#endif
    now();
    for (int phase = 0; phase < 2; ++phase)
    {
        std::atomic<bool> start(false), stop(false);
        std::atomic<size_t> ready(0), completed(0);
        std::atomic<int32_t> failure(0);
        std::vector<double> finished(producers, 0.0);
        std::vector<size_t> sent(producers, 0), expected(producers, 0);
        std::vector<uint32_t> processorBegin(producers + 1, 0), processorEnd(producers + 1, 0);
        std::vector<uint64_t> cpuUsed(producers + 1, 0);
        size_t consumed = 0, emptyPolls = 0, maintenanceCalls = 0;
        double consumerFinished = 0, firstPop = 0, started = 0;
        LockFreeQueueThreadGroup threads(stop, &start);
        // Allocate slots before any joinable thread exists; partial creation is cancelled by the group.
        threads.m_threads.reserve(producers + (phase == 1 ? 1 : 0));
        const LockFreeQueuePoolStatistics before = queue.poolStatistics();
        const Value* ownerData = owners.data();
        // Immutable hot inputs are captured by value; only final results cross threads.
        for (size_t lane = 0; lane < producers; ++lane)
        {
            threads.m_threads.emplace_back([&, lane, bound, perProducer, ownerData]()
            {
                if (!LockFreeQueueBenchmarkAffinity::pin(lane + 1))
                {
                    failure.store(-20);
                    stop.store(true);
                }
                LockFreeQueueProducer<Value> producer;
                if (bound)
                {
                    const int32_t acquired = queue.tryAcquireProducer(producer, true, false);
                    if (acquired != LockFreeQueueSuccess)
                    {
                        failure.store(acquired);
                        stop.store(true);
                    }
                }
                ready.fetch_add(1);
                while (!start.load(std::memory_order_acquire))
                {
                    std::this_thread::yield();
                }
                const size_t offset = lane * perProducer;
                processorBegin[lane] = processor();
                const uint64_t cpuStarted = cpuTicks();
                size_t submitted = 0;
                for (size_t sequence = 0; sequence < perProducer; ++sequence)
                {
                    if ((sequence & 4095) == 0 && stop.load(std::memory_order_relaxed))
                    {
                        break;
                    }
                    const int32_t status = bound ? LockFreeQueueBenchmarkPush::submit(producer, ownerData[offset + sequence]) :
                        LockFreeQueueBenchmarkPush::submit(queue, ownerData[offset + sequence]);
                    if (status != LockFreeQueueSuccess)
                    {
                        failure.store(status);
                        stop.store(true);
                        break;
                    }
                    ++submitted;
                }
                finished[lane] = now();
                cpuUsed[lane] = LockFreeQueueCpuDelta(cpuStarted, cpuTicks());
                processorEnd[lane] = processor();
                sent[lane] = submitted;
                producer.release();
                completed.fetch_add(1, std::memory_order_release);
            });
        }
        /** Consume and verify per-producer identity/FIFO inside the separate and concurrent timing windows
        Captured owners and queue outlive this sole-consumer call; writes consumer counts,
        completion time, CPU observations and failure state for inspection after join
        */
        const auto consume = [&]()
        {
            Value output[64];
            size_t localConsumed = 0, localEmptyPolls = 0, maintained = 0;
            const double deadline = now() + 300;
            bool producersDone = false;
            processorBegin[producers] = processor();
            const uint64_t cpuStarted = cpuTicks();
            while (localConsumed < items && !stop.load(std::memory_order_relaxed))
            {
                size_t count = 0;
                if (prefix)
                {
                    const bool popped = queue.popReadyPrefix(output, 64, count);
                    if (count > 64 || popped != (count != 0))
                    {
                        failure.store(-5);
                        stop.store(true);
                        break;
                    }
                }
                else
                {
                    count = queue.pop(output) ? 1 : 0;
                }
                if (prefix && (localConsumed - maintained >= 1024 || (count == 0 && (localEmptyPolls & 1023) == 0)))
                {
                    if (queue.maintain(64).result != LockFreeQueueSuccess)
                    {
                        failure.store(-6);
                        stop.store(true);
                        break;
                    }
                    ++maintenanceCalls;
                    maintained = localConsumed;
                }
                if (count == 0)
                {
                    ++localEmptyPolls;
                    // 第一次看到全部完成后重新取数，避免漏掉先前空读与完成标记之间的发布。
                    // 分段模式的生产者已退出，已知积压耗尽前不允许读空。
                    if (phase == 0 || (producersDone && queue.empty()))
                    {
                        failure.store(-3);
                        stop.store(true);
                        break;
                    }
                    if ((localEmptyPolls & 4095) == 0)
                    {
                        producersDone = completed.load(std::memory_order_acquire) == producers;
                        if (now() >= deadline)
                        {
                            failure.store(-4);
                            stop.store(true);
                            break;
                        }
                    }
                }
                if (count != 0 && localConsumed == 0)
                {
                    firstPop = now();
                }
                for (size_t index = 0; index < count; ++index)
                {
                    if (!output[index])
                    {
                        failure.store(-1);
                        stop.store(true);
                        break;
                    }
                    const uint64_t identity = output[index]->m_identity;
                    const size_t lane = static_cast<size_t>(identity >> 48);
                    const uint64_t sequence = identity & UINT64_C(0x0000FFFFFFFFFFFF);
                    if (lane >= producers || sequence != expected[lane] || sequence >= perProducer)
                    {
                        failure.store(-2);
                        stop.store(true);
                        break;
                    }
                    ++expected[lane];
                    ++localConsumed;
                }
            }
            // Releasing the last output references is also charged to consumption.
            for (size_t index = 0; index < 64; ++index)
            {
                output[index].reset();
            }
            consumed = localConsumed;
            emptyPolls = localEmptyPolls;
            consumerFinished = now();
            cpuUsed[producers] = LockFreeQueueCpuDelta(cpuStarted, cpuTicks());
            processorEnd[producers] = processor();
        };
        if (phase == 1)
        {
            threads.m_threads.emplace_back([&]()
            {
                if (!LockFreeQueueBenchmarkAffinity::pin(0))
                {
                    failure.store(-21);
                    stop.store(true);
                }
                ready.fetch_add(1);
                while (!start.load(std::memory_order_acquire))
                {
                    std::this_thread::yield();
                }
                consume();
            });
        }
        while (ready.load() != producers + (phase == 1 ? 1 : 0))
        {
            std::this_thread::yield();
        }
        started = now();
        start.store(true, std::memory_order_release);
        threads.join();
        const double producerSeconds = *std::max_element(finished.begin(), finished.end()) - started;
        double consumerStarted = started;
        if (phase == 0)
        {
            consumerStarted = now();
            consume();
        }
        const double consumerSeconds = consumerFinished - consumerStarted;
        if (!std::isfinite(producerSeconds) || !std::isfinite(consumerSeconds) ||
            producerSeconds <= 0 || consumerSeconds <= 0)
        {
            std::cerr << "FAIL id=46 invalid_clock_interval" << std::endl;
            return 3;
        }
        const LockFreeQueuePoolStatistics after = queue.poolStatistics();
        const double firstPopSeconds = firstPop - consumerStarted;
        const bool overlap = phase == 1 && firstPopSeconds < producerSeconds;
        bool valid = firstPopSeconds >= 0 && firstPopSeconds <= consumerSeconds &&
            (phase == 0 || items != 20000000 || overlap) &&
            (prefix ? (maintenanceCalls >= (items - 1) / 1087 &&
                maintenanceCalls <= (items - 1) / 1024 + emptyPolls / 1024 + (emptyPolls % 1024 != 0)) : maintenanceCalls == 0) &&
            failure.load() == 0 && consumed == items && queue.empty() && queue.size() == 0 &&
            after.activeProducers == 0 && after.currentCapacity == before.currentCapacity &&
            after.allocationCalls == before.allocationCalls && after.successfulGrowCount == before.successfulGrowCount;
        for (size_t lane = 0; lane < producers; ++lane)
        {
            valid = valid && sent[lane] == perProducer && expected[lane] == perProducer;
        }
        // 计时结束后再逐项检查唯一持有关系，不在收发循环读共享引用计数。
        for (size_t i = 0; i < items && valid; ++i)
        {
            valid = owners[i].use_count() == 1;
        }
        std::cout << "RESULT case=46 phase=" << (phase == 0 ? "separate" : "concurrent") << " items=" << items
            << " producers=" << producers << " producer_seconds=" << producerSeconds
            << " consumer_seconds=" << consumerSeconds << " first_pop_seconds=" << firstPopSeconds
            << " overlap=" << overlap << " prefix_maintenance_calls=" << maintenanceCalls
            << " producer_items_per_second=" << items / producerSeconds
            << " consumer_items_per_second=" << items / consumerSeconds << " empty_polls=" << emptyPolls
            << " pool_allocations=" << after.allocationCalls - before.allocationCalls
            << " pool_grows=" << after.successfulGrowCount - before.successfulGrowCount
            << " cas_retries=" << after.casRetries - before.casRetries
            << " retained_bytes=" << after.retainedBytes << " status=" << failure.load() << " valid=" << valid << std::endl;
        for (size_t lane = 0; lane <= producers; ++lane)
        {
            std::cout << "LANE phase=" << (phase == 0 ? "separate" : "concurrent") << " index=" << lane
                << " consumer=" << (lane == producers);
            if (cpuUsed[lane] != UINT64_MAX)
            {
                std::cout << " cpu_begin=" << processorBegin[lane] << " cpu_end=" << processorEnd[lane]
                    << " cpu_milliseconds=" << cpuUsed[lane] / 10000.0;
            }
            else
            {
                std::cout << " cpu_metrics_available=0";
            }
            std::cout << std::endl;
        }
        if (!valid)
        {
            return 3;
        }
    }
    return 0;
}

/** Execute this isolated test program and report failure through its exit code
@param [in] argc Number of command-line arguments including the program name
@param [in] argv Argument array borrowed until main returns
@return Zero on success; nonzero for invalid arguments or failed verification
*/
int main(int argc, char** argv)
{
    LockFreeQueueReportTarget();
    if ((argc != 7 && argc != 8) || std::string(argv[1]) != "46")
    {
        std::cerr << "Usage: benchmark 46 producers items bound prefix distributed [reserved]" << std::endl;
        return 2;
    }
    for (int index = 2; index <= 3; ++index)
    {
        const std::string integer(argv[index]);
        if (integer.empty() || integer.find_first_not_of("0123456789") != std::string::npos)
        {
            return 2;
        }
    }
    char* end = nullptr;
    const unsigned long producers = std::strtoul(argv[2], &end, 10);
    if (*end != 0 || producers < 1 || producers > 16)
    {
        return 2;
    }
    const unsigned long items = std::strtoul(argv[3], &end, 10);
    if (*end != 0 || items < producers || items > 20000000 || items % producers != 0)
    {
        return 2;
    }
    for (int index = 4; index < argc; ++index)
    {
        if (std::string(argv[index]) != "0" && std::string(argv[index]) != "1")
        {
            return 2;
        }
    }
    try
    {
        return LockFreeQueueSharedPtrBenchmark::run(producers, items, argv[4][0] == '1', argv[5][0] == '1', argv[6][0] == '1',
            argc == 8 && argv[7][0] == '1');
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL " << error.what() << std::endl;
        return 4;
    }
}