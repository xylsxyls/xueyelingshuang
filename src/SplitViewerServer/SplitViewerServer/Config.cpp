#include "Config.h"
#include "CStringManager/CStringManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include "NetSender/NetSenderLocal.h"
#include <algorithm>

Config::Config() :
m_lowMemory(false),
m_initialBlocks(64),
m_growthBlocks(64),
m_idleSeconds(600),
m_maxGrowthBatches(-1),
m_gatewayPid(0),
m_runForMs(0),
m_workerCount(2),
m_maxPending(64),
m_maxPayload(8208),
m_maxPendingBytes(static_cast<size_t>(m_maxPending) * m_maxPayload),
m_controlReserve(16),
m_pollMs(5),
m_stopPollMs(100),
m_retireRetryMs(20),
m_retryMs(1000),
m_channels(128),
m_help(false)
{
}

Config& Config::instance()
{
    static Config s_config;
    return s_config;
}

bool Config::load(const std::vector<std::string>& arguments)
{
    bool forceLowMemory = false;
    for (const std::string& argument : arguments)
    {
        if (argument == "--low-memory")
        {
            forceLowMemory = true;
            continue;
        }
        if (argument == "--help")
        {
            m_help = true;
            continue;
        }
        const size_t separator = argument.find('=');
        if (separator == std::string::npos)
        {
            return false;
        }
        const std::string name = argument.substr(0, separator);
        const std::string value = argument.substr(separator + 1);
        if (name == "--stop-file")
        {
            if (value.empty() || value.size() > 4096)
            {
                return false;
            }
            m_stopFile = value;
            continue;
        }
        if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos)
        {
            return false;
        }
        const int32_t number = CStringManager::parseInt32(CStringManager::Utf8ToUnicode(value), -1);
        if (number < 0)
        {
            return false;
        }
        if (name == "--gateway-pid")
        {
            m_gatewayPid = number;
        }
        else if (name == "--protocol" && number == 3)
        {
            // 当前只接安全网关3，不保留旧明文/authority/secret参数
        }
        else if (name == "--run-for-ms" && number <= 86400000)
        {
            m_runForMs = static_cast<uint32_t>(number);
        }
        else if (name == "--workers" && number >= 2 && number <= 8)
        {
            m_workerCount = static_cast<uint32_t>(number);
        }
        else
        {
            return false;
        }
    }
    uint64_t physical = 0, available = 0, addressSpace = 0;
    const bool measured = CSystem::queryMemoryAvailability(physical, available, addressSpace);
    selectMemoryProfile(measured ? physical : 0, forceLowMemory);
    return true;
}

void Config::selectMemoryProfile(uint64_t physicalBytes, bool forceLowMemory)
{
    m_lowMemory = forceLowMemory || (physicalBytes > 0 && physicalBytes <= 2ULL * 1024 * 1024 * 1024);
    m_initialBlocks = m_lowMemory ? 16 : 64;
    m_growthBlocks = m_initialBlocks;
    m_idleSeconds = m_lowMemory ? 60 : 600;
    m_maxGrowthBatches = m_lowMemory ? 7 : -1;
    m_maxPending = m_lowMemory ? 32 : 64;
    m_controlReserve = m_lowMemory ? 8 : 16;
    m_channels = m_lowMemory ? 32 : 128;
    m_maxPendingBytes = static_cast<size_t>(m_maxPending) * m_maxPayload;
}

bool Config::setIpcBudgets(ProcessWorkConfig& ipc) const
{
    if (!m_lowMemory) { return true; }
    const int64_t queueMiB = 4;
    const uint64_t floorBytes = 128ULL * 1024 * 1024;
    ipc.m_receiveMemory.m_reserveBytes = floorBytes;
    ipc.m_postMemory.m_reserveBytes = floorBytes;
    ipc.m_receiveMemory.m_localQueueInitialCapacity = m_initialBlocks;
    ipc.m_postMemory.m_localQueueInitialCapacity = m_initialBlocks;
    ipc.m_postMemory.m_postBufferMaximum = m_initialBlocks + m_growthBlocks * m_maxGrowthBatches;
    return ipc.m_receiveMemory.setLocalQueueLimitMB(queueMiB) &&
        ipc.m_postMemory.setLocalQueueLimitMB(queueMiB) &&
        ipc.m_receiveMemory.setReceiveBatchPool(ipc.m_receiveMemory.m_receiveBatchBytes, queueMiB * 1024 * 1024, 2) &&
        ipc.setSendMappingReserve(floorBytes, ipc.m_receiveMemory.m_reservePercent);
}

void Config::setGatewayBudgets(NetBufferPoolConfig& bodies, LockFreeHashMapPoolConfig& records) const
{
    if (!m_lowMemory) { return; }
    // 包括在途 RPC、终态控制和退役槽；大于业务帧的两级留给协议封装。
    const int64_t slots = 4 * m_maxPending;
    const int64_t limits[] = {slots, slots, slots, 8, 2};
    for (size_t i = 0; i < sizeof(limits) / sizeof(limits[0]); ++i)
    {
        auto& pool = bodies.m_classes[i];
        pool.maximumCapacity = (std::min)(pool.maximumCapacity, limits[i]);
        pool.initialCapacity = (std::min)(pool.initialCapacity,
            static_cast<size_t>((std::min)(int64_t(m_initialBlocks), pool.maximumCapacity)));
    }
    records.initialCapacity = m_initialBlocks;
    records.maximumCapacity = slots;
    records.lookupCacheCapacity = 0;
}

void Config::setInboxBudgets(NetSenderLocalInboxPools& inbox) const
{
    if (!m_lowMemory) { return; }
    setGatewayBudgets(inbox.m_data, inbox.m_routes);
    inbox.m_control = inbox.m_data;
    inbox.m_open = inbox.m_data;
    inbox.m_routeBuckets = m_channels;
    inbox.m_queue.initialCapacity = m_maxPending;
    // 入口同时承载数据和 ACK；节点总量高于单类正文池，独立的控制正文仍可入队。
    inbox.m_queue.maximumCapacity = 2 * inbox.m_routes.maximumCapacity;
}
