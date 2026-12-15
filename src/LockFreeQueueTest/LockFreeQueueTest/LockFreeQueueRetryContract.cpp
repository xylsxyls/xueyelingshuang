#ifdef LOCK_FREE_QUEUE_TESTING
#include "LockFreeQueueTests.h"
#endif
#include "LockFreeQueueRetryContract.h"
#include "LockFreeQueueThreadGroup.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <stdexcept>

static std::atomic<size_t> s_capacityWaits(0);
// 隔离副本最近一次容量退避收到的休眠毫秒数。
static std::atomic<uint32_t> s_capacitySleepMilliseconds(0);
static std::atomic<bool> s_observeCancelled(false);
static std::atomic<uint32_t> s_cancelledMask(0);
static std::thread::id s_cancelledWorkers[3];
bool LockFreeQueueRetryValue::m_failCopy = false;

#ifdef LOCK_FREE_QUEUE_TESTING
// 仅 capacitySettings 在没有工作线程时打开分段记录，普通场景仍调用真实休眠。
static uint32_t s_capacitySlices[3];
static size_t s_sliceCount = 0;
// ID 50 在单线程控制的首段休眠中模拟额度归还及再次占满。
static std::function<void()> s_duringWait;

/** 拦截指定用例的长等待，验证实际请求的分段且不阻塞测试进程
@param [in] slice 本段请求的毫秒数
@return true 表示已模拟本次休眠
*/
bool LockFreeQueueTestSleepSlice(uint32_t slice)
{
    if (LockFreeQueueTestControl::m_failPoint.load() == 1004)
    {
        // 第二次请求休眠明确失败，防止错误路径无限等待。
        LockFreeQueueTestControl::m_failPoint.store(1001);
        s_duringWait();
        return true;
    }
    if (LockFreeQueueTestControl::m_failPoint.load() != 1002)
    {
        return false;
    }
    if (s_sliceCount >= 3)
    {
        throw std::runtime_error("too many capacity sleep slices");
    }
    s_capacitySlices[s_sliceCount++] = slice;
    return true;
}
#endif

/** 仅隔离副本记录实际进入容量等待
@param [in] sleepMilliseconds 当前队列配置的休眠毫秒数
*/
void LockFreeQueueTestCapacityWait(uint32_t sleepMilliseconds)
{
    s_capacitySleepMilliseconds.store(sleepMilliseconds);
    s_capacityWaits.fetch_add(1);
    if (s_observeCancelled.load())
    {
        for (size_t lane = 0; lane < 3; ++lane)
        {
            if (std::this_thread::get_id() == s_cancelledWorkers[lane])
            {
                s_cancelledMask.fetch_or(uint32_t(1) << lane);
            }
        }
    }
}

LockFreeQueueRetryValue::LockFreeQueueRetryValue(int32_t value) :
m_value(value)
{
}

LockFreeQueueRetryValue::LockFreeQueueRetryValue(const LockFreeQueueRetryValue& other) :
m_value(other.m_value)
{
    if (m_failCopy)
    {
        throw std::runtime_error("payload copy failure");
    }
}

LockFreeQueueRetryObserver::LockFreeQueueRetryObserver(const bool& failCopy) :
m_failCopy(&failCopy)
{
}

LockFreeQueueRetryObserver::LockFreeQueueRetryObserver(const LockFreeQueueRetryObserver& other) :
m_failCopy(other.m_failCopy)
{
    if (*m_failCopy)
    {
        throw std::runtime_error("observer copy failure");
    }
}

void LockFreeQueueRetryObserver::operator()(size_t amount, uint64_t count) const
{
    (void)amount;
    (void)count;
}

bool LockFreeQueueRetryContract::capacity(size_t mode, bool retryContention, bool retryCapacity)
{
    LockFreeQueueEntry<int32_t> entry(2);
    LockFreeQueue<int32_t> queue(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 2;
    config.maximumCapacity = 2;
    config.maximumProducers = 4;
    if (queue.configurePool(config) != LockFreeQueueSuccess || !queue.init() || !queue.push(1))
    {
        return false;
    }
    std::atomic<bool> entered(false), finished(false), stop(false);
    LockFreeQueueResult result = LockFreeQueueInvalidState;
    /** 使用捕获的入口和重试开关提交一项，将状态写入 result 并设置 finished
    调用线程独占局部 Producer；捕获的队列、Entry 和结果存储存活到线程结束
    */
    const auto submit = [&]()
    {
        LockFreeQueueProducer<int32_t> retained;
        if ((mode & 1) && queue.tryAcquireProducer(retained) != LockFreeQueueSuccess)
        {
            finished.store(true);
            return;
        }
        entered.store(true);
        switch (mode)
        {
        case 0:
            result = queue.tryPush(2, retryContention, retryCapacity);
            break;
        case 1:
            result = retained.tryPush(2, retryContention, retryCapacity);
            break;
        case 2:
            result = queue.tryPushAndFence(2, retryContention, retryCapacity);
            break;
        case 3:
            result = retained.tryPushAndFence(2, retryContention, retryCapacity);
            break;
        case 4:
            result = queue.tryPushEntry(entry, retryContention, retryCapacity);
            break;
        case 5:
            result = retained.tryPushEntry(entry, retryContention, retryCapacity);
            break;
        case 6:
            result = queue.tryPushEntryAndFence(entry, retryContention, retryCapacity);
            break;
        case 7:
            result = retained.tryPushEntryAndFence(entry, retryContention, retryCapacity);
            break;
        case 8:
            result = queue.push(2) ? LockFreeQueueSuccess : LockFreeQueueInvalidState;
            break;
        default:
            result = retained.push(2) ? LockFreeQueueSuccess : LockFreeQueueInvalidState;
            break;
        }
        finished.store(true);
    };
    const bool waiting = retryCapacity || mode >= 8;
    int32_t value = 0;
    if (!waiting)
    {
        submit();
        return finished.load() && result == LockFreeQueueCapacityLimit && queue.pop(&value) && value == 1 && queue.empty();
    }
    s_capacityWaits.store(0);
    LockFreeQueueThreadGroup group(stop);
    group.m_threads.reserve(1);
    group.m_threads.emplace_back(submit);
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
#ifdef LOCK_FREE_QUEUE_TESTING
    while (!s_capacityWaits.load() && !finished.load() && std::chrono::steady_clock::now() < deadline)
#else
    while (!entered.load() && !finished.load() && std::chrono::steady_clock::now() < deadline)
#endif
    {
        std::this_thread::yield();
    }
    bool valid = entered.load() && !finished.load() && std::chrono::steady_clock::now() < deadline;
#ifdef LOCK_FREE_QUEUE_TESTING
    valid = s_capacityWaits.load() != 0 && valid;
#endif
    valid = queue.pop(&value) && value == 1 && valid;
    group.join();
    return valid && result == LockFreeQueueSuccess && queue.pop(&value) && value == 2 && queue.empty();
}

bool LockFreeQueueRetryContract::capacitySettings()
{
#ifdef LOCK_FREE_QUEUE_TESTING
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 2;
    config.maximumCapacity = 2;
    config.maximumProducers = 1;
    LockFreeQueueEntry<int32_t> entry(8);
    LockFreeQueue<int32_t> queue(false);
    if (queue.configurePool(config) != LockFreeQueueSuccess)
    {
        return false;
    }
    const uint32_t spins[] = {4096, 0, 3, 3, 0};
    const uint32_t delays[] = {1, 7, 11, 11, UINT32_MAX};
    for (size_t i = 0; i < sizeof(spins) / sizeof(spins[0]); ++i)
    {
        queue.destroy();
        if (i != 0 && i != 3 && queue.configureCapacityWait(spins[i], delays[i]) != LockFreeQueueSuccess)
        {
            return false;
        }
        if (queue.configureCapacityWait(17, 0) != LockFreeQueueInvalidConfiguration ||
            queue.tryInit() != LockFreeQueueSuccess || queue.configureCapacityWait(9, 5) != LockFreeQueueInvalidState ||
            queue.tryPush(3) != LockFreeQueueSuccess)
        {
            return false;
        }
        LockFreeQueueProducer<int32_t> held, extra;
        if (queue.tryAcquireProducer(held) != LockFreeQueueSuccess)
        {
            return false;
        }
        LockFreeQueueTestControl::m_failPoint.store(1001);
        for (size_t path = 0; path < 3; ++path)
        {
            s_capacityWaits.store(0);
            s_capacitySleepMilliseconds.store(0);
            const LockFreeQueueResult status = path == 0 ? held.tryPush(7, true, true) :
                (path == 1 ? held.tryPushEntry(entry, true, true) : queue.tryAcquireProducer(extra, true, true));
            if (status != LockFreeQueueResourceUnavailable || s_capacityWaits.load() != spins[i] + 1 ||
                s_capacitySleepMilliseconds.load() != delays[i])
            {
                LockFreeQueueTestControl::m_failPoint.store(0);
                return false;
            }
        }
        LockFreeQueueTestControl::m_failPoint.store(0);
        int32_t value = 0;
        if (!queue.pop(&value) || value != 3 || !queue.empty())
        {
            return false;
        }
    }
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    // 休眠期间是否发生消费，决定醒来后有无新一轮快速重试。登记等待独立于消费。
    for (size_t path = 0; path < 5; ++path)
    {
        queue.destroy();
        const uint32_t budget = path == 3 ? 0 : 3;
        if (queue.configureCapacityWait(budget, 1) != LockFreeQueueSuccess ||
            queue.tryInit() != LockFreeQueueSuccess || queue.tryPush(3) != LockFreeQueueSuccess)
        {
            return false;
        }
        LockFreeQueueProducer<int32_t> refill, extra;
        const bool registration = path == 2;
        if (registration && queue.tryAcquireProducer(refill) != LockFreeQueueSuccess)
        {
            return false;
        }
        int32_t output = 0;
        bool observed = false;
        s_duringWait = [&]() {
            observed = path == 4 || (queue.pop(&output) && output == 3 &&
                (registration ? refill.tryPush(4) : queue.tryPush(4)) == LockFreeQueueSuccess);
        };
        s_capacityWaits.store(0);
        LockFreeQueueTestControl::m_scheduleSleeps.store(0);
        LockFreeQueueTestControl::m_failPoint.store(1004);
        const LockFreeQueueResult status = registration ? queue.tryAcquireProducer(extra, true, true) :
            (path == 1 ? queue.tryPushEntry(entry, true, true) : queue.tryPush(7, true, true));
        LockFreeQueueTestControl::m_failPoint.store(0);
        s_duringWait = nullptr;
        const size_t waits = budget + 2 + (path < 2 ? budget : 0);
        if (!observed || status != LockFreeQueueResourceUnavailable || extra.attached() ||
            s_capacityWaits.load() != waits || LockFreeQueueTestControl::m_scheduleSleeps.load() != 2 ||
            !queue.pop(&output) || output != (path == 4 ? 3 : 4) || !queue.empty())
        {
            return false;
        }
    }
#endif
    uint32_t retries = 0;
    s_sliceCount = 0;
    LockFreeQueueTestControl::m_failPoint.store(1002);
    const bool waited = LockFreeQueueProgress::waitCapacity(retries, 0, UINT32_MAX);
    LockFreeQueueTestControl::m_failPoint.store(0);
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    return !waited && retries == 0 && s_sliceCount == 0;
#else
    return waited && retries == 0 && s_sliceCount == 3 &&
        s_capacitySlices[0] == uint32_t(INT32_MAX) && s_capacitySlices[1] == uint32_t(INT32_MAX) && s_capacitySlices[2] == 1;
#endif
#else
    return true;
#endif
}

bool LockFreeQueueRetryContract::delay()
{
    uint32_t retries = 0;
#ifdef LOCK_FREE_QUEUE_TESTING
    LockFreeQueueTestControl::reset();
#endif
    for (uint32_t i = 0; i < 4096; ++i)
    {
        if (!LockFreeQueueProgress::waitCapacity(retries, 4096, 1) || retries != i + 1)
        {
            return false;
        }
    }
#ifdef LOCK_FREE_QUEUE_TESTING
    if (LockFreeQueueTestControl::m_scheduleSleeps.load() != 0 ||
        LockFreeQueueTestControl::m_scheduleYields.load() != 256)
    {
        return false;
    }
#endif
    for (size_t i = 0; i < 8; ++i)
    {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
        if (LockFreeQueueProgress::waitCapacity(retries, 4096, 1) || retries != 4096)
        {
            return false;
        }
#else
        const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
        if (!LockFreeQueueProgress::waitCapacity(retries, 4096, 1) || retries != 4096 ||
            std::chrono::steady_clock::now() - begin < std::chrono::milliseconds(1))
        {
            return false;
        }
#ifdef LOCK_FREE_QUEUE_TESTING
        if (LockFreeQueueTestControl::m_scheduleSleeps.load() != i + 1)
        {
            return false;
        }
#endif
#endif
    }
    retries = UINT32_MAX - 1;
    if (!LockFreeQueueProgress::waitCapacity(retries, UINT32_MAX, 7) || retries != UINT32_MAX)
    {
        return false;
    }
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    return !LockFreeQueueProgress::waitCapacity(retries, UINT32_MAX, 7) && retries == UINT32_MAX;
#else
    const auto started = std::chrono::steady_clock::now();
    return LockFreeQueueProgress::waitCapacity(retries, UINT32_MAX, 7) && retries == UINT32_MAX &&
        std::chrono::steady_clock::now() - started >= std::chrono::milliseconds(7);
#endif
}

bool LockFreeQueueRetryContract::concurrent()
{
    // 在线程已创建、尚未开始调用库时模拟后续创建失败；必须取消并正常join。
    std::atomic<bool> cancelled(false), released(false);
    std::atomic<size_t> exited(0);
    bool caught = false;
    try
    {
        LockFreeQueueThreadGroup partial(cancelled, &released);
        partial.m_threads.reserve(4);
        partial.m_threads.emplace_back([&]()
        {
            while (!released.load())
            {
                std::this_thread::yield();
            }
            if (cancelled.load())
            {
                exited.fetch_add(1);
            }
        });
        throw std::runtime_error("injected later thread creation failure");
    }
    catch (const std::runtime_error&)
    {
        caught = true;
    }
    if (!caught || exited.load() != 1)
    {
        return false;
    }
    LockFreeQueue<int32_t> queue(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 64;
    config.maximumCapacity = 64;
    config.maximumProducers = 8;
    if (queue.configurePool(config) != LockFreeQueueSuccess || !queue.init())
    {
        return false;
    }
    // 创建失败先取消并放行启动门；线程尚未进入可能等待容量的push。
    std::atomic<bool> stop(false), start(false), failed(false);
    std::atomic<size_t> completed(0);
    LockFreeQueueThreadGroup group(stop, &start);
    group.m_threads.reserve(4);
    for (int32_t lane = 0; lane < 4; ++lane)
    {
        group.m_threads.emplace_back([&, lane]()
        {
            while (!start.load())
            {
                std::this_thread::yield();
            }
            for (int32_t i = 0; i < 2000 && !stop.load(); ++i)
            {
                if (!queue.push(lane * 2000 + i))
                {
                    failed.store(true);
                    break;
                }
            }
            completed.fetch_add(1);
        });
    }
    int32_t next[4] = {0, 0, 0, 0};
    size_t consumed = 0;
    start.store(true);
    while (completed.load() != 4 || !queue.empty())
    {
        int32_t value = 0;
        if (queue.pop(&value))
        {
            if (value < 0 || value >= 8000 || value % 2000 != next[value / 2000]++)
            {
                failed.store(true);
            }
            ++consumed;
        }
        else
        {
            std::this_thread::yield();
        }
    }
    group.join();
    return !failed.load() && consumed == 8000;
}

bool LockFreeQueueRetryContract::exceptions()
{
    LockFreeQueue<LockFreeQueueRetryValue> queue;
    LockFreeQueueProducer<LockFreeQueueRetryValue> producer;
    if (queue.tryAcquireProducer(producer) != LockFreeQueueSuccess)
    {
        return false;
    }
    LockFreeQueueRetryValue value(42);
    bool valid = true;
    LockFreeQueueRetryValue::m_failCopy = true;
    for (size_t flags = 0; flags < 4; ++flags)
    {
        const bool contention = (flags & 1) != 0, capacity = (flags & 2) != 0;
        valid = queue.tryPush(value, contention, capacity) == LockFreeQueueConstructionFailure && valid;
        valid = producer.tryPush(value, contention, capacity) == LockFreeQueueConstructionFailure && valid;
        valid = queue.tryPushAndFence(value, contention, capacity) == LockFreeQueueConstructionFailure && valid;
        valid = producer.tryPushAndFence(value, contention, capacity) == LockFreeQueueConstructionFailure && valid;
    }
    valid = !queue.push(value) && !producer.push(value) && queue.empty() && valid;
    LockFreeQueueRetryValue::m_failCopy = false;
    LockFreeQueueRetryValue output(-1);
    return queue.push(value) && queue.pop(&output) && output.m_value == 42 && queue.empty() && valid;
}

bool LockFreeQueueRetryContract::growth()
{
    // 首次策略拒绝属于容量路径，开启容量重试时值和外部条目都应恰好提交一次。
    for (size_t mode = 0; mode < 2; ++mode)
    {
        size_t attempts = 0;
        LockFreeQueueEntry<int32_t> entry(2);
        LockFreeQueue<int32_t> retry(false);
        LockFreeQueuePoolConfig pool;
        pool.initialCapacity = 2;
        pool.maximumCapacity = 4;
        pool.growThreshold = 0;
        if (retry.configurePool(pool) != LockFreeQueueSuccess ||
            retry.setGrowPolicy([&](const LockFreeQueueGrowContext&) { return ++attempts == 1 ? size_t(0) : size_t(2); }) != LockFreeQueueSuccess ||
            !retry.init() || !retry.push(1))
        {
            return false;
        }
        const LockFreeQueueResult result = mode ? retry.tryPushEntry(entry, false, true) : retry.tryPush(2, false, true);
        int32_t value = 0;
        if (result != LockFreeQueueSuccess || attempts != 2 || !retry.pop(&value) || value != 1 ||
            !retry.pop(&value) || value != 2 || !retry.empty())
        {
            return false;
        }
    }
    size_t calls = 0, slots = 0;
    uint64_t last = 0;
    bool validGrowth = true;
    LockFreeQueue<int32_t> queue(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 2;
    config.maximumCapacity = 8;
    config.growThreshold = 0;
    config.m_onGrowth = [&](size_t amount, uint64_t count)
    {
        ++calls;
        slots += amount;
        validGrowth = validGrowth && amount == 2 && count == calls;
        last = count;
        throw std::runtime_error("observer failure after committed growth");
    };
    if (queue.configurePool(config) != LockFreeQueueSuccess || !queue.init() || calls != 0 || !queue.push(0))
    {
        return false;
    }
    if (queue.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(0); }) != LockFreeQueueSuccess ||
        queue.tryPush(1, true, false) != LockFreeQueueGrowthDeclined || calls != 0)
    {
        return false;
    }
    if (queue.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(2); }) != LockFreeQueueSuccess)
    {
        return false;
    }
#ifdef LOCK_FREE_QUEUE_TESTING
    LockFreeQueueTestControl::reset();
    LockFreeQueueTestControl::m_failPoint.store(11);
    const LockFreeQueueResult allocation = queue.tryPush(1, true, false);
    LockFreeQueueTestControl::reset();
    if (allocation != LockFreeQueueAllocationFailure || calls != 0 || queue.poolStatistics().currentCapacity != 2)
    {
        return false;
    }
#endif
    for (int32_t i = 1; i < 7; ++i)
    {
        if (queue.tryPush(i, true, false) != LockFreeQueueSuccess)
        {
            return false;
        }
    }
    if (!validGrowth || calls != 3 || slots != 6 || last != 3 || queue.poolStatistics().currentCapacity != 8 ||
        queue.tryPush(7, true, false) != LockFreeQueueCapacityLimit || calls != 3)
    {
        return false;
    }
    for (int32_t i = 0; i < 7; ++i)
    {
        int32_t value = -1;
        if (!queue.pop(&value) || value != i)
        {
            return false;
        }
    }
    if (!queue.push(9) || !queue.pop(nullptr) || calls != 3)
    {
        return false;
    }
    queue.destroy();
    bool copyFailure = false;
    LockFreeQueuePoolConfig candidate(config);
    candidate.initialCapacity = 4;
    candidate.m_onGrowth = LockFreeQueueRetryObserver(copyFailure);
    copyFailure = true;
    const LockFreeQueueResult configured = queue.configurePool(candidate);
    copyFailure = false;
    if (configured != LockFreeQueueAllocationFailure || !queue.init() || calls != 3 ||
        queue.poolStatistics().currentCapacity != 2 || queue.poolStatistics().successfulGrowCount != 0)
    {
        return false;
    }
    // 原观察者和旧容量仍生效。初始分配不通知，新一代的增长次数从零开始。
    calls = slots = 0;
    last = 0;
    if (!queue.push(1) || calls != 0 || !queue.push(2) || !validGrowth || calls != 1 || slots != 2 || last != 1)
    {
        return false;
    }
    const LockFreeQueuePoolStatistics restarted = queue.poolStatistics();
    return restarted.currentCapacity == 4 && restarted.successfulGrowCount == 1;
}

bool LockFreeQueueRetryContract::growthConcurrent()
{
    std::atomic<size_t> calls(0), slots(0);
    std::atomic<bool> stop(false), start(false), failed(false);
    LockFreeQueue<int32_t> queue(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 2;
    config.maximumCapacity = 512;
    config.maximumProducers = 8;
    config.m_onGrowth = [&](size_t amount, uint64_t count)
    {
        calls.fetch_add(1);
        slots.fetch_add(amount);
        if (amount == 0 || amount > 8 || count == 0)
        {
            failed.store(true);
        }
    };
    if (queue.configurePool(config) != LockFreeQueueSuccess || !queue.init() || calls.load() != 0 ||
        queue.setGrowPolicy([](const LockFreeQueueGrowContext&) { return size_t(8); }) != LockFreeQueueSuccess)
    {
        return false;
    }
    LockFreeQueueThreadGroup group(stop, &start);
    group.m_threads.reserve(4);
    for (int32_t lane = 0; lane < 4; ++lane)
    {
        group.m_threads.emplace_back([&, lane]()
        {
            while (!start.load())
            {
                std::this_thread::yield();
            }
            for (int32_t i = 0; i < 64 && !stop.load(); ++i)
            {
                if (queue.tryPush(lane * 64 + i, true, false) != LockFreeQueueSuccess)
                {
                    failed.store(true);
                    break;
                }
            }
        });
    }
    start.store(true);
    group.join();
    const LockFreeQueuePoolStatistics stats = queue.poolStatistics();
    if (failed.load() || calls.load() == 0 || calls.load() != stats.successfulGrowCount || slots.load() != stats.currentCapacity - 2)
    {
        return false;
    }
    int32_t next[4] = {0, 0, 0, 0};
    for (size_t i = 0; i < 256; ++i)
    {
        int32_t value = -1;
        if (!queue.pop(&value) || value < 0 || value >= 256 || value % 64 != next[value / 64]++)
        {
            return false;
        }
    }
    return queue.empty();
}

bool LockFreeQueueRetryContract::registration()
{
    for (size_t flags = 0; flags < 4; ++flags)
    {
        LockFreeQueue<int32_t> queue(false);
        LockFreeQueuePoolConfig config;
        config.initialCapacity = config.maximumCapacity = 8;
        config.maximumProducers = 1;
        if (queue.configurePool(config) != LockFreeQueueSuccess || !queue.init())
        {
            return false;
        }
        LockFreeQueueProducer<int32_t> held;
        if (queue.tryAcquireProducer(held) != LockFreeQueueSuccess)
        {
            return false;
        }
        if ((flags & 2) == 0)
        {
            LockFreeQueueProducer<int32_t> other;
            if (queue.tryAcquireProducer(other, (flags & 1) != 0, false) != LockFreeQueueCapacityLimit || other.attached())
            {
                return false;
            }
            continue;
        }
        std::atomic<bool> stop(false), entered(false), finished(false);
        LockFreeQueueResult result = LockFreeQueueInvalidState;
        s_capacityWaits.store(0);
        LockFreeQueueThreadGroup group(stop);
        group.m_threads.reserve(1);
        group.m_threads.emplace_back([&]()
        {
            LockFreeQueueProducer<int32_t> other;
            entered.store(true);
            result = queue.tryAcquireProducer(other, (flags & 1) != 0, true);
            if (result == LockFreeQueueSuccess)
            {
                result = other.attached() ? other.tryPush(73, true, false) : LockFreeQueueInvalidState;
            }
            finished.store(true);
        });
        const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
#ifdef LOCK_FREE_QUEUE_TESTING
        while (!s_capacityWaits.load() && !finished.load() && std::chrono::steady_clock::now() < deadline)
#else
        while (!entered.load() && !finished.load() && std::chrono::steady_clock::now() < deadline)
#endif
        {
            std::this_thread::yield();
        }
        bool valid = entered.load() && !finished.load() && std::chrono::steady_clock::now() < deadline;
#ifdef LOCK_FREE_QUEUE_TESTING
        valid = s_capacityWaits.load() != 0 && valid;
#endif
        held.release();
        group.join();
        int32_t received = 0;
        if (!valid || result != LockFreeQueueSuccess || queue.poolStatistics().activeProducers != 0 ||
            !queue.pop(&received) || received != 73 || queue.pop(nullptr) || !queue.empty())
        {
            return false;
        }
    }
    return true;
}

bool LockFreeQueueRetryContract::prefix()
{
    for (size_t mode = 0; mode < 8; ++mode)
    {
        std::unique_ptr<LockFreeQueueEntry<int32_t>[]> entries(new LockFreeQueueEntry<int32_t>[128]);
        LockFreeQueue<int32_t> queue(false);
        LockFreeQueuePoolConfig config;
        config.initialCapacity = (mode & 1) ? 7 : 129;
        config.maximumCapacity = 129;
        if (queue.configurePool(config) != LockFreeQueueSuccess || queue.configureEntryOnly(true) != LockFreeQueueSuccess ||
            queue.configureCancelableReservations((mode & 2) != 0) != LockFreeQueueSuccess || !queue.init())
        {
            return false;
        }
        const auto take = [&](LockFreeQueueEntry<int32_t>** output, size_t limit, size_t& count) -> bool
        {
            return (mode & 4) ? queue.popReadyEntryPrefix(output, limit, count)
                : queue.probeReadyEntryPrefix(output, limit, count);
        };
        const size_t budgets[] = {1, 3, 4, 7, 63, 64, 65, SIZE_MAX};
        bool fullProbe = false;
        for (size_t round = 0; round < 30; ++round)
        {
            for (size_t i = 0; i < 128; ++i)
            {
                entries[i].m_value = static_cast<int32_t>(i);
                if (queue.tryPushEntry(entries[i], true, false) != LockFreeQueueSuccess)
                {
                    return false;
                }
            }
            size_t count = 99;
            LockFreeQueueEntry<int32_t>* output[129];
            if (take(output, 0, count) || count != 0)
            {
                return false;
            }
            size_t consumed = 0, step = round;
            while (consumed < 128)
            {
                const size_t limit = budgets[step++ % 8];
                for (size_t i = 0; i < 129; ++i)
                {
                    output[i] = nullptr;
                }
                if (!take(output, limit, count) || count == 0 || count > limit ||
                    count > 64 || count > 128 - consumed || output[count] != nullptr)
                {
                    return false;
                }
                for (size_t i = 0; i < count; ++i)
                {
                    if (output[i] != &entries[consumed + i] || output[i]->m_value != static_cast<int32_t>(consumed + i))
                    {
                        return false;
                    }
                }
                fullProbe = fullProbe || count == 64;
                consumed += count;
            }
            if (!queue.empty() || take(nullptr, 64, count) || count != 0 ||
                queue.tryPushEntry(entries[0], true, false) != LockFreeQueueSuccess ||
                !take(nullptr, 64, count) || count != 1 || !queue.empty())
            {
                return false;
            }
        }
        // 显式探测不受单项退避限制，轮换预算和段起点后应至少完整取到一次 64 项。
        if (!(mode & 4) && !fullProbe)
        {
            return false;
        }
    }
    LockFreeQueue<int32_t> ordinary;
    size_t count = 99;
    return ordinary.push(42) && !ordinary.probeReadyEntryPrefix(nullptr, 64, count) && count == 0 && ordinary.pop(nullptr);
}

bool LockFreeQueueRetryContract::reservationProgress()
{
#ifdef LOCK_FREE_QUEUE_TESTING
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 1024;
    config.maximumCapacity = 1024;
    config.maximumProducers = 4;
    LockFreeQueue<int32_t> sealed(false);
    if (sealed.configurePool(config) != LockFreeQueueSuccess ||
        sealed.configureCancelableReservations(true) != LockFreeQueueSuccess || !sealed.init())
    {
        return false;
    }
    int32_t value = -1;
    if (sealed.pop(&value) || !sealed.push(0) || !sealed.pop(&value) || value != 0)
    {
        return false;
    }
    for (int32_t index = 1; index <= 32; ++index)
    {
        // Invoke the real seal protocol, including its pending-seal marker.
        // A single registered publisher can then publish in the successor.
        if (!sealed.testSealHead() || !sealed.push(index) || !sealed.pop(&value) ||
            value != index || sealed.pop(nullptr) || !sealed.empty())
        {
            return false;
        }
    }
    if (!sealed.init() || !sealed.push(55) || !sealed.pop(&value) || value != 55 || !sealed.empty())
    {
        return false;
    }
    std::cout << "RESERVED_EMPTY seals=32 reinitialized=1 valid=1" << std::endl;
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    for (size_t phase = 0; phase < 3; ++phase)
    {
        LockFreeQueueTestControl::reset();
        g_lockFreeQueueTestLane = 0;
        LockFreeQueue<int32_t> queue(false);
        if (queue.configurePool(config) != LockFreeQueueSuccess ||
            queue.configureCancelableReservations(true) != LockFreeQueueSuccess || !queue.init() ||
            (phase != 2 && (!queue.push(0) || !queue.pop(&value) || value != 0)))
        {
            return false;
        }
        // Phase 2 starts with a fresh cell: a reservation after sequential warmup
        // may first encounter an already published cell before it can claim an empty one.
        LockFreeQueueProducer<int32_t> firstLease, secondLease;
        if (queue.tryAcquireProducer(firstLease) != LockFreeQueueSuccess ||
            queue.tryAcquireProducer(secondLease) != LockFreeQueueSuccess)
        {
            return false;
        }
        firstLease.release();
        secondLease.release();
        LockFreeQueueTestControl::m_pausePoint.store(34);
        std::atomic<int32_t> firstResult(-1);
        std::atomic<bool> stop(false);
        LockFreeQueueThreadGroup threads(stop, &LockFreeQueueTestControl::m_release);
        // Pause the owning thread after reservation and before its publication CAS.
        threads.m_threads.emplace_back([&]()
        {
            g_lockFreeQueueTestLane = 1;
            try
            {
                firstResult.store(queue.tryPush(111, true, false));
            }
            catch (...)
            {
                firstResult.store(-2);
            }
        });
        bool valid = LockFreeQueueTestControl::waitReached();
        value = -1;
        if (phase != 2)
        {
            valid = !queue.pop(&value) && value == -1 && valid;
        }
        if (phase != 0)
        {
            // The general reserved path must reach222 while111 remains paused.
            const LockFreeQueueResult secondResult = queue.tryPush(222, true, false);
            valid = secondResult == LockFreeQueueSuccess && valid;
            if (phase == 1)
            {
                valid = queue.pop(&value) && value == 222 && valid;
            }
            else
            {
                valid = queue.possiblyReady() && queue.possiblyReady() && valid;
                // Value mode: rejected Entry probes must leave the older live reservation intact.
                size_t count = 9;
                valid = !queue.popReadyEntryPrefix(nullptr, 4, count) && count == 0 && valid;
                count = 9;
                valid = !queue.probeReadyEntryPrefix(nullptr, 4, count) && count == 0 && valid;
                count = 9;
                valid = !queue.probeReadyEntrySpan(nullptr, 4, count) && count == 0 && valid;
            }
        }
        LockFreeQueueTestControl::m_release.store(true);
        threads.join();
        valid = !LockFreeQueueTestControl::m_timedOut.load() && firstResult.load() == LockFreeQueueSuccess &&
            queue.pop(&value) && value == 111 && valid;
        if (phase == 2)
        {
            valid = queue.pop(&value) && value == 222 && valid;
        }
        valid = !queue.pop(nullptr) && queue.empty() && valid;
        LockFreeQueueTestControl::reset();
        std::cout << "RESERVED_EMPTY phase=" << phase << " second_publisher=" << (phase != 0)
                  << " valid=" << valid << std::endl;
        if (!valid)
        {
            return false;
        }
    }
    // 首次提交已对消费者可见，但调用还没有返回。消费后立即将同一 Entry 交给另一个混合队列。
    for (size_t mode = 0; mode < 2; ++mode)
    {
        LockFreeQueueTestControl::reset();
        LockFreeQueueEntry<int32_t> borrowed(11);
        LockFreeQueue<int32_t> source(false), destination(false);
        LockFreeQueueProducer<int32_t> first, second;
        if (source.configurePool(config) != LockFreeQueueSuccess ||
            source.configureCancelableReservations(mode != 0) != LockFreeQueueSuccess || !source.init() ||
            destination.configurePool(config) != LockFreeQueueSuccess || !destination.init() ||
            source.tryAcquireProducer(first) != LockFreeQueueSuccess || source.tryAcquireProducer(second) != LockFreeQueueSuccess)
        {
            return false;
        }
        LockFreeQueueTestControl::m_pausePoint.store(mode == 0 ? 3 : 60);
        std::atomic<bool> stop(false);
        LockFreeQueueResult result = LockFreeQueueInvalidState;
        LockFreeQueueThreadGroup group(stop, &LockFreeQueueTestControl::m_release);
        group.m_threads.emplace_back([&]() {
            g_lockFreeQueueTestLane = 1;
            result = second.tryPushEntryAndFence(borrowed, true, false);
        });
        const bool taken = LockFreeQueueTestControl::waitReached() && source.pop(&value) && value == 11 && source.empty();
        bool valid = taken;
        if (valid)
        {
            borrowed.m_value = 22;
            valid = destination.tryPushEntry(borrowed) == LockFreeQueueSuccess;
        }
        LockFreeQueueTestControl::m_release.store(true);
        group.join();
        first.release();
        second.release();
        if (!valid || LockFreeQueueTestControl::m_timedOut.load() || result != LockFreeQueueSuccess ||
            !destination.pop(&value) || value != 22 || !destination.empty() ||
            // 普通入口的临时登记可保留未用额度。静默维护收回后再核对精确空闲数。
            source.maintain(256).result != LockFreeQueueSuccess ||
            destination.maintain(256).result != LockFreeQueueSuccess ||
            source.poolStatistics().reusableFreeCapacity != config.initialCapacity - 1 ||
            destination.poolStatistics().reusableFreeCapacity != config.initialCapacity - 1)
        {
            std::cerr << "ENTRY_REUSE mode=" << mode << " taken=" << taken << " sent=" << valid
                      << " result=" << result << " value=" << value << " source_free=" << source.poolStatistics().reusableFreeCapacity
                      << " destination_free=" << destination.poolStatistics().reusableFreeCapacity << std::endl;
            return false;
        }
    }
    // 两个租约使第一项就使用预约。第 2 项在发布前暂停，第 3 项已完成发布。
    for (size_t mode = 0; mode < 7; ++mode)
    {
        LockFreeQueueTestControl::reset();
        const bool external = mode >= 2;
        // 最后两组用可增长的外部池，分别检查普通及带屏障的单次提交被取消后可重试。
        const bool cancelOnce = mode >= 5;
        const bool fenced = mode == 6;
        uint32_t trace = 0;
        config.maximumCapacity = cancelOnce ? -1 : 1024;
        LockFreeQueueEntry<int32_t> head(10), delayed(11), next(12);
        LockFreeQueue<int32_t> queue(false);
        LockFreeQueueProducer<int32_t> first, second;
        if (queue.configurePool(config) != LockFreeQueueSuccess ||
            queue.configureEntryOnly(external) != LockFreeQueueSuccess ||
            queue.configureCancelableReservations(true) != LockFreeQueueSuccess || !queue.init() ||
            queue.tryAcquireProducer(first) != LockFreeQueueSuccess || queue.tryAcquireProducer(second) != LockFreeQueueSuccess ||
            (external ? first.tryPushEntry(head, true, false) : first.tryPush(10, true, false)) != LockFreeQueueSuccess)
        {
            return false;
        }
        LockFreeQueueTestControl::m_pausePoint.store(34);
        std::atomic<bool> stop(false);
        LockFreeQueueResult result = LockFreeQueueInvalidState;
        LockFreeQueueThreadGroup group(stop, &LockFreeQueueTestControl::m_release);
        // 第二个租约仅在线程内使用，主线程在 join 后读取结果并释放租约。
        group.m_threads.emplace_back([&]() {
            g_lockFreeQueueTestLane = 1;
            try
            {
                LockFreeQueueTestControl::takePublicationTrace();
                result = fenced ? second.tryPushEntryAndFence(delayed, false, false) :
                    external ? second.tryPushEntry(delayed, !cancelOnce, false) : second.tryPush(11, true, false);
                trace = LockFreeQueueTestControl::takePublicationTrace();
            }
            catch (...)
            {
                result = LockFreeQueueConstructionFailure;
            }
        });
        bool valid = LockFreeQueueTestControl::waitReached() &&
            (external ? first.tryPushEntry(next, true, false) : first.tryPush(12, true, false)) == LockFreeQueueSuccess;
        /** 单次必须只取一项，并保持其余输出槽不变
        @param [in] expected 预期的数值
        @param [in] entry 对应的外部对象
        @return 返回数量、内容及边界均正确
        */
        const auto take = [&](int32_t expected, LockFreeQueueEntry<int32_t>* entry) -> bool {
            size_t count = 0;
            int32_t values[3] = {-1, -1, -1};
            LockFreeQueueEntry<int32_t>* addresses[3] = {};
            const bool ok = mode == 0 ? queue.popReadyBatch(values, 3, count) :
                mode == 1 ? queue.popReadyPrefix(values, 3, count) :
                mode == 2 ? queue.popReadyEntryPrefix(addresses, 3, count) :
                mode == 3 ? queue.probeReadyEntryPrefix(addresses, 3, count) : queue.probeReadyEntrySpan(addresses, 3, count);
            return ok && count == 1 && (external ? addresses[0] == entry : values[0] == expected) &&
                !addresses[1] && !addresses[2] && values[1] == -1 && values[2] == -1;
        };
        valid = valid && take(10, &head) && take(12, &next);
        LockFreeQueueTestControl::m_release.store(true);
        group.join();
        if (!valid || LockFreeQueueTestControl::m_timedOut.load())
        {
            return false;
        }
        if (cancelOnce)
        {
            if (result != LockFreeQueueBusy || trace != 0 || delayed.m_cookie != 0 || delayed.m_owner != nullptr ||
                queue.size() != 0 || queue.pop(nullptr))
            {
                return false;
            }
            LockFreeQueueTestControl::takePublicationTrace();
            result = fenced ? second.tryPushEntryAndFence(delayed, false, false) :
                second.tryPushEntry(delayed, false, false);
            if (LockFreeQueueTestControl::takePublicationTrace() != (fenced ? 6u : 1u))
            {
                return false;
            }
        }
        if (result != LockFreeQueueSuccess || !take(11, &delayed) || !queue.empty() || queue.pop(nullptr))
        {
            return false;
        }
        first.release();
        second.release();
        const LockFreeQueuePoolStatistics pool = queue.poolStatistics();
        if (pool.activeProducers != 0 || pool.currentCapacity != config.initialCapacity ||
            pool.reusableFreeCapacity != config.initialCapacity - 1 || pool.usedNodes != 1)
        {
            return false;
        }
    }
    LockFreeQueueTestControl::reset();
#endif
#endif
    return true;
}

bool LockFreeQueueRetryContract::cancelledConsumer()
{
    for (size_t mode = 0; mode < 2; ++mode)
    {
        LockFreeQueue<int32_t> queue(false);
        LockFreeQueuePoolConfig config;
        config.initialCapacity = config.maximumCapacity = 2;
        config.maximumProducers = 4;
        if (queue.configurePool(config) != LockFreeQueueSuccess || !queue.init() || !queue.push(1))
        {
            return false;
        }
        std::atomic<bool> stop(false), start(false);
        std::atomic<size_t> entered(0), completed(0), accepted(0);
        LockFreeQueueThreadGroup workers(stop, &start);
        workers.m_threads.reserve(3);
        s_capacityWaits.store(0);
        s_cancelledMask.store(0);
        // Create behind the gate. A partial creation failure exits before any blocking call.
        try
        {
            for (size_t lane = 0; lane < 3; ++lane)
            {
                workers.m_threads.emplace_back([&, lane]()
                {
                    while (!start.load()) { std::this_thread::yield(); }
                    if (!stop.load())
                    {
                        entered.fetch_add(1);
                        const bool result = mode == 0 ? queue.push(static_cast<int32_t>(lane + 10)) :
                            queue.tryPush(static_cast<int32_t>(lane + 10), true, true) == LockFreeQueueSuccess;
                        if (result) { accepted.fetch_add(1); }
                    }
                    completed.fetch_add(1);
                });
                s_cancelledWorkers[lane] = workers.m_threads.back().get_id();
            }
        }
        catch (...)
        {
            workers.cancelAndDrain(queue, completed);
            return false;
        }
        s_observeCancelled.store(true);
        start.store(true);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
#ifdef LOCK_FREE_QUEUE_TESTING
        while (s_cancelledMask.load() != 7 &&
            std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::yield();
        }
        const bool waiting = entered.load() == 3 && s_cancelledMask.load() == 7 && completed.load() == 0 &&
            std::chrono::steady_clock::now() < deadline;
#else
        while (entered.load() != 3 && std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::yield();
        }
        const bool waiting = entered.load() == 3 && completed.load() == 0 && std::chrono::steady_clock::now() < deadline;
#endif
        // Simulated consumer validation failure: accepted items must be discarded during cancellation.
        workers.cancelAndDrain(queue, completed);
        s_observeCancelled.store(false);
        if (!waiting || !stop.load() || completed.load() != 3 || accepted.load() != 3 || !queue.empty())
        {
            return false;
        }
    }
    return true;
}

bool LockFreeQueueRetryContract::valuePrefix()
{
    const size_t rounds = 4;
    const size_t bursts[] = {1, 2, 3, 4, 7, 31, 64, 65, 257};
    const size_t budgets[] = {1, 2, 3, 4, 7, 64, 65};
    for (size_t mode = 0; mode < 4; ++mode)
    {
        LockFreeQueue<int32_t> queue(false);
        LockFreeQueuePoolConfig config;
        config.initialCapacity = (mode & 1) ? 7 : 512;
        config.maximumCapacity = (mode & 1) ? 1024 : 512;
        config.maximumProducers = 4;
        if (queue.configurePool(config) != LockFreeQueueSuccess ||
            queue.configureCancelableReservations((mode & 2) != 0) != LockFreeQueueSuccess || !queue.init())
        {
            return false;
        }
        for (size_t round = 0; round < rounds; ++round)
        {
            const bool paired = round + 1 == rounds;
            // 前三轮复用单条记录，末轮同时持有两条，覆盖预约发布与跨记录 FIFO。
            LockFreeQueueProducer<int32_t> producers[2];
            if (paired && (queue.tryAcquireProducer(producers[0]) != LockFreeQueueSuccess ||
                queue.tryAcquireProducer(producers[1]) != LockFreeQueueSuccess))
            {
                return false;
            }
            for (size_t burst = 0; burst < sizeof(bursts) / sizeof(bursts[0]); ++burst)
            {
                for (size_t budget = 0; budget < sizeof(budgets) / sizeof(budgets[0]); ++budget)
                {
                    for (size_t item = 0; item < bursts[burst]; ++item)
                    {
                        const int32_t value = static_cast<int32_t>(item);
                        const LockFreeQueueResult result = paired ? producers[item % 2].tryPush(value, true, false) :
                            queue.tryPush(value, true, false);
                        if (result != LockFreeQueueSuccess)
                        {
                            return false;
                        }
                    }
                    size_t count = 99;
                    if (queue.popReadyPrefix(nullptr, 0, count) || count != 0 || queue.size() != bursts[burst])
                    {
                        return false;
                    }
                    size_t consumed = 0;
                    while (consumed < bursts[burst])
                    {
                        int32_t output[65];
                        for (size_t index = 0; index < 65; ++index)
                        {
                            output[index] = -1;
                        }
                        if (!queue.popReadyPrefix(output, budgets[budget], count) || count == 0 ||
                            count > budgets[budget] || count > 64 || count > bursts[burst] - consumed)
                        {
                            return false;
                        }
                        for (size_t index = 0; index < 65; ++index)
                        {
                            const int32_t expected = index < count ? static_cast<int32_t>(consumed + index) : -1;
                            if (output[index] != expected)
                            {
                                return false;
                            }
                        }
                        consumed += count;
                    }
                    if (!queue.empty() || queue.popReadyPrefix(nullptr, 64, count) || count != 0 ||
                        queue.tryPush(42, true, false) != LockFreeQueueSuccess ||
                        !queue.popReadyPrefix(nullptr, 64, count) || count != 1 || !queue.empty())
                    {
                        return false;
                    }
                }
            }
        }
    }
#ifdef LOCK_FREE_QUEUE_TESTING
    const int32_t liveBefore = LockFreeQueueTestValue::m_live.load();
    const bool oldCopy = LockFreeQueueTestValue::m_throwCopy;
    const bool oldAssign = LockFreeQueueTestValue::m_throwAssign;
    bool valid = true;
    LockFreeQueueTestValue::m_throwCopy = false;
    LockFreeQueueTestValue::m_throwAssign = false;
    try
    {
        for (size_t mode = 0; mode < 4; ++mode)
        {
            LockFreeQueue<LockFreeQueueTestValue> queue(false);
            LockFreeQueuePoolConfig config;
            config.initialCapacity = (mode & 1) ? 7 : 512;
            config.maximumCapacity = (mode & 1) ? 1024 : 512;
            LockFreeQueueTestValue input(321);
            LockFreeQueueTestValue output[2] = {LockFreeQueueTestValue(-1), LockFreeQueueTestValue(-2)};
            if (queue.configurePool(config) != LockFreeQueueSuccess ||
                queue.configureCancelableReservations((mode & 2) != 0) != LockFreeQueueSuccess ||
                !queue.init() || !queue.push(input))
            {
                valid = false;
                break;
            }
            size_t count = 99;
            bool threw = false;
            LockFreeQueueTestValue::m_throwAssign = true;
            try
            {
                queue.popReadyPrefix(output, 2, count);
            }
            catch (const std::runtime_error&)
            {
                threw = true;
            }
            LockFreeQueueTestValue::m_throwAssign = false;
            valid = threw && count == 0 && queue.size() == 1 && output[0].m_value == -999 &&
                output[1].m_value == -2 && valid;
            valid = queue.popReadyPrefix(output, 2, count) && count == 1 && output[0].m_value == 321 &&
                output[1].m_value == -2 && queue.empty() && valid;
        }
    }
    catch (...)
    {
        valid = false;
    }
    LockFreeQueueTestValue::m_throwCopy = oldCopy;
    LockFreeQueueTestValue::m_throwAssign = oldAssign;
    if (!valid || LockFreeQueueTestValue::m_live.load() != liveBefore)
    {
        return false;
    }
#endif
    std::cout << "VALUE_PREFIX modes=4 bursts=9 budgets=7 rounds=" << rounds << " valid=1" << std::endl;
    return true;
}

bool LockFreeQueueRetryContract::publisherCapacity()
{
    const size_t capacities[] = {1, 1048575, 1048576, 1048577, 2097151, 2097152, 2097153, 4194305};
    for (size_t mode = 0; mode != 2; ++mode)
    {
        for (size_t index = 0; index != sizeof(capacities) / sizeof(capacities[0]); ++index)
        {
            LockFreeQueueArena<int32_t> arena;
            LockFreeQueuePoolConfig config;
            config.initialCapacity = capacities[index];
            config.maximumCapacity = mode == 0 ? static_cast<int64_t>(capacities[index]) : -1;
            config.maximumProducers = 4;
            if (arena.configure(config) != LockFreeQueueSuccess || arena.initialize() != LockFreeQueueSuccess)
            {
                return false;
            }
            LockFreeQueueArena<int32_t>::Record* records[4] = {};
            bool valid = true;
            size_t acquired = 0;
            for (size_t count = 0; count <= 4; ++count)
            {
                const size_t participants = count == 0 ? 1 : count;
                const size_t freeNodes = capacities[index] - 1;
                valid = arena.statistics().reusableFreeCapacity == freeNodes && valid;
                const bool expected = freeNodes / participants >= 1048576;
                valid = (arena.amplePublisherCapacity() == expected) && valid;
                if (count != 4)
                {
                    LockFreeQueueResult result = LockFreeQueueSuccess;
                    records[count] = arena.enter(false, &result);
                    if (records[count] == nullptr || result != LockFreeQueueSuccess)
                    {
                        valid = false;
                        break;
                    }
                    ++acquired;
                }
            }
            for (size_t count = 0; count < acquired; ++count)
            {
                arena.leave(*records[count], true);
            }
            // Registration history remains monotone even after the leases end.
            const size_t participants = acquired == 0 ? 1 : acquired;
            valid = arena.statistics().reusableFreeCapacity == capacities[index] - 1 &&
                (arena.amplePublisherCapacity() == ((capacities[index] - 1) / participants >= 1048576)) && valid;
            if (!valid || arena.statistics().activeProducers != 0)
            {
                return false;
            }
        }
    }
    std::cout << "PUBLISHER_CAPACITY modes=2 capacities=8 registered=0..4 valid=1" << std::endl;
    return true;
}

bool LockFreeQueueRetryContract::solePublisherTransition()
{
    // 从单登记切换到多登记时，即使尾提示落后，也不能把已发布的旧槽当成竞争。
    const int32_t counts[] = {1, 15, 16, 255, 256, 257};
    for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); ++i)
    {
        for (int32_t drain = 0; drain <= 1; ++drain)
        {
            LockFreeQueue<int32_t> queue(false);
            LockFreeQueuePoolConfig config;
            config.initialCapacity = config.maximumCapacity = 1024;
            config.maximumProducers = 2;
            LockFreeQueueProducer<int32_t> a, b;
            if (queue.configurePool(config) != LockFreeQueueSuccess ||
                queue.configureCancelableReservations(true) != LockFreeQueueSuccess || !queue.init() ||
                queue.tryAcquireProducer(a) != LockFreeQueueSuccess)
            {
                return false;
            }
            int32_t output = -1;
            for (int32_t j = 0; j < counts[i]; ++j)
            {
                if (a.tryPush(j) != LockFreeQueueSuccess || (drain && (!queue.pop(&output) || output != j)))
                {
                    return false;
                }
            }
            if (queue.tryAcquireProducer(b) != LockFreeQueueSuccess || b.tryPush(999) != LockFreeQueueSuccess)
            {
                return false;
            }
            for (int32_t j = 0; !drain && j < counts[i]; ++j)
            {
                if (!queue.pop(&output) || output != j)
                {
                    return false;
                }
            }
            if (!queue.pop(&output) || output != 999 || !queue.empty() || queue.poolStatistics().casRetries != 0)
            {
                return false;
            }
        }
    }
#if defined(LOCK_FREE_QUEUE_TESTING) && (!defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__))
    const int32_t warmups[] = {0, 1, 15, 16, 255, 256, 257};
    for (size_t counters = 0; counters < 2; ++counters)
    {
        for (size_t warm = 0; warm < sizeof(warmups) / sizeof(warmups[0]); ++warm)
        {
            for (int32_t point = 2; point <= 3; ++point)
            {
                for (size_t joining = 0; joining < 2; ++joining)
                {
                    LockFreeQueueTestControl::reset();
                    g_lockFreeQueueTestLane = 0;
                    LockFreeQueue<int32_t> queue(false);
                    LockFreeQueuePoolConfig config;
                    config.initialCapacity = config.maximumCapacity = 1024;
                    config.maximumProducers = 4;
                    if (queue.configurePool(config) != LockFreeQueueSuccess ||
                        queue.configureProducerCounters(counters != 0) != LockFreeQueueSuccess ||
                        queue.configureCancelableReservations(true) != LockFreeQueueSuccess || !queue.init())
                    {
                        return false;
                    }
                    int32_t value = -1;
                    for (int32_t index = 0; index < warmups[warm]; ++index)
                    {
                        if (!queue.push(index) || !queue.pop(&value) || value != index)
                        {
                            return false;
                        }
                    }
                    LockFreeQueueTestControl::m_pausePoint.store(point);
                    std::atomic<int32_t> firstResult(-1);
                    std::atomic<bool> stop(false);
                    LockFreeQueueThreadGroup threads(stop, &LockFreeQueueTestControl::m_release);
                    // Point2 is before the owner's slot CAS; point3 is after its LP.
                    threads.m_threads.emplace_back([&]()
                    {
                        g_lockFreeQueueTestLane = 1;
                        try
                        {
                            firstResult.store(queue.tryPush(111, true, false));
                        }
                        catch (...)
                        {
                            firstResult.store(-2);
                        }
                    });
                    bool valid = LockFreeQueueTestControl::waitReached();
                    if (joining != 0)
                    {
                        valid = queue.tryPush(222, true, false) == LockFreeQueueSuccess && valid;
                    }
                    if (point == 3)
                    {
                        valid = queue.pop(&value) && value == 111 && valid;
                    }
                    if (joining != 0)
                    {
                        valid = queue.pop(&value) && value == 222 && valid;
                    }
                    valid = !queue.pop(nullptr) && firstResult.load() == -1 && valid;
                    LockFreeQueueTestControl::m_release.store(true);
                    threads.join();
                    valid = !LockFreeQueueTestControl::m_timedOut.load() &&
                        firstResult.load() == LockFreeQueueSuccess && valid;
                    if (point == 2)
                    {
                        valid = queue.pop(&value) && value == 111 && valid;
                    }
                    valid = !queue.pop(nullptr) && queue.empty() && valid;
                    LockFreeQueueTestControl::reset();
                    if (!valid)
                    {
                        std::cout << "SOLE_TRANSITION counters=" << counters << " warm=" << warmups[warm]
                            << " point=" << point << " joining=" << joining << " valid=0" << std::endl;
                        return false;
                    }
                }
            }
        }
    }
    std::cout << "SOLE_TRANSITION scenarios=56 valid=1" << std::endl;
#endif
    return true;
}

bool LockFreeQueueRetryContract::solePublisherHole()
{
#if defined(LOCK_FREE_QUEUE_TESTING) && (!defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__))
    const int32_t warmups[] = {0, 16, 256};
    for (size_t counters = 0; counters < 2; ++counters)
    {
        for (size_t warm = 0; warm < sizeof(warmups) / sizeof(warmups[0]); ++warm)
        {
            LockFreeQueueTestControl::reset();
            g_lockFreeQueueTestLane = 0;
            LockFreeQueue<int32_t> queue(false);
            LockFreeQueuePoolConfig config;
            config.initialCapacity = config.maximumCapacity = 1024;
            config.maximumProducers = 4;
            if (queue.configurePool(config) != LockFreeQueueSuccess ||
                queue.configureProducerCounters(counters != 0) != LockFreeQueueSuccess ||
                queue.configureCancelableReservations(true) != LockFreeQueueSuccess || !queue.init())
            {
                return false;
            }
            int32_t value = -1;
            for (int32_t index = 0; index < warmups[warm]; ++index)
            {
                if (!queue.push(index) || !queue.pop(&value) || value != index)
                {
                    return false;
                }
            }
            std::atomic<int32_t> firstResult(-1);
            std::atomic<int32_t> secondResult(-1);
            std::atomic<bool> stop(false);
            LockFreeQueueThreadGroup first(stop, &LockFreeQueueTestControl::m_release);
            LockFreeQueueThreadGroup second(stop, &LockFreeQueueTestControl::m_secondRelease);
            LockFreeQueueTestControl::m_pausePoint.store(1);
            first.m_threads.emplace_back([&]()
            {
                g_lockFreeQueueTestLane = 1;
                try
                {
                    firstResult.store(queue.tryPush(111, true, false));
                }
                catch (...)
                {
                    firstResult.store(-2);
                }
            });
            bool valid = LockFreeQueueTestControl::waitReached();
            LockFreeQueueTestControl::m_secondPause.store(true);
            second.m_threads.emplace_back([&]()
            {
                g_lockFreeQueueTestLane = 2;
                try
                {
                    secondResult.store(queue.tryPush(222, true, false));
                }
                catch (...)
                {
                    secondResult.store(-2);
                }
            });
            const uint64_t deadline = LockFreeQueueTestControl::ticks() + 3000000000ULL;
            while (!LockFreeQueueTestControl::m_secondReached.load() && LockFreeQueueTestControl::ticks() < deadline)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            valid = LockFreeQueueTestControl::m_secondReached.load() && LockFreeQueueTestControl::ticks() < deadline && valid;
            LockFreeQueueTestControl::m_release.store(true);
            first.join();
            valid = firstResult.load() == LockFreeQueueSuccess && secondResult.load() == -1 && valid;
            valid = queue.pop(&value) && value == 111 && valid;
            valid = !queue.pop(nullptr) && secondResult.load() == -1 && valid;
            LockFreeQueueTestControl::m_secondRelease.store(true);
            second.join();
            valid = secondResult.load() == LockFreeQueueSuccess &&
                !LockFreeQueueTestControl::m_timedOut.load() && valid;
            valid = queue.pop(&value) && value == 222 && valid;
            valid = !queue.pop(nullptr) && queue.empty() && valid;
            LockFreeQueueTestControl::reset();
            if (!valid)
            {
                std::cout << "SOLE_HOLE counters=" << counters << " warm=" << warmups[warm] << " valid=0" << std::endl;
                return false;
            }
        }
    }
    std::cout << "SOLE_HOLE scenarios=6 valid=1" << std::endl;
#endif
    return true;
}

bool LockFreeQueueRetryContract::reservationReuse()
{
    const size_t recordBytes = sizeof(LockFreeQueueArenaRecord<int32_t>);
    if (recordBytes != (sizeof(void*) == 4 ? 64 : 128))
    {
        std::cout << "RESERVATION_REUSE record_bytes=" << recordBytes << " valid=0" << std::endl;
        return false;
    }
    for (size_t counters = 0; counters != 2; ++counters)
    {
        LockFreeQueue<int32_t> queue(false);
        LockFreeQueuePoolConfig config;
        config.initialCapacity = config.maximumCapacity = 65;
        config.maximumProducers = 4;
        if (queue.configurePool(config) != LockFreeQueueSuccess ||
            queue.configureProducerCounters(counters != 0) != LockFreeQueueSuccess ||
            queue.configureCancelableReservations(true) != LockFreeQueueSuccess)
        {
            return false;
        }
        for (int32_t cycle = 0; cycle != 16; ++cycle)
        {
            if (queue.tryInit() != LockFreeQueueSuccess)
            {
                return false;
            }
            int32_t output = -1;
            // A newly initialized first record must remain usable before joining.
            if (!queue.push(cycle) || !queue.pop(&output) || output != cycle)
            {
                return false;
            }
            LockFreeQueueProducer<int32_t> first, second;
            if (queue.tryAcquireProducer(first) != LockFreeQueueSuccess ||
                queue.tryAcquireProducer(second) != LockFreeQueueSuccess)
            {
                return false;
            }
            for (int32_t round = 0; round != 64; ++round)
            {
                const int32_t value = cycle * 10000 + round * 3;
                if (!first.push(value) || !second.push(value + 1) ||
                    !queue.pop(&output) || output != value ||
                    !queue.pop(&output) || output != value + 1)
                {
                    return false;
                }
                // Release and reacquire a real slot; no internal state is seeded.
                first.release();
                if (!queue.push(value + 2) || !queue.pop(&output) || output != value + 2 ||
                    queue.tryAcquireProducer(first) != LockFreeQueueSuccess)
                {
                    return false;
                }
            }
            first.release();
            second.release();
            if (queue.pop(nullptr) || !queue.empty() || queue.size() != 0 ||
                queue.poolStatistics().activeProducers != 0)
            {
                return false;
            }
        }
    }
    std::cout << "RESERVATION_REUSE counters=2 cycles=16 rounds=64 record_bytes=" << recordBytes << " valid=1" << std::endl;
    return true;
}

bool LockFreeQueueRetryContract::run()
{
    if (!publisherCapacity() || !reservationReuse())
    {
        return false;
    }
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    LockFreeQueue<int32_t> full(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = config.maximumCapacity = 2;
    int32_t value = 0;
    if (full.configurePool(config) != LockFreeQueueSuccess || !full.init() || !full.push(1) ||
        full.tryPush(2, true, false) != LockFreeQueueCapacityLimit ||
        full.tryPush(2, true, true) != LockFreeQueueResourceUnavailable || full.push(2) ||
        full.size() != 1 || !full.pop(&value) || value != 1 || full.pop(nullptr) ||
        full.tryPush(2, true, true) != LockFreeQueueSuccess || !full.pop(&value) || value != 2 ||
        !full.empty() || full.pop(nullptr))
    {
        return false;
    }
#else
    for (size_t mode = 0; mode < 10; ++mode)
    {
        // 两个 push 入口均无重试参数，各验证一次。八个 try 入口逐一覆盖四种组合。
        const size_t combinations = mode < 8 ? 4 : 1;
        for (size_t flags = 0; flags < combinations; ++flags)
        {
            if (!capacity(mode, (flags & 1) != 0, (flags & 2) != 0))
            {
                std::cout << "FAIL capacity mode=" << mode << " flags=" << flags << std::endl;
                return false;
            }
        }
    }
    if (!concurrent() || !registration() || !growthConcurrent() || !cancelledConsumer())
    {
        return false;
    }
#endif
    LockFreeQueue<int32_t> uninitialized(false);
    if (uninitialized.push(1) || uninitialized.tryPush(1, true, true) != LockFreeQueueNotInitialized)
    {
        return false;
    }
    return delay() && exceptions() && growth() && prefix() && reservationProgress() && valuePrefix() && solePublisherTransition() && solePublisherHole();
}

#ifdef LOCK_FREE_QUEUE_TESTING
#define LFQ_NEW_API_CHECK(expression) \
    do \
    { \
        if (!(expression)) \
        { \
            std::cerr << "FAIL new_api line=" << __LINE__ << " condition=" << #expression << std::endl; \
            return false; \
        } \
    } while (0)

bool LockFreeQueueRetryContract::consumerYield()
{
    const uint32_t intervals[] = {4096, 1, 2, 3, 4096, 65536};
    for (size_t i = 0; i < sizeof(intervals) / sizeof(intervals[0]); ++i)
    {
        LockFreeQueue<int> queue(false);
        LFQ_NEW_API_CHECK(i == 0 || queue.configureConsumerYieldInterval(intervals[i]) == LockFreeQueueSuccess);
        LFQ_NEW_API_CHECK(queue.configureConsumerYieldInterval(0) == LockFreeQueueInvalidConfiguration);
        LFQ_NEW_API_CHECK(queue.configureConsumerYieldInterval(65537) == LockFreeQueueInvalidConfiguration);
        LFQ_NEW_API_CHECK(queue.configureConsumerYieldInterval(UINT32_MAX) == LockFreeQueueInvalidConfiguration);
        for (size_t lifecycle = 0; lifecycle < 2; ++lifecycle)
        {
            LFQ_NEW_API_CHECK(queue.tryInit() == LockFreeQueueSuccess);
            LFQ_NEW_API_CHECK(queue.configureConsumerYieldInterval(1) == LockFreeQueueInvalidState);
            LockFreeQueueTestControl::m_scheduleYields = 0;
            for (size_t n = 0; n < 2 * size_t(intervals[i]) + 1; ++n)
            {
                LFQ_NEW_API_CHECK(!queue.pop(nullptr));
                LFQ_NEW_API_CHECK(LockFreeQueueTestControl::m_scheduleYields == (n + 1) / intervals[i]);
            }
            queue.destroy();
        }
    }
    // 第一条生产流发布的一项已被取走，第二条流此时登记；尾提示仍可能落后于消费游标。
    LockFreeQueue<int> reserved(false);
    LockFreeQueueProducer<int> first, second;
    LFQ_NEW_API_CHECK(reserved.configureCancelableReservations(true) == LockFreeQueueSuccess);
    LFQ_NEW_API_CHECK(reserved.configureConsumerYieldInterval(4) == LockFreeQueueSuccess);
    LFQ_NEW_API_CHECK(reserved.tryInit() == LockFreeQueueSuccess);
    LFQ_NEW_API_CHECK(reserved.tryAcquireProducer(first) == LockFreeQueueSuccess);
    LFQ_NEW_API_CHECK(first.tryPush(71) == LockFreeQueueSuccess);
    int received = 0;
    LFQ_NEW_API_CHECK(reserved.popReady(&received) && received == 71);
    LFQ_NEW_API_CHECK(!reserved.possiblyReady());
    LFQ_NEW_API_CHECK(reserved.tryAcquireProducer(second) == LockFreeQueueSuccess);
    LFQ_NEW_API_CHECK(!reserved.possiblyReady());
    const size_t beforeEmpty = LockFreeQueueTestControl::m_scheduleYields.load();
    for (size_t empty = 1; empty <= 7; ++empty)
    {
        LFQ_NEW_API_CHECK(!reserved.popReady(&received));
        LFQ_NEW_API_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() - beforeEmpty == (1 + empty) / 4);
    }
    LFQ_NEW_API_CHECK(second.tryPush(72, true, false) == LockFreeQueueSuccess);
    LFQ_NEW_API_CHECK(reserved.popReady(&received) && received == 72 && reserved.empty());
    return consumerBatchBudget();
}

LockFreeQueueAddressOnly::LockFreeQueueAddressOnly(size_t& copies) :
m_copies(&copies)
{

}

LockFreeQueueAddressOnly::LockFreeQueueAddressOnly(const LockFreeQueueAddressOnly& other) :
m_copies(other.m_copies)
{
    ++*m_copies;
}

bool LockFreeQueueRetryContract::entrySpan()
{
    {
        size_t copies = 0;
        LockFreeQueueAddressOnly payload(copies);
        LockFreeQueueEntry<LockFreeQueueAddressOnly> entry(payload);
        LockFreeQueue<LockFreeQueueAddressOnly> queue(false);
        LockFreeQueuePoolConfig config;
        config.initialCapacity = 2;
        config.maximumCapacity = 2;
        LFQ_NEW_API_CHECK(queue.configurePool(config) == LockFreeQueueSuccess);
        LFQ_NEW_API_CHECK(queue.configureEntryOnly(true) == LockFreeQueueSuccess && queue.init());
        const size_t before = copies;
        for (size_t method = 0; method < 3; ++method)
        {
            LFQ_NEW_API_CHECK(queue.tryPushEntryAndFence(entry, true, false) == LockFreeQueueSuccess);
            LockFreeQueueEntry<LockFreeQueueAddressOnly>* output = nullptr;
            size_t count = 0;
            const bool popped = method == 0 ? queue.popReadyEntryPrefix(&output, 1, count) :
                (method == 1 ? queue.probeReadyEntryPrefix(&output, 1, count) : queue.probeReadyEntrySpan(&output, 1, count));
            LFQ_NEW_API_CHECK(popped && count == 1 && output == &entry && copies == before && queue.empty());
        }
        // 清空不依赖载荷赋值，外部专用和混合池均应归还额度，不复制借用值。
        LFQ_NEW_API_CHECK(queue.tryPushEntry(entry) == LockFreeQueueSuccess);
        queue.clear();
        queue.clear();
        LFQ_NEW_API_CHECK(queue.empty() && copies == before && queue.poolStatistics().usedNodes == 1);
        queue.destroy();
        LFQ_NEW_API_CHECK(queue.configureEntryOnly(false) == LockFreeQueueSuccess && queue.init());
        LFQ_NEW_API_CHECK(queue.tryPush(payload) == LockFreeQueueSuccess);
        queue.clear();
        LFQ_NEW_API_CHECK(queue.empty() && copies == before + 1 && queue.tryPushEntry(entry) == LockFreeQueueSuccess);
        queue.clear();
        LFQ_NEW_API_CHECK(queue.empty() && copies == before + 1 && queue.poolStatistics().usedNodes == 1);
    }
    typedef LockFreeQueueEntry<uint64_t> Entry;
    const size_t budgets[] = {0, 1, 2, 3, 4, 5, 15, 16, 63, 64, 65, 127, 128, 255, 256, 257, SIZE_MAX};
    size_t scenarios = 0;
    for (size_t mode = 0; mode < 4; ++mode)
    {
        // 每轮先排空再销毁队列，同一模式可复用外借数组及末尾哨兵。
        std::unique_ptr<Entry[]> entries(new Entry[513]);
        for (size_t n = 0; n < 512; ++n)
        {
            entries[n].m_value = n;
        }
        for (size_t offset = 0; offset < 256; ++offset)
        {
            for (size_t b = 0; b < sizeof(budgets) / sizeof(budgets[0]); ++b)
            {
                LockFreeQueue<uint64_t> queue(false);
                LockFreeQueuePoolConfig config;
                config.initialCapacity = (mode & 1) ? 65 : 1025;
                config.maximumCapacity = (mode & 1) ? -1 : 1025;
                config.maximumProducers = 2;
                LFQ_NEW_API_CHECK(queue.configurePool(config) == LockFreeQueueSuccess);
                LFQ_NEW_API_CHECK(queue.configureCancelableReservations((mode & 2) != 0) == LockFreeQueueSuccess);
                LFQ_NEW_API_CHECK(queue.configureEntryOnly(true) == LockFreeQueueSuccess);
                LFQ_NEW_API_CHECK(queue.tryInit() == LockFreeQueueSuccess);
                // Two leases also exercise the reservation implementation rather than its sole-publisher shortcut.
                LockFreeQueueProducer<uint64_t> first, second;
                LFQ_NEW_API_CHECK(queue.tryAcquireProducer(first) == LockFreeQueueSuccess);
                LFQ_NEW_API_CHECK(queue.tryAcquireProducer(second) == LockFreeQueueSuccess);
                for (size_t n = 0; n < 512; ++n)
                {
                    LFQ_NEW_API_CHECK((n & 1 ? first : second).tryPushEntry(entries[n], true, false) == LockFreeQueueSuccess);
                }
                for (size_t n = 0; n < offset; ++n)
                {
                    uint64_t value = UINT64_MAX;
                    LFQ_NEW_API_CHECK(queue.pop(&value) && value == n);
                }
                Entry* output[258];
                size_t consumed = SIZE_MAX;
                const bool discard = ((offset + b) & 1) != 0;
                if (!discard)
                {
                    std::fill(output, output + 258, &entries[512]);
                }
                const size_t expected = (std::min)(budgets[b], (std::min)(size_t(256) - offset, size_t((mode & 1) ? 64 : 256)));
                const bool result = queue.probeReadyEntrySpan(discard ? nullptr : output + 1, budgets[b], consumed);
                LFQ_NEW_API_CHECK(result == (expected != 0) && consumed == expected);
                if (!discard)
                {
                    LFQ_NEW_API_CHECK(output[0] == &entries[512] && output[257] == &entries[512]);
                    for (size_t n = 0; n < 256; ++n)
                    {
                        LFQ_NEW_API_CHECK(output[n + 1] == (n < consumed ? &entries[offset + n] : &entries[512]));
                    }
                }
                for (size_t n = offset + consumed; n < 512; ++n)
                {
                    uint64_t value = UINT64_MAX;
                    LFQ_NEW_API_CHECK(queue.pop(&value) && value == n);
                }
                LFQ_NEW_API_CHECK(queue.empty());
                LFQ_NEW_API_CHECK(!queue.probeReadyEntrySpan(nullptr, SIZE_MAX, consumed) && consumed == 0);
                LFQ_NEW_API_CHECK(first.tryPushEntry(entries[0], true, false) == LockFreeQueueSuccess);
                LFQ_NEW_API_CHECK(queue.probeReadyEntrySpan(output, SIZE_MAX, consumed) && consumed == 1 && output[0] == &entries[0]);
                ++scenarios;
            }
        }
    }
    // 满池后取完整段再填满，能检出前缀消费少归还或多归还一个额度。
    for (size_t mode = 0; mode < 4; ++mode)
    {
        Entry entries[257];
        Entry* output[256] = {};
        LockFreeQueue<uint64_t> queue(false);
        LockFreeQueuePoolConfig config;
        config.initialCapacity = (mode & 1) ? 65 : 257;
        config.maximumCapacity = 257;
        config.maximumProducers = 2;
        LFQ_NEW_API_CHECK(queue.configurePool(config) == LockFreeQueueSuccess);
        LFQ_NEW_API_CHECK(queue.configureEntryOnly(true) == LockFreeQueueSuccess);
        LFQ_NEW_API_CHECK(queue.configureCancelableReservations((mode & 2) != 0) == LockFreeQueueSuccess);
        LFQ_NEW_API_CHECK(queue.tryInit() == LockFreeQueueSuccess);
        LockFreeQueueProducer<uint64_t> first, second;
        LFQ_NEW_API_CHECK(queue.tryAcquireProducer(first) == LockFreeQueueSuccess);
        LFQ_NEW_API_CHECK(queue.tryAcquireProducer(second) == LockFreeQueueSuccess);
        uint64_t grows = 0;
        for (size_t round = 0; round < 5; ++round)
        {
            for (size_t n = 0; n < 256; ++n)
            {
                LFQ_NEW_API_CHECK((n & 1 ? first : second).tryPushEntry(entries[n], true, false) == LockFreeQueueSuccess);
            }
            LFQ_NEW_API_CHECK(first.tryPushEntry(entries[256], true, false) == LockFreeQueueCapacityLimit);
            const LockFreeQueuePoolStatistics full = queue.poolStatistics();
            LFQ_NEW_API_CHECK(full.currentCapacity == 257 && queue.size() == 256);
            if (round == 0)
            {
                grows = full.successfulGrowCount;
                LFQ_NEW_API_CHECK((grows != 0) == ((mode & 1) != 0));
            }
            LFQ_NEW_API_CHECK(full.successfulGrowCount == grows);
            if (round == 3)
            {
                // 从整段起点混合使用值丢弃入口，按地址验证游标，下一轮重新填满验证额度。
                size_t removed = SIZE_MAX;
                LFQ_NEW_API_CHECK(queue.pop(nullptr) && queue.popReady(nullptr));
                LFQ_NEW_API_CHECK(queue.popReadyBatch(nullptr, 64, removed) && removed == 16);
                LFQ_NEW_API_CHECK(queue.popReadyPrefix(nullptr, 128, removed) && removed == 64);
                LFQ_NEW_API_CHECK(queue.popReadyEntryPrefix(output, 1, removed) && removed == 1 &&
                    output[0] == &entries[82] && queue.size() == 173);
                queue.clear();
                LFQ_NEW_API_CHECK(queue.empty() && queue.poolStatistics().usedNodes == 1);
                continue;
            }
            const size_t width = (mode & 1) ? 64 : 256;
            for (size_t offset = 0; offset < 256; offset += width)
            {
                size_t count = 0;
                LFQ_NEW_API_CHECK(queue.probeReadyEntrySpan(round == 1 ? nullptr : output, 256, count) && count == width);
                for (size_t i = 0; round != 1 && i < count; ++i)
                {
                    LFQ_NEW_API_CHECK(output[i] == &entries[offset + i]);
                }
            }
            LFQ_NEW_API_CHECK(queue.empty() && queue.size() == 0);
        }
        // 显式短探测不能让随后已有积压的普通前缀退化成逐项消费。
        for (size_t probe = 0; probe < 2; ++probe)
        {
            size_t removed = 0;
            LFQ_NEW_API_CHECK(first.tryPushEntry(entries[0], true, false) == LockFreeQueueSuccess);
            const bool taken = probe == 0 ? queue.probeReadyEntryPrefix(output, 64, removed) :
                queue.probeReadyEntrySpan(output, 256, removed);
            LFQ_NEW_API_CHECK(taken && removed == 1 && output[0] == &entries[0] && queue.empty());
            for (size_t n = 1; n <= 64; ++n)
            {
                LFQ_NEW_API_CHECK(first.tryPushEntry(entries[n], true, false) == LockFreeQueueSuccess);
            }
            if (probe == 0)
            {
                LFQ_NEW_API_CHECK(queue.popReadyEntryPrefix(output, 64, removed) && removed == 64);
                for (size_t n = 0; n < removed; ++n)
                {
                    LFQ_NEW_API_CHECK(output[n] == &entries[n + 1]);
                }
            }
            else
            {
                LFQ_NEW_API_CHECK(queue.popReadyPrefix(nullptr, 64, removed) && removed == 64);
            }
            LFQ_NEW_API_CHECK(queue.empty());
        }
        // 已有单项预算时，显式探测既不能清掉、重置或扣减预算，也不能只取一项。
        size_t removed = 0;
        LFQ_NEW_API_CHECK(first.tryPushEntry(entries[0], true, false) == LockFreeQueueSuccess);
        LFQ_NEW_API_CHECK(queue.popReadyPrefix(nullptr, 64, removed) && removed == 1);
        for (size_t n = 0; n < 75; ++n)
        {
            LFQ_NEW_API_CHECK(first.tryPushEntry(entries[n], true, false) == LockFreeQueueSuccess);
        }
        size_t cursor = 0;
        for (size_t single = 0; single < 7; ++single)
        {
            if (single == 3)
            {
                LFQ_NEW_API_CHECK(queue.probeReadyEntryPrefix(output, 2, removed) && removed == 2 &&
                    output[0] == &entries[cursor] && output[1] == &entries[cursor + 1]);
                cursor += 2;
                LFQ_NEW_API_CHECK(queue.probeReadyEntrySpan(output, 2, removed) && removed == 2 &&
                    output[0] == &entries[cursor] && output[1] == &entries[cursor + 1]);
                cursor += 2;
            }
            LFQ_NEW_API_CHECK(queue.popReadyEntryPrefix(output, 64, removed) && removed == 1 &&
                output[0] == &entries[cursor]);
            ++cursor;
        }
        LFQ_NEW_API_CHECK(queue.popReadyEntryPrefix(output, 64, removed) && removed == 64 && queue.empty());
        for (size_t n = 0; n < removed; ++n)
        {
            LFQ_NEW_API_CHECK(output[n] == &entries[cursor + n]);
        }
    }
    LockFreeQueue<uint64_t> ordinary;
    LFQ_NEW_API_CHECK(ordinary.push(7));
    size_t consumed = SIZE_MAX;
    LFQ_NEW_API_CHECK(!ordinary.probeReadyEntrySpan(nullptr, 256, consumed) && consumed == 0);
    uint64_t value = 0;
    LFQ_NEW_API_CHECK(ordinary.pop(&value) && value == 7);
    // 维护回调可以借用调用者的变量，输出数量必须在回调结束后按实际消费量回填。
    for (size_t mode = 0; mode < 2; ++mode)
    {
        Entry entries[6];
        size_t delivered = 0, callbacks = 0;
        LockFreeQueue<uint64_t> queue(false);
        LockFreeQueuePoolConfig config;
        config.initialCapacity = 32;
        config.maximumCapacity = mode ? -1 : 32;
        LFQ_NEW_API_CHECK(queue.configurePool(config) == LockFreeQueueSuccess);
        LFQ_NEW_API_CHECK(queue.configureEntryOnly(true) == LockFreeQueueSuccess);
        LFQ_NEW_API_CHECK(queue.configureAutomaticMaintenance(1, 8) == LockFreeQueueSuccess);
        // 不重入队列，只修改外部计数，禁用实际缩容。
        LFQ_NEW_API_CHECK(queue.setShrinkPolicy([&](const LockFreeQueueShrinkContext&) {
            ++callbacks;
            delivered = 0;
            return LockFreeQueueShrinkDecision();
        }) == LockFreeQueueSuccess);
        LFQ_NEW_API_CHECK(queue.init());
        for (size_t i = 0; i < 6; ++i)
        {
            LFQ_NEW_API_CHECK(queue.tryPushEntry(entries[i], true, false) == LockFreeQueueSuccess);
        }
        Entry* out[3] = {};
        LFQ_NEW_API_CHECK(queue.popReadyEntryPrefix(out, 1, delivered) && delivered == 1 && out[0] == entries);
        LFQ_NEW_API_CHECK(queue.probeReadyEntryPrefix(out, 2, delivered) && delivered == 2 &&
            out[0] == entries + 1 && out[1] == entries + 2);
        LFQ_NEW_API_CHECK(queue.probeReadyEntrySpan(out, 3, delivered) && delivered == 3 &&
            out[0] == entries + 3 && out[1] == entries + 4 && out[2] == entries + 5);
        LFQ_NEW_API_CHECK(callbacks == 3 && queue.empty());
    }
    LFQ_NEW_API_CHECK(scenarios == 17408);
    std::cout << "SPAN_SCENARIOS=" << scenarios << std::endl;
    return true;
}

bool LockFreeQueueRetryContract::consumerBatchBudget()
{
    LockFreeQueueEntry<int> entries[256];
    LockFreeQueue<int> queue(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 513;
    config.maximumCapacity = 513;
    config.maximumProducers = 1;
    LFQ_NEW_API_CHECK(queue.configurePool(config) == LockFreeQueueSuccess);
    LFQ_NEW_API_CHECK(queue.configureEntryOnly(true) == LockFreeQueueSuccess);
    LFQ_NEW_API_CHECK(queue.configureConsumerYieldInterval(1) == LockFreeQueueSuccess);
    LFQ_NEW_API_CHECK(queue.tryInit() == LockFreeQueueSuccess);
    for (size_t n = 0; n < 256; ++n)
    {
        LFQ_NEW_API_CHECK(queue.tryPushEntry(entries[n], true, false) == LockFreeQueueSuccess);
    }
    LockFreeQueueTestControl::m_scheduleYields = 0;
    size_t consumed = 0;
    LFQ_NEW_API_CHECK(queue.probeReadyEntrySpan(nullptr, 256, consumed) && consumed == 256);
    LFQ_NEW_API_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 2);
    // 首项探测和已消费的剩余前缀各结算一次，先让三次预算只剩一次。
    queue.destroy();
    LFQ_NEW_API_CHECK(queue.configureConsumerYieldInterval(3) == LockFreeQueueSuccess && queue.init());
    for (size_t n = 0; n < 256; ++n)
    {
        LFQ_NEW_API_CHECK(queue.tryPushEntry(entries[n], true, false) == LockFreeQueueSuccess);
    }
    LockFreeQueueTestControl::m_scheduleYields = 0;
    LFQ_NEW_API_CHECK(queue.pop(nullptr) && queue.pop(nullptr));
    LFQ_NEW_API_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 0);
    LFQ_NEW_API_CHECK(queue.probeReadyEntrySpan(nullptr, 256, consumed) && consumed == 254);
    LFQ_NEW_API_CHECK(LockFreeQueueTestControl::m_scheduleYields.load() == 2 && queue.empty());
    std::cout << "BATCH_YIELD_OBSERVATION interval=3 consumed=" << consumed << " yields=" << LockFreeQueueTestControl::m_scheduleYields << std::endl;
    return true;
}

#undef LFQ_NEW_API_CHECK
#endif
