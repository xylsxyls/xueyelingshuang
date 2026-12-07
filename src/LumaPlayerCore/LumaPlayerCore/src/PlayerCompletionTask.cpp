#include "PlayerCompletionTask.h"
#include "LogManager/LogManagerAPI.h"

PlayerCompletionTask::PlayerCompletionTask() :
CTask(2003),
m_incoming(false),
m_reserved(0),
m_initialized(false),
m_exit(false)
{
    LockFreeQueuePoolConfig config;
    // 逻辑额度独立于节点池额度，给哨兵及保护中的元数据保留余量。
    config.initialCapacity = kCapacity + 64;
    config.maximumCapacity = static_cast<int64_t>(config.initialCapacity);
    config.maximumProducers = 16;
    m_initialized = m_incoming.configurePool(config) == LockFreeQueueSuccess &&
        m_incoming.tryInit() == LockFreeQueueSuccess;
    m_waiting.reserve(kCapacity);
}

bool PlayerCompletionTask::reserve(const std::shared_ptr<PlayerCompletionDelivery>& delivery)
{
    if (!delivery || !m_initialized || m_exit.load(std::memory_order_acquire))
    {
        return false;
    }
    size_t count = m_reserved.load(std::memory_order_relaxed);
    do
    {
        if (count >= kCapacity)
        {
            return false;
        }
    }
    while (!m_reserved.compare_exchange_weak(count, count + 1, std::memory_order_acq_rel, std::memory_order_relaxed));
    if (m_incoming.tryPush(delivery) != LockFreeQueueSuccess)
    {
        // 未接受业务前可安全回退；不把排队失败伪装成已接纳。
        m_reserved.fetch_sub(1, std::memory_order_release);
        return false;
    }
    m_ready.trySignal();
    return true;
}

void PlayerCompletionTask::publish(const std::shared_ptr<PlayerCompletionDelivery>& delivery)
{
    delivery->m_ready.store(true, std::memory_order_release);
    // 不再申请队列节点、复制回调或持有互斥锁。
    m_ready.trySignal();
}

void PlayerCompletionTask::doTask()
{
    for (;;)
    {
        std::shared_ptr<PlayerCompletionDelivery> delivery;
        size_t pulled = 0;
        while (pulled < kCapacity && m_incoming.pop(&delivery))
        {
            m_waiting.push_back(delivery);
            ++pulled;
        }
        for (size_t index = 0; index < m_waiting.size();)
        {
            if (!m_waiting[index]->m_ready.load(std::memory_order_acquire))
            {
                ++index;
                continue;
            }
            delivery = m_waiting[index];
            m_waiting[index] = m_waiting.back();
            m_waiting.pop_back();
            m_reserved.fetch_sub(1, std::memory_order_release);
            if (!delivery->m_accepted)
            {
                continue;
            }
            try
            {
                delivery->m_callback(delivery->m_completion);
            }
            catch (...)
            {
                LOGERROR("Core completion callback threw; continuing remaining deliveries");
            }
        }
        if (m_exit.load(std::memory_order_acquire) && m_reserved.load(std::memory_order_acquire) == 0)
        {
            return;
        }
        // 消费与睡眠之间的通知会积存；即使OS唤醒失败，10ms兜底检查也不会丢结果。
        m_ready.waitResult(10);
    }
}

void PlayerCompletionTask::stopTask()
{
    m_exit.store(true, std::memory_order_release);
    m_ready.trySignal();
}