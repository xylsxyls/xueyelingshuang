#include "HiRedisPoolGeneration.h"
#include "HiRedisPoolWake.h"
#include <stdexcept>

HiRedisPoolGeneration::HiRedisPoolGeneration(const HiRedisConfig& config, size_t minimum, size_t maximum) :
m_closed(false),
m_reserved(0),
m_live(0),
m_config(config),
m_minimum(minimum),
m_maximum(maximum),
m_idle(minimum ? new std::atomic<HiRedis*>[minimum] : nullptr),
m_wake(new HiRedisPoolWake)
{
    for (size_t i = 0; i < minimum; ++i)
    {
        m_idle[i].store(nullptr);
    }
}

HiRedisPoolGeneration::~HiRedisPoolGeneration()
{
    close();
}

bool HiRedisPoolGeneration::prepare(std::string& error)
{
    if (!m_reserved.is_lock_free() || !m_closed.is_lock_free() || !m_wake->m_waiters.is_lock_free() ||
        (m_minimum != 0 && !m_idle[0].is_lock_free()))
    {
        error = "redis pool requires native lock-free atomics";
        return false;
    }
    if (!m_wake->ready())
    {
        error = "redis pool could not create wait resources";
        return false;
    }
    for (size_t i = 0; i < m_minimum; ++i)
    {
        std::unique_ptr<HiRedis> connection(new HiRedis);
        if (!connection->init(m_config))
        {
            error = connection->lastError();
            return false;
        }
        m_idle[i].store(connection.release());
        m_live.fetch_add(1);
        m_reserved.fetch_add(1);
    }
    return true;
}

void HiRedisPoolGeneration::close()
{
    if (m_closed.exchange(true))
    {
        return;
    }
    m_wake->stop();
    for (size_t i = 0; i < m_minimum; ++i)
    {
        HiRedis* connection = m_idle[i].exchange(&m_closedSlot);
        if (connection)
        {
            discard(connection);
        }
    }
}

void HiRedisPoolGeneration::discard(HiRedis* connection)
{
    delete connection;
    m_live.fetch_sub(1);
    m_reserved.fetch_sub(1);
}

size_t HiRedisPoolGeneration::availableCount() const
{
    size_t count = 0;
    for (size_t i = 0; i < m_minimum; ++i)
    {
        HiRedis* connection = m_idle[i].load();
        if (connection && connection != &m_closedSlot)
        {
            ++count;
        }
    }
    return count;
}

HiRedis* HiRedisPoolGeneration::tryAcquire(std::string& error)
{
    for (size_t i = 0; i < m_minimum; ++i)
    {
        HiRedis* connection = m_idle[i].load();
        while (connection && connection != &m_closedSlot)
        {
            if (m_idle[i].compare_exchange_weak(connection, nullptr))
            {
                return connection;
            }
        }
    }

    size_t count = m_reserved.load();
    while (count < m_maximum)
    {
        if (!m_reserved.compare_exchange_weak(count, count + 1))
        {
            continue;
        }
        try
        {
            if (!m_closed.load())
            {
                std::unique_ptr<HiRedis> connection(new HiRedis);
                if (connection->init(m_config))
                {
                    m_live.fetch_add(1);
                    return connection.release();
                }
                error = connection->lastError();
            }
        }
        catch (...)
        {
            m_reserved.fetch_sub(1);
            m_wake->signal();
            throw;
        }
        m_reserved.fetch_sub(1);
        m_wake->signal();
        break;
    }
    return nullptr;
}

void HiRedisPoolGeneration::release(HiRedis* connection)
{
    // 发布到空槽后所有权已经转移，本线程不再访问这个会话。
    for (size_t i = 0; i < m_minimum; ++i)
    {
        HiRedis* empty = nullptr;
        if (m_idle[i].compare_exchange_strong(empty, connection))
        {
            m_wake->signal();
            return;
        }
    }
    discard(connection);
    m_wake->signal();
}

std::shared_ptr<HiRedis> HiRedisPoolGeneration::acquire(bool useDefault, int32_t timeoutMs, std::string& error)
{
    if (useDefault)
    {
        timeoutMs = m_config.m_poolAcquireTimeoutMs;
    }
    const uint64_t start = timeoutMs > 0 ? HiRedisPoolWake::milliseconds() : 0;
    try
    {
        while (!m_closed.load())
        {
            HiRedis* connection = tryAcquire(error);
            if (connection)
            {
                auto owner = shared_from_this();
                // 删除器持有本代而非池对象。最后一份借用将 value 的所有权交还本代。
                std::shared_ptr<HiRedis> lease(connection, [owner](HiRedis* value) { owner->release(value); });
                if (m_closed.load())
                {
                    break;
                }
                if (m_wake->m_waiters.load() && (m_reserved.load() < m_maximum || availableCount() != 0))
                {
                    m_wake->signal();
                }
                if (!connection->isConnected() && !connection->connect(m_config))
                {
                    error = connection->lastError();
                    return nullptr;
                }
                if (m_closed.load())
                {
                    break;
                }
                return lease;
            }
            if (m_closed.load())
            {
                break;
            }
            if (!error.empty())
            {
                return nullptr;
            }
            int32_t remaining = -1;
            if (timeoutMs >= 0)
            {
                const uint64_t elapsed = timeoutMs > 0 ? HiRedisPoolWake::milliseconds() - start : 0;
                if (elapsed >= static_cast<uint64_t>(timeoutMs))
                {
                    error = "redis pool acquire timeout";
                    return nullptr;
                }
                remaining = timeoutMs - static_cast<int32_t>(elapsed);
            }
            // 先登记再查一次真实名额。登记前发生的归还由检查观察；之后的归还会发出通知。
            m_wake->m_waiters.fetch_add(1);
            const bool mustWait = !m_closed.load() && m_reserved.load() == m_maximum && availableCount() == 0;
            const bool ok = !mustWait || m_wake->wait(remaining);
            m_wake->m_waiters.fetch_sub(1);
            if (!ok)
            {
                error = "redis pool wait failed";
                return nullptr;
            }
        }
        error = "redis pool is not initialized";
    }
    catch (const std::exception& failure)
    {
        error = failure.what();
    }
    return nullptr;
}