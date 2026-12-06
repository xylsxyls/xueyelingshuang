#include "HiRedisConnectionPool.h"
#include "HiRedisPoolGeneration.h"
#include "HiRedisHelper.h"
#include <limits>
#include <stdexcept>

std::shared_ptr<HiRedisPoolGeneration> HiRedisConnectionPool::snapshot()
{
    // 先登记再复核槽号。发布者在切换后只能改写无读者的旧槽。
    for (;;)
    {
        const unsigned index = m_current.load();
        m_readers[index].fetch_add(1);
        if (m_current.load() == index)
        {
            std::shared_ptr<HiRedisPoolGeneration> result = m_generations[index];
            m_readers[index].fetch_sub(1);
            return result;
        }
        m_readers[index].fetch_sub(1);
    }
}

HiRedisConnectionPool::HiRedisConnectionPool() :
m_current(0)
{
    m_readers[0].store(0);
    m_readers[1].store(0);
}

HiRedisConnectionPool::~HiRedisConnectionPool()
{
    close();
}

bool HiRedisConnectionPool::init(const HiRedisConfig& config)
{
    std::string error;
    return init(config, error);
}

bool HiRedisConnectionPool::init(const HiRedisConfig& config, std::string& error)
{
    return initRange(config, static_cast<size_t>(config.m_poolMinConnections), config.m_poolMaxConnections, error);
}

bool HiRedisConnectionPool::init(const HiRedisConfig& config, size_t connectionCount)
{
    std::string error;
    return init(config, connectionCount, error);
}

bool HiRedisConnectionPool::init(const HiRedisConfig& config, size_t connectionCount, std::string& error)
{
    return initRange(config, connectionCount, static_cast<int64_t>(connectionCount), error);
}

bool HiRedisConnectionPool::initRange(const HiRedisConfig& config, size_t minimum, int64_t maximum, std::string& error)
{
    error.clear();
    const unsigned index = m_current.load();
    const auto& previous = m_generations[index];
    if (previous && !previous->m_closed.load())
    {
        return true;
    }
    if (maximum < -1 || maximum == 0 || minimum > (std::numeric_limits<size_t>::max)() / sizeof(std::atomic<HiRedis*>) ||
        (maximum > 0 && minimum > static_cast<uint64_t>(maximum)))
    {
        error = "redis invalid pool capacity";
        return false;
    }
    const char* invalid = HiRedisHelper::connectionConfigError(config);
    if (invalid)
    {
        error = invalid;
        return false;
    }
    const unsigned next = 1 - index;
    if ((previous && previous->m_reserved.load() != 0) || m_readers[next].load() != 0)
    {
        error = "redis pool still has active connections or readers";
        return false;
    }
    try
    {
        size_t limit = maximum < 0 ? (std::numeric_limits<size_t>::max)() : static_cast<size_t>(maximum);
        auto generation = std::make_shared<HiRedisPoolGeneration>(config, minimum, limit);
        if (!generation->prepare(error))
        {
            return false;
        }
        m_generations[next] = generation;
        m_current.store(next);
        if (m_readers[index].load() == 0)
        {
            m_generations[index].reset();
        }
        return true;
    }
    catch (const std::exception& failure)
    {
        error = failure.what();
        return false;
    }
}

void HiRedisConnectionPool::uninit()
{
    close();
}

void HiRedisConnectionPool::close()
{
    const auto& generation = m_generations[m_current.load()];
    if (generation)
    {
        generation->close();
    }
}

std::shared_ptr<HiRedis> HiRedisConnectionPool::acquire()
{
    std::string error;
    return acquire(error);
}

std::shared_ptr<HiRedis> HiRedisConnectionPool::acquire(std::string& error)
{
    return acquireImpl(true, 0, error);
}

std::shared_ptr<HiRedis> HiRedisConnectionPool::acquire(int32_t timeoutMs)
{
    std::string error;
    return acquire(timeoutMs, error);
}

std::shared_ptr<HiRedis> HiRedisConnectionPool::acquire(int32_t timeoutMs, std::string& error)
{
    return acquireImpl(false, timeoutMs, error);
}

std::shared_ptr<HiRedis> HiRedisConnectionPool::acquireImpl(bool useDefault, int32_t timeoutMs, std::string& error)
{
    error.clear();
    auto generation = snapshot();
    if (!generation)
    {
        error = "redis pool is not initialized";
        return nullptr;
    }
    return generation->acquire(useDefault, timeoutMs, error);
}

size_t HiRedisConnectionPool::availableCount()
{
    auto generation = snapshot();
    return generation ? generation->availableCount() : 0;
}

size_t HiRedisConnectionPool::totalCount()
{
    auto generation = snapshot();
    return generation ? generation->m_live.load() : 0;
}