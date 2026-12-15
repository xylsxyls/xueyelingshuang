#pragma once

// 两个独立可执行程序各包含一次，统一计时、分配计数、取样和校验。
// 预热方式和容量约束由各驱动单独定义，计时窗口与分派逻辑共用。
bool g_lockFreeQueueMeasureSkipAllocations = false;
bool g_lockFreeQueueMeasurePreallocated = false;
std::atomic<bool> g_lockFreeQueueMeasureAllocations(false);
std::atomic<uint64_t> g_lockFreeQueueMeasureCalls(0);
std::atomic<uint64_t> g_lockFreeQueueMeasureBytes(0);

#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
/** 在配置前检查被测队列所需的原子对齐
@param [in] queue 本轮队列
@return 起始地址符合该模板类型的对齐要求
*/
static bool LockFreeQueueAligned(const LockFreeQueue<uint64_t>& queue)
{
    const size_t queueAlignment = std::alignment_of<LockFreeQueue<uint64_t>>::value;
    const volatile uintptr_t address = reinterpret_cast<uintptr_t>(&queue);
    if (address % queueAlignment != 0)
    {
        std::cout << "FAIL queue_atomic_alignment address=" << address << " required=" << queueAlignment << std::endl;
        return false;
    }
    return true;
}
#endif

/** 在计时外预热并按序取回全部项，队列另做四次回收
@param [in,out] queue 已初始化的空队列或链表参照
@param [in] itemCount 本轮驱动选定的预热项数
@return 数据和回收结果均正确
*/
static bool LockFreeQueueWarmPool(LockFreeQueue<uint64_t>& queue, size_t itemCount)
{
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
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
    for (size_t pass = 0; pass < 4; ++pass)
    {
        valid = queue.maintain(itemCount + 1).result == LockFreeQueueSuccess && valid;
    }
#endif
    return valid;
}

/** 按实际驱动选择首次初始化方式，随后要配置池时不先建立默认池
@return 当前负载独占的队列，列表对照始终使用默认构造
*/
template <class Value>
static std::unique_ptr<LockFreeQueue<Value>> LockFreeQueueWorkload()
{
#ifdef LOCK_FREE_QUEUE_LIST_MUTEX
    return std::unique_ptr<LockFreeQueue<Value>>(new LockFreeQueue<Value>());
#else
#ifdef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
    const bool immediate = !g_lockFreeQueueMeasurePreallocated;
#else
    const bool immediate = g_lockFreeQueueBenchmarkProfile == 2;
#endif
    return std::unique_ptr<LockFreeQueue<Value>>(new LockFreeQueue<Value>(immediate));
#endif
}

#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
/** 判断并发计时路径能否重试同一项，重试次数和时间计入本轮
@param [in] result 本次提交的返回值
@return 争用可重试。只有有限动态池允许末批预算已预留但尚未发布时的容量拒绝
*/
static bool LockFreeQueueRetryMeasurement(int32_t result)
{
#ifndef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
    if (g_lockFreeQueueBenchmarkProfile == 4 && result == LockFreeQueueCapacityLimit)
    {
        return true;
    }
#endif
    return LockFreeQueueBenchmarkPush::transient(result);
}

/** 在工作线程收回后输出与当前测量相同的池快照
@param [in] stats 本次测量对应的队列统计
*/
static void LockFreeQueueReportPool(const LockFreeQueuePoolStatistics& stats)
{
    std::cout << "POOL capacity=" << stats.currentCapacity << " retained_bytes=" << stats.retainedBytes <<
        " protection_bytes=" << stats.protectionBytes << " retries=" << stats.casRetries <<
        " active_producers=" << stats.activeProducers << std::endl;
}
#endif

void* operator new(size_t bytes)
{
    void* memory = std::malloc(bytes == 0 ? 1 : bytes);
    if (memory == nullptr)
    {
        throw std::bad_alloc();
    }
    if (g_lockFreeQueueMeasureAllocations.load(std::memory_order_relaxed))
    {
        g_lockFreeQueueMeasureCalls.fetch_add(1, std::memory_order_relaxed);
        g_lockFreeQueueMeasureBytes.fetch_add(bytes, std::memory_order_relaxed);
    }
    return memory;
}

void operator delete(void* memory) throw()
{
    std::free(memory);
}

void* operator new[](size_t bytes)
{
    return ::operator new(bytes);
}

void operator delete[](void* memory) throw()
{
    ::operator delete(memory);
}

#include "LockFreeQueueTestClock.h"

uint64_t LockFreeQueueMeasurements::ticks()
{
    return LockFreeQueueNanoseconds(LockFreeQueueRawTicks());
}

uint64_t LockFreeQueueMeasurements::cpu()
{
#ifdef _WIN32
    FILETIME creation, exitTime, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exitTime, &kernel, &user))
    {
        return UINT64_MAX;
    }
    return ((uint64_t(kernel.dwHighDateTime) << 32) + kernel.dwLowDateTime +
        (uint64_t(user.dwHighDateTime) << 32) + user.dwLowDateTime) * 100;
#else
    return UINT64_MAX;
#endif
}

void LockFreeQueueMeasurements::resources(const char* phase)
{
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX memory = {};
    memory.cb = sizeof(memory);
    const BOOL memoryOK = GetProcessMemoryInfo(GetCurrentProcess(),
        reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory));
    DWORD handles = 0;
    const BOOL handlesOK = GetProcessHandleCount(GetCurrentProcess(), &handles);
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    size_t threads = 0;
    bool threadsOK = false;
    THREADENTRY32 entry = {};
    entry.dwSize = sizeof(entry);
    if (snapshot != INVALID_HANDLE_VALUE && Thread32First(snapshot, &entry))
    {
        do
        {
            threads += entry.th32OwnerProcessID == GetCurrentProcessId() ? 1 : 0;
        } while (Thread32Next(snapshot, &entry));
        threadsOK = GetLastError() == ERROR_NO_MORE_FILES && threads != 0;
    }
    if (snapshot != INVALID_HANDLE_VALUE)
    {
        CloseHandle(snapshot);
    }
    std::cout << "RESOURCE phase=" << phase << " memory_ok=" << memoryOK << " handles_ok=" << handlesOK <<
        " private_bytes=" << memory.PrivateUsage << " working_set=" << memory.WorkingSetSize <<
        " peak_working_set=" << memory.PeakWorkingSetSize <<
        " handles=" << handles << " threads_ok=" << threadsOK << " threads=" << threads << std::endl;
#else
    std::cout << "RESOURCE phase=" << phase << " NOT_RUN=native_resource_probe" << std::endl;
#endif
}

void LockFreeQueueMeasurements::latency(const char* operation, std::vector<std::vector<uint64_t>>& lanes)
{
    if (lanes.empty())
    {
        return;
    }
    std::vector<uint64_t>& combined = lanes.front();
    size_t count = combined.size();
    for (size_t i = 1; i < lanes.size(); ++i)
    {
        count += lanes[i].size();
    }
    combined.reserve(count);
    for (size_t i = 1; i < lanes.size(); ++i)
    {
        combined.insert(combined.end(), lanes[i].begin(), lanes[i].end());
    }
    latency(operation, combined);
}

void LockFreeQueueMeasurements::latency(const char* operation, std::vector<uint64_t>& samples)
{
    if (samples.empty())
    {
        return;
    }
    const size_t last = samples.size() - 1;
    const size_t positions[] = {last / 2, last * 95 / 100, last * 99 / 100, last};
    // 保留已选位置，只在右侧区间选下一个分位，少量样本可能共用同一下标。
    size_t first = 0;
    for (size_t i = 0; i < 4; ++i)
    {
        const size_t at = positions[i];
        if (at >= first)
        {
            std::nth_element(samples.begin() + first, samples.begin() + at, samples.end());
            first = at + 1;
        }
    }
    std::cout << "LATENCY operation=" << operation << " samples=" << samples.size() <<
        " p50_ns=" << samples[positions[0]] << " p95_ns=" << samples[positions[1]] <<
        " p99_ns=" << samples[positions[2]] << " max_ns=" << samples.back() << std::endl;
}

bool LockFreeQueueMeasurements::burst(size_t width, size_t rounds)
{
    auto instance = LockFreeQueueWorkload<uint64_t>();
    LockFreeQueue<uint64_t>& queue = *instance;
    std::vector<uint64_t> pushes, pops;
    pushes.reserve((width * rounds + 63) / 64);
    pops.reserve((width * rounds + 63) / 64);
    uint64_t allocationBaseline = 0;
#ifdef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
    if (g_lockFreeQueueMeasurePreallocated)
    {
        if (!preparePool(queue, width, allocationBaseline))
        {
            return false;
        }
    }
    else
    {
        // Warm the same retained capacity before measuring hot paths.
        for (size_t i = 0; i < width; ++i)
        {
            LockFreeQueueBenchmarkPush::checked(queue, i);
        }
        queue.clear();
    }
#else
    std::cout << "BURST_BEGIN width=" << width << std::endl;
    if (!preparePool(queue, width, allocationBaseline))
    {
        return false;
    }
#endif
#if LOCK_FREE_QUEUE_BENCH_VARIANT >= 3
    LockFreeQueueProducer<uint64_t> producer;
    if (queue.tryAcquireProducer(producer) != LockFreeQueueSuccess)
    {
        return false;
    }
#endif
    g_lockFreeQueueMeasureCalls.store(0);
    LockFreeQueueLatencySampler pushSampler(width * rounds, 1), popSampler(width * rounds);
    g_lockFreeQueueMeasureBytes.store(0);
    const uint64_t cpuStart = cpu();
    const uint64_t start = ticks();
    bool valid = true;
    g_lockFreeQueueMeasureAllocations.store(!g_lockFreeQueueMeasureSkipAllocations);
    for (size_t round = 0; round < rounds; ++round)
    {
        for (size_t i = 0; i < width; ++i)
        {
            const bool sample = pushSampler.selected(round * width + i);
            const uint64_t begin = sample ? LockFreeQueueRawTicks() : 0;
#if LOCK_FREE_QUEUE_BENCH_VARIANT <= 1
            LockFreeQueueBenchmarkPush::checked(queue, round * width + i);
#elif LOCK_FREE_QUEUE_BENCH_VARIANT == 2
            valid = queue.tryPush(round * width + i) == LockFreeQueueSuccess && valid;
#elif LOCK_FREE_QUEUE_BENCH_VARIANT == 3
            valid = producer.tryPush(round * width + i) == LockFreeQueueSuccess && valid;
#else
            LockFreeQueueBenchmarkPush::checked(producer, round * width + i);
#endif
            if (sample)
            {
                pushes.push_back(LockFreeQueueElapsed(begin));
            }
        }
        for (size_t i = 0; i < width; ++i)
        {
            uint64_t value = UINT64_MAX;
            const bool sample = popSampler.selected(round * width + i);
            const uint64_t begin = sample ? LockFreeQueueRawTicks() : 0;
            const bool popped = queue.pop(&value);
            if (sample)
            {
                pops.push_back(LockFreeQueueElapsed(begin));
            }
            valid = popped && value == round * width + i && valid;
        }
    }
    g_lockFreeQueueMeasureAllocations.store(false);
    const uint64_t elapsed = ticks() - start;
    const uint64_t cpuElapsed = LockFreeQueueCpuDelta(cpuStart, cpu());
#if LOCK_FREE_QUEUE_BENCH_VARIANT >= 3
    producer.release();
#endif
#ifdef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
    if (g_lockFreeQueueMeasurePreallocated)
    {
        valid = verifyPool(queue, width, allocationBaseline) && valid;
    }
#else
    valid = verifyPool(queue, width, allocationBaseline) && valid;
#endif
    std::cout << "BURST width=" << width << " rounds=" << rounds << " items=" << width * rounds <<
        " elapsed_ns=" << elapsed << LockFreeQueueCpuField(cpuElapsed) << " items_per_second=" <<
        (double(width) * rounds * 1000000000.0 / elapsed) << LockFreeQueueAllocationFields(g_lockFreeQueueMeasureSkipAllocations, g_lockFreeQueueMeasureCalls.load(), g_lockFreeQueueMeasureBytes.load()) << " valid=" << valid << std::endl;
#ifdef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
    LockFreeQueueReportPool(queue.poolStatistics());
#elif defined(LOCK_FREE_QUEUE_LIST_MUTEX)
    std::cout << "POOL NOT_APPLICABLE=list_has_no_node_pool container_object_bytes=" << sizeof(queue) << std::endl;
#endif
    latency("push", pushes);
    latency("pop", pops);
    resources("drained");
    return valid && queue.empty();
}

bool LockFreeQueueMeasurements::concurrent(size_t producers, size_t count)
{
    auto instance = LockFreeQueueWorkload<uint64_t>();
    LockFreeQueue<uint64_t>& queue = *instance;
    uint64_t allocationBaseline = 0;
    // 即使消费者暂时停顿，各生产者的私有缓存也不能挤占剩余投递量。
    const size_t limit = (std::numeric_limits<size_t>::max)();
    if (!count || !producers || count > limit - 64 || producers > limit / (count + 64))
    {
        return false;
    }
    const size_t slots = producers * (count + 64);
#ifdef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
    const bool preallocated = g_lockFreeQueueMeasurePreallocated;
#else
    const bool preallocated = true;
#endif
    if (preallocated && !preparePool(queue, slots, allocationBaseline))
    {
        return false;
    }
    std::vector<uint64_t> next(producers, 0);
    std::vector<uint64_t> popSamples;
    std::vector<std::vector<uint64_t>> pushSamples(producers);
    std::atomic<bool> start(false), stop(false), error(false);
    std::atomic<size_t> ready(0);
    std::vector<uint64_t> finished(producers);
    std::atomic<uint64_t> refused(0);
    std::atomic<size_t> timedLanes(0);
    uint64_t cpuEnd = 0;
    LockFreeQueueThreadGroup group(stop, &start);
    std::vector<std::thread>& workers = group.m_threads;
    workers.reserve(producers);
    popSamples.reserve((producers * count + 63) / 64);
    for (size_t lane = 0; lane < producers; ++lane)
    {
        pushSamples[lane].reserve((count / 64 + 1) * (lane == 0 ? producers : 1));
        workers.emplace_back([&, lane]() {
            std::vector<uint64_t> localSamples;
            localSamples.swap(pushSamples[lane]);
            LockFreeQueueLatencySampler pushSampler(count, lane + 1);
            uint64_t localRefused = 0;
            if (!LockFreeQueueBenchmarkAffinity::pin(lane + 1))
            {
                error.store(true);
                stop.store(true);
            }
            try
            {
            ready.fetch_add(1);
            while (!start.load())
            {
                std::this_thread::yield();
            }
            for (size_t i = 0; i < count && !stop.load(); ++i)
            {
                const bool sample = pushSampler.selected(i);
                const uint64_t begin = sample ? LockFreeQueueRawTicks() : 0;
                const uint64_t value = (uint64_t(lane) << 32) | i;
#ifdef LOCK_FREE_QUEUE_LIST_MUTEX
                LockFreeQueueBenchmarkPush::checked(queue, value);
#else
                do
                {
                    const LockFreeQueueResult result = queue.tryPush(value);
                    if (result == LockFreeQueueSuccess)
                    {
                        break;
                    }
                    if (!LockFreeQueueRetryMeasurement(result))
                    {
                        error.store(true);
                        stop.store(true);
                    }
                    ++localRefused;
                    std::this_thread::yield();
                } while (!stop.load());
#endif
                if (sample)
                {
                    localSamples.push_back(LockFreeQueueElapsed(begin));
                }
            }
            }
            catch (...)
            {
                error.store(true);
                stop.store(true);
            }
            finished[lane] = ticks();
            if (timedLanes.fetch_add(1) + 1 == producers + 1)
            {
                g_lockFreeQueueMeasureAllocations.store(false);
                cpuEnd = cpu();
            }
            pushSamples[lane].swap(localSamples);
            refused.fetch_add(localRefused, std::memory_order_relaxed);
        });
    }
    while (ready.load() != producers)
    {
        std::this_thread::yield();
    }
    g_lockFreeQueueMeasureCalls.store(0);
    g_lockFreeQueueMeasureBytes.store(0);
    const uint64_t cpuStart = cpu();
    LockFreeQueueLatencySampler popSampler(producers * count);
    const uint64_t begin = ticks();
    const uint64_t deadline = begin + 30000000000ULL;
    size_t received = 0;
    bool valid = true;
    g_lockFreeQueueMeasureAllocations.store(!g_lockFreeQueueMeasureSkipAllocations);
    start.store(true);
    // 每 1024 次尝试检查超时，空读也计入，结束时再严格核对期限。
    uint64_t firstPop = 0;
    size_t attempts = 0;
    while (received < producers * count && !stop.load() &&
        ((++attempts & 1023) != 0 || ticks() < deadline))
    {
        uint64_t value = 0;
        const bool sample = popSampler.selected(received);
        const uint64_t popStart = sample ? LockFreeQueueRawTicks() : 0;
        if (queue.pop(&value))
        {
            if (sample)
            {
                popSamples.push_back(LockFreeQueueElapsed(popStart));
            }
            if (received == 0)
            {
                firstPop = ticks();
            }
            ++received;
            const size_t lane = static_cast<size_t>(value >> 32);
            if (lane >= producers || uint32_t(value) != next[lane]++)
            {
                valid = false;
            }
        }
        else
        {
            std::this_thread::yield();
        }
    }
    const uint64_t consumerEnd = ticks();
    valid = valid && consumerEnd < deadline;
    if (timedLanes.fetch_add(1) + 1 == producers + 1)
    {
        g_lockFreeQueueMeasureAllocations.store(false);
        cpuEnd = cpu();
    }
    stop.store(true);
    group.join();
    const uint64_t producerEnd = *std::max_element(finished.begin(), finished.end());
    valid = valid && firstPop >= begin && firstPop < producerEnd && producerEnd < deadline;
    const uint64_t elapsed = (std::max)(consumerEnd, producerEnd) - begin;
    const uint64_t cpuElapsed = LockFreeQueueCpuDelta(cpuStart, cpuEnd);
    for (size_t lane = 0; lane < producers; ++lane)
    {
        valid = next[lane] == count && valid;
    }
    valid = valid && !error.load() && received == producers * count && queue.empty() && !queue.pop(nullptr);
    if (preallocated)
    {
        valid = verifyPool(queue, slots, allocationBaseline) && valid;
    }
    std::cout << "MPSC producers=" << producers << " items=" << received << " elapsed_ns=" << elapsed <<
        " producer_elapsed_ns=" << producerEnd - begin <<
        " consumer_elapsed_ns=" << consumerEnd - begin <<
        " first_pop_ns=" << firstPop - begin <<
        LockFreeQueueCpuField(cpuElapsed) << " items_per_second=" << received * 1000000000.0 / elapsed <<
        LockFreeQueueAllocationFields(g_lockFreeQueueMeasureSkipAllocations, g_lockFreeQueueMeasureCalls.load(), g_lockFreeQueueMeasureBytes.load()) <<
        " rejected_retries=" << refused.load() << " valid=" << valid << std::endl;
    latency("push", pushSamples);
    latency("pop", popSamples);
#ifdef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
    LockFreeQueueReportPool(queue.poolStatistics());
#endif
    resources("joined");
    return valid;
}

bool LockFreeQueueMeasurements::producersOnly(size_t producers, size_t count)
{
    auto instance = LockFreeQueueWorkload<uint64_t>();
    LockFreeQueue<uint64_t>& queue = *instance;
    // Identical physical headroom for all pooled versions. One maximum private
    // batch per active producer prevents a cached batch from becoming pressure.
    const size_t capacityItems = producers * count + producers * 64;
    uint64_t baseline = 0;
    if (!preparePool(queue, capacityItems, baseline))
    {
        return false;
    }
    std::atomic<bool> start(false), stop(false), failed(false);
    std::vector<uint64_t> finished(producers);
    std::atomic<uint64_t> refused(0);
    std::atomic<size_t> ready(0);
    std::vector<std::vector<uint64_t>> samples(producers);
    std::atomic<size_t> timedProducers(0);
    uint64_t cpuEnd = 0;
    LockFreeQueueThreadGroup group(stop, &start);
    for (size_t lane = 0; lane < producers; ++lane)
    {
        samples[lane].reserve((count / 64 + 1) * (lane == 0 ? producers : 1));
        group.m_threads.emplace_back([&, lane]() {
            std::vector<uint64_t> localSamples;
            localSamples.swap(samples[lane]);
            LockFreeQueueLatencySampler pushSampler(count, lane + 1);
            uint64_t localRefused = 0;
            if (!LockFreeQueueBenchmarkAffinity::pin(lane + 1))
            {
                failed.store(true);
                stop.store(true);
            }
            ready.fetch_add(1);
            while (!start.load())
            {
                std::this_thread::yield();
            }
            try
            {
                for (size_t index = 0; index < count && !stop.load(); ++index)
                {
                    const uint64_t value = (uint64_t(lane) << 32) | index;
                    const bool sample = pushSampler.selected(index);
                    const uint64_t began = sample ? LockFreeQueueRawTicks() : 0;
#ifdef LOCK_FREE_QUEUE_LIST_MUTEX
                    LockFreeQueueBenchmarkPush::checked(queue, value);
#else
                    for (;;)
                    {
                        const LockFreeQueueResult result = queue.tryPush(value);
                        if (result == LockFreeQueueSuccess)
                        {
                            break;
                        }
                        ++localRefused;
                        if (!LockFreeQueueRetryMeasurement(result) || stop.load())
                        {
                            failed.store(true);
                            stop.store(true);
                            break;
                        }
                        std::this_thread::yield();
                    }
#endif
                    if (sample)
                    {
                        localSamples.push_back(LockFreeQueueElapsed(began));
                    }
                }
            }
            catch (...)
            {
                failed.store(true);
                stop.store(true);
            }
            finished[lane] = ticks();
            // 以最终完成的线程为准收口计费窗口，不计入调用方收尾。
            if (timedProducers.fetch_add(1) + 1 == producers)
            {
                g_lockFreeQueueMeasureAllocations.store(false);
                cpuEnd = cpu();
            }
            samples[lane].swap(localSamples);
            refused.fetch_add(localRefused, std::memory_order_relaxed);
        });
    }
    while (ready.load() != producers)
    {
        std::this_thread::yield();
    }
    g_lockFreeQueueMeasureCalls.store(0);
    g_lockFreeQueueMeasureBytes.store(0);
    const uint64_t cpuStart = cpu();
    const uint64_t begin = ticks();
    g_lockFreeQueueMeasureAllocations.store(!g_lockFreeQueueMeasureSkipAllocations);
    start.store(true);
    // The caller performs no queue reads, pops or validation during enqueue.
    group.join();
    const uint64_t elapsed = *std::max_element(finished.begin(), finished.end()) - begin;
    const uint64_t cpuElapsed = LockFreeQueueCpuDelta(cpuStart, cpuEnd);
    bool valid = !failed.load() && queue.size() == producers * count;
    std::vector<uint64_t> next(producers, 0);
    size_t received = 0;
    uint64_t value = 0;
    while (queue.pop(&value))
    {
        const size_t lane = static_cast<size_t>(value >> 32);
        if (lane >= producers || uint32_t(value) != next[lane]++)
        {
            valid = false;
        }
        ++received;
    }
    valid = received == producers * count && queue.empty() && valid;
    for (size_t lane = 0; lane < producers; ++lane)
    {
        valid = next[lane] == count && valid;
    }
    valid = verifyPool(queue, capacityItems, baseline) && valid;
    std::cout << "PRODUCERS_ONLY producers=" << producers << " items=" << received <<
        " capacity_items=" << capacityItems << " elapsed_ns=" << elapsed << LockFreeQueueCpuField(cpuElapsed) <<
        " items_per_second=" << received * 1e9 / elapsed <<
        LockFreeQueueAllocationFields(g_lockFreeQueueMeasureSkipAllocations, g_lockFreeQueueMeasureCalls.load(), g_lockFreeQueueMeasureBytes.load()) <<
        " rejected_retries=" << refused.load() << " valid=" << valid << std::endl;
    latency("push", samples);
#ifdef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
    LockFreeQueueReportPool(queue.poolStatistics());
#endif
    return valid;
}

bool LockFreeQueueMeasurements::backlog(size_t count)
{
    auto instance = LockFreeQueueWorkload<uint64_t>();
    LockFreeQueue<uint64_t>& queue = *instance;
#ifndef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
    uint64_t allocationBaseline = 0;
    if (!preparePool(queue, count, allocationBaseline))
    {
        return false;
    }
#endif
    std::vector<uint64_t> samples(count);
    for (size_t i = 0; i < count; ++i)
    {
        LockFreeQueueBenchmarkPush::checked(queue, i);
    }
    bool valid = true;
    for (size_t i = 0; i < count; ++i)
    {
        uint64_t value = UINT64_MAX;
        const uint64_t start = LockFreeQueueRawTicks();
        const bool popped = queue.pop(&value);
        samples[i] = LockFreeQueueElapsed(start);
        valid = popped && value == i && valid;
    }
    std::cout << "BACKLOG count=" << count << " first_pop_ns=" << samples.front() << " valid=" << valid << std::endl;
    latency("pop_backlog", samples);
    return valid && queue.empty();
}

bool LockFreeQueueMeasurements::poolPaths()
{
#ifndef LOCK_FREE_QUEUE_LIST_MUTEX
    std::vector<uint64_t> growth, full, shrink;
    growth.reserve(50);
    full.reserve(50);
    shrink.reserve(50);
    size_t beforeBytes = 0, afterBytes = 0;
    bool valid = true;
    for (size_t round = 0; round < 50; ++round)
    {
        std::unique_ptr<LockFreeQueue<uint64_t>> instance(new LockFreeQueue<uint64_t>(false));
        LockFreeQueue<uint64_t>& queue = *instance;
        LockFreeQueuePoolConfig config;
        config.initialCapacity = 2;
        config.maximumCapacity = 8;
        config.maximumProducers = 8;
        if (queue.configurePool(config) != LockFreeQueueSuccess || queue.tryInit() != LockFreeQueueSuccess ||
            queue.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(2); }) != LockFreeQueueSuccess)
        {
            return false;
        }
        LockFreeQueueBenchmarkPush::checked(queue, 0);
        uint64_t start = LockFreeQueueRawTicks();
        const LockFreeQueueResult expanded = queue.tryPush(1);
        growth.push_back(LockFreeQueueElapsed(start));
        valid = expanded == LockFreeQueueSuccess && valid;
        if (!valid || queue.poolStatistics().currentCapacity != 4 || queue.poolStatistics().successfulGrowCount != 1)
        {
            return false;
        }
        for (uint64_t i = 2; i < 7; ++i)
        {
            LockFreeQueueBenchmarkPush::checked(queue, i);
        }
        start = LockFreeQueueRawTicks();
        const LockFreeQueueResult rejected = queue.tryPush(7);
        full.push_back(LockFreeQueueElapsed(start));
        valid = rejected == LockFreeQueueCapacityLimit && valid;
        for (uint64_t i = 0; i < 7; ++i)
        {
            uint64_t value = UINT64_MAX;
            valid = queue.pop(&value) && value == i && valid;
        }
        if (queue.poolStatistics().currentCapacity != 8 || queue.poolStatistics().successfulGrowCount != 3 ||
            queue.setShrinkPolicy([](const LockFreeQueueShrinkContext&) {
                LockFreeQueueShrinkDecision decision = { 100, 1 };
                return decision;
            }) != LockFreeQueueSuccess || queue.maintain(128).result != LockFreeQueueSuccess)
        {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        beforeBytes = queue.poolStatistics().retainedBytes;
        start = LockFreeQueueRawTicks();
        const LockFreeQueueMaintenanceResult first = queue.maintain(128);
        const LockFreeQueueMaintenanceResult second = queue.maintain(128);
        shrink.push_back(LockFreeQueueElapsed(start));
        afterBytes = queue.poolStatistics().retainedBytes;
        valid = first.result == LockFreeQueueSuccess && second.result == LockFreeQueueSuccess &&
            first.releasedCapacity + second.releasedCapacity == 6 &&
            queue.poolStatistics().currentCapacity == 2 && beforeBytes > afterBytes && valid;
    }
    latency("growth_allocate_publish", growth);
    latency("full_pool_reject", full);
    latency("shrink_detach_free_budget256", shrink);
    std::cout << "SHRINK before_retained_bytes=" << beforeBytes << " after_retained_bytes=" << afterBytes <<
        " initial_capacity=2 drained_capacity=2 valid=" << valid << std::endl;
    return valid;
#else
    std::cout << "POOL_PATHS NOT_APPLICABLE=std_list_mutex_has_no_pool" << std::endl;
    return true;
#endif
}

bool LockFreeQueueMeasurements::payloadCost()
{
    std::unique_ptr<LockFreeQueue<std::shared_ptr<std::vector<int32_t>>>> instance(new LockFreeQueue<std::shared_ptr<std::vector<int32_t>>>());
    LockFreeQueue<std::shared_ptr<std::vector<int32_t>>>& queue = *instance;
    std::vector<uint64_t> direct, queued;
    direct.reserve(64);
    queued.reserve(64);
    bool valid = true;
    for (size_t i = 0; i < 64; ++i)
    {
        std::shared_ptr<std::vector<int32_t>> value = std::make_shared<std::vector<int32_t>>(65536, 9);
        std::weak_ptr<std::vector<int32_t>> directWeak(value);
        uint64_t start = LockFreeQueueRawTicks();
        value.reset();
        direct.push_back(LockFreeQueueElapsed(start));
        valid = directWeak.expired() && valid;
        value = std::make_shared<std::vector<int32_t>>(65536, 9);
        std::weak_ptr<std::vector<int32_t>> weak = value;
        LockFreeQueueBenchmarkPush::checked(queue, value);
        value.reset();
        valid = weak.use_count() == 1 && valid;
        start = LockFreeQueueRawTicks();
        const bool popped = queue.pop(nullptr);
        queued.push_back(LockFreeQueueElapsed(start));
        valid = popped && weak.expired() && queue.empty() && valid;
    }
    latency("direct_destroy_256kb_payload", direct);
    latency("pop_destroy_256kb_payload", queued);
    return valid;
}

#ifdef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
// 独立 ID 35 使用绑定 tryPush。ID 5 的突发段用 queue.push，并发段用 queue.tryPush 并计入重试。
#define LOCK_FREE_QUEUE_BENCH_VARIANT 3
#endif

bool LockFreeQueueMeasurements::registered(size_t producers, size_t count, bool consume)
{
    auto instance = LockFreeQueueWorkload<uint64_t>();
    LockFreeQueue<uint64_t>& queue = *instance;
    const size_t capacityItems = producers * count + producers * 64;
#ifndef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
    std::cout << "SCENARIO phase=" << (consume ? "mpsc" : "producer") << " producers=" << producers << std::endl;
#endif
    uint64_t allocationBaseline = 0;
    if (!preparePool(queue, capacityItems, allocationBaseline))
    {
        return false;
    }
    LockFreeQueueBenchmarkControl control;
    std::atomic<bool>& start = control.m_start;
    std::atomic<bool>& stop = control.m_stop;
    std::atomic<bool>& failed = control.m_failed;
    std::atomic<size_t>& ready = control.m_ready;
    std::atomic<size_t>& done = control.m_done;
    std::vector<uint64_t> finished(producers);
#if LOCK_FREE_QUEUE_BENCH_VARIANT == 2 || LOCK_FREE_QUEUE_BENCH_VARIANT == 3
    std::atomic<uint64_t>& refused = control.m_refused;
    std::atomic<uint64_t>& capacityRefused = control.m_capacityRefused;
#endif
    std::vector<std::vector<uint64_t>> samples(producers);
    std::vector<uint64_t> popSamples;
    if (consume)
    {
        popSamples.reserve((producers * count + 63) / 64);
    }
    std::vector<uint64_t> next(producers, 0);
    std::atomic<size_t> timedProducers(0);
    uint64_t cpuEnd = 0;
    LockFreeQueueThreadGroup group(stop, &start);
    group.m_threads.reserve(producers);
    for (size_t lane = 0; lane < producers; ++lane)
    {
        samples[lane].reserve((count / 64 + 1) * (lane == 0 ? producers : 1));
        group.m_threads.emplace_back([&, lane, count, producers]() {
            std::vector<uint64_t> localSamples;
            localSamples.swap(samples[lane]);
            LockFreeQueueLatencySampler pushSampler(count, lane + 1);
#if LOCK_FREE_QUEUE_BENCH_VARIANT == 2 || LOCK_FREE_QUEUE_BENCH_VARIANT == 3
            uint64_t localRefused = 0;
            uint64_t localCapacityRefused = 0;
#endif
            if (!LockFreeQueueBenchmarkAffinity::pin(lane + 1))
            {
                failed.store(true);
                stop.store(true);
            }
#if LOCK_FREE_QUEUE_BENCH_VARIANT >= 3
            LockFreeQueueProducer<uint64_t> producer;
            if (queue.tryAcquireProducer(producer) != LockFreeQueueSuccess)
            {
                failed.store(true);
                stop.store(true);
            }
#endif
            ready.fetch_add(1);
            while (!start.load())
            {
                std::this_thread::yield();
            }
            try
            {
                for (size_t index = 0; index < count && !stop.load(); ++index)
                {
                    const uint64_t value = (uint64_t(lane) << 32) | index;
                    const bool sample = pushSampler.selected(index);
                    const uint64_t began = sample ? LockFreeQueueRawTicks() : 0;
#ifdef LOCK_FREE_QUEUE_LIST_MUTEX
                    LockFreeQueueBenchmarkPush::checked(queue, value);
#else
                    for (;;)
                    {
                        int32_t result;
#if LOCK_FREE_QUEUE_BENCH_VARIANT == 1
                        result = LockFreeQueueBenchmarkPush::submit(queue, value);
#elif LOCK_FREE_QUEUE_BENCH_VARIANT == 2
                        result = queue.tryPush(value);
#elif LOCK_FREE_QUEUE_BENCH_VARIANT == 3
                        result = producer.tryPush(value);
#else
                        result = LockFreeQueueBenchmarkPush::submit(producer, value);
#endif
                        if (result == LockFreeQueueSuccess)
                        {
                            break;
                        }
#if LOCK_FREE_QUEUE_BENCH_VARIANT == 2 || LOCK_FREE_QUEUE_BENCH_VARIANT == 3
                        ++localRefused;
                        if (result == LockFreeQueueCapacityLimit) { ++localCapacityRefused; }
#endif
                        if (!LockFreeQueueRetryMeasurement(result) || stop.load())
                        {
                            failed.store(true);
                            stop.store(true);
                            break;
                        }
                        std::this_thread::yield();
                    }
#endif
                    if (sample)
                    {
                        localSamples.push_back(LockFreeQueueElapsed(began));
                    }
                }
            }
            catch (...)
            {
                failed.store(true);
                stop.store(true);
            }
            finished[lane] = ticks();
            // 以最终完成的线程为准收口计费窗口，不计入调用方收尾。
            if (timedProducers.fetch_add(1) + 1 == producers + (consume ? 1 : 0))
            {
                g_lockFreeQueueMeasureAllocations.store(false);
                cpuEnd = cpu();
            }
            samples[lane].swap(localSamples);
#if LOCK_FREE_QUEUE_BENCH_VARIANT == 2 || LOCK_FREE_QUEUE_BENCH_VARIANT == 3
            refused.fetch_add(localRefused, std::memory_order_relaxed);
            capacityRefused.fetch_add(localCapacityRefused, std::memory_order_relaxed);
#endif
#if LOCK_FREE_QUEUE_BENCH_VARIANT >= 3
            producer.release();
#endif
            done.fetch_add(1);
        });
    }
    while (ready.load() != producers)
    {
        std::this_thread::yield();
    }
    g_lockFreeQueueMeasureCalls.store(0);
    g_lockFreeQueueMeasureBytes.store(0);
    const uint64_t cpuStart = cpu();
    const uint64_t begin = ticks();
    const uint64_t deadline = begin + 30000000000ULL;
    g_lockFreeQueueMeasureAllocations.store(!g_lockFreeQueueMeasureSkipAllocations);
    size_t received = 0;
    bool valid = true;
    uint64_t consumerEnd = 0, firstPop = 0;
    start.store(true);
    if (consume)
    {
        LockFreeQueueLatencySampler popSampler(producers * count);
        // 每 1024 次尝试检查超时，空读也计入，结束时再严格核对期限。
        size_t attempts = 0;
        while (received < producers * count && !stop.load() &&
            ((++attempts & 1023) != 0 || ticks() < deadline))
        {
            uint64_t value = 0;
            const bool sample = popSampler.selected(received);
            const uint64_t began = sample ? LockFreeQueueRawTicks() : 0;
            if (queue.pop(&value))
            {
                if (sample)
                {
                    popSamples.push_back(LockFreeQueueElapsed(began));
                }
                if (received == 0)
                {
                    firstPop = ticks();
                }
                ++received;
                const size_t lane = static_cast<size_t>(value >> 32);
                if (lane >= producers || uint32_t(value) != next[lane]++)
                {
                    valid = false;
                }
            }
            else
            {
                std::this_thread::yield();
            }
        }
        consumerEnd = ticks();
        valid = valid && consumerEnd < deadline;
        if (timedProducers.fetch_add(1) + 1 == producers + 1)
        {
            g_lockFreeQueueMeasureAllocations.store(false);
            cpuEnd = cpu();
        }
        stop.store(true);
    }
    if (failed.load() || (consume && received != producers * count))
    {
        valid = false;
        group.cancelAndDrain(queue, done);
        g_lockFreeQueueMeasureAllocations.store(false);
    }
    else
    {
        group.join();
    }
    const uint64_t producerEnd = *std::max_element(finished.begin(), finished.end());
    valid = valid && (!consume || (firstPop >= begin && firstPop < producerEnd && producerEnd < deadline));
    const uint64_t elapsed = (std::max)(consumerEnd, producerEnd) - begin;
    const uint64_t cpuElapsed = LockFreeQueueCpuDelta(cpuStart, cpuEnd);
    valid = verifyPool(queue, capacityItems, allocationBaseline, consume ? 0 : producers * count) && valid;
#ifndef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
    resources(consume ? "timed_drained" : "timed_filled");
#endif
    if (!consume)
    {
        // No queue observation or consumption occurred during producer timing.
        uint64_t value = 0;
        while (queue.pop(&value))
        {
            ++received;
            const size_t lane = static_cast<size_t>(value >> 32);
            if (lane >= producers || uint32_t(value) != next[lane]++)
            {
                valid = false;
            }
        }
    }
    valid = valid && !failed.load() && received == producers * count && queue.empty();
    for (size_t lane = 0; lane < producers; ++lane)
    {
        valid = next[lane] == count && valid;
    }
    std::cout << (consume ? "REGISTERED_MPSC" : "REGISTERED_PRODUCERS") << " producers=" << producers <<
        " items=" << received << " capacity_items=" << capacityItems << " elapsed_ns=" << elapsed <<
        " producer_elapsed_ns=" << producerEnd - begin << " consumer_elapsed_ns=" << (consume ? consumerEnd - begin : 0) <<
        " first_pop_ns=" << (consume ? firstPop - begin : 0) <<
        LockFreeQueueCpuField(cpuElapsed) <<
        " items_per_second=" << received * 1e9 / elapsed <<
        LockFreeQueueAllocationFields(g_lockFreeQueueMeasureSkipAllocations, g_lockFreeQueueMeasureCalls.load(), g_lockFreeQueueMeasureBytes.load()) <<
#if LOCK_FREE_QUEUE_BENCH_VARIANT == 2 || LOCK_FREE_QUEUE_BENCH_VARIANT == 3
        " rejected_retries=" << refused.load() << " capacity_rejections=" << capacityRefused.load()
#else
        " retry_metrics_available=0"
#endif
        << " valid=" << valid << std::endl;
    latency("push", samples);
    if (consume)
    {
        latency("pop", popSamples);
    }
#ifdef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
    const LockFreeQueuePoolStatistics stats = queue.poolStatistics();
    LockFreeQueueReportPool(stats);
    valid = stats.activeProducers == 0 && valid;
#else
    resources("after_validation");
#endif
    return valid;
}

#ifdef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
#undef LOCK_FREE_QUEUE_BENCH_VARIANT
#endif

int LockFreeQueueMeasurements::run(int argc, char** argv)
{
    if (argc < 2 || argc > 4 || (std::strcmp(argv[1], "5") != 0 && std::strcmp(argv[1], "22") != 0 && std::strcmp(argv[1], "33") != 0 && std::strcmp(argv[1], "35") != 0))
    {
        return 2;
    }
#if LOCK_FREE_QUEUE_BENCH_VARIANT != 2 && !defined(LOCK_FREE_QUEUE_LIST_MUTEX) && !defined(LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS)
    // 独立 5/33 的并发路径固定调用普通 tryPush，拒绝用其他变体名报告它。
    if (std::strcmp(argv[1], "5") == 0 || std::strcmp(argv[1], "33") == 0)
    {
        return 2;
    }
#endif
    g_lockFreeQueueMeasureSkipAllocations = false;
    g_lockFreeQueueMeasurePreallocated = false;
    for (int i = 2; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--no-allocation-count") == 0 && !g_lockFreeQueueMeasureSkipAllocations)
        {
            g_lockFreeQueueMeasureSkipAllocations = true;
        }
        else if (std::strcmp(argv[i], "--preallocated") == 0 && !g_lockFreeQueueMeasurePreallocated)
        {
            g_lockFreeQueueMeasurePreallocated = true;
        }
        else
        {
            return 2;
        }
    }
    if (g_lockFreeQueueMeasurePreallocated && std::strcmp(argv[1], "5") != 0 && std::strcmp(argv[1], "33") != 0 && std::strcmp(argv[1], "35") != 0)
    {
        return 2;
    }
#ifdef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
    if (std::strcmp(argv[1], "33") == 0 || std::strcmp(argv[1], "35") == 0)
    {
        g_lockFreeQueueMeasurePreallocated = true;
    }
#ifndef _WIN32
    std::cout << "ENV cpu_metrics_available=0" << std::endl;
#endif
#else
    const bool prepared = g_lockFreeQueueBenchmarkProfile < 2 || g_lockFreeQueueBenchmarkProfile == 5;
    if (g_lockFreeQueueMeasurePreallocated && !prepared)
    {
        return 2;
    }
    g_lockFreeQueueMeasurePreallocated = prepared;
#endif
    // ID 22 只做逐项出队延迟测量，所有入口均如实标记未跟踪分配。
    if (std::strcmp(argv[1], "22") == 0)
    {
        g_lockFreeQueueMeasureSkipAllocations = true;
    }
    std::cout << "ENV allocation_tracking=" << (g_lockFreeQueueMeasureSkipAllocations ? "disabled" : "enabled") <<
        " pointer_bytes=" << sizeof(void*) << " queue_object_bytes=" << sizeof(LockFreeQueue<uint64_t>) <<
        " seed=20261104 implementation=";
#if defined(LOCK_FREE_QUEUE_LIST_MUTEX)
    std::cout << "std_list_mutex";
#else
    std::cout << "current";
#endif
    std::cout << " preallocated=" << g_lockFreeQueueMeasurePreallocated << std::endl;
    resources("before");
    bool valid = true;
    if (std::strcmp(argv[1], "35") == 0)
    {
#ifdef LOCK_FREE_QUEUE_STANDALONE_MEASUREMENTS
        for (size_t producers = 1; producers <= 8; producers *= 2)
        {
            valid = registered(producers, 250000, false) && valid;
            valid = registered(producers, 50000, true) && valid;
        }
#else
        for (size_t producers = 1; producers <= 16; producers *= 2)
        {
            valid = registered(producers, 4000000 / producers, false) && valid;
            valid = registered(producers, 1000000 / producers, true) && valid;
        }
#endif
    }
    else if (std::strcmp(argv[1], "33") == 0)
    {
        for (size_t producers = 1; producers <= 8; producers *= 2)
        {
            valid = producersOnly(producers, 250000) && valid;
        }
    }
    else if (std::strcmp(argv[1], "22") == 0)
    {
        // 独立热身，不占用被测队列的槽位，也不改变各积压量的初始池配置。
        {
            LockFreeQueue<uint64_t> warm;
            for (uint64_t i = 0; i < 4096; ++i)
            {
                LockFreeQueueBenchmarkPush::checked(warm, i);
                uint64_t value = UINT64_MAX;
                if (!warm.pop(&value) || value != i)
                {
                    return 1;
                }
            }
        }
        const size_t counts[] = { 1, 1024, 65536, 262144 };
        for (size_t i = 0; i < 4; ++i)
        {
            valid = backlog(counts[i]) && valid;
        }
    }
    else
    {
        valid = burst(1, 200000) && valid;
        valid = burst(4096, 30) && valid;
        for (size_t producers = 1; producers <= 8; producers *= 2)
        {
            valid = concurrent(producers, 50000) && valid;
        }
        // 额外探针不参与分配计数，仅在不带计数器的计时轮执行。
        if (!g_lockFreeQueueMeasurePreallocated && g_lockFreeQueueMeasureSkipAllocations)
        {
            valid = poolPaths() && valid;
            valid = payloadCost() && valid;
        }
    }
    resources("after_destroy");
    std::cout << (valid ? "PASS" : "FAIL") << " id=" << argv[1] << std::endl;
    return valid ? 0 : 1;
}