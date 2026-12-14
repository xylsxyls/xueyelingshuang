#include "SemaphoreTest.h"
#include "SemaphorePolicyTests.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <new>
#include <system_error>
#include <thread>
#include <vector>

SemaphoreCopyPolicy::SemaphoreCopyPolicy(const int32_t& failure) :
m_failure(&failure)
{

}

SemaphoreCopyPolicy::SemaphoreCopyPolicy(const SemaphoreCopyPolicy& other) :
m_failure(other.m_failure)
{
    switch (*m_failure)
    {
    case 1:
    {
        throw std::bad_alloc();
    }
    case 2:
    {
        throw std::invalid_argument("copy");
    }
    case 3:
    {
        throw std::system_error(std::error_code(123, std::system_category()));
    }
    case 4:
    {
        throw std::runtime_error("copy");
    }
    }
}

size_t SemaphoreCopyPolicy::operator()(const SemaphoreGrowContext& context) const
{
    (void)context;
    return 0;
}

/** 核对静止期配置保留旧池及构造第二个池失败时的回滚
@return 失败分类、系统错误码、原池及恢复结果均正确时为真
*/
static bool CheckPolicyCopy()
{
    int32_t fault = 0;
    SemaphoreConfig config;
    SemaphorePoolConfig& events = config.configureEventPool();
    events.initialCapacity = 3;
    SemaphorePoolConfig& counts = config.configureCountPool();
    counts.initialCapacity = 2;
    counts.grow = SemaphoreCopyPolicy(fault);
    Semaphore existing;
    if (existing.configureEventPool(events).status != SEMAPHORE_OK ||
        existing.configureCountPool(events).status != SEMAPHORE_OK)
    {
        return false;
    }
    const SemaphoreStatus expected[] = {SEMAPHORE_OK, SEMAPHORE_NO_MEMORY, SEMAPHORE_INVALID,
        SEMAPHORE_SYSTEM_ERROR, SEMAPHORE_POLICY};
    for (fault = 1; fault <= 4; ++fault)
    {
        Semaphore rejected(config);
        const SemaphoreResult results[] = {rejected.initializationResult(), existing.configureEventPool(counts),
            existing.configureCountPool(counts)};
        for (size_t i = 0; i < 3; ++i)
        {
            if (results[i].status != expected[fault] || results[i].committed || results[i].nativeError != (fault == 3 ? 123 : 0))
            {
                return false;
            }
        }
        if (rejected.eventPoolStatistics().capacity != 0 || rejected.countPoolStatistics().capacity != 0 ||
            existing.eventPoolStatistics().freeCapacity != 3 || existing.countPoolStatistics().freeCapacity != 3 ||
            !existing.signal() || !existing.wait(0))
        {
            return false;
        }
    }
    // 非法上限应在复制任一策略之前报告。两份有效回调若被提前复制都会抛出分配异常。
    fault = 0;
    events.grow = SemaphoreCopyPolicy(fault);
    counts.maxCapacity = 1;
    fault = 1;
    Semaphore invalid(config);
    if (invalid.initializationResult().status != SEMAPHORE_INVALID ||
        existing.configureEventPool(counts).status != SEMAPHORE_INVALID ||
        existing.configureCountPool(counts).status != SEMAPHORE_INVALID ||
        existing.eventPoolStatistics().freeCapacity != 3 || existing.countPoolStatistics().freeCapacity != 3)
    {
        return false;
    }
    fault = 0;
    counts.maxCapacity = -1;
    Semaphore retry(config);
    return retry.initializationResult().status == SEMAPHORE_OK && retry.eventPoolStatistics().capacity == 3 &&
        retry.countPoolStatistics().capacity == 2 && existing.configureEventPool(counts).status == SEMAPHORE_OK &&
        existing.eventPoolStatistics().capacity == 2;
}

/** 检查真实DLL或静态边界复制的用户回调
*/
int32_t SemaphorePolicyTests()
{
    try
    {
        if (!CheckPolicyCopy())
        {
            return 6;
        }
        std::atomic<int32_t> growCalls(0);
        std::atomic<int32_t> shrinkCalls(0);
        Semaphore sem;
        {
            SemaphorePoolConfig config;
            config.initialCapacity = 0;
            config.maxCapacity = 3;
            std::vector<int32_t> capture(512, 7);

            /** 计算本用例期望的新增记录数，异常分支用于验证策略错误反馈
            @param [in] context 容量及增长历史快照
            @return 期望新增记录数，实际容量由库截断
            */
            config.grow = [capture, &growCalls](const SemaphoreGrowContext& context) -> size_t
            {
                if (capture[511] != 7 || context.initialCapacity != 0)
                {
                    throw std::runtime_error("growth copy");
                }
                ++growCalls;
                return 32;
            };
            /** 根据本用例的空闲条件提出缩容要求
            @param [in] context 空闲容量及增长历史快照
            @return 期望缩容量及连续空闲毫秒
            */
            config.shrink = [capture, &shrinkCalls](const SemaphoreShrinkContext& context) -> SemaphoreShrinkDecision
            {
                if (capture[511] != 7 || !context.hasLastGrow)
                {
                    throw std::runtime_error("shrink copy");
                }
                if (++shrinkCalls == 1)
                {
                    throw std::runtime_error("first shrink");
                }
                const SemaphoreShrinkDecision decision = {100, 1};
                return decision;
            };
            if (sem.configureEventPool(config).status != SEMAPHORE_OK)
            {
                return 1;
            }
        }
        // 调用方回调及捕获容器已经销毁，库持有独立副本
        const SemaphoreResult wait = sem.eventWaitResult(250);
        if (wait.status != SEMAPHORE_TIMEOUT || wait.committed || growCalls.load() != 1 ||
            sem.eventPoolStatistics().capacity != 3)
        {
            return 2;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        size_t released = 0;
        const SemaphoreResult rejected = sem.maintainEventPool(released);
        if (rejected.status != SEMAPHORE_POLICY || rejected.committed || released != 0 ||
            sem.eventPoolStatistics().freeCapacity != 3 || shrinkCalls.load() != 1)
        {
            return 7;
        }
        if (sem.maintainEventPool(released).status != SEMAPHORE_OK || released != 3 ||
            sem.eventPoolStatistics().capacity != 0 || shrinkCalls.load() != 2)
        {
            return 3;
        }
        SemaphorePoolConfig failing;
        failing.initialCapacity = 0;
        /** 在调用方抛出策略异常，核对库边界将异常转换为可观察结果
        @param [in] context 容量及增长历史快照，本策略不使用
        @return 无正常返回，库应报告POLICY
        */
        failing.grow = [](const SemaphoreGrowContext& context) -> size_t
        {
            throw std::runtime_error("caller policy");
        };
        if (sem.configureEventPool(failing).status != SEMAPHORE_OK)
        {
            return 4;
        }
        const SemaphoreResult failure = sem.eventWaitResult(2000);
        if (failure.status != SEMAPHORE_POLICY || failure.committed)
        {
            return 4;
        }
        std::printf(
            "DETAIL id=52 copied callables, clamp, shrink, and caller exception across public library boundary\n");
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "FAIL id=52 %s\n", error.what());
        return 5;
    }
}