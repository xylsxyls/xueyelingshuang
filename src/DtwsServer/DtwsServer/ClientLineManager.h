#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

// Accessed exclusively by the service poll executor, for one gateway generation.
class ClientLineManager
{
public:
    void registerClient(const std::string& name, uint64_t endpoint);
    void remove(uint64_t endpoint);
    bool contains(uint64_t endpoint) const;
    std::vector<uint64_t> others(uint64_t sender) const;
    void clear();

private:
    std::map<std::string, uint64_t> m_clients;
};