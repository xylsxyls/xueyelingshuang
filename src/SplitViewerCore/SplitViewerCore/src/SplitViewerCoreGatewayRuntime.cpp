#include "SplitViewerCoreGatewayRuntime.h"
#include "CSystem/CSystemAPI.h"
#include <chrono>
#include <cstdlib>

#if !defined(SPLITVIEWER_IN_PROCESS_GATEWAY)
size_t SplitViewerCoreGatewayRuntime::s_automaticClients = 0;
#endif

SplitViewerCoreGatewayRuntime::SplitViewerCoreGatewayRuntime(const SplitViewerCoreGatewayConfig& config,
    const NetInterfaceClientCallbacks& callbacks) :
m_config(config),
m_callbacks(callbacks),
m_handle(nullptr),
m_prepared(false),
m_prepareDeadline(now() + config.m_prepareTimeoutMs),
m_retryAt(0),
m_closing(false),
m_stopped(false),
m_closeSent(false),
m_closeReason(0),
m_forward(true),
m_activeCallbacks(0),
m_ready(false),
m_generation(0),
m_error(NI_OK),
m_detail(0)
#if !defined(SPLITVIEWER_IN_PROCESS_GATEWAY)
, m_automaticClient(false)
#endif
{

}

uint64_t SplitViewerCoreGatewayRuntime::now()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

int32_t SplitViewerCoreGatewayRuntime::connect()
{
    // Account 使用 post，显式选择串行分派，原号及提交顺序由同一执行者维护。
    const int32_t dispatch = NetSender::instance().configureDispatch(m_handle, false);
    if (dispatch != NI_OK)
    {
        return dispatch;
    }
    NetSenderGatewayOptions configuration = {};
    NetInterfaceClientOptions& options = configuration.m_network;
    options.structSize = sizeof(options);
    options.version = 1;
    options.platform = m_config.m_platform;
    options.capabilities = 7;
    options.maxRequests = m_config.m_maxRequests;
    options.maxChunk = m_config.m_maxChunk;
    options.handshakeTimeoutMs = m_config.m_handshakeTimeoutMs;
    options.tls.handshakeTimeoutMs = m_config.m_handshakeTimeoutMs;
    options.address = m_config.m_serverAddress.empty() ? nullptr : m_config.m_serverAddress.c_str();
    options.port = m_config.m_serverPort;
    for (uint32_t index = 0; index < 16; ++index)
    {
        options.device[index] = static_cast<uint8_t>(std::strtoul(
            m_config.m_deviceHex.substr(index * 2, 2).c_str(), nullptr, 16));
    }
#if !defined(SPLITVIEWER_IN_PROCESS_GATEWAY)
    if (m_config.m_gatewayPid > 0)
    {
        const int32_t configured = NetSender::backend().configureGateway(m_handle, m_config.m_gatewayPid);
        if (configured != NI_OK)
        {
            return configured;
        }
    }
    else if (!m_automaticClient)
    {
        // DETACH 后自动重连不能重新登记，首个新会话须显式 START。后续会话复用该登记。
        const bool first = s_automaticClients == 0;
        ++s_automaticClients;
        m_automaticClient = true;
        if (first)
        {
            const int32_t started = NetSender::instance().controlGateway(NET_SENDER_GATEWAY_START);
            if (started != NI_OK)
            {
                return started;
            }
        }
    }
#endif
    return NetSender::instance().connectServiceGateway(m_handle, m_config.m_productId, configuration, this);
}

#if !defined(SPLITVIEWER_IN_PROCESS_GATEWAY)
int32_t SplitViewerCoreGatewayRuntime::releaseRegistration()
{
    if (m_automaticClient)
    {
        if (s_automaticClients == 1)
        {
            const int32_t released = NetSender::instance().controlGateway(NET_SENDER_GATEWAY_DETACH);
            if (released != NI_OK)
            {
                return released;
            }
        }
        --s_automaticClients;
        m_automaticClient = false;
    }
    return NI_OK;
}
#endif

int32_t SplitViewerCoreGatewayRuntime::poll()
{
    if (m_stopped)
    {
        return NI_OK;
    }
    NetSender& sender = NetSender::instance();
    if (!m_prepared)
    {
        const uint64_t time = now();
        if (m_closing)
        {
            m_stopped = true;
            return NI_OK;
        }
        if (time >= m_prepareDeadline)
        {
            m_error.store(NI_TIMEOUT);
            m_stopped = true;
            return NI_TIMEOUT;
        }
        if (time < m_retryAt)
        {
            return NI_READY;
        }
        // 上次 prepare 失败时 SDK 可能仍在回收接收器，须在原执行者推进后再试。
        if (m_retryAt != 0)
        {
            const int32_t control = sender.pollGatewayControl();
            if (control != NI_OK)
            {
                if (control < NI_OK)
                {
                    m_error.store(control);
                }
                m_retryAt = time + m_config.m_prepareRetryMs;
                return NI_READY;
            }
        }
        if (m_handle == nullptr)
        {
            const int32_t created = sender.createClient(m_handle);
            if (created != NI_OK)
            {
                m_error.store(created);
                m_stopped = true;
                return created;
            }
        }
        const int32_t prepared = sender.prepareGatewayWithMemoryProfile(m_handle);
        if (prepared != NI_OK)
        {
            m_error.store(prepared);
            m_retryAt = time + m_config.m_prepareRetryMs;
            // 旧IPC映射尚存时，保留静止客户端重试prepare，不反复创建接收器
            if (prepared != NI_INVALID_STATE)
            {
                m_stopped = true;
                return prepared;
            }
            return NI_READY;
        }
        m_prepared = true;
        const int32_t connected = connect();
        if (connected != NI_OK)
        {
            m_error.store(connected);
            m_closing = true;
            m_closeReason = connected;
        }
        else
        {
            m_error.store(NI_OK);
        }
    }
    if (m_closing && !m_closeSent)
    {
        sender.closeGateway(m_handle, m_closeReason);
        m_closeSent = true;
    }
    const int32_t running = sender.pollGateway(m_handle);
    if (running != NI_READY)
    {
        m_ready.store(false);
        if (running < 0)
        {
            m_error.store(running);
        }
        if (running == NI_OK)
        {
            m_stopped = true;
        }
    }
    return running;
}

SplitViewerCoreGatewayState SplitViewerCoreGatewayRuntime::state() const
{
    SplitViewerCoreGatewayState value;
    value.m_preparing = !m_prepared && !m_stopped && !m_closing;
    value.m_running = !m_stopped;
    value.m_ready = !m_closing && !m_stopped && m_ready.load();
    value.m_closing = m_closing;
    value.m_stopped = m_stopped;
    value.m_generation = m_generation.load();
    if (m_handle && m_prepared && !m_stopped)
    {
        uint64_t generation = 0;
        bool ready = false;
        if (NetSender::instance().gatewayState(m_handle, generation, ready) == NI_OK)
        {
            value.m_generation = generation;
            value.m_ready = !m_closing && ready;
        }
        else
        {
            value.m_ready = false;
        }
    }
    value.m_error = m_error.load();
    value.m_detail = m_detail.load();
    return value;
}

void SplitViewerCoreGatewayRuntime::onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk)
{
    m_generation.store(generation);
    m_error.store(NI_OK);
    m_detail.store(0);
    m_ready.store(true);
    m_activeCallbacks.fetch_add(1);
    try
    {
        if (m_forward.load())
        {
            m_callbacks.ready(m_callbacks.context, generation, requests, chunk);
        }
    }
    catch (...)
    {
        m_activeCallbacks.fetch_sub(1);
        throw;
    }
    m_activeCallbacks.fetch_sub(1);
}

void SplitViewerCoreGatewayRuntime::onSessionResult(uint64_t generation, uint64_t request,
    uint32_t product, uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size)
{
    m_activeCallbacks.fetch_add(1);
    try
    {
        if (m_forward.load())
        {
            m_callbacks.result(m_callbacks.context, generation, request, product, operation,
                status, bytes, size);
        }
    }
    catch (...)
    {
        m_activeCallbacks.fetch_sub(1);
        throw;
    }
    m_activeCallbacks.fetch_sub(1);
}

bool SplitViewerCoreGatewayRuntime::onSessionFrame(uint64_t generation, const NetInterfaceFrame& value)
{
    m_activeCallbacks.fetch_add(1);
    bool accepted = true;
    try
    {
        accepted = !m_forward.load() || m_callbacks.frame(m_callbacks.context, generation, &value) != 0;
    }
    catch (...)
    {
        m_activeCallbacks.fetch_sub(1);
        throw;
    }
    m_activeCallbacks.fetch_sub(1);
    return accepted;
}

void SplitViewerCoreGatewayRuntime::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    m_ready.store(false);
    m_error.store(reason);
    m_detail.store(detail);
    m_activeCallbacks.fetch_add(1);
    try
    {
        if (m_forward.load())
        {
            m_callbacks.closed(m_callbacks.context, generation, reason, detail);
        }
    }
    catch (...)
    {
        m_activeCallbacks.fetch_sub(1);
        throw;
    }
    m_activeCallbacks.fetch_sub(1);
}

void SplitViewerCoreGatewayRuntime::stopForwarding()
{
    m_forward.store(false);
    while (m_activeCallbacks.load() != 0)
    {
        CSystem::sleepPrecise(1);
    }
}
