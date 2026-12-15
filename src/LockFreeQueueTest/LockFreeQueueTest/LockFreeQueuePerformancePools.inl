#include <algorithm>

inline int32_t LockFreeQueuePerformancePools::submit(LockFreeQueue<uint64_t>& queue,
    uint64_t value, LockFreeQueueProducer<uint64_t>* producer)
{
#ifdef LOCK_FREE_QUEUE_LIST_MUTEX
    (void)producer;
    LockFreeQueueBenchmarkPush::checked(queue, value);
    return 0;
#else
#if LOCK_FREE_QUEUE_BENCH_VARIANT == 2
    (void)producer;
    return queue.tryPush(value);
#elif LOCK_FREE_QUEUE_BENCH_VARIANT == 3
    return producer->tryPush(value);
#else
#if LOCK_FREE_QUEUE_BENCH_VARIANT == 4
    return LockFreeQueueBenchmarkPush::submit(*producer, value);
#else
    (void)producer;
    return LockFreeQueueBenchmarkPush::submit(queue, value);
#endif
#endif
#endif
}

#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
inline void LockFreeQueuePerformancePools::pool(const LockFreeQueuePoolStatistics& s)
{
    std::cout << "POLICY_POOL capacity=" << s.currentCapacity << " used=" << s.usedNodes <<
        " free=" << s.reusableFreeCapacity << " retired=" << s.retiredNodes <<
        " pending=" << s.retiringBlockCapacity << " reserved=" << s.reservedCapacity <<
        " peak=" << s.peakReservedCapacity << " retained_bytes=" << s.retainedBytes <<
        " allocations=" << s.allocationCalls << " grows=" << s.successfulGrowCount <<
        " retries=" << s.casRetries << " active=" << s.activeProducers << std::endl;
}
#endif

inline bool LockFreeQueuePerformancePools::cycles(const char* name, size_t threshold,
    size_t growth, bool shrink)
{
#ifdef LOCK_FREE_QUEUE_LIST_MUTEX
    std::unique_ptr<LockFreeQueue<uint64_t>> instance(new LockFreeQueue<uint64_t>());
#else
    std::unique_ptr<LockFreeQueue<uint64_t>> instance(new LockFreeQueue<uint64_t>(false));
#endif
    LockFreeQueue<uint64_t>& queue = *instance;
    const size_t count = growth == 0 ? 32768 : 4095;
    const size_t rounds = shrink ? 8 : 4;
    bool valid = true;
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 64;
    config.maximumCapacity = growth == 0 ? -1 : 4096;
    config.growThreshold = threshold;
    if (queue.configurePool(config) != LockFreeQueueSuccess || queue.tryInit() != LockFreeQueueSuccess)
    {
        return false;
    }
    if (growth != 0)
    {
        // Snapshot-only policy; no mutation of the pool from inside its callback.
        valid = queue.setGrowPolicy([growth](const LockFreeQueueGrowContext& c) {
            return growth == 2 ? (std::max)(c.initialCapacity, c.currentCapacity / 2) :
                (growth == 3 ? size_t(512) : size_t(256));
        }) == LockFreeQueueSuccess && valid;
    }

#endif
    std::vector<uint64_t> pushes, pops;
    pushes.reserve((count + 63) / 64);
    pops.reserve((count + 63) / 64);
    for (size_t round = 0; round < rounds; ++round)
    {
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
        if (shrink)
        {
            // Each cycle times growth with shrinking disabled; explicit owner
            // maintenance below is the separately timed physical shrink phase.
            valid = queue.setShrinkPolicy(LockFreeQueueShrinkPolicy()) == LockFreeQueueSuccess && valid;
        }
#endif
        LockFreeQueueProducer<uint64_t>* session = nullptr;
#if LOCK_FREE_QUEUE_BENCH_VARIANT >= 3
        LockFreeQueueProducer<uint64_t> owner;
        if (queue.tryAcquireProducer(owner) != LockFreeQueueSuccess)
        {
            return false;
        }
        session = &owner;
#endif
        LockFreeQueueLatencySampler pushSampler(count, 1 + round * 2), popSampler(count, round * 2);
        pushes.clear();
        pops.clear();
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
        const LockFreeQueuePoolStatistics before = queue.poolStatistics();
#endif
        std::cout << "POLICY case=" << name << " phase=" << (round == 0 || shrink ? "growth" : "reuse") <<
            " cycle=" << round << " threshold=" << threshold << " growth_policy=" << growth <<
    #ifdef LOCK_FREE_QUEUE_LIST_MUTEX
        " finite_limit=-1 items=" << count << std::endl;
#else
        " finite_limit=" << (growth == 0 ? -1 : 4096) << " items=" << count << std::endl;
#endif
        g_lockFreeQueueMeasureCalls.store(0);
        g_lockFreeQueueMeasureBytes.store(0);
        const uint64_t cpuStart = LockFreeQueueMeasurements::cpu();
        const uint64_t started = LockFreeQueueMeasurements::ticks();
        g_lockFreeQueueMeasureAllocations.store(!g_lockFreeQueueMeasureSkipAllocations);
        for (size_t i = 0; i < count; ++i)
        {
            const bool sample = pushSampler.selected(i);
            const uint64_t stamp = sample ? LockFreeQueueRawTicks() : 0;
            if (submit(queue, i + round * count, session) != 0)
            {
                valid = false;
                break;
            }
            if (sample)
            {
                pushes.push_back(LockFreeQueueElapsed(stamp));
            }
        }
        for (size_t i = 0; i < count; ++i)
        {
            uint64_t value = UINT64_MAX;
            const bool sample = popSampler.selected(i);
            const uint64_t stamp = sample ? LockFreeQueueRawTicks() : 0;
            const bool popped = queue.pop(&value);
            if (sample)
            {
                pops.push_back(LockFreeQueueElapsed(stamp));
            }
            valid = popped && value == i + round * count && valid;
        }
        const uint64_t elapsed = LockFreeQueueMeasurements::ticks() - started;
        g_lockFreeQueueMeasureAllocations.store(false);
        const uint64_t cpuElapsed = LockFreeQueueCpuDelta(cpuStart, LockFreeQueueMeasurements::cpu());
        const uint64_t allocations = g_lockFreeQueueMeasureCalls.load();
        const uint64_t bytes = g_lockFreeQueueMeasureBytes.load();
#if LOCK_FREE_QUEUE_BENCH_VARIANT >= 3
        owner.release();
#endif
        valid = queue.empty() && valid;
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
        LockFreeQueuePoolStatistics after = queue.poolStatistics();
        valid = after.activeProducers == 0 && (growth == 0 || after.peakReservedCapacity <= 4096) && valid;
        const size_t expectedCapacity = growth == 0 ? 65536 : 4096;
        const size_t expectedGrows = shrink ? (4096 - before.currentCapacity + 511) / 512 :
            round == 0 ? (growth == 1 ? 16 : 10) : 0;
        valid = after.currentCapacity == expectedCapacity &&
            after.successfulGrowCount == before.successfulGrowCount + expectedGrows &&
            (expectedGrows || (after.allocationCalls == before.allocationCalls && after.retainedBytes == before.retainedBytes)) && valid;
#endif
        std::cout << "POLICY_RESULT operations=" << count << " elapsed_ns=" << elapsed <<
            " items_per_second=" << count * 1e9 / elapsed << LockFreeQueueCpuField(cpuElapsed) <<
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
            " grow_delta=" << after.successfulGrowCount - before.successfulGrowCount <<
#endif
            LockFreeQueueAllocationFields(g_lockFreeQueueMeasureSkipAllocations, allocations, bytes) << " valid=" << valid << std::endl;
        LockFreeQueueMeasurements::latency("push", pushes);
        LockFreeQueueMeasurements::latency("pop", pops);
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
        pool(after);
#endif
        LockFreeQueueMeasurements::resources("policy_drained");
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
        // Cleanup is outside the roundtrip timer and measured separately.
        const uint64_t maintenanceStarted = LockFreeQueueMeasurements::ticks();
        for (size_t pass = 0; pass < 8; ++pass)
        {
            valid = queue.maintain(count * 4 + 1024).result == LockFreeQueueSuccess && valid;
        }
        const uint64_t cleanupNs = LockFreeQueueMeasurements::ticks() - maintenanceStarted;
        after = queue.poolStatistics();
        valid = after.retiredNodes == 0 && after.usedNodes == 1 && valid;
        std::cout << "MAINTENANCE phase=reclaim elapsed_ns=" << cleanupNs << " valid=" << valid << std::endl;
        if (shrink)
        {
            // A positive idle duration must elapse before actual block release.
            valid = queue.setShrinkPolicy([](const LockFreeQueueShrinkContext& c) {
                LockFreeQueueShrinkDecision d = { c.currentCapacity, c.currentCapacity > 1024 ? uint64_t(2) : uint64_t(1) };
                return d;
            }) == LockFreeQueueSuccess && valid;

            // No test clock: wait outside timing, then measure actual detach/free.
            const size_t beforeCapacity = after.currentCapacity;
            const size_t beforeBytes = after.retainedBytes;
            const uint64_t beforeAllocations = after.allocationCalls;
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
            const uint64_t shrinkStarted = LockFreeQueueMeasurements::ticks();
            size_t released = 0;
            for (size_t pass = 0; pass < 8; ++pass)
            {
                const LockFreeQueueMaintenanceResult r = queue.maintain(65536);
                released += r.releasedCapacity;
                valid = r.result == LockFreeQueueSuccess && valid;
            }
            const uint64_t shrinkNs = LockFreeQueueMeasurements::ticks() - shrinkStarted;
            after = queue.poolStatistics();
            valid = after.usedNodes == 1 && after.retainedBytes < beforeBytes && after.allocationCalls == beforeAllocations &&
                released > 0 && after.currentCapacity < beforeCapacity && released == beforeCapacity - after.currentCapacity &&
                // 初始块 64，增长块 512，最后一块截为 448。只允许整块回收。
                (after.currentCapacity == 64 || after.currentCapacity == 512 || after.currentCapacity == 576) && valid;
            std::cout << "MAINTENANCE phase=shrink elapsed_ns=" << shrinkNs <<
                " released=" << released << " before_capacity=" << beforeCapacity <<
                " after_capacity=" << after.currentCapacity << " valid=" << valid << std::endl;
            pool(after);
            LockFreeQueueMeasurements::resources("policy_after_shrink");
        }
#else
        if (shrink)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
            std::cout << "MAINTENANCE NOT_APPLICABLE=std_list_mutex_has_no_pool" << std::endl;
        }
#endif
        if (!valid)
        {
            return false;
        }
    }
    return valid;
}

inline bool LockFreeQueuePerformancePools::pressure(size_t threshold, size_t producers)
{
#ifdef LOCK_FREE_QUEUE_LIST_MUTEX
    std::unique_ptr<LockFreeQueue<uint64_t>> instance(new LockFreeQueue<uint64_t>());
#else
    std::unique_ptr<LockFreeQueue<uint64_t>> instance(new LockFreeQueue<uint64_t>(false));
#endif
    LockFreeQueue<uint64_t>& queue = *instance;
    const size_t count = 200000 / producers;
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 256;
    config.maximumCapacity = 256;
    config.growThreshold = threshold;
    if (queue.configurePool(config) != LockFreeQueueSuccess || queue.tryInit() != LockFreeQueueSuccess)
    {
        return false;
    }

    const LockFreeQueuePoolStatistics initialized = queue.poolStatistics();
#endif
    std::cout << "POLICY case=bounded" << threshold << "_p" << producers << " phase=pressure cycle=0 threshold=" << threshold <<
#ifdef LOCK_FREE_QUEUE_LIST_MUTEX
        " growth_policy=0 finite_limit=-1 items=" << count * producers << std::endl;
#else
        " growth_policy=0 finite_limit=256 items=" << count * producers << std::endl;
#endif
    std::atomic<bool> start(false), stop(false), failed(false);
    std::atomic<size_t> ready(0), completed(0), timed(0);
    std::vector<uint64_t> finished(producers, 0);
    uint64_t firstPop = 0, cpuEnd = 0;
    /** 生产者最后一次入队返回及消费者完成各调用一次，最后到达者关闭测量窗口
    */
    const auto finishTiming = [&]()
    {
        if (timed.fetch_add(1) == producers)
        {
            g_lockFreeQueueMeasureAllocations.store(false);
            cpuEnd = LockFreeQueueMeasurements::cpu();
        }
    };
    std::vector<uint64_t> next(producers, 0);
#if LOCK_FREE_QUEUE_BENCH_VARIANT == 2 || LOCK_FREE_QUEUE_BENCH_VARIANT == 3
    std::vector<uint64_t> refused(producers, 0), full(producers, 0);
#endif
    std::vector<std::vector<uint64_t>> samples(producers);
    LockFreeQueueThreadGroup group(stop, &start);
    group.m_threads.reserve(producers);
    for (size_t lane = 0; lane < producers; ++lane)
    {
        // Each worker owns its sequence, rejection count and latency vector.
        group.m_threads.emplace_back([&, lane]() {
            if (!LockFreeQueueBenchmarkAffinity::pin(lane + 1))
            {
                failed.store(true);
                stop.store(true);
            }
            try
            {
                LockFreeQueueProducer<uint64_t>* session = nullptr;
#if LOCK_FREE_QUEUE_BENCH_VARIANT >= 3
                LockFreeQueueProducer<uint64_t> owner;
                if (queue.tryAcquireProducer(owner) != LockFreeQueueSuccess)
                {
                    failed.store(true);
                    stop.store(true);
                }
                session = &owner;
#endif
#if LOCK_FREE_QUEUE_BENCH_VARIANT == 2 || LOCK_FREE_QUEUE_BENCH_VARIANT == 3
                uint64_t rejected = 0, capacityFailures = 0;
#endif
                LockFreeQueueLatencySampler pushSampler(count, lane + 1);
                std::vector<uint64_t> local;
                local.reserve(((count + 63) / 64) * (lane == 0 ? producers : 1));
                ready.fetch_add(1);
                while (!start.load() && !stop.load())
                {
                    std::this_thread::yield();
                }
                for (size_t index = 0; index < count && !stop.load(); ++index)
                {
                    const bool sample = pushSampler.selected(index);
                    const uint64_t stamp = sample ? LockFreeQueueRawTicks() : 0;
                    for (;;)
                    {
                        const int32_t result = submit(queue, (uint64_t(lane) << 32) | index, session);
                        if (result == 0)
                        {
                            break;
                        }
#if LOCK_FREE_QUEUE_BENCH_VARIANT == 2 || LOCK_FREE_QUEUE_BENCH_VARIANT == 3
                        ++rejected;
                        if (result == LockFreeQueueCapacityLimit)
                        {
                            ++capacityFailures;
                        }
                        else if (!LockFreeQueueBenchmarkPush::transient(result))
#else
                        // 布尔接口提交失败即为不可恢复的失败，列表提交失败会抛异常。
#endif
                        {
                            failed.store(true);
                            stop.store(true);
                        }
                        if (stop.load())
                        {
                            break;
                        }
                        std::this_thread::yield();
                    }
                    if (sample)
                    {
                        local.push_back(LockFreeQueueElapsed(stamp));
                    }
                }
                finished[lane] = LockFreeQueueMeasurements::ticks();
                finishTiming();
#if LOCK_FREE_QUEUE_BENCH_VARIANT == 2 || LOCK_FREE_QUEUE_BENCH_VARIANT == 3
                refused[lane] = rejected;
                full[lane] = capacityFailures;
#endif
                samples[lane].swap(local);
            }
            catch (...)
            {
                failed.store(true);
                stop.store(true);
            }
            completed.fetch_add(1);
        });
    }
    const uint64_t readyDeadline = LockFreeQueueMeasurements::ticks() + 5000000000ULL;
    while (ready.load() != producers && !stop.load() && LockFreeQueueMeasurements::ticks() < readyDeadline)
    {
        std::this_thread::yield();
    }
    bool valid = ready.load() == producers && !stop.load() && LockFreeQueueMeasurements::ticks() < readyDeadline;
    size_t received = 0;
    g_lockFreeQueueMeasureCalls.store(0);
    g_lockFreeQueueMeasureBytes.store(0);
    const uint64_t cpuStart = LockFreeQueueMeasurements::cpu();
    const uint64_t began = LockFreeQueueMeasurements::ticks();
    g_lockFreeQueueMeasureAllocations.store(!g_lockFreeQueueMeasureSkipAllocations);
    start.store(true);
    size_t attempts = 0;
    while (valid && received < count * producers && !stop.load() &&
        ((++attempts & 1023) != 0 || LockFreeQueueMeasurements::ticks() - began < 30000000000ULL))
    {
        uint64_t value = 0;
        if (queue.pop(&value))
        {
            if (received == 0)
            {
                firstPop = LockFreeQueueMeasurements::ticks();
            }
            const size_t lane = static_cast<size_t>(value >> 32);
            valid = lane < producers && uint32_t(value) == next[lane]++ && valid;
            ++received;
        }
        else
        {
            std::this_thread::yield();
        }
    }
    const uint64_t consumerEnd = LockFreeQueueMeasurements::ticks();
    finishTiming();
    stop.store(true);
    if (!valid || failed.load() || received != count * producers)
    {
        valid = false;
        group.cancelAndDrain(queue, completed);
    }
    else
    {
        group.join();
    }
    g_lockFreeQueueMeasureAllocations.store(false);
    const uint64_t producerEnd = *std::max_element(finished.begin(), finished.end());
    const uint64_t elapsed = (std::max)(consumerEnd, producerEnd) - began;
    valid = valid && firstPop >= began && firstPop < producerEnd && consumerEnd >= firstPop;
    const uint64_t cpuElapsed = LockFreeQueueCpuDelta(cpuStart, cpuEnd);
    valid = valid && elapsed != 0 && elapsed < 30000000000ULL && !failed.load() &&
        received == count * producers && queue.empty();
#if LOCK_FREE_QUEUE_BENCH_VARIANT == 2 || LOCK_FREE_QUEUE_BENCH_VARIANT == 3
    uint64_t rejections = 0, capacityRejections = 0;
#endif
    for (size_t lane = 0; lane < producers; ++lane)
    {
        valid = next[lane] == count && valid;
#if LOCK_FREE_QUEUE_BENCH_VARIANT == 2 || LOCK_FREE_QUEUE_BENCH_VARIANT == 3
        rejections += refused[lane];
        capacityRejections += full[lane];
#endif
    }
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
    const LockFreeQueuePoolStatistics after = queue.poolStatistics();
    // The new allocator has two initial allocations. Extra publication segments
    // are a bounded metadata cache, not extra payload capacity. Keep measuring
    // their actual allocations inside the workload; do not prewarm them away.
    const size_t auxiliaryLimit = config.maximumProducers * 4 + 4;
    valid = after.currentCapacity == 256 && after.peakReservedCapacity == 256 && after.activeProducers == 0 &&
        after.successfulGrowCount == 0 && initialized.allocationCalls == 2 &&
        after.allocationCalls >= initialized.allocationCalls &&
        after.allocationCalls - initialized.allocationCalls <= auxiliaryLimit &&
        after.retainedBytes == initialized.retainedBytes +
            (after.allocationCalls - initialized.allocationCalls) * sizeof(LockFreeQueueArena<uint64_t>::Segment) && valid;
    // Preserve the exact empty-pool oracle after explicitly returning private
    // batches. This cleanup is outside timing, and never changes accepted data.
    const uint64_t cleanupStarted = LockFreeQueueMeasurements::ticks();
    valid = queue.maintain(config.maximumProducers * 8 + 1024).result == LockFreeQueueSuccess && valid;
    const uint64_t cleanupNs = LockFreeQueueMeasurements::ticks() - cleanupStarted;
    std::cout << "MAINTENANCE phase=reclaim elapsed_ns=" << cleanupNs << " valid=" << valid << std::endl;
    const LockFreeQueuePoolStatistics reclaimed = queue.poolStatistics();
    valid = reclaimed.usedNodes == 1 && reclaimed.reusableFreeCapacity == 255 &&
        reclaimed.retiredNodes == 0 && reclaimed.reservedCapacity == 0 && valid;
#endif
    std::cout << "POLICY_RESULT operations=" << received << " elapsed_ns=" << elapsed <<
        " producer_elapsed_ns=" << producerEnd - began << " consumer_elapsed_ns=" << consumerEnd - began <<
        " first_pop_ns=" << (firstPop >= began ? firstPop - began : 0) <<
        " items_per_second=" << (elapsed ? received * 1e9 / elapsed : 0.0) << LockFreeQueueCpuField(cpuElapsed) <<
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
        " grow_delta=" << after.successfulGrowCount - initialized.successfulGrowCount <<
#endif
        LockFreeQueueAllocationFields(g_lockFreeQueueMeasureSkipAllocations, g_lockFreeQueueMeasureCalls.load(), g_lockFreeQueueMeasureBytes.load()) <<
#if LOCK_FREE_QUEUE_BENCH_VARIANT == 2 || LOCK_FREE_QUEUE_BENCH_VARIANT == 3
        " rejected_retries=" << rejections << " capacity_rejections=" << capacityRejections <<
#else
        " retry_metrics_available=0" <<
#endif
        " valid=" << valid << std::endl;
    LockFreeQueueMeasurements::latency("push_including_retry", samples);
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
    pool(reclaimed);
#endif
    LockFreeQueueMeasurements::resources("bounded_after_join");
    return valid;
}

inline bool LockFreeQueuePerformancePools::run()
{
    bool valid = cycles("default_zero", 0, 0, false);
    valid = cycles("default_positive", 8, 0, false) && valid;
    valid = cycles("finite_fixed_zero", 0, 1, false) && valid;
    valid = cycles("finite_fixed_positive", 8, 1, false) && valid;
    valid = cycles("finite_proportional", 8, 2, false) && valid;
    valid = cycles("shrink_regrow_zero", 0, 3, true) && valid;
    valid = cycles("shrink_regrow_positive", 8, 3, true) && valid;
    for (size_t p = 1; p <= 16; p *= 4)
    {
        valid = pressure(0, p) && valid;
        valid = pressure(1, p) && valid;
    }
    std::cout << (valid ? "PASS" : "FAIL") << " id=38" << std::endl;
    return valid;
}