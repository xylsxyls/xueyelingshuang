#include "BatchPrinterServerNetworkTask.h"
#include "NetServerEnrollment.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CSystem/CSystemAPI.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>
#include <utility>

BatchPrinterServerNetworkTask::BatchPrinterServerNetworkTask(const BatchPrinterServerConfig& config,
                                                       BatchPrinterServerDispatcher& dispatcher) :
m_config(config), m_dispatcher(dispatcher), m_state(dispatcher.state()), m_exit(false), m_done(false), m_error(NI_OK),
m_readyEndpoint(0), m_closedReason(NI_OK), m_closedPending(false)
{
    if (!m_state->m_failed.load())
    {
        m_pending.reserve(static_cast<size_t>(config.m_maxPending) + 2);
    }
}

void BatchPrinterServerNetworkTask::stopTask()
{
    m_exit.store(true);
}

bool BatchPrinterServerNetworkTask::done() const
{
    return m_done.load();
}

int32_t BatchPrinterServerNetworkTask::error() const
{
    return m_error.load();
}

void BatchPrinterServerNetworkTask::onServiceReady(uint64_t endpoint)
{
    NetInterfaceFrame frame = {};
    frame.m_requestId = endpoint;
    NetInterfaceOrigin origin = {};
    if (!m_dispatcher.post(frame, origin, BatchPrinterServerReady))
    {
        m_readyEndpoint = endpoint;
    }
}

bool BatchPrinterServerNetworkTask::onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    return m_dispatcher.post(frame, origin);
}

void BatchPrinterServerNetworkTask::onServiceClosed(int32_t reason)
{
    NetInterfaceFrame frame = {};
    frame.m_messageType = static_cast<uint32_t>(reason);
    NetInterfaceOrigin origin = {};
    if (!m_dispatcher.post(frame, origin, BatchPrinterServerClosed))
    {
        m_closedReason = reason;
        m_closedPending = true;
    }
}

void BatchPrinterServerNetworkTask::postNotifications()
{
    NetInterfaceFrame frame = {};
    NetInterfaceOrigin origin = {};
    if (m_readyEndpoint != 0)
    {
        frame.m_requestId = m_readyEndpoint;
        if (m_dispatcher.post(frame, origin, BatchPrinterServerReady))
        {
            m_readyEndpoint = 0;
        }
    }
    if (m_closedPending)
    {
        frame.m_requestId = 0;
        frame.m_messageType = static_cast<uint32_t>(m_closedReason);
        if (m_dispatcher.post(frame, origin, BatchPrinterServerClosed))
        {
            m_closedPending = false;
        }
    }
}

bool BatchPrinterServerNetworkTask::deliver(BatchPrinterServerPacket& packet)
{
    if (packet.m_epoch != m_state->m_epoch.load()) { return true; }
    if (packet.m_disposition == BatchPrinterServerDrop)
    {
        if (packet.m_frame.m_kind == NI_REQUEST) { m_cancelled.erase(packet.m_frame.m_requestId); }
        return true;
    }
    if (packet.m_disposition == BatchPrinterServerReady)
    {
        std::printf("BATCHPRINTER_SERVICE_READY endpoint=%llu product=106 pid=%u\n",
                    static_cast<unsigned long long>(packet.m_frame.m_requestId), CSystem::currentProcessPid());
        std::fflush(stdout);
        return true;
    }
    if (packet.m_disposition == BatchPrinterServerClosed)
    {
        return true;
    }
    NetInterfaceFrame frame = packet.view();
    if (packet.m_deadline != 0 && BatchPrinterServerState::now() >= packet.m_deadline)
    {
        if (frame.m_kind == NI_REQUEST) { m_cancelled.erase(frame.m_requestId); }
        return true;
    }
    if (frame.m_kind == NI_CANCEL)
    {
        // 只为仍在产品队列中的根请求保存墓碑；已转发请求的取消由Proxy负责。
        // 墓碑随根结果释放，不能把一分钟内所有已结束取消积累成整进程退出。
        if (m_state->hasPendingRoot(frame.m_requestId))
        {
            m_cancelled[frame.m_requestId] = BatchPrinterServerState::now() + m_config.m_cancelRetentionMs;
        }
        return m_proxy->accept(frame, packet.m_origin);
    }
    if (frame.m_kind == NI_REQUEST && m_cancelled.count(frame.m_requestId))
    {
        m_cancelled.erase(frame.m_requestId);
        return true;
    }
    if (packet.m_disposition == BatchPrinterServerReject)
    {
        if (frame.m_kind != NI_REQUEST)
        {
            m_state->m_failed.store(true);
            return true;
        }
        uint8_t bytes[16];
        uint32_t required = 0;
        if (NetInterfaceRpc::encode(NI_RESPONSE, packet.m_status, 0, nullptr, 0, bytes, sizeof(bytes), required) !=
            NI_OK)
        {
            m_state->m_failed.store(true);
            return true;
        }
        frame.m_kind = NI_RESPONSE;
        frame.m_payload = bytes;
        frame.m_payloadSize = required;
        const int32_t sent = m_service->send(frame);
        if (sent != NI_OK && sent != NI_LIMIT_EXCEEDED && sent != NI_NOT_FOUND)
        {
            m_state->m_failed.store(true);
        }
        return sent != NI_LIMIT_EXCEEDED;
    }
    if (frame.m_kind == NI_REQUEST)
    {
        const uint64_t now = BatchPrinterServerState::now();
        if (now >= packet.m_deadline)
        {
            return true;
        }
        NetInterfaceRpcView rpc = {};
        if (NetInterfaceRpc::parse(frame, rpc) != NI_OK)
        {
            m_state->m_failed.store(true);
            return true;
        }
        uint8_t header[16];
        uint32_t required = 0;
        const int32_t encoded =
            NetInterfaceRpc::encode(NI_REQUEST, static_cast<uint32_t>(packet.m_deadline - now), 0, nullptr,
                                    0, header, sizeof(header), required);
        if (encoded != NI_OK)
        {
            m_state->m_failed.store(true);
            return true;
        }
        std::memcpy(packet.m_bytes.data(), header, sizeof(header));
        frame = packet.view();
        const bool accepted = m_proxy->accept(frame, packet.m_origin);
        if (accepted)
        {
            return true;
        }
        // Proxy已满时明确返回忙，不占住宿主预算等待同一IPC后面的内部响应来释放容量。
        packet.m_disposition = BatchPrinterServerReject;
        packet.m_status = NI_RPC_BUSY;
        return deliver(packet);
    }
    return m_proxy->accept(frame, packet.m_origin);
}

void BatchPrinterServerNetworkTask::flush()
{
    while (std::shared_ptr<BatchPrinterServerPacket> packet = m_state->take())
    {
        try
        {
            m_pending.push_back(packet);
        }
        catch (...)
        {
            m_state->release(*packet);
            throw;
        }
    }
    // 仅网络执行者归还预算，故本轮完成量有硬上限；不在每次背压重试中分配deque节点。
    std::set<uint64_t> blocked;
    for (auto& packet : m_pending)
    {
        const bool request = packet->m_frame.m_kind == NI_REQUEST;
        if ((!request || blocked.count(packet->m_origin.m_endpoint) == 0) && deliver(*packet))
        {
            m_state->release(*packet);
            packet.reset();
        }
        else if (request)
        {
            blocked.insert(packet->m_origin.m_endpoint);
        }
    }
    // shared_ptr移动不分配；只保留未完成项，保持原有发送次序。
    size_t remaining = 0;
    for (size_t index = 0; index < m_pending.size(); ++index)
    {
        if (m_pending[index])
        {
            if (index != remaining)
            {
                m_pending[remaining] = std::move(m_pending[index]);
            }
            ++remaining;
        }
    }
    m_pending.resize(remaining);
    const uint64_t now = BatchPrinterServerState::now();
    for (auto item = m_cancelled.begin(); item != m_cancelled.end();)
    {
        if (item->second <= now)
        {
            item = m_cancelled.erase(item);
        }
        else
        {
            ++item;
        }
    }
}

void BatchPrinterServerNetworkTask::reset()
{
    ++m_state->m_epoch;
    if (m_service)
    {
        m_service->shutdown();
    }
    m_proxy.reset();
    m_service.reset();
    m_readyEndpoint = 0;
    m_closedPending = false;
    for (const auto& packet : m_pending)
    {
        // flush异常前已完成的槽为空，不重复归还预算。
        if (packet)
        {
            m_state->release(*packet);
        }
    }
    m_pending.clear();
    m_cancelled.clear();
}

void BatchPrinterServerNetworkTask::doTask()
{
    NetExecution execution;
    NetExecutionScope scope(execution);
    NetSenderExecutionScope senderScope(execution);
    bool registered = false;
    try
    {
        ProcessWork& work = ProcessWork::instance();
        NetSenderLocalInboxPools inbox;
        m_config.limitBodyPools(inbox.m_data, 128);
        m_config.limitBodyPools(inbox.m_control, 64);
        m_config.limitBodyPools(inbox.m_open, 16);
        inbox.m_queue.initialCapacity = 32;
        inbox.m_queue.maximumCapacity = 512;
        inbox.m_routes.initialCapacity = 8;
        inbox.m_routes.maximumCapacity = 512;
        ProcessWorkConfig ipc;
        ipc.m_readThread.m_taskBuckets = ipc.m_receiveThread.m_taskBuckets = BatchPrinterServerConfig::taskBuckets;
        ipc.m_receiveMemory.m_reserveBytes = ipc.m_postMemory.m_reserveBytes = 128ULL * 1024 * 1024;
        const bool configured = work.canStartExclusiveReceive() && m_inbox.configurePools(inbox) == NI_OK &&
            ipc.m_receiveMemory.setLocalQueueLimitMB(2) && ipc.m_postMemory.setLocalQueueLimitMB(2) &&
            ipc.m_receiveMemory.setReceiveBatchPool(ipc.m_receiveMemory.m_receiveBatchBytes, 2 * 1024 * 1024, 2) &&
            ipc.setSendMappingReserve(ipc.m_receiveMemory.m_reserveBytes, ipc.m_receiveMemory.m_reservePercent) &&
            work.configure(ipc);
        registered = configured && work.addProcessReceiveCallback(&m_inbox);
        const bool receiving = registered && work.initReceive(kNetSenderLocalReceiveBytes, m_config.initialIpcBlocks,
            0, m_config.growIpcBlocks, 60, m_config.maxIpcGrowths);
        if (!receiving)
        {
            uint64_t physical = 0, available = 0, addressSpace = 0;
            const bool measured = CSystem::queryMemoryAvailability(physical, available, addressSpace);
            std::fprintf(stderr, "BATCHPRINTER_IPC_FAILED phase=%s memory_known=%u physical_bytes=%llu available_bytes=%llu\n",
                !configured ? "configure" : !registered ? "register" : "receive", measured ? 1u : 0u,
                static_cast<unsigned long long>(physical), static_cast<unsigned long long>(available));
            m_error.store(NI_INVALID_STATE);
        }
        else
        {
            std::printf("BATCHPRINTER_IPC_READY blocks=%d payload_limit=%d\n", work.receiveBufferCount(), work.receivePayloadLimit());
            std::fflush(stdout);
        }
        uint64_t retryAt = 0;
        while (receiving && !m_exit.load())
        {
            execution.beginLocal();
            if (!m_service)
            {
                // 断代后即使网关仍离线，也归还已完成旧任务的预算，不等新ready才清理。
                while (std::shared_ptr<BatchPrinterServerPacket> packet = m_state->take())
                {
                    m_state->release(*packet);
                }
            }
            if (!m_service && BatchPrinterServerState::now() >= retryAt)
            {
                int32_t pid = 0;
                const int32_t found = NetSenderService::findGateway(m_config.m_gatewayPid, pid);
                if (found != NI_OK && found != NI_NOT_FOUND)
                {
                    m_error.store(found);
                    break;
                }
                if (found == NI_OK)
                {
                    m_service.reset(new NetSenderService(m_inbox));
                    m_proxy.reset(new NetSenderServiceProxy(*m_service));
                    // 代理拥有根请求直至子请求终态；记录和每个正文级别使用真实池限额。
                    LockFreeHashMapPoolConfig records;
                    records.initialCapacity = (std::min)(m_config.m_requestLimit, m_config.m_maxPending);
                    records.maximumCapacity = m_config.m_maxPending;
                    records.lookupCacheCapacity = 0;
                    NetBufferPoolConfig bodies;
                    m_config.limitBodyPools(bodies, m_config.m_maxPending);
                    // 发送队列独立于代理，给响应和控制消息另留空间。
                    LockFreeHashMapPoolConfig queueRecords = records;
                    queueRecords.maximumCapacity = 2 * m_config.m_maxPending + 8;
                    if (m_proxy->configurePools(bodies, records) != NI_OK ||
                        m_service->configureQueuePools(bodies, queueRecords) != NI_OK ||
                        m_service->connectManaged(pid, PROJECT_BATCH_PRINTER, NetServerEnrollment::proof, nullptr, this,
                                                  m_config.m_requestLimit, 1, m_config.m_channels) != NI_OK)
                    {
                        reset();
                    }
                }
                retryAt = BatchPrinterServerState::now() + m_config.m_gatewayRetryMs;
            }
            if (m_service)
            {
                const bool running = m_service->poll();
                if (running)
                {
                    postNotifications();
                    flush();
                    m_proxy->poll();
                }
                if (!running || !m_proxy->valid() || m_state->m_failed.load())
                {
                    reset();
                    retryAt = BatchPrinterServerState::now() + m_config.m_gatewayRetryMs;
                }
            }
            if (m_state->m_failed.load())
            {
                m_error.store(NI_INVALID_STATE);
                break;
            }
            const uint32_t delay = execution.remainingWaitMs(m_config.m_pollMs);
            if (delay != 0)
            {
                CSystem::sleepPrecise(delay);
            }
        }
    }
    catch (...)
    {
        m_error.store(NI_NO_MEMORY);
    }
    reset();
    // 本独立服务是进程接收器唯一owner；初始化失败也清理预登记的inbox回调。
    while (registered && !ProcessWork::instance().uninitReceiveCallback(&m_inbox))
    {
        m_error.store(NI_INVALID_STATE);
        CSystem::sleepPrecise(m_config.m_pollMs);
    }
    m_done.store(true);
}
