#include "LibuvTcp/LibuvTcpAPI.h"
#include "NetClientResourceConfig.h"
#include "NetClientGateway.h"
#include "NetClientOpaqueGatewayPeer.h"
#include <algorithm>

// 同一进程的其他线程及嵌套拨号分别使用各自的配置。
#ifdef _MSC_VER
static __declspec(thread) NetClientDialOperation* g_clientDialOperation = nullptr;
#else
static thread_local NetClientDialOperation* g_clientDialOperation = nullptr;
#endif

NetClientDialOperation::NetClientDialOperation(const std::function<int32_t(void*)>& configure, const NetWorkHostPools* pools) :
m_previous(g_clientDialOperation), m_configure(configure ? &configure : nullptr),
m_configureStatus(NI_OK), m_hostStatus(0), m_hostAttempted(false), m_poolScope(pools)
{
    g_clientDialOperation = this;
}

NetClientDialOperation::~NetClientDialOperation()
{
    g_clientDialOperation = m_previous;
}

int32_t NetClientDialOperation::apply(void* host)
{
    NetClientDialOperation* operation = g_clientDialOperation;
    if (!operation)
    {
        return NI_OK;
    }
    g_clientDialOperation = nullptr;
    if (!operation->m_poolScope.applied())
    {
        return NI_INVALID_STATE;
    }
    const std::function<int32_t(void*)>* config = operation->m_configure;
    operation->m_configure = nullptr;
    if (config == nullptr)
    {
        return NI_OK;
    }
    const int32_t result = (*config)(host);
    return result > NI_OK ? NI_INVALID_STATE : result;
}

int32_t NetClientDialOperation::connectHost(int32_t (*connect)(void*, const char*, uint32_t, uint64_t*),
    void* host, const char* address, uint32_t port, uint64_t* peer)
{
    NetClientDialOperation* operation = g_clientDialOperation;
    if (peer != nullptr) { *peer = 0; }
    int32_t configured = NI_INVALID_ARGUMENT;
    try
    {
        if (connect != nullptr && peer != nullptr) { configured = apply(host); }
    }
    catch (...)
    {
        configured = NI_INVALID_STATE;
    }
    if (operation != nullptr) { operation->m_configureStatus = configured; }
    if (configured != NI_OK) { return configured; }
    int32_t status;
    if (operation != nullptr) { operation->m_hostAttempted = true; }
    try
    {
        status = connect(host, address, port, peer);
    }
    catch (...)
    {
        // 未知异常没有可证明的网络错误来源，不能作为自动重试依据。
        status = LibuvTcp::hostUnknownError();
    }
    if (operation != nullptr) { operation->m_hostStatus = status; }
    if (status != 0) { *peer = 0; }
    return status;
}

bool NetClientDialOperation::retryable() const
{
    return m_configureStatus == NI_OK && m_hostAttempted && LibuvTcp::hostIsRetryableConnectError(m_hostStatus);
}

int32_t NetClientDialOperation::result(int32_t status) const
{
    if (m_configureStatus != NI_OK) { return m_configureStatus; }
    return status == NI_OK && (m_configure || !m_poolScope.applied()) ? NI_INVALID_STATE : status;
}

bool NetClientLocalConfig::valid() const
{
    const auto& r = m_receiver;
    const int64_t total = static_cast<int64_t>(r.m_initial) + static_cast<int64_t>(r.m_increment) * r.m_rounds;
    return m_reserve > 0 && r.m_bytes >= 16452 && r.m_bytes < INT32_MAX && r.m_initial > 0 && r.m_initial <= 0xffffff &&
        r.m_threshold >= 0 && r.m_increment >= 0 && r.m_idleSeconds >= 0 && r.m_rounds >= -1 &&
        ((r.m_increment == 0) == (r.m_rounds == 0)) && (r.m_rounds == -1 || total <= 0xffffff);
}

bool NetClientLocalConfig::startReceiver() const
{
    const auto& r = m_receiver;
    return valid() && NetSenderDesktopBackend::processWork().initReceive(r.m_bytes, r.m_initial, r.m_threshold,
        r.m_increment, r.m_idleSeconds, r.m_rounds);
}

/** 验证通知池的显式参数，预检期间不建立系统通知
@param [in] config 文件或 IPC 的通知配置
@return 两种池均可用时返回 true
*/
static bool ClientNotificationValid(const SemaphoreConfig& config)
{
    return (!config.eventPool() || config.eventPool()->valid()) && (!config.countPool() || config.countPool()->valid());
}

bool NetClientResourceConfig::validFilePools(const NetWorkFilePools& file)
{
    LockFreeQueue<void*> queue(false);
    return (!file.m_thread || file.m_thread->acceptsStartupTask()) && file.m_idleWaitMs > 0 &&
        file.m_idleWaitMs <= INT32_MAX && file.m_maintenanceBudget > 0 && file.m_hashChunkBytes > 0 &&
        file.m_hashChunkBytes <= 65536 && file.m_bodies.validPools() && ClientNotificationValid(file.m_wake) &&
        NetObjectPool<uint8_t>::validConfig(file.m_entries) && NetObjectPool<uint8_t>::validConfig(file.m_files) &&
        file.m_queue.apply(queue) == LockFreeQueueSuccess;
}

/** 检查本机接收器是否能建立并接纳一个完整 IPC 包
@param [in] local,memory 本位置接收块和进程队列预算
@return 接收块形状、可用系统预算和队列接纳条件有效时返回 true
*/
static bool ClientReceiverValid(const NetClientLocalConfig& local, const ProcessWorkMemoryConfig& memory)
{
    const NetSenderReceiverConfig& r = local.m_receiver;
    return local.valid() && memory.receivePayloadLimit(r.m_bytes) >= 16440 &&
        ProcessWorkReceiveQueue::canDeliver(memory, ProcessWorkMemory::initialReceiveBytes(r.m_bytes, r.m_initial));
}

bool NetClientResourceConfig::validProcess(const ProcessWorkConfig& ipc)
{
    // 只预检实际 Post 队列，不建立系统通知或申请队列节点。
    LockFreeQueue<char*> post(false);
    LockFreeQueuePoolConfig pool;
    if (!ipc.m_postMemory.m_queueOptions.valid() || !ProcessWorkMemory::queueConfig(ipc.m_postMemory, false, pool) ||
        post.configurePool(pool) != LockFreeQueueSuccess)
    {
        return false;
    }
    return ipc.m_sendMappingReservePercent <= 90 && ProcessWorkMemory::valid(ipc.m_receiveMemory) &&
        ProcessWorkMemory::valid(ipc.m_postMemory) && ipc.m_readThread.acceptsStartupTask() &&
        ipc.m_receiveThread.acceptsStartupTask() && ipc.m_postThread.acceptsStartupTask() &&
        ClientNotificationValid(ipc.m_receiveMemory.m_notification) && ClientNotificationValid(ipc.m_postMemory.m_notification) &&
        ClientNotificationValid(ipc.m_receiveDataReady) && ClientNotificationValid(ipc.m_receiveSpaceReady) &&
        ClientNotificationValid(ipc.m_sendDataReady) && ClientNotificationValid(ipc.m_sendSpaceReady) &&
        LockFreeMap<int32_t, std::shared_ptr<ProcessWorkChannel>>::lockFreeMapValidConfig(ipc.m_sendChannels) &&
        LockFreeMap<std::string, std::shared_ptr<SharedMemory>>::lockFreeMapValidConfig(ipc.m_sendNames) &&
        LockFreeMap<std::pair<int64_t, uint64_t>, std::shared_ptr<ProcessWorkProducerState>>::lockFreeMapValidConfig(ipc.m_producers) &&
        (!ipc.m_configureManager || (ipc.m_manager.m_threadMap.operationRecordLimit >= 4 &&
            ipc.m_manager.m_defaultThread.validStartupResources() &&
            LockFreeMap<uint32_t, std::shared_ptr<CTaskThread>>::lockFreeMapValidConfig(ipc.m_manager.m_threadMap)));
}

bool NetClientResourceConfig::validSessionPools(const NetClientSessionConfig& session)
{
    return session.m_bodies.validPools() && NetObjectPool<NetClientGatewayPeer>::validConfig(session.m_peers) &&
        NetObjectPool<NetClientGatewayRequest>::validConfig(session.m_requests) &&
        NetObjectPool<NetClientGatewayFile>::validConfig(session.m_files) &&
        NetObjectPool<std::pair<uint32_t, uint32_t>>::validConfig(session.m_cancels) &&
        NetObjectPool<uint32_t>::validConfig(session.m_products) &&
        NetObjectPool<std::pair<uint32_t, uint64_t>>::validConfig(session.m_fileCancels);
}

bool NetClientResourceConfig::valid() const
{
    NetPeerConfig transports;
    transports.m_discovery = m_relay.m_discovery;
    transports.m_direct = m_session.m_transport;
    // 透明中继使用与链路运输相同的宿主和中继物理池，由依赖按实际槽大小核对。
    transports.m_service.m_host = m_relay.m_host;
    transports.m_service.m_relay = m_relay.m_transport;
    NetInterfaceTlsOptions tls = {};
    return m_leaseWaitMs <= 30000 && m_pollMs > 0 && m_waitMs > 0 && m_idleMs > 0 && m_shutdownMs > 0 &&
        (!m_executor || m_executor->acceptsStartupTask()) &&
        validFilePools(m_filePools) && validProcess(m_process) &&
        ClientReceiverValid(m_relay.m_local, m_process.m_receiveMemory) && ClientReceiverValid(m_session.m_local, m_process.m_receiveMemory) &&
        transports.m_service.validPools() && transports.m_direct.validPools() && transports.m_discovery.m_transport.validPools() &&
        NetObjectPool<NetClientOpaqueGatewayPeer>::validConfig(m_relay.m_peers) && validSessionPools(m_session) &&
        m_relay.m_drainMs > 0 && m_session.m_drainMs > 0 && m_session.m_reconnectMs > 0 &&
        m_session.m_cancelBudget > 0 && m_session.m_requestBudget > 0 &&
        transports.valid() && tls.setHandshakeTimeout(m_relay.m_discoveryTlsMs) && tls.setHandshakeTimeout(m_session.m_localTlsMs) &&
        tls.setHandshakeTimeout(m_session.m_remoteTlsMs) && (m_session.m_localCapabilities & ~7U) == 0 &&
        NetInterfaceHandshake::validLimits(m_session.m_localCapabilities ? m_session.m_localCapabilities : (m_session.m_capabilities & 7U),
            m_session.m_localRequestsPerPeer ? m_session.m_localRequestsPerPeer : m_session.m_requestsPerPeer,
            m_session.m_localChunkBytes ? m_session.m_localChunkBytes : m_session.m_chunkBytes, m_session.m_localHandshakeMs) &&
        NetInterfaceHandshake::validLimits(m_session.m_capabilities, m_session.m_requestsPerPeer, m_session.m_chunkBytes,
            m_session.m_remoteHandshakeMs);
}

NetInterfaceHandshakeOptions NetClientSessionConfig::localHandshake(uint32_t capabilities, uint32_t requests, uint32_t chunk) const
{
    NetInterfaceHandshakeOptions options = {};
    options.m_server = 1;
    options.m_capabilities = capabilities & (m_localCapabilities ? m_localCapabilities : 7U);
    options.m_maxRequests = m_localRequestsPerPeer ? (std::min)(m_localRequestsPerPeer, requests) : requests;
    options.m_maxChunk = m_localChunkBytes ? (std::min)(m_localChunkBytes, chunk) : chunk;
    options.m_timeoutMs = m_localHandshakeMs;
    return options;
}

NetClientRelayConfig::NetClientRelayConfig() :
m_discoveryTlsMs(0),
m_drainMs(5000)
{
    // 每条业务中继独立拨号，宿主连接槽及待写记录按需增长。
    m_host.m_peers.initialCapacity = 2;
    m_transport.m_controlRecords.initialCapacity = 16;
    m_transport.m_dataRecords.initialCapacity = 16;
    m_peers.initialCapacity = 2;
    m_peers.maximumCapacity = 8388608 / sizeof(LockFreeHashMapPoolSlot<NetObjectPoolItem<NetClientOpaqueGatewayPeer>>);
}

NetClientLocalConfig::NetClientLocalConfig() :
m_reserve(32)
{
    m_receiver.m_initial = 16;
    m_receiver.m_increment = 16;
    m_receiver.m_idleSeconds = 60;
    m_receiver.m_rounds = 31;
}

NetClientHostPoolOverride::NetClientHostPoolOverride() :
m_enabled(false)
{

}

NetClientSessionConfig::NetClientSessionConfig() :
m_localTlsMs(10000),
m_remoteTlsMs(10000),
m_localHandshakeMs(5000),
m_remoteHandshakeMs(5000),
m_capabilities(7),
m_localCapabilities(0),
m_requestsPerPeer(32),
m_chunkBytes(65536),
m_localRequestsPerPeer(0),
m_localChunkBytes(0),
m_reconnectMs(1000),
m_drainMs(5000),
m_cancelBudget(16),
m_requestBudget(64)
{

}

NetClientResourceConfig::NetClientResourceConfig() :
m_leaseWaitMs(10000),
m_pollMs(10),
m_waitMs(100),
m_idleMs(2),
m_shutdownMs(1)
{

}