#include "CookGatewayNetwork.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "CookGatewayWire.h"
#include "CookProcessMemory.h"
#include "CookGatewayEventTask.h"
#include "LogManager/LogManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include "NetWork/NetWorkAPI.h"
#include "NetServerEnrollment.h"
#include <chrono>
#include <iostream>
#include <cstring>
#include <limits.h>

CookGatewayNetwork::CookGatewayNetwork(const CookGatewayConfiguration& configuration, CookGatewayQueue& queue, NetFileIo& io,
    CookApiService& api, uint32_t threadId) :
m_configuration(configuration),
m_queue(queue),
m_epoch(0),
m_bytes(0),
m_files(io, api, configuration.m_product),
m_threadId(threadId),
m_started(false),
m_receiving(false),
m_closing(false),
m_reconnect(false),
m_eventBytes(0),
m_pendingEvents(0),
m_retry(0),
m_connection(0),
m_exit(false)
{
}

uint64_t CookGatewayNetwork::now()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

int32_t CookGatewayNetwork::entropy(void* context, uint8_t* bytes, uint32_t size)
{
    (void)context;
    return NetInterface::entropyBytes(CSystem::secureRandomBytesCallback, nullptr, bytes, size);
}

void CookGatewayNetwork::onServiceReady(uint64_t endpoint)
{
    try
    {
        postEvent(std::make_shared<CookGatewayEventTask>(shared_from_this(), endpoint, m_connection), true);
    }
    catch (...)
    {
        m_queue.m_stop.store(true);
    }
}

void CookGatewayNetwork::abandon()
{
    m_queue.m_endpoint.store(0);
    for (const auto& item : m_calls)
    {
        item.second->m_cancelled.store(true);
    }
    m_calls.clear();
    m_authentication.clear();
    m_completed.clear();
    m_bytes = 0;
    m_files.cancel();
}

void CookGatewayNetwork::onServiceClosed(int32_t reason)
{
    LOGINFO("Cook gateway connection closed reason=%d", reason);
    try
    {
        postEvent(std::make_shared<CookGatewayEventTask>(shared_from_this(), 0, m_connection), true);
    }
    catch (...)
    {
        m_queue.m_stop.store(true);
    }
}

bool CookGatewayNetwork::reject(const NetInterfaceFrame& frame, uint32_t status)
{
    NetInterfaceFrame response = frame;
    response.m_kind = NI_RESPONSE;
    std::vector<uint8_t> bytes;
    const std::vector<uint8_t> empty;
    if (CookGatewayWire::rpc(response, status, 0, empty, bytes) != NI_OK)
    {
        m_reconnect = true;
        return true;
    }
    const int32_t sent = m_service->send(response);
    if (sent != NI_OK && sent != NI_LIMIT_EXCEEDED)
    {
        m_reconnect = true;
    }
    return sent != NI_LIMIT_EXCEEDED;
}

void CookGatewayNetwork::complete(const std::shared_ptr<CookGatewayCall>& call, uint32_t status, const std::vector<uint8_t>& body)
{
    CookGatewayReply reply;
    reply.m_call = call;
    reply.m_status = status;
    if (status == NI_RPC_SUCCESS)
    {
        reply.m_body = body;
    }
    m_completed.push_back(std::move(reply));
}

bool CookGatewayNetwork::enqueue(const std::shared_ptr<CookGatewayCall>& call)
{
    if (m_queue.m_stop.load() || m_queue.m_count >= 32 || call->m_body.size() > 4194304 - m_queue.m_bytes)
    {
        return false;
    }
    auto slot = std::find(m_queue.m_running.begin(), m_queue.m_running.end(), std::shared_ptr<CookGatewayCall>());
    call->m_enqueuedAt = now();
    if (slot == m_queue.m_running.end() || m_queue.m_input.tryPush(call) != LockFreeQueueSuccess) return false;
    *slot = call;
    m_queue.m_bytes += call->m_body.size();
    ++m_queue.m_count;
    m_queue.m_wake.signal();
    return true;
}

bool CookGatewayNetwork::onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    const std::pair<uint32_t, uint64_t> key(frame.m_messageType == NI_FILE_DATA_TYPE ? NI_FILE_DATA_TYPE : 0, frame.m_requestId);
    if (m_pendingFrames.count(key) || m_pendingFrames.size() >= 32 || frame.m_payloadSize > 4194304 - m_eventBytes)
    {
        return false;
    }
    try
    {
        const std::shared_ptr<CookGatewayEventTask> task(new CookGatewayEventTask(shared_from_this(), frame, origin, m_connection));
        m_pendingFrames[key] = frame.m_payloadSize;
        m_eventBytes += frame.m_payloadSize;
        if (postEvent(task, true))
        {
            return true;
        }
        m_eventBytes -= frame.m_payloadSize;
        m_pendingFrames.erase(key);
    }
    catch (...)
    {
        m_queue.m_stop.store(true);
    }
    return false;
}

bool CookGatewayNetwork::postEvent(const std::shared_ptr<CookGatewayEventTask>& task, bool first)
{
    try
    {
        const auto thread = CTaskThreadManager::instance().getThreadInterface(m_threadId);
        if (thread && (!first || m_pendingEvents < 40))
        {
            if (thread->tryPostTask(task, 1, true, false))
            {
                if (first) ++m_pendingEvents;
                return true;
            }
        }
    }
    catch (...)
    {
        LOGERROR("Cook gateway callback task allocation failed");
    }
    m_queue.m_stop.store(true);
    return false;
}

bool CookGatewayNetwork::processEvent(bool isFrame, uint64_t endpoint, const NetInterfaceFrame& frame,
    const NetInterfaceOrigin& origin, uint64_t receivedAt, uint64_t connection, bool cancelled)
{
    try
    {
        if (m_queue.m_stop.load() || m_reconnect || cancelled || connection != m_connection)
        {
            return true;
        }
        if (isFrame)
        {
            return receiveFrame(frame, origin, receivedAt);
        }
        if (endpoint)
        {
            if (m_epoch == UINT64_MAX) m_queue.m_stop.store(true);
            else { ++m_epoch; m_queue.m_endpoint.store(endpoint); }
        }
        else
        {
            m_reconnect = true;
        }
    }
    catch (...)
    {
        LOGERROR("Cook gateway protocol task failed");
        m_queue.m_stop.store(true);
    }
    return true;
}

void CookGatewayNetwork::eventFinished(const NetInterfaceFrame* frame)
{
    if (frame)
    {
        const std::pair<uint32_t, uint64_t> key(frame->m_messageType == NI_FILE_DATA_TYPE ? NI_FILE_DATA_TYPE : 0, frame->m_requestId);
        m_eventBytes -= frame->m_payloadSize;
        m_pendingFrames.erase(key);
    }
    --m_pendingEvents;
}

bool CookGatewayNetwork::receiveFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin, uint64_t receivedAt)
{
    if (frame.m_kind == NI_DATA || frame.m_kind == NI_DATA_ACK || (frame.m_kind == NI_EVENT && frame.m_messageType == NI_FILE_CANCEL) ||
        (frame.m_kind == NI_CANCEL && frame.m_messageType == NI_FILE_DATA_TYPE))
    {
        return m_files.accept(frame, origin);
    }
    if (frame.m_kind == NI_CANCEL)
    {
        const auto found = m_calls.find(frame.m_requestId);
        if (found != m_calls.end())
        {
            found->second->m_cancelled.store(true);
        }
        return true;
    }
    NetInterfaceRpcView rpc = {};
    if (NetInterfaceRpc::parse(frame, rpc) != NI_OK)
    {
        if (frame.m_kind == NI_REQUEST) return reject(frame, NI_RPC_FAILED);
        m_reconnect = true;
        return true;
    }
    if (frame.m_kind == NI_RESPONSE)
    {
        const auto child = m_authentication.find(frame.m_requestId);
        if (child == m_authentication.end())
        {
            return true;
        }
        const std::shared_ptr<CookGatewayCall> call = child->second.m_call;
        if (!child->second.m_sent || frame.m_productId != m_configuration.m_product || frame.m_messageType != child->second.m_operation ||
            origin.m_endpoint != call->m_origin.m_endpoint || origin.m_platform != call->m_origin.m_platform ||
            std::memcmp(origin.m_device, call->m_origin.m_device, 16) != 0)
        {
            m_reconnect = true;
            return true;
        }
        m_authentication.erase(child);
        if (call->m_cancelled.load() || now() >= call->m_deadline)
        {
            return true;
        }
        if (rpc.m_value != NI_RPC_SUCCESS)
        {
            complete(call, rpc.m_value, std::vector<uint8_t>());
            return true;
        }
        if (rpc.m_size > 8192)
        {
            complete(call, NI_RPC_FAILED, std::vector<uint8_t>());
            return true;
        }
        if (rpc.m_size)
        {
            call->m_proof.assign(rpc.m_data, rpc.m_data + rpc.m_size);
        }
        if (call->m_type == COOK_GATEWAY_REQUEST || call->m_type == COOK_GATEWAY_FILE_INFO || NetInterfaceFile::isControl(call->m_type))
        {
            // 即使证明为失败也返给客户端SDK；业务层拒绝非法身份。
            CookGatewayWire::identity(rpc.m_data, rpc.m_size, m_configuration.m_product, call->m_identity);
            if (!enqueue(call))
            {
                complete(call, NI_RPC_BUSY, std::vector<uint8_t>());
            }
        }
        else
        {
            complete(call, NI_RPC_SUCCESS, call->m_proof);
        }
        return true;
    }
    if (frame.m_kind != NI_REQUEST || rpc.m_parent != 0 || frame.m_productId != m_configuration.m_product || origin.m_endpoint == 0 ||
        (frame.m_messageType != COOK_GATEWAY_REQUEST && frame.m_messageType != COOK_GATEWAY_FILE_INFO &&
         !NetInterfaceFile::isControl(frame.m_messageType) &&
         (frame.m_messageType < ACCOUNT_REGISTER_PASSWORD || (frame.m_messageType > ACCOUNT_RESET_PASSWORD || frame.m_messageType == ACCOUNT_EVENT_SESSION_REPLACED))))
    {
        return reject(frame, NI_RPC_FAILED);
    }
    if (m_calls.size() >= 32 || rpc.m_size > 4194304 - m_bytes)
    {
        return reject(frame, NI_RPC_BUSY);
    }
    if (m_calls.count(frame.m_requestId))
    {
        m_reconnect = true;
        return true;
    }
    std::shared_ptr<CookGatewayCall> call(new CookGatewayCall(frame, origin, receivedAt, rpc));
    call->m_epoch = m_epoch;
    if (call->m_type == NI_FILE_OPEN_UPLOAD || call->m_type == NI_FILE_OPEN_DOWNLOAD)
    {
        size_t all = m_files.count();
        size_t owned = m_files.count(origin.m_endpoint);
        for (const auto& pending : m_calls)
        {
            if (pending.second->m_type != NI_FILE_OPEN_UPLOAD && pending.second->m_type != NI_FILE_OPEN_DOWNLOAD)
            {
                continue;
            }
            ++all;
            if (pending.second->m_origin.m_endpoint == origin.m_endpoint)
            {
                ++owned;
            }
        }
        if (all >= 8 || owned >= 2)
        {
            return reject(frame, NI_RPC_BUSY);
        }
    }
    HttpRequest request;
    if ((call->m_type == COOK_GATEWAY_REQUEST || call->m_type == COOK_GATEWAY_FILE_INFO) &&
        CookGatewayWire::request(*call, request) != NI_OK)
    {
        return reject(frame, NI_RPC_FAILED);
    }
    const bool publicHealth = call->m_type == COOK_GATEWAY_REQUEST && request.m_uri == "/api/health" && request.m_method == "GET";
    CookGatewayAuthentication authentication;
    authentication.m_call = call;
    authentication.m_operation =
        call->m_type == COOK_GATEWAY_REQUEST || call->m_type == COOK_GATEWAY_FILE_INFO || NetInterfaceFile::isControl(call->m_type)
            ? ACCOUNT_QUERY_STATE
            : call->m_type;
    if (!publicHealth &&
        CookGatewayWire::authentication(*call, authentication.m_operation, m_configuration.m_product, authentication.m_body) != NI_OK)
    {
        return reject(frame, NI_RPC_FAILED);
    }
    uint64_t childId = 0;
    if (!publicHealth && m_service->nextRequestId(childId) != NI_OK)
    {
        return reject(frame, NI_RPC_BUSY);
    }
    m_calls[call->m_root] = call;
    m_bytes += call->m_body.size();
    if (publicHealth)
    {
        if (!enqueue(call))
        {
            complete(call, NI_RPC_BUSY, std::vector<uint8_t>());
        }
    }
    else
    {
        m_authentication[childId] = std::move(authentication);
    }
    return true;
}

void CookGatewayNetwork::flush()
{
    const uint64_t current = now();
    for (auto child = m_authentication.begin(); child != m_authentication.end();)
    {
        CookGatewayAuthentication& auth = child->second;
        if (auth.m_call->m_cancelled.load() || current >= auth.m_call->m_deadline)
        {
            child = m_authentication.erase(child);
            continue;
        }
        if (!auth.m_sent)
        {
            NetInterfaceFrame frame = {};
            frame.m_kind = NI_REQUEST;
            // 网关以非零parent选择内部通用服务；产品号仍为真实Cook产品。
            frame.m_productId = m_configuration.m_product;
            frame.m_messageType = auth.m_operation;
            frame.m_requestId = child->first;
            std::vector<uint8_t> wire;
            if (CookGatewayWire::rpc(frame, static_cast<uint32_t>(auth.m_call->m_deadline - current), auth.m_call->m_root, auth.m_body,
                                     wire) != NI_OK)
            {
                m_reconnect = true;
                return;
            }
            const int32_t sent = m_service->send(frame);
            if (sent == NI_LIMIT_EXCEEDED)
            {
                break;
            }
            if (sent != NI_OK)
            {
                m_reconnect = true;
                return;
            }
            auth.m_sent = true;
            NetInterface::wipe(auth.m_body.empty() ? nullptr : auth.m_body.data(), static_cast<uint32_t>(auth.m_body.size()));
            auth.m_body.clear();
        }
        ++child;
    }
    std::deque<CookGatewayReply> completed;
    m_queue.collect(completed);
    {
        // Only the network executor owns protocol and file-transfer state.
        while (!completed.empty())
        {
            CookGatewayReply reply = std::move(completed.front());
            completed.pop_front();
            const bool current = reply.m_call->m_epoch == m_epoch && m_calls.count(reply.m_call->m_root);
            if (reply.m_call->m_type == NI_FILE_OPEN_UPLOAD || reply.m_call->m_type == NI_FILE_OPEN_DOWNLOAD)
            {
                if (!current)
                {
                    reply.m_call->m_cancelled.store(true);
                }
                m_files.prepare(reply);
            }
            else if (current)
            {
                if (reply.m_status == NI_RPC_SUCCESS && (reply.m_call->m_type == NI_FILE_QUERY || reply.m_call->m_type == NI_FILE_CANCEL))
                {
                    m_files.control(reply);
                }
                m_completed.push_back(std::move(reply));
            }
        }
    }
    m_files.poll(m_service.get(), current, m_completed);
    while (!m_completed.empty())
    {
        CookGatewayReply& reply = m_completed.front();
        const std::shared_ptr<CookGatewayCall> call = reply.m_call;
        if (!call->m_cancelled.load() && current < call->m_deadline)
        {
            NetInterfaceFrame frame = {};
            frame.m_kind = NI_RESPONSE;
            frame.m_productId = m_configuration.m_product;
            frame.m_requestId = call->m_root;
            frame.m_messageType = call->m_type;
            std::vector<uint8_t> wire;
            if (CookGatewayWire::rpc(frame, reply.m_status, 0, reply.m_body, wire) != NI_OK)
            {
                m_reconnect = true;
                return;
            }
            const int32_t sent = m_service->send(frame);
            if (sent == NI_LIMIT_EXCEEDED)
            {
                break;
            }
            if (sent != NI_OK)
            {
                m_reconnect = true;
                return;
            }
        }
        const auto existing = m_calls.find(call->m_root);
        if (existing != m_calls.end())
        {
            m_bytes -= call->m_body.size();
            m_calls.erase(existing);
        }
        if (reply.m_status == NI_RPC_SUCCESS && !call->m_cancelled.load() && current < call->m_deadline)
        {
            m_files.granted(call->m_root);
        }
        m_completed.pop_front();
    }
    for (auto call = m_calls.begin(); call != m_calls.end();)
    {
        if (current >= call->second->m_deadline || call->second->m_cancelled.load())
        {
            call->second->m_cancelled.store(true);
            m_bytes -= call->second->m_body.size();
            call = m_calls.erase(call);
        }
        else
        {
            ++call;
        }
    }
}

void CookGatewayNetwork::doTask()
{
    try
    {
        advance();
        if (!m_queue.m_networkDone.load())
        {
            // 回调事件在同优先级队列中先于下一次poll执行。
            const auto thread = CTaskThreadManager::instance().getThreadInterface(m_threadId);
            if (thread && thread->tryPostTask(shared_from_this(), 1, true, false))
            {
                return;
            }
            m_queue.m_stop.store(true);
        }
    }
    catch (...)
    {
        LOGERROR("Cook gateway network task failed");
        m_queue.m_stop.store(true);
    }
    // 重新提交失败时不丢弃网络资源，由当前执行者完成故障收尾。
    while (!m_queue.m_networkDone.load())
    {
        try
        {
            advance();
        }
        catch (...)
        {
            m_queue.m_stop.store(true);
            m_queue.m_wake.signal();
            CSystem::sleepPrecise(2);
        }
    }
}

void CookGatewayNetwork::advance()
{
    NetExecution& execution = *m_queue.m_execution;
    NetExecutionScope executionScope(execution);
    NetSenderExecutionScope senderScope(execution);
    execution.begin();
    if (!m_started)
    {
        m_started = true;
        ProcessWork& work = NetSenderDesktopBackend::processWork();
        m_receiving = work.addProcessReceiveCallback(&m_inbox);
        std::string error;
        if (!m_receiving || !CookProcessMemory::startReceiver(error))
        {
            if (!m_receiving) error = "cannot register Cook gateway IPC callback";
            LOGERROR("Cook gateway startup: %s", error.c_str());
            std::cerr << "COOK_START_FAILED gateway IPC: " << error << std::endl;
            m_queue.m_stop.store(true);
        }
    }
    if (!m_queue.m_stop.load() && !m_exit.load())
    {
        NetInterfaceTlsOptions tls = {};
        tls.authority = reinterpret_cast<const uint8_t*>(m_configuration.m_authority.c_str());
        tls.authoritySize = static_cast<uint32_t>(m_configuration.m_authority.size() + 1);
        tls.hostname = m_configuration.m_hostname.c_str();
        tls.entropy = &CookGatewayNetwork::entropy;
        tls.handshakeTimeoutMs = 5000;
            if (!m_service && now() >= m_retry)
            {
                int32_t pid = 0;
                if (NetSenderService::findGateway(static_cast<int32_t>(m_configuration.m_gatewayPid), pid) == NI_OK)
                {
                    if (m_connection == UINT64_MAX) { m_queue.m_stop.store(true); return; }
                    ++m_connection;
                    m_service.reset(new NetSenderService(m_inbox));
                    const int32_t connected = m_configuration.m_protocol == 3 ?
                        m_service->connectManaged(static_cast<int32_t>(pid), m_configuration.m_product, NetServerEnrollment::proof, nullptr, this, 32, 1, 256) :
                        m_service->connect(static_cast<int32_t>(pid), tls, m_configuration.m_product, m_configuration.m_secret, this, 32);
                    // Cook封包混合账号证明和业务文本，禁止加入公开RPC压缩白名单。
                    const int32_t compression = connected == NI_OK && m_configuration.m_protocol == 3 ?
                        m_service->configureCompression(nullptr, 0) : NI_OK;
                    if (connected != NI_OK || compression != NI_OK)
                    {
                        m_service.reset();
                    }
                }
                m_retry = now() + 1000;
            }
            if (m_service)
            {
                if (!m_reconnect && !m_service->poll()) m_reconnect = true;
                if (!m_reconnect && !m_queue.m_stop.load() && m_service->endpoint()) flush();
                if (m_reconnect)
                {
                    // Only this transport generation failed. Retire its proof, files
                    // and replies before discovering the gateway again.
                    abandon();
                    m_service.reset();
                    m_reconnect = false;
                    if (m_connection < UINT64_MAX) ++m_connection;
                    else m_queue.m_stop.store(true);
                    m_retry = now() + 1000;
                }
            }
            if (!m_service) NetExecution::deadline(m_retry, now());
            // File disk completions are polled separately. IPC and worker results wake
            // this executor directly; never sleep ahead of already posted callbacks.
            if (!m_pendingEvents && !m_queue.m_stop.load() &&
                execution.wait(m_files.done() && m_completed.empty() ? 50 : 2) != NI_OK)
                m_queue.m_stop.store(true);
        return;
    }
    if (!m_closing)
    {
        m_closing = true;
        m_queue.m_stop.store(true);
        m_queue.m_wake.signal();
        if (m_service)
        {
            m_service->shutdown();
            m_service.reset();
        }
        abandon();
    }
    // Acquire completed work before releasing file reservations.
    std::deque<CookGatewayReply> closing;
    const bool producersDone = m_queue.m_done.load() && !m_queue.m_activeTasks.load();
    m_queue.collect(closing);
    for (CookGatewayReply& reply : closing)
    {
        reply.m_call->m_cancelled.store(true);
        if (reply.m_call->m_type == NI_FILE_OPEN_UPLOAD || reply.m_call->m_type == NI_FILE_OPEN_DOWNLOAD)
        {
            m_files.prepare(reply);
        }
    }
        std::deque<CookGatewayReply> discarded;
        m_files.poll(nullptr, now(), discarded);
    if (producersDone && m_files.done())
    {
        if (m_receiving)
        {
            if (!NetSenderDesktopBackend::processWork().uninitReceiveCallback(&m_inbox)) return;
            m_receiving = false;
        }
        m_queue.m_networkDone.store(true);
        return;
    }
    CSystem::sleepPrecise(2);
}

void CookGatewayNetwork::stopTask()
{
    m_exit.store(true);
    m_queue.m_stop.store(true);
    m_queue.m_wake.signal();
}
