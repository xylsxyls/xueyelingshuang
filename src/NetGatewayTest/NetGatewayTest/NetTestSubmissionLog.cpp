#include "NetTestSubmissionLog.h"
#include <algorithm>

NetTestSubmissionLog::NetTestSubmissionLog()
{
    for (unsigned round = 0; round < Rounds; ++round)
    {
        for (auto& id : m_ids[round])
        {
            id.store(0, std::memory_order_relaxed);
        }
        std::fill(m_micros[round], m_micros[round] + Sent, UINT32_MAX);
    }
}

bool NetTestSubmissionLog::matches(uint64_t generation, uint64_t id, uint32_t status, const uint8_t* bytes, uint32_t size) const
{
    if (generation == 0 || generation > Rounds || id == 0)
    {
        return false;
    }
    const auto& ids = m_ids[generation - 1];
    if (status == NI_RPC_SUCCESS)
    {
        return size == 3 && bytes != nullptr && bytes[0] == 7 && bytes[1] < Producers && bytes[2] < PerProducer &&
            ids[bytes[1] * PerProducer + bytes[2]].load(std::memory_order_acquire) == id;
    }
    if (status != NI_RPC_CANCELLED || size != 0)
    {
        return false;
    }
    for (unsigned slot = Sent; slot < PerRound; ++slot)
    {
        if (ids[slot].load(std::memory_order_acquire) == id)
        {
            return true;
        }
    }
    return false;
}

std::vector<uint32_t> NetTestSubmissionLog::sortedMicros() const
{
    std::vector<uint32_t> values;
    for (const auto& round : m_micros)
    {
        for (uint32_t value : round)
        {
            if (value != UINT32_MAX)
            {
                values.push_back(value);
            }
        }
    }
    std::sort(values.begin(), values.end());
    return values;
}