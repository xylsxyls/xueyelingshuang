#pragma once
#include <map>
#include <string>
#include <vector>
#include <stdint.h>

// Owned exclusively by the service poll executor for one gateway generation.
class NetLineManager
{
public:
    void add(const std::string& name, uint64_t channel);
    void remove(uint64_t channel);
    bool registered(uint64_t channel) const;
    std::vector<uint64_t> collectors(const std::string& list) const;

private:
    std::map<uint64_t, std::string> m_names;
    std::map<std::string, uint64_t> m_latest;
};