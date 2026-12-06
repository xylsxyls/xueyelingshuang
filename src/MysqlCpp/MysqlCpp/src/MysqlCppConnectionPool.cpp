#include "MysqlCppConnectionPool.h"
#include "MysqlCpp.h"
#include "MysqlCppPoolLifetime.h"
#include <chrono>
#include <exception>
#include <limits>

MysqlCppPoolLifetime::MysqlCppPoolLifetime(const MysqlCppConfig& config, size_t minimum, size_t maximum) :
m_config(config), m_minimum(minimum), m_maximum(maximum),
m_slots(minimum ? new std::atomic<MysqlCpp*>[minimum] : nullptr),
m_reserved(0), m_total(0), m_closed(false), m_demand(0)
{
    for (size_t i = 0; i < m_minimum; ++i)
    {
        m_slots[i].store(nullptr);
    }
}

MysqlCppPoolLifetime::~MysqlCppPoolLifetime()
{
    close();
}

bool MysqlCppPoolLifetime::supported() const
{
    std::atomic<MysqlCpp*> pointer(nullptr);
    return pointer.is_lock_free() && m_reserved.is_lock_free() && m_demand.is_lock_free() && m_closed.is_lock_free() &&
        m_wake.initializationResult().status == SEMAPHORE_OK;
}

size_t MysqlCppPoolLifetime::availableCount() const
{
    size_t count = 0;
    for (size_t i = 0; i < m_minimum; ++i)
    {
        count += m_slots[i].load() != nullptr;
    }
    return count;
}

bool MysqlCppPoolLifetime::tryTake(MysqlCpp*& connection, std::string& error)
{
    for (size_t i = 0; i < m_minimum; ++i)
    {
        if (m_slots[i].load())
        {
            connection = m_slots[i].exchange(nullptr);
            if (connection)
            {
                return true;
            }
        }
    }
    size_t occupied = m_reserved.load();
    while (occupied < m_maximum)
    {
        if (m_reserved.compare_exchange_weak(occupied, occupied + 1))
        {
            try
            {
                std::unique_ptr<MysqlCpp> created(new MysqlCpp);
                if (created->connect(m_config))
                {
                    ++m_total;
                    connection = created.release();
                    return true;
                }
                error = created->lastError();
            }
            catch (...)
            {
                --m_reserved;
                notifyOne();
                throw;
            }
            --m_reserved;
            notifyOne();
            return true;
        }
    }
    return false;
}

void MysqlCppPoolLifetime::discard(MysqlCpp* connection)
{
    delete connection;
    --m_total;
    --m_reserved;
}

void MysqlCppPoolLifetime::release(MysqlCpp* connection, bool reusable)
{
    if (reusable && !m_closed.load())
    {
        for (size_t i = 0; i < m_minimum; ++i)
        {
            MysqlCpp* empty = nullptr;
            if (m_slots[i].compare_exchange_strong(empty, connection))
            {
                // 若 close 已扫描过这个槽，由发布者补做清理。exchange 只交付一次所有权。
                if (m_closed.load())
                {
                    MysqlCpp* late = m_slots[i].exchange(nullptr);
                    if (late)
                    {
                        discard(late);
                    }
                }
                notifyOne();
                return;
            }
        }
    }
    discard(connection);
    notifyOne();
}

bool MysqlCppPoolLifetime::notifyOne()
{
    ptrdiff_t demand = m_demand.load();
    while (demand > 0)
    {
        if (m_demand.compare_exchange_weak(demand, demand - 1))
        {
            if (m_wake.signal())
            {
                return true;
            }
            ++m_demand;
            return false;
        }
    }
    return false;
}

void MysqlCppPoolLifetime::close()
{
    if (m_closed.exchange(true))
    {
        return;
    }
    while (notifyOne())
    {
        // 每次只为一项尚未得到许可的登记发布通知。
    }
    for (size_t i = 0; i < m_minimum; ++i)
    {
        MysqlCpp* idle = m_slots[i].exchange(nullptr);
        if (idle)
        {
            discard(idle);
        }
    }
}

bool MysqlCppPoolLifetime::waitForChange(const std::chrono::steady_clock::time_point* deadline, std::string& error)
{
    ++m_demand;
    const bool ready = m_closed.load() || m_reserved.load() < m_maximum || availableCount() != 0;
    uint32_t remaining = 0;
    if (deadline)
    {
        const auto left = *deadline - std::chrono::steady_clock::now();
        if (left <= std::chrono::steady_clock::duration::zero())
        {
            --m_demand;
            error = "mysql pool acquire timeout";
            return false;
        }
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(left);
        remaining = static_cast<uint32_t>(ms.count() + (ms < left ? 1 : 0));
    }
    if (ready)
    {
        --m_demand;
        return true;
    }
    const SemaphoreResult result = deadline ? m_wake.waitResult(remaining) : m_wake.waitResult();
    if (result.committed)
    {
        // 登记和对应许可一起消失，差值已经在通知时扣除。
        return true;
    }
    --m_demand;
    error = result.status == SEMAPHORE_TIMEOUT ? "mysql pool acquire timeout" : "mysql pool wait failed";
    return false;
}

MysqlCppConnectionPool::MysqlCppConnectionPool()
{
}

MysqlCppConnectionPool::~MysqlCppConnectionPool()
{
    close();
}

bool MysqlCppConnectionPool::init(const MysqlCppConfig& config)
{
    std::string error;
    return init(config, error);
}

bool MysqlCppConnectionPool::init(const MysqlCppConfig& config, std::string& error)
{
    if (m_lifetime && !m_lifetime->m_closed.load())
    {
        error.clear();
        return true;
    }
    if (config.m_poolMinConnections < 0 || config.m_poolMaxConnections < -1)
    {
        error = "mysql invalid pool capacity";
        return false;
    }
    return initRange(config, static_cast<size_t>(config.m_poolMinConnections),
        static_cast<size_t>(config.m_poolMaxConnections), error);
}

bool MysqlCppConnectionPool::init(const MysqlCppConfig& config, size_t connectionCount)
{
    std::string error;
    return init(config, connectionCount, error);
}

bool MysqlCppConnectionPool::init(const MysqlCppConfig& config, size_t connectionCount, std::string& error)
{
    return initRange(config, connectionCount, connectionCount, error);
}

bool MysqlCppConnectionPool::initRange(const MysqlCppConfig& config, size_t minimum, size_t maximum, std::string& error)
{
    error.clear();
    if (m_lifetime && !m_lifetime->m_closed.load())
    {
        return true;
    }
    if (!config.validConnection() || maximum == 0 || minimum > maximum ||
        minimum > (std::numeric_limits<size_t>::max)() / sizeof(std::atomic<MysqlCpp*>))
    {
        error = "invalid mysql connection parameters or pool capacity";
        return false;
    }
    if (m_lifetime && m_lifetime->m_reserved.load() != 0)
    {
        error = "mysql pool still has active connections";
        return false;
    }
    if (!MysqlCpp::initializeDriver())
    {
        error = "mysql driver unavailable or initialization in progress";
        return false;
    }
    try
    {
        auto state = std::make_shared<MysqlCppPoolLifetime>(config, minimum, maximum);
        if (!state->supported())
        {
            error = "mysql pool requires lock-free atomics and a working wait backend";
            return false;
        }
        for (size_t i = 0; i < minimum; ++i)
        {
            std::unique_ptr<MysqlCpp> item(new MysqlCpp);
            if (!item->connect(config))
            {
                error = item->lastError();
                return false;
            }
            ++state->m_total;
            ++state->m_reserved;
            state->m_slots[i].store(item.release());
        }
        m_lifetime = state;
        return true;
    }
    catch (const std::exception& failure)
    {
        error = failure.what();
        return false;
    }
}

void MysqlCppConnectionPool::uninit()
{
    close();
}

void MysqlCppConnectionPool::close()
{
    if (m_lifetime)
    {
        m_lifetime->close();
    }
}

std::shared_ptr<MysqlCpp> MysqlCppConnectionPool::acquire()
{
    std::string error;
    return acquire(error);
}

std::shared_ptr<MysqlCpp> MysqlCppConnectionPool::acquire(std::string& error)
{
    return acquire(m_lifetime ? m_lifetime->m_config.m_poolAcquireTimeoutMs : 0, error);
}

std::shared_ptr<MysqlCpp> MysqlCppConnectionPool::acquire(int32_t timeoutMs)
{
    std::string error;
    return acquire(timeoutMs, error);
}

std::shared_ptr<MysqlCpp> MysqlCppConnectionPool::acquire(int32_t timeoutMs, std::string& error)
{
    error.clear();
    const auto state = m_lifetime;
    const auto deadline = timeoutMs > 0 ? std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs) :
        std::chrono::steady_clock::time_point();
    try
    {
        while (state && !state->m_closed.load())
        {
            MysqlCpp* item = nullptr;
            if (state->tryTake(item, error))
            {
                if (!item)
                {
                    return nullptr;
                }
                // 先取得 RAII 所有权，再进行可能分配内存的健康检查及错误文本复制。
                const auto discard = [state](MysqlCpp* failed) { state->release(failed, false); };
                std::unique_ptr<MysqlCpp, decltype(discard)> guard(item, discard);
                if (state->m_closed.load())
                {
                    break;
                }
                if (!item->ping() && !item->connect(state->m_config))
                {
                    error = item->lastError();
                    return nullptr;
                }
                if (state->m_closed.load())
                {
                    break;
                }
                return std::shared_ptr<MysqlCpp>(guard.release(), [state](MysqlCpp* borrowed)
                {
                    state->release(borrowed, true);
                });
            }
            if (timeoutMs == 0)
            {
                error = "mysql pool acquire timeout";
                return nullptr;
            }
            if (!state->waitForChange(timeoutMs > 0 ? &deadline : nullptr, error))
            {
                return nullptr;
            }
        }
        error = "mysql pool is not initialized";
    }
    catch (const std::exception& failure)
    {
        error = failure.what();
    }
    return nullptr;
}

size_t MysqlCppConnectionPool::availableCount()
{
    return m_lifetime && !m_lifetime->m_closed.load() ? m_lifetime->availableCount() : 0;
}

size_t MysqlCppConnectionPool::totalCount()
{
    return m_lifetime ? m_lifetime->m_total.load() : 0;
}