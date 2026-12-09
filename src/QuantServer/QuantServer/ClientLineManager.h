#pragma once
#include <cstdint>
#include <map>
#include <string>

// Accessed exclusively by the service poll executor, for one gateway generation.
class ClientLineManager
{
public:
    using Clients = std::map<std::string, uint64_t>;
    void registerClient(const std::string& name, uint64_t endpoint);
    Clients::const_iterator remove(Clients::const_iterator client);
    bool contains(uint64_t endpoint) const;
    const Clients& clients() const;
    void clear();

private:
    Clients m_clients;
};
