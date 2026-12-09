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

ClientLineManager::Clients::const_iterator ClientLineManager::remove(Clients::const_iterator client)
{
    return m_clients.erase(client);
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

const ClientLineManager::Clients& ClientLineManager::clients() const
{
    return m_clients;
}

void ClientLineManager::clear()
{
    m_clients.clear();
}
