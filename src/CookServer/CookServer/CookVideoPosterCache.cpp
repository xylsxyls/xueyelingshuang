#include "CookVideoPosterCache.h"

CookVideoPosterCache::CookVideoPosterCache() : m_bytes(0) {}

bool CookVideoPosterCache::get(const std::string& key, std::string& body, std::string& type) const
{
    const auto it = m_entries.find(key);
    if (it == m_entries.end()) return false;
    body = it->second.body;
    type = it->second.type;
    return true;
}

void CookVideoPosterCache::put(const std::string& key, const std::string& body, const std::string& type,
    size_t maxItems, size_t maxBytes)
{
    if (key.empty() || body.empty() || !maxItems || body.size() > maxBytes) return;
    Entry value = {body, type.empty() ? "image/jpeg" : type};
    const auto slot = m_entries.emplace(key, Entry());
    if (slot.second)
    {
        try { m_order.push_back(key); }
        catch (...) { m_entries.erase(slot.first); throw; }
    }
    m_bytes -= slot.first->second.body.size();
    slot.first->second.body.swap(value.body);
    slot.first->second.type.swap(value.type);
    m_bytes += body.size();
    while (m_order.size() > maxItems || m_bytes > maxBytes)
    {
        const auto oldest = m_entries.find(m_order.front());
        m_bytes -= oldest->second.body.size();
        m_entries.erase(oldest);
        m_order.pop_front();
    }
}
