#pragma once

inline int32_t NetSession::beginForwardedRequest(uint32_t product, uint32_t type, uint64_t startedMs,
    uint32_t timeoutMs, uint64_t& requestId)
{
    return reserveRequest(0, product, type, startedMs, timeoutMs, requestId);
}