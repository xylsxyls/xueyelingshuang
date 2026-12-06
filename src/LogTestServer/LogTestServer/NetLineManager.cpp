#include "NetLineManager.h"
#include "CStringManager/CStringManagerAPI.h"

void NetLineManager::add(const std::string& name, uint64_t channel)
{
    remove(channel);
    m_names[channel] = name;
    m_latest[name] = channel;
}

void NetLineManager::remove(uint64_t channel)
{
    const auto entry = m_names.find(channel);
    if (entry != m_names.end())
    {
        const auto latest = m_latest.find(entry->second);
        if (latest != m_latest.end() && latest->second == channel)
        {
            m_latest.erase(latest);
        }
        m_names.erase(entry);
    }
}

bool NetLineManager::registered(uint64_t channel) const
{
    return m_names.count(channel) != 0;
}

std::vector<uint64_t> NetLineManager::collectors(const std::string& list) const
{
    std::vector<uint64_t> result;
    for (const auto& name : CStringManager::split(list, ","))
    {
        const auto it = m_latest.find(name);
        if (it != m_latest.end())
        {
            result.push_back(it->second);
        }
    }
    return result;
}