#include "RedisManager.h"
#include <QProcess>
#include <cstdlib>
#include <memory>
#include <chrono>
#include <thread>
#ifdef _WIN32
#include <winsock2.h> // timeval used by hiredis
#else
#include <sys/time.h>
#endif
#include <hiredis.h>

namespace
{
    typedef std::unique_ptr<redisReply, decltype(&freeReplyObject)> Reply;

    Reply command(redisContext* context, const std::vector<std::string>& args)
    {
        if (context == nullptr || context->err || args.empty())
        {
            return Reply(nullptr, freeReplyObject);
        }
        std::vector<const char*> values;
        std::vector<size_t> lengths;
        for (const std::string& arg : args)
        {
            values.push_back(arg.data());
            lengths.push_back(arg.size());
        }
        auto raw = redisCommandArgv(context, static_cast<int>(args.size()), values.data(), lengths.data());
        return Reply(static_cast<redisReply*>(raw), freeReplyObject);
    }
}

RedisManager::RedisManager() : m_connection(nullptr)
{
    struct timeval timeout = {3, 0};
    m_connection = redisConnectWithTimeout("127.0.0.1", 6379, timeout);
    if (connected() && redisSetTimeout(m_connection, timeout) != REDIS_OK)
    {
        redisFree(m_connection);
        m_connection = nullptr;
    }
}

RedisManager::~RedisManager()
{
    if (m_connection)
    {
        redisFree(m_connection);
    }
}

bool RedisManager::connected() const
{
    return m_connection && !m_connection->err;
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
    Reply reply = command(m_connection, args);
    return reply && (reply->type == REDIS_REPLY_INTEGER || reply->type == REDIS_REPLY_STATUS);
}

int64_t RedisManager::count(const std::vector<std::string>& args)
{
    Reply reply = command(m_connection, args);
    return reply && reply->type == REDIS_REPLY_INTEGER ? reply->integer : -1;
}

std::vector<std::string> RedisManager::strings(const std::vector<std::string>& args)
{
    std::vector<std::string> result;
    Reply reply = command(m_connection, args);
    if (!reply || reply->type != REDIS_REPLY_ARRAY)
    {
        RCSend("Redis query failed: %s", args.empty() ? "" : args.front().c_str());
        return result;
    }
    for (size_t i = 0; i < reply->elements; ++i)
    {
        const redisReply* item = reply->element[i];
        if (item->type != REDIS_REPLY_STRING)
        {
            return {};
        }
        result.emplace_back(item->str, item->len);
    }
    return result;
}
