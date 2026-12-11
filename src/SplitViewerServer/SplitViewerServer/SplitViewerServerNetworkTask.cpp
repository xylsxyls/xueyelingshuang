#include "SplitViewerServerNetworkTask.h"
#include "SplitViewerServerDispatchTask.h"
#include "SplitViewerServerDispatchHelper.h"
#include "NetServerEnrollment.h"
#include "NetSender/NetSenderLocalPacket.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CSystem/CSystemAPI.h"
#include <cstdio>
#include <set>

SplitViewerServerNetworkTask::SplitViewerServerNetworkTask(const Config& config) :
m_done(false),
m_error(NI_OK),
m_config(config),
m_exit(false),
m_wake(std::make_shared<Semaphore>()),
m_generation(0),
m_pendingBytes(0),
m_closed(false),
m_readyEndpoint(0)
{
}

void SplitViewerServerNetworkTask::stopTask()
{
    if (!m_exit.exchange(true))
    {
        // 已发布停止条件；提示失败也由有限等待观察，不重复增加通知计数。
        m_wake->trySignal();
    }
}

void SplitViewerServerNetworkTask::onServiceReady(uint64_t endpoint)
{
    m_readyEndpoint = endpoint;
}

void SplitViewerServerNetworkTask::onServiceClosed(int32_t reason)
{
    (void)reason;
    m_closed = true;
}

bool SplitViewerServerNetworkTask::onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    if (m_exit.load() || m_closed)
    {
        return true;
    }
    const bool oversized = frame.m_payloadSize > m_config.m_maxPayload ||
        (frame.m_payloadSize != 0 && frame.m_payload == nullptr);
    const bool control = frame.m_kind == NI_CANCEL || frame.m_kind == NI_RESPONSE;
    const size_t slots = m_config.m_maxPending + (control ? m_config.m_controlReserve : 0);
    const size_t capacity = m_config.m_maxPendingBytes +
        (control ? static_cast<size_t>(m_config.m_controlReserve) * m_config.m_maxPayload : 0);
    const size_t copiedSize = oversized ? 0 : frame.m_payloadSize;
    if (m_pending.size() >= slots || m_workers.empty() || copiedSize > capacity ||
        m_pendingBytes > capacity - copiedSize)
    {
        return false;
    }
    try
    {
        const size_t selected = SplitViewerServerDispatchHelper::selectWorker(m_loads);
        const std::shared_ptr<CTaskThread>& executor = m_executors[selected];
        NetInterfaceFrame bounded = frame;
        if (oversized)
        {
            bounded.m_payload = nullptr;
            bounded.m_payloadSize = 0;
        }
        std::shared_ptr<SplitViewerServerRequest> request(
            new SplitViewerServerRequest(bounded, origin, m_generation, selected));
        request->m_rejectOnly = oversized;
        std::shared_ptr<CTask> task(new SplitViewerServerDispatchTask(request, m_wake));
        m_pending.push_back(request);
        try
        {
            if (!executor->tryPostTaskResult(task).m_committed)
            {
                m_pending.pop_back();
                return false;
            }
        }
        catch (...)
        {
            m_pending.pop_back();
            return false;
        }
        ++m_loads[selected];
        m_pendingBytes += request->m_payload.size();
        return true;
    }
    catch (...)
    {
        return false;
    }
}

bool SplitViewerServerNetworkTask::deliver(SplitViewerServerRequest& request)
{
    if (request.m_generation != m_generation || m_closed || request.m_drop ||
        request.m_result == SPLITVIEWER_SERVER_IGNORE)
    {
        return true;
    }
    NetInterfaceFrame frame = request.m_frame;
    if (request.m_result == SPLITVIEWER_SERVER_REJECT)
    {
        if (SplitViewerServerDispatchHelper::now() >= request.m_deadlineMs)
        {
            return true;
        }
        uint8_t bytes[16];
        uint32_t size = 0;
        if (NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_FAILED, 0, nullptr, 0, bytes, sizeof(bytes), size) != NI_OK)
        {
            m_closed = true;
            return true;
        }
        frame.m_kind = NI_RESPONSE;
        frame.m_payload = bytes;
        frame.m_payloadSize = size;
        const int32_t sent = m_service->send(frame);
        if (sent != NI_OK && sent != NI_NOT_FOUND && sent != NI_LIMIT_EXCEEDED)
        {
            m_closed = true;
        }
        return sent != NI_LIMIT_EXCEEDED;
    }
    if (frame.m_kind == NI_CANCEL)
    {
        for (const auto& pending : m_pending)
        {
            if (pending.get() != &request && pending->m_frame.m_kind == NI_REQUEST &&
                SplitViewerServerDispatchHelper::sameRequest(*pending, request))
            {
                pending->m_drop = true;
            }
        }
    }
    if (frame.m_kind == NI_REQUEST)
    {
        const uint64_t now = SplitViewerServerDispatchHelper::now();
        if (now >= request.m_deadlineMs)
        {
            return true;
        }
        NetInterfaceRpcView view = {};
        if (NetInterfaceRpc::parse(frame, view) != NI_OK)
        {
            return true;
        }
        std::vector<uint8_t> adjusted(frame.m_payloadSize);
        uint32_t required = 0;
        if (NetInterfaceRpc::encode(NI_REQUEST, static_cast<uint32_t>(request.m_deadlineMs - now), 0,
            view.m_data, view.m_size, adjusted.data(), static_cast<uint32_t>(adjusted.size()), required) != NI_OK)
        {
            m_closed = true;
            return true;
        }
        frame.m_payload = adjusted.data();
        frame.m_payloadSize = required;
        const bool accepted = m_proxy->accept(frame, request.m_origin);
        NetInterface::wipe(adjusted.data(), static_cast<uint32_t>(adjusted.size()));
        return accepted;
    }
    return m_proxy->accept(frame, request.m_origin);
}

void SplitViewerServerNetworkTask::consume()
{
    // 已完成控制先结算，先到取消不能被本批尚未转发的普通请求越过
    for (uint32_t pass = 0; pass < 2; ++pass)
    {
        // 认证root endpoint在本服务代次唯一；同根前序未完成/背压时不越过，其他根继续
        std::set<uint64_t> blockedRoots;
        for (auto iterator = m_pending.begin(); iterator != m_pending.end();)
        {
            const auto& request = *iterator;
            const bool control = request->m_frame.m_kind != NI_REQUEST;
            if (!control && pass == 1 && request->m_generation == m_generation &&
                blockedRoots.count(request->m_origin.m_endpoint) != 0)
            {
                ++iterator;
                continue;
            }
            if (control == (pass == 0) && request->m_done.load() && deliver(*request))
            {
                --m_loads[request->m_worker];
                m_pendingBytes -= request->m_payload.size();
                iterator = m_pending.erase(iterator);
            }
            else
            {
                if (!control && pass == 1 && request->m_generation == m_generation)
                {
                    blockedRoots.insert(request->m_origin.m_endpoint);
                }
                ++iterator;
            }
        }
    }
}

void SplitViewerServerNetworkTask::disconnect()
{
    if (m_service)
    {
        m_service->shutdown();
    }
    m_proxy.reset();
    m_service.reset();
    m_closed = false;
    m_readyEndpoint = 0;
    // 已投递项由原业务执行者完成；不在重连中释放它们，代次会拒绝迟到结果。
}

bool SplitViewerServerNetworkTask::startReceive(bool& registered)
{
    ProcessWork& work = NetSenderDesktopBackend::processWork();
    if (!work.canStartExclusiveReceive())
    {
        return false;
    }
    if (m_config.m_lowMemory)
    {
        ProcessWorkConfig ipc;
        NetSenderLocalInboxPools pools;
        m_config.setInboxBudgets(pools);
        if (!m_config.setIpcBudgets(ipc) || !work.configure(ipc) || m_inbox.configurePools(pools) != NI_OK)
        {
            return false;
        }
    }
    registered = work.addProcessReceiveCallback(&m_inbox);
    return registered && work.initReceive(kNetSenderLocalReceiveBytes, m_config.m_initialBlocks, 0,
        m_config.m_growthBlocks, m_config.m_idleSeconds, m_config.m_maxGrowthBatches);
}

int32_t SplitViewerServerNetworkTask::connectService(int32_t pid)
{
    m_service.reset(new NetSenderService(m_inbox));
    m_proxy.reset(new NetSenderServiceProxy(*m_service));
    if (m_config.m_lowMemory)
    {
        LockFreeHashMapPoolConfig records;
        NetBufferPoolConfig bodies;
        m_config.setGatewayBudgets(bodies, records);
        const int32_t queued = m_service->configureQueuePools(bodies, records);
        if (queued != NI_OK)
        {
            return queued;
        }
        const int32_t proxied = m_proxy->configurePools(bodies, records);
        if (proxied != NI_OK)
        {
            return proxied;
        }
    }
    return m_service->connectManaged(pid, PROJECT_SPLIT_VIEWER, NetServerEnrollment::proof,
        nullptr, this, 32, 1, m_config.m_channels);
}

void SplitViewerServerNetworkTask::doTask()
{
    bool receiving = false;
    bool registered = false;
    try
    {
        NetExecution execution;
        NetExecutionScope networkScope(execution);
        NetSenderExecutionScope senderScope(execution);
        m_workers.reserve(m_config.m_workerCount);
        m_executors.reserve(m_config.m_workerCount);
        for (uint32_t index = 0; index < m_config.m_workerCount; ++index)
        {
            const uint32_t id = CTaskThreadManager::instance().init();
            if (id == 0)
            {
                m_error.store(NI_INVALID_STATE);
                m_exit.store(true);
                break;
            }
            m_workers.push_back(id);
            const auto executor = CTaskThreadManager::instance().getThreadInterface(id);
            if (!executor)
            {
                m_error.store(NI_INVALID_STATE);
                m_exit.store(true);
                break;
            }
            m_executors.push_back(executor);
        }
        m_loads.assign(m_workers.size(), 0);
        receiving = !m_exit.load() && startReceive(registered);
        if (!receiving && !m_exit.load())
        {
            m_error.store(NI_INVALID_STATE);
            std::fprintf(stderr, "SPLITVIEWER_IPC_INIT_FAILED low_memory=%u initial_blocks=%d\n",
                m_config.m_lowMemory ? 1u : 0u, m_config.m_initialBlocks);
        }
        uint64_t retryAt = 0;
        while (receiving && !m_exit.load())
        {
            execution.begin();
            if (!m_service && SplitViewerServerDispatchHelper::now() >= retryAt)
            {
                int32_t pid = 0;
                const int32_t found = NetSenderService::findGateway(m_config.m_gatewayPid, pid);
                if (found == NI_OK)
                {
                    if (++m_generation == 0)
                    {
                        m_error.store(NI_LIMIT_EXCEEDED);
                        break;
                    }
                    if (connectService(pid) != NI_OK)
                    {
                        disconnect();
                    }
                }
                retryAt = SplitViewerServerDispatchHelper::now() + m_config.m_retryMs;
            }
            if (m_service)
            {
                const bool running = m_service->poll();
                if (m_readyEndpoint != 0)
                {
                    std::printf("SPLITVIEWER_SERVICE_READY endpoint=%llu product=102 pid=%u low_memory=%u initial_blocks=%d\n",
                        static_cast<unsigned long long>(m_readyEndpoint), CSystem::currentProcessPid(),
                        m_config.m_lowMemory ? 1u : 0u, m_config.m_initialBlocks);
                    std::fflush(stdout);
                    m_readyEndpoint = 0;
                }
                if (running && !m_closed)
                {
                    consume();
                    m_proxy->poll();
                }
                if (!running || m_closed || !m_proxy->valid())
                {
                    disconnect();
                }
            }
            // 没有服务时也消费上一代已完成项，只释放预算，不触碰新代网络。
            if (!m_service)
            {
                for (auto iterator = m_pending.begin(); iterator != m_pending.end();)
                {
                    if ((*iterator)->m_done.load())
                    {
                        --m_loads[(*iterator)->m_worker];
                        m_pendingBytes -= (*iterator)->m_payload.size();
                        iterator = m_pending.erase(iterator);
                    }
                    else
                    {
                        ++iterator;
                    }
                }
            }
            if (!m_service)
            {
                NetExecution::deadline(retryAt, SplitViewerServerDispatchHelper::now());
            }
            m_wake->wait(execution.remainingWaitMs(m_config.m_pollMs));
        }
    }
    catch (...)
    {
        m_error.store(NI_NO_MEMORY);
    }
    disconnect();
    if (registered)
    {
        while (!NetSenderDesktopBackend::processWork().uninitReceiveCallback(&m_inbox))
        {
            CSystem::sleepPrecise(1);
        }
    }
    // 网络不再生产；此处是退出阶段，不在GUI或活跃网络回调中等待。
    for (uint32_t& id : m_workers)
    {
        SplitViewerServerDispatchHelper::retire(id, m_config.m_retireRetryMs);
    }
    m_executors.clear();
    m_workers.clear();
    m_pending.clear();
    m_done.store(true);
}
