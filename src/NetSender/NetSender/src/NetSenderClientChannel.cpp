#include "NetSenderMacro.h"
#include "NetSenderClientChannel.h"
#include "NetSenderGatewayLaunch.h"
#include "CSystem/CSystemAPI.h"
#include <algorithm>

NetSenderClientChannel::NetSenderClientChannel(NetSenderLocalInbox& inbox, int32_t gatewayPid) :
NetSenderClientChannel(inbox, gatewayPid, NetSenderDesktopConfig())
{

}

NetSenderClientChannel::NetSenderClientChannel(NetSenderLocalInbox& inbox, int32_t gatewayPid, const NetSenderDesktopConfig& config) :
NetSenderClientChannel(inbox, gatewayPid, config, false)
{

}

NetSenderClientChannel::NetSenderClientChannel(NetSenderLocalInbox& inbox, int32_t gatewayPid,
    const NetSenderDesktopConfig& config, bool sessionHeartbeat) :
m_config(config),
m_inbox(&inbox),
m_local(nullptr),
m_listener(nullptr),
m_pid(gatewayPid),
m_peer(0),
m_localPeer(0),
m_closed(true),
m_sessionHeartbeat(sessionHeartbeat),
m_automatic(gatewayPid == 0), m_polling(false), m_closing(false), m_closeReason(NI_OK), m_connectDeadline(0)
{

}

NetSenderClientChannel::~NetSenderClientChannel()
{
    shutdown();
    delete m_local;
}

int32_t NetSenderClientChannel::Entropy(void* context, uint8_t* output, uint32_t size)
{
    (void)context;
    return CSystem::secureRandomBytes(output, size) ? 0 : -1;
}

int32_t NetSenderClientChannel::configureConnectionPools(const NetConnectionPoolConfig& config)
{
    if (!m_closed)
    {
        return NI_INVALID_STATE;
    }
    if (!config.validCodecSettings())
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        std::unique_ptr<NetConnectionPoolConfig> copy(new NetConnectionPoolConfig(config));
        m_connectionPools.swap(copy);
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t NetSenderClientChannel::connect(const char* address, uint32_t port, const NetInterfaceTlsOptions& options,
                                        NetTransportListener* listener, uint64_t& peer)
{
    peer = 0;
    if (!m_closed || m_polling || (m_local && m_local->polling()))
    {
        return NI_INVALID_STATE;
    }
    if (m_peer == UINT64_MAX)
    {
        return NI_LIMIT_EXCEEDED;
    }
    if (address == nullptr || address[0] == 0 || port == 0 || port > 65535 ||
        listener == nullptr || m_pid < 0 || options.server != 0)
    {
        return NI_INVALID_ARGUMENT;
    }
    const uint64_t started = NetInterface::monotonicMilliseconds();
    const uint64_t duration = options.handshakeTimeoutMs == 0 ? 10000 : options.handshakeTimeoutMs;
    const uint64_t deadline = started > UINT64_MAX - duration ? UINT64_MAX : started + duration;
    try
    {
        std::unique_ptr<NetSenderLocal> local(new NetSenderLocal(*m_inbox));
        delete m_local;
        m_local = nullptr;
        if (m_connectionPools)
        {
            const int32_t configured = local->configureConnectionPools(*m_connectionPools);
            if (configured != NI_OK)
            {
                return configured;
            }
        }
        if (m_config.m_configureDirect != nullptr)
        {
            const int32_t configured = m_config.m_configureDirect(m_config.m_context, *local);
            if (configured != NI_OK)
            {
                return configured < NI_OK ? configured : NI_INVALID_STATE;
            }
        }
        if (m_sessionHeartbeat)
        {
            const int32_t configured = local->configureListenerHeartbeat(true);
            if (configured != NI_OK)
            {
                return configured;
            }
        }
        auto tls = options;
        if (tls.entropy == nullptr)
        {
            tls.entropy = &Entropy;
            tls.entropyContext = nullptr;
        }
        m_localPeer = 0;
        m_permit.reset();
        const int32_t result = local->prepareConnect(tls, this);
        if (result != NI_OK) { return result; }
        if (NetInterface::monotonicMilliseconds() >= deadline) { return NI_TIMEOUT; }
        if (m_automatic)
        {
            m_pid = 0;
            const int32_t acquired = NetSenderGatewayLaunch::acquire(m_permit);
            if (acquired != NI_OK) { return acquired; }
        }
        else
        {
            const int32_t connected = local->connectPrepared(m_pid, m_localPeer);
            if (connected != NI_OK) { return connected; }
        }
        if (NetInterface::monotonicMilliseconds() >= deadline) { return NI_TIMEOUT; }
        m_local = local.release();
        m_closed = false;
        m_closing = false;
        m_closeReason = NI_OK;
        m_connectDeadline = deadline;
        m_listener = listener;
        peer = ++m_peer;
        NetExecution::progress();
        return NI_OK;
    }
    catch (const std::bad_alloc&)
    {
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

bool NetSenderClientChannel::poll()
{
    if (m_closed || !m_local) { return false; }
    if (m_polling) { return true; }
    m_polling = true;
    try
    {
        uint64_t now = NetInterface::monotonicMilliseconds();
        if (!m_closing && m_connectDeadline != 0 && now >= m_connectDeadline)
        {
            close(m_peer, NI_TIMEOUT);
        }
        if (!m_closing && m_localPeer == 0)
        {
            NetSenderGatewayLaunch::advance();
            uint32_t pid = 0;
            const int32_t result = m_permit ? m_permit->ready(pid) : NI_INVALID_STATE;
            now = NetInterface::monotonicMilliseconds();
            if (now >= m_connectDeadline) { close(m_peer, NI_TIMEOUT); }
            else if (result == NI_OK && pid != 0 && pid <= INT32_MAX)
            {
                m_pid = static_cast<int32_t>(pid);
                const int32_t connected = m_local->connectPrepared(m_pid, m_localPeer);
                if (connected != NI_OK) { close(m_peer, connected); }
                else if (NetInterface::monotonicMilliseconds() >= m_connectDeadline) { close(m_peer, NI_TIMEOUT); }
            }
            else if (result != NI_READY) { close(m_peer, result == NI_OK ? NI_INVALID_STATE : result); }
            else { NetExecution::deadline((std::min)(m_connectDeadline, now + 1), now); }
        }
        if (m_closing && m_localPeer == 0)
        {
            m_local->shutdown();
            finishClosed(m_closeReason);
        }
        else if (m_localPeer != 0)
        {
            if (m_connectDeadline != 0) { NetExecution::deadline(m_connectDeadline, now); }
            if (!m_local->poll() && !m_closed) { finishClosed(m_closing ? m_closeReason : NI_INVALID_STATE); }
        }
    }
    catch (...)
    {
        close(m_peer, NI_INVALID_STATE);
        m_local->shutdown();
        finishClosed(m_closeReason);
    }
    m_polling = false;
    return !m_closed;
}

int32_t NetSenderClientChannel::send(uint64_t peer, const NetInterfaceFrame& frame)
{
    return !m_closed && !m_closing && m_localPeer != 0 && peer == m_peer ? m_local->send(m_localPeer, frame) : NI_INVALID_STATE;
}

int32_t NetSenderClientChannel::configureCompression(uint64_t peer, const uint32_t* types, uint32_t count, bool negotiated)
{
    return !m_closed && !m_closing && m_localPeer != 0 && peer == m_peer ? m_local->configureCompression(m_localPeer, types, count, negotiated) : NI_INVALID_STATE;
}

int32_t NetSenderClientChannel::configureCompact(uint64_t peer, bool enabled)
{
    return !m_closed && !m_closing && m_localPeer != 0 && peer == m_peer ? m_local->configureCompact(m_localPeer, enabled) : NI_INVALID_STATE;
}

void NetSenderClientChannel::close(uint64_t peer, int32_t reason)
{
    if (!m_closed && !m_closing && peer == m_peer)
    {
        m_closing = true;
        m_closeReason = reason;
        m_connectDeadline = 0;
        if (m_localPeer != 0) { m_local->close(m_localPeer, reason); }
        NetExecution::progress();
    }
}

void NetSenderClientChannel::shutdown()
{
    if (m_local)
    {
        if (!m_closed && m_localPeer == 0)
        {
            if (!m_closing) { m_closeReason = NI_CANCELLED; m_closing = true; }
            m_local->shutdown();
            const bool polling = m_polling;
            m_polling = true;
            finishClosed(m_closeReason);
            m_polling = polling;
        }
        else { m_local->shutdown(); }
    }
}

void NetSenderClientChannel::onLocalReady(uint64_t peer, int32_t pid)
{
    if (m_listener == nullptr || peer != m_localPeer || pid != m_pid)
    {
        m_local->close(peer, NI_PROTOCOL_ERROR);
        return;
    }
    if (m_closing || (m_connectDeadline != 0 && NetInterface::monotonicMilliseconds() >= m_connectDeadline))
    {
        close(m_peer, NI_TIMEOUT);
        return;
    }
    m_connectDeadline = 0;
    m_permit.reset();
    m_listener->onReady(m_peer);
}

bool NetSenderClientChannel::onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    return m_listener == nullptr || m_closed || peer != m_localPeer ? true : m_listener->onFrame(m_peer, frame);
}

void NetSenderClientChannel::onLocalClosed(uint64_t peer, int32_t reason)
{
    if (m_closed || peer != m_localPeer)
    {
        return;
    }
    finishClosed(m_closing ? m_closeReason : reason);
}

void NetSenderClientChannel::finishClosed(int32_t reason)
{
    if (m_closed) { return; }
    m_closed = true;
    m_connectDeadline = 0;
    m_permit.reset();
    NetTransportListener* listener = m_listener;
    m_listener = nullptr;
    if (listener != nullptr)
    {
        try { listener->onClosed(m_peer, reason, 0); }
        catch (...) { /* 本代已封闭；与实际Local回收路径相同，不让监听者异常穿过析构。 */ }
    }
}

int32_t NetSenderClientChannel::outputState(uint64_t peer) const
{
    return !m_closed && !m_closing && m_localPeer != 0 && peer == m_peer ? m_local->outputState(m_localPeer) : NI_INVALID_STATE;
}