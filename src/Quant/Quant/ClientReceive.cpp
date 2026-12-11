#include "ClientReceive.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <QSettings>

ClientReceive::ClientReceive(const std::string& name) :
m_name(name), m_options(), m_client(nullptr), m_registered(0), m_stop(false),
m_session(0), m_pending(0), m_reconnect(false), m_commandGeneration(0), m_needsPost(false)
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

bool ClientReceive::loadDevice()
{
    QSettings settings(QSettings::defaultFormat(), QSettings::UserScope, "Quant", "Quant");
    QByteArray device = settings.value("gateway/device").toByteArray();
    if (device.size() != 16 || device == QByteArray(16, 0))
    {
        device.resize(16);
        if (NetSender::randomBytes(reinterpret_cast<uint8_t*>(device.data()), 16) != NI_OK)
            return false;
        settings.setValue("gateway/device", device);
        settings.sync();
    }
    if (settings.status() != QSettings::NoError) return false;
    std::memcpy(m_options.m_network.device, device.constData(), 16);
    return true;
}

bool ClientReceive::submitPrint()
{
    const uint64_t session = generation();
    return session && !m_stop.load() &&
        m_commands.tryPush(session, true, false) == LockFreeQueueSuccess;
}

uint64_t ClientReceive::generation() const
{
    return m_registered.load();
}

void ClientReceive::onSessionReady(uint64_t generation, uint32_t, uint32_t)
{
    m_session = generation;
}

void ClientReceive::onSessionClosed(uint64_t, int32_t, int32_t)
{
    m_registered.store(0);
    m_session = 0;
    m_pending = 0;
    m_commandGeneration = 0;
    m_needsPost = false;
}

void ClientReceive::onSessionResult(uint64_t generation, uint64_t id, uint32_t product,
    uint32_t type, uint32_t status, const uint8_t*, uint32_t)
{
    if (m_reconnect || m_stop.load() || generation != m_session || id != m_pending || product != PROJECT_QUANT_GATEWAY)
    {
        return;
    }
    m_pending = 0;
    m_needsPost = false;
    m_commandGeneration = 0;
    if (type == QUANT_REGISTER && status == NI_RPC_SUCCESS)
    {
        m_registered.store(generation);
    }
    else if (status != NI_RPC_SUCCESS)
    {
        std::fprintf(stderr, "Quant request %u ended with status %u\n", type, status);
        if (type == QUANT_REGISTER || status == NI_RPC_UNAUTHORIZED)
        {
            m_reconnect = true;
            m_registered.store(0);
        }
    }
}

bool ClientReceive::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    if (!m_stop.load() && generation == m_session && generation && frame.m_kind == NI_EVENT &&
        frame.m_productId == PROJECT_QUANT_GATEWAY && frame.m_messageType == QUANT_PRINT && frame.m_payloadSize == 0)
    {
        std::printf("buffer = %u\n", static_cast<unsigned>(QUANT_PRINT));
    }
    return true;
}

void ClientReceive::submitNext()
{
    if (!m_session || m_reconnect || (m_pending && !m_needsPost))
    {
        return;
    }
    const bool registered = generation() != 0;
    if (registered && !m_commandGeneration)
    {
        if (!m_commands.pop(&m_commandGeneration))
        {
            return;
        }
        if (m_commandGeneration != m_session)
        {
            m_commandGeneration = 0;
            return;
        }
    }
    NetSender& sender = NetSender::instance();
    if (!m_pending)
    {
        uint64_t id = 0;
        const int32_t result = sender.beginRequest(m_client, PROJECT_QUANT_GATEWAY,
            registered ? QUANT_PRINT : QUANT_REGISTER, 5000, id);
        if (result == NI_LIMIT_EXCEEDED)
        {
            return;
        }
        if (result != NI_OK)
        {
            m_reconnect = true;
            return;
        }
        m_pending = id;
        m_needsPost = true;
    }
    const int32_t result = sender.postRequest(m_client, m_pending,
        registered ? nullptr : reinterpret_cast<const uint8_t*>(m_name.data()),
        registered ? 0 : static_cast<uint32_t>(m_name.size()));
    if (result != NI_LIMIT_EXCEEDED)
    {
        m_needsPost = false;
        if (result != NI_OK)
        {
            sender.cancelRequest(m_client, m_pending);
            m_reconnect = true;
        }
    }
}

void ClientReceive::doTask()
{
    NetExecution execution;
    NetSenderExecutionScope scope(execution);
    NetSender& sender = NetSender::instance();
    bool startAccepted = false;
    bool configured = false;
    bool running = false;
    auto retry = std::chrono::steady_clock::now();
    unsigned startDelay = 1;
    const auto retryStart = [&](int32_t error) {
        std::fprintf(stderr, "Quant gateway START failed (%d), retry in %u s\n", error, startDelay);
        startAccepted = false;
        m_registered.store(0);
        if (running)
        {
            m_reconnect = true;
            sender.closeGateway(m_client);
        }
        retry = std::chrono::steady_clock::now() + std::chrono::seconds(startDelay);
        if (startDelay < 16) startDelay *= 2;
    };
    while (!m_stop.load() && execution.status() == NI_OK)
    {
        execution.begin();
        if (!startAccepted && !running && std::chrono::steady_clock::now() >= retry)
        {
            const int32_t result = sender.controlGateway(NET_SENDER_GATEWAY_START);
            if (result == NI_OK) startAccepted = true;
            else retryStart(result);
        }
        const int32_t control = sender.pollGatewayControl();
        if (control < NI_OK && startAccepted) retryStart(control);
        if (startAccepted && control == NI_OK && !running && std::chrono::steady_clock::now() >= retry)
        {
            m_reconnect = false;
            startDelay = 1;
            configured = configured || (!m_name.empty() && m_name.size() <= 255 && loadDevice());
            int32_t result = configured ? NI_OK : NI_INVALID_ARGUMENT;
            if (result == NI_OK && !m_client)
            {
                result = sender.createClient(m_client);
            }
            if (result == NI_OK)
            {
                result = sender.prepareGatewayWithMemoryProfile(m_client);
            }
            if (result == NI_OK)
            {
                // The default transport waits for this Guard ticket to report STARTED before opening IPC.
                result = sender.connectServiceGateway(m_client, PROJECT_QUANT_GATEWAY, m_options, this);
            }
            running = result == NI_OK;
            if (!running && configured) startAccepted = false;
            retry = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        }
        if (running)
        {
            int32_t result = sender.pollGateway(m_client);
            if (result == NI_READY)
            {
                if (startAccepted && !m_stop.load() && sender.gatewayReady(m_client))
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
                if (startAccepted)
                {
                    startAccepted = false;
                    retry = std::chrono::steady_clock::now() + std::chrono::seconds(1);
                }
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(execution.remainingWaitMs(running ? 2 : 25)));
    }
    m_registered.store(0);
    if (m_client)
    {
        sender.closeGateway(m_client);
        while (sender.pollGateway(m_client) != NI_OK || sender.destroyClient(m_client) != NI_OK)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    // Even a failed asynchronous START may already have bound a ticket.
    int32_t detached = sender.controlGateway(NET_SENDER_GATEWAY_DETACH);
    while (detached == NI_LIMIT_EXCEEDED || detached == NI_READY)
    {
        sender.pollGatewayControl();
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        detached = sender.controlGateway(NET_SENDER_GATEWAY_DETACH);
    }
    if (detached != NI_OK)
        std::fprintf(stderr, "Quant gateway detach failed (%d)\n", detached);
    while (sender.pollGatewayControl() != NI_OK)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void ClientReceive::stopTask()
{
    m_stop.store(true);
}
