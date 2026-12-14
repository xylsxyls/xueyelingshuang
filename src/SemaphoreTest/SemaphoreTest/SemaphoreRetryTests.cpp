#include "SemaphoreRetryTests.h"
#include "SemaphoreTests.h"
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
#include "SemaphoreRetry.h"
#include "SemaphoreEventPool.h"
#include "SemaphoreTestHooks.h"
#endif
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#ifndef _WIN32
#include "SemaphoreProcessMemory.h"
#endif

#ifdef SEMAPHORE_TEST_INSTRUMENTATION
// 发布者记录首次退避的发布序号，再用休眠时间通知观察线程。
static std::atomic<uint32_t> s_firstSleepAttempt(0);
static std::atomic<uint32_t> s_firstSleepMilliseconds(0);
// 按调用计数，避免将系统调度延迟当作进入休眠的证据。
static std::atomic<uint32_t> s_capacitySleeps(0);

void SemaphoreTestObserveCapacitySleep(uint32_t milliseconds)
{
    ++s_capacitySleeps;
    SemaphoreTestHook(24, nullptr);
    if (s_firstSleepMilliseconds.load() == 0)
    {
        s_firstSleepAttempt.store(SemaphoreTestPublishAttempts());
        s_firstSleepMilliseconds.store(milliseconds);
    }
}
#endif

bool SemaphoreRetryTests::capacity(int32_t mode)
{
#if (defined(_WIN32) && !defined(SEMAPHORE_TEST_POSIX_NAME)) || defined(SEMAPHORE_SHARED_COUNTER)
    const std::string name = SemaphoreTests::name(880 + mode);
    SemaphoreConfig config;
    if (mode == 4)
    {
        SemaphoreWaitPolicy policy;
        policy.m_capacityAttempts = 3;
        policy.m_capacitySleep = 7;
        if (config.setWaitPolicy(policy).status != SEMAPHORE_OK)
        {
            return false;
        }
    }
    Semaphore semaphore(config);
    if (!SemaphoreTests::processMissing(semaphore, name))
    {
        return false;
    }
#ifndef _WIN32
    // 创建与撤名之间若宿主中断，留下候选供核对，不能仅凭名称判断归属。
    if (std::printf("IPC_CANDIDATES id=88 mode=%d name=%s\n", mode, name.c_str()) <= 0 || std::fflush(stdout) != 0)
    {
        return false;
    }
#endif
    if (semaphore.createProcessResult(name, 1).status != SEMAPHORE_OK)
    {
        return false;
    }
    const SemaphoreResult initial = semaphore.tryProcessSignalResult();
    if (initial.status != SEMAPHORE_OK || !initial.committed)
    {
        return false;
    }
    const bool waitCapacity = mode == 4 || (mode & 2) != 0;
    if (!waitCapacity)
    {
        const SemaphoreResult full = semaphore.tryProcessSignalResult((mode & 1) != 0, false);
        if (full.status != SEMAPHORE_OVERFLOW || full.committed || !semaphore.processWait(0))
        {
            return false;
        }
        const SemaphoreResult empty = semaphore.processWaitResult(0);
        return empty.status == SEMAPHORE_TIMEOUT && !empty.committed;
    }
    // 提前打开另一引用，主端释放失败时可从另一端应急消费，不能把补救算成本次测试成功。
    Semaphore recovery;
    if (recovery.openProcessResult(name).status != SEMAPHORE_OK)
    {
        return false;
    }
#ifndef _WIN32
    // 引用齐备后不再依赖名称，无限容量重试即使被看门狗终止也不会留下共享文件。
    if (!semaphore.unlinkProcessName())
    {
        return false;
    }
#endif
    // 普通发布还须穿过实例配置的快速重试次数，进入首次休眠后才释放容量。
    std::atomic<bool> started(false);
    std::atomic<bool> done(false);
    std::atomic<bool> threw(false);
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
    SemaphoreTestPublishAttempts(true);
    s_firstSleepMilliseconds.store(0);
    s_firstSleepAttempt.store(0);
#endif
    SemaphoreResult result(SEMAPHORE_INVALID);
    SemaphoreTestThreads producer;
    /** 在满载时按当前模式发布，记录正常结果或异常并最终发布完成标记
    */
    producer.start([&]()
    {
        started.store(true);
        try
        {
            result = mode == 4 ? SemaphoreResult(SEMAPHORE_OK, semaphore.processSignal()) :
                semaphore.tryProcessSignalResult((mode & 1) != 0, waitCapacity);
        }
        catch (...)
        {
            threw.store(true);
        }
        done.store(true);
    });
    while (!started.load())
    {
        std::this_thread::yield();
    }
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done.load() && std::chrono::steady_clock::now() < deadline &&
        (mode == 4 ? s_firstSleepMilliseconds.load() == 0 : SemaphoreTestPublishAttempts() < 2))
    {
        std::this_thread::yield();
    }
    const bool retried = mode == 4 ? s_firstSleepMilliseconds.load() == 7 && s_firstSleepAttempt.load() == 4 :
        SemaphoreTestPublishAttempts() >= 2;
#else
    // 宿主调度可能使生产者还没进入发布调用。此处只判定公开行为，重试次数由白盒单独验证。
    std::printf("SCOPE capacity mode=%d: public delivery only, retry attempts not observed\n", mode);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
#endif
    const bool early = done.load();
    const SemaphoreResult consumed = semaphore.processWaitResult(0);
    if (consumed.status != SEMAPHORE_OK || !consumed.committed)
    {
        std::fprintf(stderr, "capacity release failed mode=%d status=%d native=%d committed=%d\n",
            mode, static_cast<int32_t>(consumed.status), consumed.nativeError, consumed.committed ? 1 : 0);
        if (!consumed.committed && !done.load())
        {
            const SemaphoreResult rescued = recovery.processWaitResult(250);
            std::fprintf(stderr, "capacity recovery status=%d native=%d committed=%d\n",
                static_cast<int32_t>(rescued.status), rescued.nativeError, rescued.committed ? 1 : 0);
        }
        std::fflush(stderr);
        // 两个入口都永久故障时，满载发布按合同不能取消，只能由外层进程看门狗收尾。
        return false;
    }
    producer.join();
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
    if (!retried)
    {
        return false;
    }
#endif
    if (threw.load() || early || result.status != SEMAPHORE_OK || !result.committed ||
        !semaphore.processWait(0))
    {
        return false;
    }
    const SemaphoreResult empty = semaphore.processWaitResult(0);
    return empty.status == SEMAPHORE_TIMEOUT && !empty.committed;
#else
    if (mode == 0)
    {
        std::printf("SCOPE named capacity NOT_RUN: this platform uses its system maximum\n");
    }
    return true;
#endif
}

#ifdef SEMAPHORE_TEST_INSTRUMENTATION
bool SemaphoreRetryTests::immediateCapacity(uint32_t attempts, uint32_t milliseconds)
{
    if (attempts != 0 || milliseconds != 2)
    {
        return false;
    }
    s_firstSleepMilliseconds.store(0);
    s_capacitySleeps.store(0);
    uint32_t current = 0;
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    const SemaphoreResult result = SemaphoreRetry::capacity(current, attempts, milliseconds);
    return result.status == SEMAPHORE_OK && current == 0 && s_capacitySleeps.load() == 1 &&
        s_firstSleepMilliseconds.load() == 2 && std::chrono::steady_clock::now() - begin >= std::chrono::milliseconds(2);
}
#endif

bool SemaphoreRetryTests::run()
{
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
    s_capacitySleeps.store(0);
    s_firstSleepMilliseconds.store(0);
    uint32_t attempts = 0;
    for (uint32_t i = 0; i < 4096; ++i)
    {
        if (SemaphoreRetry::capacity(attempts, 4096, 1).status != SEMAPHORE_OK || attempts != i + 1 ||
            s_capacitySleeps.load() != 0)
        {
            return false;
        }
    }
    for (uint32_t i = 0; i < 8; ++i)
    {
        const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
        if (SemaphoreRetry::capacity(attempts, 4096, 1).status != SEMAPHORE_OK || attempts != 4096 ||
            s_capacitySleeps.load() != i + 1 || s_firstSleepMilliseconds.load() != 1 ||
            std::chrono::steady_clock::now() - begin < std::chrono::milliseconds(1))
        {
            return false;
        }
    }
    // 直接从最后一次快速重试起步，确认到达类型上限后不回绕。
    attempts = UINT32_MAX - 1;
    s_capacitySleeps.store(0);
    if (SemaphoreRetry::capacity(attempts, UINT32_MAX, 1).status != SEMAPHORE_OK ||
        attempts != UINT32_MAX || s_capacitySleeps.load() != 0)
    {
        return false;
    }
    if (SemaphoreRetry::capacity(attempts, UINT32_MAX, 1).status != SEMAPHORE_OK ||
        attempts != UINT32_MAX || s_capacitySleeps.load() != 1)
    {
        return false;
    }
#else
    std::printf("SCOPE internal backoff and growth NOT_RUN: requires instrumentation\n");
#endif
    for (int32_t mode = 0; mode < 5; ++mode)
    {
        if (!capacity(mode))
        {
            return false;
        }
    }
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
    SemaphorePoolConfig poolConfig;
    poolConfig.initialCapacity = 1;
    poolConfig.freeThreshold = 0;
    /** 保留当前容量，拒绝新增记录但允许归还后复用
    @param [in] context 本次扩容前的容量快照
    @return 0不增加容量
    */
    poolConfig.grow = [](const SemaphoreGrowContext& context) -> size_t
    {
        (void)context;
        return 0;
    };
    SemaphoreTestEventPool pool(poolConfig);
    SemaphoreTests::checkPool(pool, poolConfig.initialCapacity);
    SemaphoreEventRecord* held = nullptr;
    SemaphoreEventRecord* next = nullptr;
    if (pool.begin(held).status != SEMAPHORE_OK || held == nullptr)
    {
        return false;
    }
    const SemaphoreResult full = pool.begin(next);
    if (pool.finish(held) || full.status != SEMAPHORE_CAPACITY || full.committed || next != nullptr ||
        pool.begin(next).status != SEMAPHORE_OK || next == nullptr || pool.finish(next))
    {
        return false;
    }
#endif
    Semaphore closed;
    if (closed.tryProcessSignalResult(true, true).status != SEMAPHORE_NOT_OPEN)
    {
        return false;
    }
    Semaphore count;
    std::atomic<bool> failed(false);
    SemaphoreTestThreads producers;
    try
    {
        for (int32_t p = 0; p < 4; ++p)
        {
            /** 发布一万个许可，任何失败都记录到共享标记；捕获对象活到线程回收
            */
            producers.start([&]()
            {
                try
                {
                    for (int32_t i = 0; i < 10000; ++i)
                    {
                        const SemaphoreResult published = count.trySignal(true, true);
                        if (published.status != SEMAPHORE_OK || !published.committed)
                        {
                            failed.store(true);
                            return;
                        }
                    }
                }
                catch (...)
                {
                    failed.store(true);
                }
            });
        }
        for (int32_t i = 0; i < 40000; ++i)
        {
            const SemaphoreResult received = count.waitResult(5000);
            if (received.status != SEMAPHORE_OK || !received.committed)
            {
                failed.store(true);
                break;
            }
        }
    }
    catch (...)
    {
        failed.store(true);
    }
    producers.join();
    const SemaphoreResult remaining = count.waitResult(0);
    return !failed.load() && remaining.status == SEMAPHORE_TIMEOUT && !remaining.committed;
}