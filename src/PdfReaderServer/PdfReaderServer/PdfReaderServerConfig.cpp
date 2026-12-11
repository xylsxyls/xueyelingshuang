#include "PdfReaderServerConfig.h"
#include "NetSender/NetSenderAPI.h"
#include "ProcessWork/ProcessWorkAPI.h"
#include <algorithm>

PdfReaderServerConfig::PdfReaderServerConfig() :
m_ipcBlocks(16), m_lowMemory(ProcessWorkMemory::needsLowMemory(ProcessWorkMemory::Role::Server)), m_ipcGrowthRounds(7), m_ipcIdleSeconds(60), m_ipcQueueMiB(4), m_systemReserveMiB(128),
m_warmClients(4), m_workerCount(2), m_maxPending(64), m_maxPendingBytes(512 * 1024), m_maxFrameBytes(8192 + 16), m_pollMs(2),
m_gatewayRetryMs(1000), m_requestLimit(32), m_channels(128), m_maxCancelled(m_maxPending), m_cancelRetentionMs(60000),
m_gatewayPid(0), m_runForMs(0)
{
    if (m_lowMemory)
    {
        m_ipcBlocks = ProcessWorkMemory::LowMemoryBlocks;
        m_warmClients = 1;
        m_maxPending = 16;
        m_maxCancelled = m_maxPending;
        m_maxPendingBytes = 128 * 1024;
        m_requestLimit = 8;
    }
}

bool PdfReaderServerConfig::configureIpc(ProcessWorkConfig& ipc) const
{
    if (m_lowMemory)
    {
        ipc.useLowMemory();
        return true;
    }
    const uint64_t bytesPerMiB = 1024ULL * 1024;
    ipc.m_receiveMemory.m_reserveBytes = m_systemReserveMiB * bytesPerMiB;
    ipc.m_postMemory.m_reserveBytes = ipc.m_receiveMemory.m_reserveBytes;
    return ipc.m_receiveMemory.setLocalQueueLimitMB(m_ipcQueueMiB) &&
        ipc.m_postMemory.setLocalQueueLimitMB(m_ipcQueueMiB) &&
        ipc.m_receiveMemory.setReceiveBatchPool(ipc.m_receiveMemory.m_receiveBatchBytes,
            m_ipcQueueMiB * bytesPerMiB, 2) &&
        ipc.setSendMappingReserve(ipc.m_receiveMemory.m_reserveBytes, ipc.m_receiveMemory.m_reservePercent);
}

int32_t PdfReaderServerConfig::configureGateway(void* context, NetEndpointRouter&, NetSenderServiceGateway& gateway)
{
    const PdfReaderServerConfig& config = *static_cast<const PdfReaderServerConfig*>(context);
    LockFreeHashMapPoolConfig clients;
    clients.initialCapacity = (std::min)(config.m_warmClients, config.m_channels);
    clients.maximumCapacity = config.m_channels;
    clients.lookupCacheCapacity = 0;
    const int32_t result = gateway.configureClientPool(clients);
    if (result != NI_OK) { return result; }

    // 每条已连接的客户端分别持有这些池，降低预热而保留 SDK 的增长和协议上限。
    NetConnectionPoolConfig pools;
    pools.m_dataRecords.initialCapacity = config.m_requestLimit;
    pools.m_controlRecords.initialCapacity = config.m_requestLimit;
    pools.m_dataBytes.m_classes[0].initialCapacity = config.m_requestLimit;
    pools.m_controlBytes.m_classes[0].initialCapacity = config.m_requestLimit;
    return gateway.configureConnectionPools(pools);
}