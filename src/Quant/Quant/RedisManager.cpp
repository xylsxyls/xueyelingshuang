#include "RedisManager.h"
#include "HiRedis/HiRedisAPI.h"
#include <QProcess>
#include <chrono>
#include <thread>

RedisManager::RedisManager() : m_connection(new HiRedis)
{
    HiRedisConfig config;
    config.setEndpoint("127.0.0.1", 6379);
    config.setTimeouts(3000, 3000);
    config.setDatabase(-1); // Use the server's initial database without issuing SELECT.
    config.setKeepAlive(false);
    m_connection->init(config);
}

RedisManager::~RedisManager() = default;

bool RedisManager::connected() const
{
    return m_connection->isConnected();
}

bool RedisManager::startLocalServer()
{
    if (RedisManager().connected())
    {
        return true;
    }
    if (!QProcess::startDetached(QStringLiteral("D:/redis7.4.2/redis-server.exe"), QStringList()))
    {
        return false;
    }
    for (int attempt = 0; attempt < 20; ++attempt)
    {
        if (RedisManager().connected())
        {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return false;
}

bool RedisManager::execute(const std::vector<std::string>& args)
{
    const auto result = m_connection->command(args);
    const auto type = result->reply().type();
    return type == HiRedisReplyView::Integer || type == HiRedisReplyView::Status;
}

int64_t RedisManager::count(const std::vector<std::string>& args)
{
    const auto result = m_connection->command(args);
    const auto reply = result->reply();
    return reply.type() == HiRedisReplyView::Integer ? reply.integer() : -1;
}

std::vector<std::string> RedisManager::strings(const std::vector<std::string>& args)
{
    const auto result = m_connection->command(args);
    const auto reply = result->reply();
    if (reply.type() != HiRedisReplyView::Array)
    {
        RCSend("Redis query failed: %s", args.empty() ? "" : args.front().c_str());
        return {};
    }
    std::vector<std::string> values;
    values.reserve(reply.size());
    for (size_t i = 0; i < reply.size(); ++i)
    {
        const auto item = reply.at(i);
        if (item.type() != HiRedisReplyView::String)
        {
            return {};
        }
        values.push_back(item.text());
    }
    return values;
}
