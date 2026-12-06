#include "AccountExecutionTest.h"
#include "AccountServerTest.h"
#include <NetInterface/NetInterfaceAPI.h>
#include <LockFreeQueue/LockFreeQueueAPI.h>
#include <atomic>
#include <thread>
#include <vector>
#include <stdexcept>

/** 明确等待契约失败，不把超时当成功
@param [in] value 条件
@param [in] reason 固定脱敏诊断
*/
static void CheckAccountExecution(bool value, const char* reason)
{
    accountTestCheckpoint();
    if (!value)
    {
        throw std::runtime_error(reason);
    }
}

/** 每个生产者只发布自己的唯一序号，成功后通知；不丢弃已接纳工作
@param [in,out] queue 多生产者单消费者队列
@param [in,out] execution 消费者拥有的等待对象
@param [in,out] stop 截止或线程创建失败时退出
@param [in,out] failed 记录非瞬态错误
@param [in] producer 独占序号区间
*/
static void ProduceAccountExecution(LockFreeQueue<uint32_t>* queue, NetExecution* execution,
    std::atomic<bool>* stop, std::atomic<bool>* failed, uint32_t producer)
{
    for (uint32_t index = 0; index < 10000 && !stop->load(); ++index)
    {
        const uint32_t value = producer * 10000 + index;
        for (;;)
        {
            if (stop->load())
            {
                return;
            }
            const LockFreeQueueResult result = queue->tryPush(value, true, false);
            if (result == LockFreeQueueSuccess)
            {
                execution->wake(); break;
            }
            if (result != LockFreeQueueBusy && result != LockFreeQueueCapacityLimit && result != LockFreeQueueResourceUnavailable)
            {
                failed->store(true); execution->wake(); return;
            }
            std::this_thread::yield();
        }
    }
}

void RunAccountExecutionTest(const std::string& path)
{
    (void)path;
    NetExecution execution;
    CheckAccountExecution(execution.status() == NI_OK, "execution create");
    NetExecutionScope scope(execution);
    execution.begin();
    execution.wake();
    uint64_t started = NetInterface::monotonicMilliseconds();
    CheckAccountExecution(execution.wait(1000) == NI_OK && NetInterface::monotonicMilliseconds() - started < 500,
        "wake between begin and wait was lost");
    execution.begin();
    NetExecution::deadline(1, 0);
    started = NetInterface::monotonicMilliseconds();
    CheckAccountExecution(execution.wait(1000) == NI_OK && NetInterface::monotonicMilliseconds() - started < 500,
        "execution ignored business deadline");
    LockFreeQueue<uint32_t> queue(false);
    LockFreeQueuePoolConfig config;
    config.initialCapacity = config.maximumCapacity = 128;
    config.maximumProducers = 8;
    CheckAccountExecution(queue.configurePool(config) == LockFreeQueueSuccess && queue.tryInit() == LockFreeQueueSuccess,
        "execution queue init");
    std::atomic<bool> stop(false), failed(false);
    std::vector<std::thread> producers;
    std::vector<uint8_t> observed(80000, 0);
    producers.reserve(8);
    try
    {
        for (uint32_t producer = 0; producer < 8; ++producer)
            producers.emplace_back(ProduceAccountExecution, &queue, &execution, &stop, &failed, producer);
        uint32_t consumed = 0;
        const uint64_t deadline = NetInterface::monotonicMilliseconds() + 15000;
        while (consumed < 80000 && !failed.load() && NetInterface::monotonicMilliseconds() < deadline)
        {
            execution.begin();
            uint32_t value = 0;
            while (queue.pop(&value))
            {
                if (value >= observed.size() || observed[value])
                {
                    failed.store(true); break;
                }
                observed[value] = 1;
                ++consumed;
                NetExecution::progress();
            }
            if (consumed < 80000 && execution.wait(1000) != NI_OK)
            {
                failed.store(true);
            }
        }
        if (consumed != 80000)
        {
            failed.store(true);
        }
    }
    catch (...)
    {
        stop.store(true);
        for (auto& producer : producers)
        {
            producer.join();
        }
        throw;
    }
    stop.store(true);
    for (auto& producer : producers)
    {
        producer.join();
    }
    CheckAccountExecution(!failed.load(), "execution concurrent publication lost or duplicated work");
}