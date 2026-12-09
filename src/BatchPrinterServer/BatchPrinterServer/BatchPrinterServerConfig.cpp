#include "BatchPrinterServerConfig.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <algorithm>

BatchPrinterServerConfig::BatchPrinterServerConfig() :
m_workerCount(2), m_maxPending(32), m_maxPendingBytes(256 * 1024), m_maxFrameBytes(8192 + 16), m_pollMs(2),
m_gatewayRetryMs(1000), m_requestLimit(8), m_channels(128), m_maxCancelled(32), m_cancelRetentionMs(60000),
m_gatewayPid(0), m_runForMs(0)
{

}

void BatchPrinterServerConfig::limitBodyPools(NetBufferPoolConfig& pools, uint32_t slots)
{
    // 对应 SDK 的 64 B、1 KiB、16448 B、128 KiB 及约 1 MiB 五档。
    const int64_t limits[] = { slots, slots, slots, 2, 1 };
    for (size_t i = 0; i < sizeof(limits) / sizeof(limits[0]); ++i)
    {
        auto& pool = pools.m_classes[i];
        pool.maximumCapacity = (std::min)(pool.maximumCapacity, limits[i]);
        pool.initialCapacity = (std::min)(pool.initialCapacity,
            static_cast<size_t>((std::min)(pool.maximumCapacity, int64_t(8))));
    }
}
