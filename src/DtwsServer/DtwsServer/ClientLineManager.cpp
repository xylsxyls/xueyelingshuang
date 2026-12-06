#include "ClientLineManager.h"

void ClientLineManager::registerClient(const std::string& name, uint64_t endpoint)
{
    // Publish the replacement before dropping any previous alias for this endpoint.
    m_clients[name] = endpoint;
    for (auto it = m_clients.begin(); it != m_clients.end();)
    {
        if (it->second == endpoint && it->first != name)
        {
            it = m_clients.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void ClientLineManager::remove(uint64_t endpoint)
{
    for (auto it = m_clients.begin(); it != m_clients.end(); ++it)
    {
        if (it->second == endpoint)
        {
            m_clients.erase(it);
            return;
        }
    }
}

bool ClientLineManager::contains(uint64_t endpoint) const
{
    for (const auto& client : m_clients)
    {
        if (client.second == endpoint)
        {
            return true;
        }
    }
    return false;
}

std::vector<uint64_t> ClientLineManager::others(uint64_t sender) const
{
    std::vector<uint64_t> targets;
    for (const auto& client : m_clients)
    {
        if (client.second != sender)
        {
            targets.push_back(client.second);
        }
    }
    return targets;
}

void ClientLineManager::clear()
{
    m_clients.clear();
}