#include "PdfReaderServerNetworkTask.h"
#include "NetServerEnrollment.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CSystem/CSystemAPI.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>
#include <utility>

PdfReaderServerNetworkTask::PdfReaderServerNetworkTask(const PdfReaderServerConfig& config,
                                                       PdfReaderServerDispatcher& dispatcher) :
m_config(config), m_dispatcher(dispatcher), m_state(dispatcher.state()), m_exit(false), m_done(false), m_error(NI_OK),
m_readyEndpoint(0), m_closedReason(NI_OK), m_closedPending(false)
{
    if (!m_state->m_failed.load())
    {
        m_pending.reserve(static_cast<size_t>(config.m_maxPending) + 2);
    }
}

void PdfReaderServerNetworkTask::stopTask()
{
    m_exit.store(true);
}

bool PdfReaderServerNetworkTask::done() const
{
    return m_done.load();
}

int32_t PdfReaderServerNetworkTask::error() const
{
    return m_error.load();
}

void PdfReaderServerNetworkTask::onServiceReady(uint64_t endpoint)
{
    NetInterfaceFrame frame = {};
    frame.m_requestId = endpoint;
    NetInterfaceOrigin origin = {};
    if (!m_dispatcher.post(frame, origin, PdfReaderServerReady))
    {
        m_readyEndpoint = endpoint;
    }
}

bool PdfReaderServerNetworkTask::onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    return m_dispatcher.post(frame, origin);
}

void PdfReaderServerNetworkTask::onServiceClosed(int32_t reason)
{
    NetInterfaceFrame frame = {};
    frame.m_messageType = static_cast<uint32_t>(reason);
    NetInterfaceOrigin origin = {};
    if (!m_dispatcher.post(frame, origin, PdfReaderServerClosed))
    {
        m_closedReason = reason;
        m_closedPending = true;
    }
}

void PdfReaderServerNetworkTask::postNotifications()
{
    NetInterfaceFrame frame = {};
    NetInterfaceOrigin origin = {};
    if (m_readyEndpoint != 0)
    {
        frame.m_requestId = m_readyEndpoint;
        if (m_dispatcher.post(frame, origin, PdfReaderServerReady))
        {
            m_readyEndpoint = 0;
        }
    }
    if (m_closedPending)
    {
        frame.m_requestId = 0;
        frame.m_messageType = static_cast<uint32_t>(m_closedReason);
        if (m_dispatcher.post(frame, origin, PdfReaderServerClosed))
        {
            m_closedPending = false;
        }
    }
}

bool PdfReaderServerNetworkTask::deliver(PdfReaderServerPacket& packet)
{
    if (packet.m_epoch != m_state->m_epoch.load()) { return true; }
    if (packet.m_disposition == PdfReaderServerDrop)
    {
        if (packet.m_frame.m_kind == NI_REQUEST) { m_cancelled.erase(packet.m_frame.m_requestId); }
        return true;
    }
    if (packet.m_disposition == PdfReaderServerReady)
    {
        std::printf("PDF_SERVICE_READY endpoint=%llu product=103 pid=%u\n",
                    static_cast<unsigned long long>(packet.m_frame.m_requestId), CSystem::currentProcessPid());
        std::fflush(stdout);
        return true;
    }
    if (packet.m_disposition == PdfReaderServerClosed)
    {
        return true;
    }
    NetInterfaceFrame frame = packet.view();
    if (packet.m_deadline != 0 && PdfReaderServerState::now() >= packet.m_deadline)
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
            m_cancelled[frame.m_requestId] = PdfReaderServerState::now() + m_config.m_cancelRetentionMs;
        }
        return m_proxy->accept(frame, packet.m_origin);
    }
    if (frame.m_kind == NI_REQUEST && m_cancelled.count(frame.m_requestId))
    {
        m_cancelled.erase(frame.m_requestId);
        return true;
    }
    if (packet.m_disposition == PdfReaderServerReject)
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
        const uint64_t now = PdfReaderServerState::now();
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
        packet.m_disposition = PdfReaderServerReject;
        packet.m_status = NI_RPC_BUSY;
        return deliver(packet);
    }
    return m_proxy->accept(frame, packet.m_origin);
}

void PdfReaderServerNetworkTask::flush()
{
    while (std::shared_ptr<PdfReaderServerPacket> packet = m_state->take())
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
    const uint64_t now = PdfReaderServerState::now();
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

void PdfReaderServerNetworkTask::reset()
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

void PdfReaderServerNetworkTask::doTask()
{
    NetExecution execution;
    NetExecutionScope scope(execution);
    NetSenderExecutionScope senderScope(execution);
    bool registered = false;
    try
    {
        ProcessWork& work = NetSenderDesktopBackend::processWork();
        ProcessWorkConfig ipc;
        registered = work.canStartExclusiveReceive() && m_config.configureIpc(ipc) && work.configure(ipc) &&
            work.addProcessReceiveCallback(&m_inbox);
        const bool receiving = registered && work.initReceive(kNetSenderLocalReceiveBytes, m_config.m_ipcBlocks,
            0, m_config.m_ipcBlocks, m_config.m_ipcIdleSeconds, m_config.m_ipcGrowthRounds);
        if (!receiving)
        {
            std::fprintf(stderr, "PDF_IPC_START_FAILED phase=%s initial_blocks=%d block_bytes=%d\n",
                         registered ? "init_receive" : "prepare_receiver", m_config.m_ipcBlocks, kNetSenderLocalReceiveBytes);
            m_error.store(NI_INVALID_STATE);
        }
        uint64_t retryAt = 0;
        while (receiving && !m_exit.load())
        {
            execution.beginLocal();
            if (!m_service)
            {
                // 断代后即使网关仍离线，也归还已完成旧任务的预算，不等新ready才清理。
                while (std::shared_ptr<PdfReaderServerPacket> packet = m_state->take())
                {
                    m_state->release(*packet);
                }
            }
            if (!m_service && PdfReaderServerState::now() >= retryAt)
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
                    for (auto& sizeClass : bodies.m_classes)
                    {
                        sizeClass.maximumCapacity = (std::min)(sizeClass.maximumCapacity,
                            static_cast<int64_t>(m_config.m_maxPending));
                        sizeClass.initialCapacity = (std::min)(sizeClass.initialCapacity,
                            static_cast<size_t>(sizeClass.maximumCapacity));
                    }
                    NetSenderServiceConfig serviceConfig;
                    serviceConfig.m_context = &m_config;
                    serviceConfig.m_configureManaged = PdfReaderServerConfig::configureGateway;
                    if (m_service->configure(serviceConfig) != NI_OK ||
                        m_service->configureQueuePools(bodies, records) != NI_OK ||
                        m_proxy->configurePools(bodies, records) != NI_OK ||
                        m_service->connectManaged(pid, PROJECT_PDF_READER, NetServerEnrollment::proof, nullptr, this,
                                                  m_config.m_requestLimit, 1, 0) != NI_OK)
                    {
                        reset();
                    }
                }
                retryAt = PdfReaderServerState::now() + m_config.m_gatewayRetryMs;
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
                    retryAt = PdfReaderServerState::now() + m_config.m_gatewayRetryMs;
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
    while (registered && !NetSenderDesktopBackend::processWork().uninitReceiveCallback(&m_inbox))
    {
        m_error.store(NI_INVALID_STATE);
        CSystem::sleepPrecise(m_config.m_pollMs);
    }
    m_done.store(true);
}