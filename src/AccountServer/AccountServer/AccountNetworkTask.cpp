#include "AccountNetworkTask.h"
#include "AccountFrameTask.h"
#include "CSystem/CSystemAPI.h"

#include "NetServerEnrollment.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <set>

AccountNetworkTask::AccountNetworkTask(const AccountServerConfiguration& configuration, AccountServerState& state) :
m_configuration(configuration),
m_state(state),
m_registered(false),
m_reconnect(false),
m_epoch(0),
m_pendingFrames(0)
{
}

AccountNetworkTask::~AccountNetworkTask()
{
    if (m_service)
    {
        m_service->shutdown();
    }
    closeReceive();
}

void AccountNetworkTask::closeReceive()
{
    if (!m_registered)
    {
        return;
    }
    // 所属网络任务已停止所有发送；只撤销本代登记，不关闭其他拥有者的资源。
    while (!NetSenderDesktopBackend::processWork().uninitReceiveCallback(&m_inbox))
    {
        m_state.fail(NI_INVALID_STATE, "ipc_close");
        CSystem::sleepPrecise(1);
    }
    m_registered = false;
}

uint64_t AccountNetworkTask::now()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

int32_t AccountNetworkTask::entropy(void* context, uint8_t* output, uint32_t size)
{
    (void)context;
    return CSystem::secureRandomBytesCallback(nullptr, output, size);
}

void AccountNetworkTask::abandon()
{
    m_state.m_endpoint.store(0);
    for (auto& job : m_jobs)
    {
        job.second->m_cancelled.store(true);
    }
    m_jobs.clear();
    m_observers.clear();
    m_events.clear();
    m_state.m_requests.clear();
    m_state.m_completed.clear();
    // 旧worker仍可能正在提交；保留running/来源占位直到真实完成，不与新代同根并发。
    for (uint32_t index = 0; index < m_state.m_workers; ++index)
    {
        if (m_state.m_running[index])
        {
            m_state.m_running[index]->m_cancelled.store(true);
        }
    }
}

void AccountNetworkTask::onServiceReady(uint64_t endpoint)
{
    if (m_epoch == UINT64_MAX)
    {
        m_state.fail(NI_LIMIT_EXCEEDED);
        return;
    }
    ++m_epoch;
    m_state.m_endpoint.store(endpoint);
}

void AccountNetworkTask::onServiceClosed(int32_t reason)
{
    (void)reason;
    m_state.m_endpoint.store(0);
    m_reconnect = true;
}

bool AccountNetworkTask::reject(const NetInterfaceFrame& request, uint32_t status)
{
    uint8_t bytes[16];
    uint32_t size = 0;
    NetInterfaceRpc::encode(NI_RESPONSE, status, 0, nullptr, 0, bytes, sizeof(bytes), size);
    NetInterfaceFrame response = request;
    response.m_kind = NI_RESPONSE;
    response.m_payload = bytes;
    response.m_payloadSize = size;
    const int32_t sent = m_service->send(response);
    if (sent == NI_LIMIT_EXCEEDED)
    {
        NetExecution::deadline(1, 0);
    }
    if (sent != NI_OK && sent != NI_LIMIT_EXCEEDED)
    {
        m_reconnect = true;
    }
    return sent != NI_LIMIT_EXCEEDED;
}

bool AccountNetworkTask::onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    // 控制请求保留额外16个入口位置；没有副作用时返回false，由框架有界背压
    if (m_state.m_stop.load() || m_reconnect || m_pendingFrames >= 80 ||
        (frame.m_kind != NI_CANCEL && m_state.pendingCount() + m_pendingFrames >= 64))
    {
        return false;
    }
    auto executor = CTaskThreadManager::instance().getThreadInterface(m_state.m_ingressThread);
    if (!executor)
    {
        return false;
    }
    std::shared_ptr<AccountServerRequest> request(new AccountServerRequest);
    request->m_frame = frame;
    request->m_frame.m_payload = nullptr;
    request->m_frame.m_payloadSize = frame.m_payloadSize;
    request->m_origin.platform = origin.m_platform;
    request->m_origin.endpoint = origin.m_endpoint;
    std::memcpy(request->m_origin.device, origin.m_device, sizeof(origin.m_device));
    request->m_deadline = now();
    request->m_stop = &m_state.m_stop;
    request->m_serviceEpoch = m_epoch;
    if (frame.m_payloadSize != 0 && frame.m_payloadSize <= 8208)
    {
        request->m_input.assign(frame.m_payload, frame.m_payload + frame.m_payloadSize);
    }
    const std::shared_ptr<CTask> task(new AccountFrameTask(request, m_state));
    const CTaskThreadResult posted = executor->tryPostTaskResult(task, 1, true, false);
    if (!posted.m_committed)
    {
        return false;
    }
    ++m_pendingFrames;
    if (posted.m_status != CTaskThreadOk)
    {
        m_state.fail(NI_INVALID_STATE, "ingress_post", posted.m_status);
    }
    return true;
}

void AccountNetworkTask::drainFrames()
{
    for (uint32_t count = 0; count < 80 && !m_reconnect; ++count)
    {
        if (!m_frontFrame && !m_state.m_frames.pop(&m_frontFrame))
        {
            break;
        }
        const bool current = m_service && m_service->endpoint() != 0 && m_frontFrame->m_serviceEpoch == m_epoch;
        if (current && !acceptFrame(m_frontFrame))
        {
            break;
        }
        m_frontFrame.reset();
        --m_pendingFrames;
        NetExecution::progress();
    }
}

bool AccountNetworkTask::acceptFrame(const std::shared_ptr<AccountServerRequest>& request)
{
    const NetInterfaceFrame& frame = request->m_frame;
    if (request->m_validation != NI_OK)
    {
        return frame.m_kind == NI_REQUEST ? reject(frame, NI_RPC_FAILED) : true;
    }
    if (frame.m_kind == NI_CANCEL)
    {
        const auto found = m_jobs.find(frame.m_requestId);
        if (found != m_jobs.end())
        {
            found->second->m_cancelled.store(true);
            m_jobs.erase(found);
        }
        return true;
    }
    if (m_state.pendingCount() >= 64)
    {
        return reject(frame, NI_RPC_BUSY);
    }
    if (m_jobs.count(frame.m_requestId) != 0)
    {
        m_reconnect = true;
        return true;
    }
    m_jobs.emplace(frame.m_requestId, request);
    try
    {
        m_state.m_requests.push_back(request);
    }
    catch (...)
    {
        m_jobs.erase(frame.m_requestId);
        throw;
    }
    return true;
}

void AccountNetworkTask::flush()
{
    drainFrames();
    const bool eventsAvailable = flushEvents();
    const uint64_t currentTime = now();
    for (auto job = m_jobs.begin(); job != m_jobs.end() && !m_reconnect;)
    {
        if (job->second->m_cancelled.load() || currentTime >= job->second->m_deadline)
        {
            job->second->m_cancelled.store(true);
            if (!reject(job->second->m_frame, NI_RPC_TIMEOUT))
            {
                break;
            }
            job = m_jobs.erase(job);
        }
        else
        {
            NetExecution::deadline(job->second->m_deadline, currentTime);
            ++job;
        }
    }
    for (uint32_t count = 0; eventsAvailable && count < 64 && !m_reconnect; ++count)
    {
        std::shared_ptr<AccountServerRequest> request;
        if (m_state.m_completed.empty())
        {
            break;
        }
        request = m_state.m_completed.front();
        const auto waiting = m_jobs.find(request->m_frame.m_requestId);
        if (!prepareEffect(*request))
        {
            break;
        }
        if (!request->m_cancelled.load() && request->m_serviceEpoch == m_epoch &&
            waiting != m_jobs.end() && waiting->second == request)
        {
            NetInterfaceFrame response = request->m_frame;
            response.m_kind = NI_RESPONSE;
            response.m_payload = request->m_response.data();
            response.m_payloadSize = static_cast<uint32_t>(request->m_response.size());
            const int32_t sent = m_service->send(response);
            if (sent == NI_LIMIT_EXCEEDED)
            {
                NetExecution::deadline(1, 0);
                break;
            }
            if (sent != NI_OK)
            {
                m_reconnect = true;
                break;
            }
            m_jobs.erase(waiting);
        }
        m_state.m_completed.pop_front();
        NetExecution::progress();
    }
    flushEvents();
}

bool AccountNetworkTask::queueRevocation(uint64_t target, uint32_t product, const char* user, const char* generation)
{
    if (m_events.size() + (target == 0 ? 1 : 2) > 1024)
    {
        return false;
    }
    uint8_t scope[16] = {};
    for (uint32_t index = 0; index < 32; ++index)
    {
        const char digit = generation[index];
        if (!((digit >= '0' && digit <= '9') || (digit >= 'a' && digit <= 'f')))
        {
            m_state.fail(NI_PROTOCOL_ERROR);
            return false;
        }
        scope[index / 2] |= static_cast<uint8_t>((digit <= '9' ? digit - '0' : digit - 'a' + 10) << (index % 2 == 0 ? 4 : 0));
    }
    if (target != 0)
    {
        NetInterfaceMessageHandle message = nullptr;
        if (NetInterface::messageCreate(&message) != NI_OK)
        {
            m_state.fail(NI_NO_MEMORY);
            return false;
        }
        uint8_t bytes[512] = {};
        uint32_t size = 0;
        const uint8_t unauthorized[4] = {ACCOUNT_UNAUTHORIZED, 0, 0, 0};
        uint8_t productBytes[4] = {};
        for (uint32_t index = 0; index < 4; ++index)
        {
            productBytes[index] = static_cast<uint8_t>(product >> (index * 8));
        }
        const bool encoded = NetInterface::messageSetValue(message, 0, ACCOUNT_FIELD_USER_ID, 4,
            reinterpret_cast<const uint8_t*>(user), static_cast<uint32_t>(std::strlen(user))) == NI_OK &&
            NetInterface::messageSetValue(message, 0, ACCOUNT_FIELD_GENERATION, 4,
                reinterpret_cast<const uint8_t*>(generation), 32) == NI_OK &&
            NetInterface::messageSetValue(message, 0, ACCOUNT_FIELD_PRODUCT, 1, productBytes, 4) == NI_OK &&
            NetInterface::messageSetValue(message, 0, ACCOUNT_FIELD_RESULT, 1, unauthorized, 4) == NI_OK &&
            NetInterface::messageSetCode(message, ACCOUNT_UNAUTHORIZED, nullptr, 0) == NI_OK &&
            NetInterface::messageEncode(message, bytes, sizeof(bytes), &size) == NI_OK;
        NetInterface::messageDestroy(message);
        if (!encoded)
        {
            m_state.fail(NI_PROTOCOL_ERROR);
            return false;
        }
        AccountSessionEvent event;
        event.m_target = target;
        event.m_product = product;
        event.m_revoke = false;
        event.m_bytes.assign(bytes, bytes + size);
        m_events.push_back(std::move(event));
    }
    AccountSessionEvent revoke;
    revoke.m_target = 0;
    revoke.m_product = product;
    revoke.m_revoke = true;
    revoke.m_bytes.assign(scope, scope + sizeof(scope));
    m_events.push_back(std::move(revoke));
    return true;
}

bool AccountNetworkTask::prepareEffect(AccountServerRequest& request)
{
    const AccountServiceEffect& identity = request.m_effect;
    if (request.m_effectDone || identity.user[0] == '\0' || request.m_serviceEpoch != m_epoch)
    {
        return true;
    }
    const bool allProducts = identity.revokeOnly != 0 && identity.product == 0 && identity.slot == 0;
    const bool revoked = allProducts || identity.previousGeneration[0] != 0;
    if (revoked && !allProducts && !request.m_effectRevokeQueued)
    {
        if (!queueRevocation(0, identity.product, identity.user, identity.previousGeneration))
        {
            return false;
        }
        request.m_effectRevokeQueued = true;
    }
    // key以UID和分隔符开头，只访问当前用户的观察者，不扫描所有在线用户。
    const std::string prefix = std::string(identity.user) + ":";
    for (auto observer = m_observers.lower_bound(prefix); revoked && observer != m_observers.end() &&
        observer->first.compare(0, prefix.size(), prefix) == 0;)
    {
        const AccountServiceEffect& seen = observer->second.m_identity;
        const bool matches = std::strcmp(seen.user, identity.user) == 0 &&
            (allProducts || (seen.product == identity.product && seen.slot == identity.slot &&
                std::strcmp(seen.generation, identity.previousGeneration) == 0));
        if (!matches)
        {
            ++observer;
            continue;
        }
        // The initiating root applies its own RPC response; an earlier event would cancel that response.
        const uint64_t target = observer->second.m_endpoint == request.m_origin.endpoint ? 0 : observer->second.m_endpoint;
        if (!queueRevocation(target, seen.product, seen.user, seen.generation))
        {
            return false;
        }
        // 仅在本次通知已入队后移除；超过一轮事件预算时保留其余观察者，下轮继续。
        observer = m_observers.erase(observer);
    }
    if (identity.revokeOnly == 0)
    {
        const std::string key = std::string(identity.user) + ":" + std::to_string(identity.product) + ":" +
            std::to_string(identity.slot) + ":" + std::to_string(request.m_origin.endpoint);
        if (m_observers.size() < 8192 || m_observers.count(key) != 0)
        {
            AccountSessionObserver observer;
            observer.m_endpoint = request.m_origin.endpoint;
            observer.m_identity = identity;
            m_observers[key] = observer;
        }
    }
    request.m_effectDone = true;
    return true;
}

bool AccountNetworkTask::flushEvents()
{
    for (uint32_t count = 0; count < 64 && !m_events.empty() && !m_reconnect; ++count)
    {
        const AccountSessionEvent& event = m_events.front();
        const int32_t result =
            m_service->sendEvent(event.m_target, event.m_product, event.m_revoke ? NI_FILE_REVOKE_SCOPE : ACCOUNT_EVENT_SESSION_REPLACED,
                                 event.m_bytes.data(), static_cast<uint32_t>(event.m_bytes.size()), event.m_revoke);
        if (result == NI_LIMIT_EXCEEDED)
        {
            NetExecution::deadline(1, 0);
            return false;
        }
        // A superseded client may have already closed its root connection.
        // Its durable session is revoked; a missed notification must not stop
        // the account service or interrupt other users' dependency channels.
        if (result != NI_OK && !(result == NI_NOT_FOUND && !event.m_revoke))
        {
            m_reconnect = true;
            return false;
        }
        m_events.pop_front();
        NetExecution::progress();
    }
    return m_events.size() < 1024;
}

void AccountNetworkTask::doTask()
{
    if (!m_state.m_execution)
    {
        m_state.fail(NI_INVALID_STATE, "network_execution");
        m_state.m_networkDone.store(true);
        return;
    }
    NetExecution& execution = *m_state.m_execution;
    NetExecutionScope executionScope(execution);
    NetSenderExecutionScope senderScope(execution);
    try
    {
        ProcessWork& work = NetSenderDesktopBackend::processWork();
        // 小内存主机按至少128 MiB和SDK的物理内存比例预留系统余量；收发使用同一标准。
        ProcessWorkConfig ipc;
        const uint64_t reserveFloor = 128ULL * 1024 * 1024;
        ipc.m_receiveMemory.m_reserveBytes = reserveFloor;
        ipc.m_postMemory.m_reserveBytes = reserveFloor;
        if (!work.canStartExclusiveReceive())
        {
            m_state.fail(NI_INVALID_STATE, "ipc_owner");
        }
        else if (!ipc.setSendMappingReserve(reserveFloor, ipc.m_receiveMemory.m_reservePercent) || !work.configure(ipc))
        {
            m_state.fail(NI_INVALID_STATE, "ipc_configure");
        }
        else if (!(m_registered = work.addProcessReceiveCallback(&m_inbox)))
        {
            m_state.fail(NI_INVALID_STATE, "ipc_register");
        }
        else if (!work.initReceive(16452, 64))
        {
            m_state.fail(NI_INVALID_STATE, "ipc_init_receive");
            uint64_t total = 0, available = 0, virtualBytes = 0;
            if (CSystem::queryMemoryAvailability(total, available, virtualBytes))
            {
                std::fprintf(stderr, "ACCOUNT_IPC_MEMORY physical_bytes=%llu available_bytes=%llu virtual_bytes=%llu reserve_floor_bytes=%llu reserve_percent=%u\n",
                    static_cast<unsigned long long>(total), static_cast<unsigned long long>(available),
                    static_cast<unsigned long long>(virtualBytes), static_cast<unsigned long long>(reserveFloor),
                    static_cast<unsigned>(ipc.m_receiveMemory.m_reservePercent));
            }
        }
        NetInterfaceTlsOptions tls = {};
        tls.authority = reinterpret_cast<const uint8_t*>(m_configuration.m_authority.c_str());
        tls.authoritySize = static_cast<uint32_t>(m_configuration.m_authority.size() + 1);
        tls.hostname = m_configuration.m_hostname.c_str();
        tls.entropy = &AccountNetworkTask::entropy;
        tls.handshakeTimeoutMs = 5000;
        uint64_t retryAt = 0;
        while (!m_state.m_stop.load())
        {
            // 先取得唤醒代次再检查队列，避免检查为空到等待之间漏掉发布。
            execution.begin();
            // 断线期间也回收旧worker完成，保留总预算和同根串行约束。
            m_state.dispatch();
            if (!m_service)
            {
                m_state.m_completed.clear();
            }
            drainFrames();
            if (!m_state.m_databaseReady.load())
            {
                if (!m_state.m_stop.load() && execution.wait(1000) != NI_OK)
                {
                    m_state.fail(NI_INVALID_STATE, "network_wait_database");
                }
                continue;
            }
            if (!m_service && now() >= retryAt)
            {
                int32_t pid = 0;
                if (NetSenderService::findGateway(static_cast<int32_t>(m_configuration.m_gatewayPid), pid) == NI_OK)
                {
                    m_reconnect = false;
                    m_service.reset(new NetSenderService(m_inbox));
                    const int32_t connected = m_configuration.m_protocol == 3 ?
                        m_service->connectManaged(static_cast<int32_t>(pid), PROJECT_ACCOUNT_SERVER, NetServerEnrollment::proof, nullptr, this, 32, 1, 32) :
                        m_service->connect(static_cast<int32_t>(pid), tls, PROJECT_ACCOUNT_SERVER, m_configuration.m_secret, this, 32);
                    if (connected != NI_OK)
                    {
                        m_service.reset();
                        m_reconnect = false;
                    }
                }
                retryAt = now() + 1000;
            }
            if (m_service)
            {
                if (!m_reconnect && !m_service->poll())
                {
                    m_reconnect = true;
                }
                if (!m_reconnect && m_service->endpoint() != 0)
                {
                    flush();
                    if (!m_reconnect)
                    {
                        m_state.dispatch();
                    }
                }
                if (m_reconnect)
                {
                    abandon();
                    m_service.reset();
                    m_reconnect = false;
                    retryAt = now() + 1000;
                }
            }
            if (!m_service)
            {
                NetExecution::deadline(retryAt, now());
            }
            // IPC、入口校验、数据库完成和停止均可唤醒；协议期限限制最长等待。
            if (!m_state.m_stop.load() && execution.wait(1000) != NI_OK)
            {
                m_state.fail(NI_INVALID_STATE, "network_wait");
            }
        }
    }
    catch (...)
    {
        m_state.fail(NI_NO_MEMORY);
    }
    if (m_service)
    {
        m_service->shutdown();
        m_service.reset();
    }
    abandon();
    closeReceive();
    m_state.m_networkDone.store(true);
}

void AccountNetworkTask::stopTask()
{
    m_state.stop();
}
