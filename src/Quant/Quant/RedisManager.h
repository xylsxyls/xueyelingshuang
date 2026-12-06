#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class HiRedis;

// A synchronous database operation owns its connection until its batch finishes.
class RedisManager
{
public:
    RedisManager();
    ~RedisManager();
    RedisManager(const RedisManager&) = delete;
    RedisManager& operator=(const RedisManager&) = delete;

    static bool startLocalServer();
    bool connected() const;
    bool execute(const std::vector<std::string>& args);
    std::vector<std::string> strings(const std::vector<std::string>& args);
    int64_t count(const std::vector<std::string>& args);

private:
    std::unique_ptr<HiRedis> m_connection;
};
