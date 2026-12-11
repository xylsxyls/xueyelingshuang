#include "ClientReceive.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <chrono>
#include <cstdio>
#include <thread>

ClientReceive::ClientReceive(const LoadIdentity& loadIdentity, const Dispatch& dispatch, const StatusChanged& changed) :
m_dispatch(dispatch), m_loadIdentity(loadIdentity), m_changed(changed), m_status(Starting), m_statusCode(NI_OK),
m_options(), m_client(nullptr), m_commands(false), m_registered(0), m_stop(false),
m_session(0), m_pending(0), m_superseded(false), m_unposted(false), m_reconnect(false), m_haveCommand(false), m_current()
{
    NetWorkClientOptions& network = m_options.m_network;
    network.structSize = sizeof(network);
    network.version = 1;
    network.platform = 1;
    network.capabilities = 7;
    network.maxRequests = 32;
    network.maxChunk = 65536;
    network.handshakeTimeoutMs = 5000;
    network.tls.handshakeTimeoutMs = 5000;
}

void ClientReceive::report(Status status, int32_t code)
{
    if (status == m_status && code == m_statusCode) { return; }
    m_status = status;
    m_statusCode = code;
    if (m_changed) { m_changed(status, code); }
}

bool ClientReceive::submit(uint32_t type, bool stopFirst)
{
    DtwsCommand command = { generation(), type, stopFirst };
    if (command.generation && !m_stop.load() && type >= DTWS_STOP && type <= DTWS_CONFIRM &&
        m_commands.tryPush(command, true, false) == LockFreeQueueSuccess)
    {
        return true;
    }
    std::fprintf(stderr, "Dtws command %u was not queued\n", type);
    return false;
}

uint64_t ClientReceive::generation() const
{
    return m_registered.load();
}

void ClientReceive::publishRegistration(uint64_t generation)
{
    const uint64_t previous = m_registered.exchange(generation);
    if ((previous == 0) != (generation == 0))
    {
        report(generation ? Connected : Connecting);
    }
}

void ClientReceive::onSessionReady(uint64_t generation, uint32_t, uint32_t)
{
    m_session = generation;
    m_superseded = false;
}

void ClientReceive::onSessionClosed(uint64_t, int32_t, int32_t)
{
    publishRegistration(0);
    m_session = 0;
    m_pending = 0;
    m_unposted = false;
    m_haveCommand = false;
}

void ClientReceive::onSessionResult(uint64_t generation, uint64_t id, uint32_t product,
    uint32_t type, uint32_t status, const uint8_t*, uint32_t)
{
    if (generation != m_session || id != m_pending || product != PROJECT_DTWS_GATEWAY)
    {
        return;
    }
    m_pending = 0;
    m_unposted = false;
    m_haveCommand = false;
    if (type == DTWS_REGISTER && status == NI_RPC_SUCCESS)
    {
        publishRegistration(generation);
    }
    else if (status != NI_RPC_SUCCESS)
    {
        std::fprintf(stderr, "Dtws request %u ended with status %u\n", type, status);
        if (type == DTWS_REGISTER)
        {
            m_reconnect = true;
        }
        else if (status == NI_RPC_UNAUTHORIZED)
        {
            // A newer endpoint owns this computer name until this session ends.
            m_superseded = true;
        }
        if (m_reconnect || m_superseded)
        {
            publishRegistration(0);
        }
    }
}

bool ClientReceive::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    if (!m_stop.load() && generation != 0 && generation == m_registered.load() && frame.m_kind == NI_EVENT &&
        frame.m_productId == PROJECT_DTWS_GATEWAY && frame.m_messageType >= DTWS_STOP &&
        frame.m_messageType <= DTWS_CONFIRM && (frame.m_payloadSize == 0 ||
        (frame.m_payloadSize == 1 && frame.m_payload && frame.m_payload[0] == 1)))
    {
        m_dispatch(generation, frame.m_messageType, frame.m_payloadSize == 1);
    }
    return true;
}

void ClientReceive::submitNext()
{
    if (!m_session || m_reconnect || m_superseded || (m_pending && !m_unposted))
    {
        return;
    }
    uint32_t type = DTWS_REGISTER;
    const uint8_t one = 1;
    const uint8_t* body = reinterpret_cast<const uint8_t*>(m_name.data());
    uint32_t size = static_cast<uint32_t>(m_name.size());
    if (generation())
    {
        if (!m_haveCommand)
        {
            if (!m_commands.pop(&m_current) || m_current.generation != m_session)
            {
                return;
            }
            m_haveCommand = true;
        }
        type = m_current.type;
        body = &one;
        size = m_current.stopFirst ? 1 : 0;
    }
    NetSender& sender = NetSender::instance();
    if (!m_pending)
    {
        const int32_t result = sender.beginRequest(m_client, PROJECT_DTWS_GATEWAY, type, 5000, m_pending);
        if (result != NI_OK)
        {
            m_reconnect = result != NI_LIMIT_EXCEEDED;
            return;
        }
        m_unposted = true;
    }
    const int32_t result = sender.postRequest(m_client, m_pending, body, size);
    if (result == NI_LIMIT_EXCEEDED)
    {
        // This reservation has not been accepted. Its original deadline still applies.
        return;
    }
    m_haveCommand = false;
    m_unposted = false;
    if (result != NI_OK)
    {
        m_reconnect = true;
        sender.cancelRequest(m_client, m_pending);
    }
}

void ClientReceive::doTask()
{
    NetExecution execution;
    NetSenderExecutionScope scope(execution);
    NetSender& sender = NetSender::instance();
    bool started = false;
    bool running = false;
    bool queueReady = false;
    bool haveIdentity = false;
    unsigned startDelay = 1;
    auto retry = std::chrono::steady_clock::now();
    const auto startFailed = [&](int32_t code) {
        started = false;
        if (running) { sender.closeGateway(m_client); }
        publishRegistration(0);
        report(StartFailed, code);
        retry = std::chrono::steady_clock::now() + std::chrono::seconds(startDelay);
        if (startDelay < 16) { startDelay *= 2; }
    };
    while (!m_stop.load() && execution.status() == NI_OK)
    {
        execution.begin();
        if (!started && !running && std::chrono::steady_clock::now() >= retry)
        {
            const int32_t result = sender.controlGateway(NET_SENDER_GATEWAY_START);
            if (result == NI_OK) { started = true; }
            else { startFailed(result); }
        }
        const int32_t control = sender.pollGatewayControl();
        if (control < NI_OK && started)
        {
            startFailed(control);
        }
        if (started && control == NI_OK && !running && std::chrono::steady_clock::now() >= retry)
        {
            startDelay = 1;
            retry = std::chrono::steady_clock::now() + std::chrono::seconds(1);
            if (!queueReady)
            {
                LockFreeQueuePoolConfig pool;
                pool.initialCapacity = 256;
                pool.maximumCapacity = 256;
                pool.maximumProducers = 8;
                queueReady = m_commands.configurePool(pool) == LockFreeQueueSuccess && m_commands.tryInit() == LockFreeQueueSuccess;
                if (!queueReady) { report(QueueUnavailable); continue; }
            }
            if (!haveIdentity)
            {
                haveIdentity = m_loadIdentity(m_name, m_options.m_network.device) && !m_name.empty() &&
                    m_name.size() <= 255 && m_name.find(char(0)) == std::string::npos;
                if (!haveIdentity) { report(IdentityUnavailable); continue; }
            }
            m_reconnect = false;
            int32_t result = m_client ? NI_OK : sender.createClient(m_client);
            if (result == NI_OK)
            {
                result = sender.prepareGatewayWithMemoryProfile(m_client);
            }
            if (result == NI_OK)
            {
                result = sender.connectServiceGateway(m_client, PROJECT_DTWS_GATEWAY, m_options, this);
            }
            running = result == NI_OK;
            report(running ? Connecting : ConnectionFailed, result);
            if (!running) { started = false; }
        }
        if (running)
        {
            int32_t result = sender.pollGateway(m_client);
            if (result == NI_READY)
            {
                if (started && sender.gatewayReady(m_client))
                {
                    submitNext();
                }
                if (m_reconnect)
                {
                    sender.closeGateway(m_client);
                }
            }
            else
            {
                onSessionClosed(0, result, 0);
                running = false;
                if (started)
                {
                    started = false;
                    report(ConnectionFailed, result);
                    retry = std::chrono::steady_clock::now() + std::chrono::seconds(1);
                }
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(execution.remainingWaitMs(running ? 2 : 25)));
    }
    publishRegistration(0);
    if (execution.status() < NI_OK) { report(ConnectionFailed, execution.status()); }
    if (m_client)
    {
        sender.closeGateway(m_client);
        while (sender.pollGateway(m_client) != NI_OK || sender.destroyClient(m_client) != NI_OK)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    // Only release this process's ticket. The resident Guard and Manager keep running.
    int32_t detached = NI_OK;
    do
    {
        detached = sender.controlGateway(NET_SENDER_GATEWAY_DETACH);
        if (detached != NI_OK)
        {
            std::fprintf(stderr, "Dtws detach failed (%d)\n", detached);
            sender.pollGatewayControl();
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    } while (detached == NI_LIMIT_EXCEEDED);
    while (sender.pollGatewayControl() != NI_OK)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void ClientReceive::stopTask()
{
    m_stop.store(true);
}
