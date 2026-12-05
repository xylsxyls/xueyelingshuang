#include "NetSenderMacro.h"
#include "NetSenderGatewayTransport.h"
#include "NetSenderGatewayLaunch.h"
#include "CSystem/CSystemAPI.h"
#include <algorithm>
#include <new>

NetSenderGatewayTransportFactory::NetSenderGatewayTransportFactory(NetSenderLocalInbox& inbox, int32_t pid) :
NetSenderGatewayTransportFactory(inbox, pid, NetSenderDesktopConfig())
{
}

NetSenderGatewayTransportFactory::NetSenderGatewayTransportFactory(NetSenderLocalInbox& inbox, int32_t pid,
    const NetSenderDesktopConfig& config) : m_config(config), m_inbox(&inbox), m_pid(pid), m_prepared(NI_READY)
{
}

int32_t NetSenderGatewayTransportFactory::prepareGateway()
{
    if (m_prepared == NI_READY)
    {
        m_prepared = m_pid < 0 ? NI_INVALID_ARGUMENT : m_pid != 0 ? NI_OK : NetSenderGatewayLaunch::acquire(m_permit);
    }
    return m_prepared;
}

NetGatewayTransport* NetSenderGatewayTransportFactory::create()
{
    const int32_t prepared = prepareGateway();
    return new NetSenderGatewayTransport(*m_inbox, m_pid, m_config, m_permit, prepared);
}

NetSenderGatewayTransport::NetSenderGatewayTransport(NetSenderLocalInbox& inbox, int32_t pid) :
NetSenderGatewayTransport(inbox, pid, NetSenderDesktopConfig())
{
}

NetSenderGatewayTransport::NetSenderGatewayTransport(NetSenderLocalInbox& inbox, int32_t pid,
    const NetSenderDesktopConfig& config) :
NetSenderGatewayTransport(inbox, pid, config, std::shared_ptr<NetSenderGatewayPermit>(), NI_READY)
{
}

NetSenderGatewayTransport::NetSenderGatewayTransport(NetSenderLocalInbox& inbox, int32_t pid,
    const NetSenderDesktopConfig& config, const std::shared_ptr<NetSenderGatewayPermit>& permit, int32_t prepared) :
m_config(config), m_link(inbox), m_pid(pid), m_permit(permit), m_prepared(prepared),
m_listener(nullptr), m_peer(0), m_connectDeadline(0), m_running(false), m_used(false), m_stopping(false), m_polling(false)
{
}

NetSenderGatewayTransport::~NetSenderGatewayTransport()
{
    shutdown();
}

int32_t NetSenderGatewayTransport::connect(const char* address, uint32_t port, const NetInterfaceLinkOptions& options,
    NetLinkTransportListener* listener, uint64_t& peer)
{
    (void)address;
    (void)port;
    peer = 0;
    if (m_used || m_polling) { return NI_INVALID_STATE; }
    if (m_pid < 0 || listener == nullptr) { return NI_INVALID_ARGUMENT; }
    if (m_prepared < NI_OK) { return m_prepared; }
    const uint64_t started = NetInterface::monotonicMilliseconds();
    const uint64_t duration = options.m_tls.handshakeTimeoutMs == 0 ? 10000 : options.m_tls.handshakeTimeoutMs;
    const uint64_t deadline = started > UINT64_MAX - duration ? UINT64_MAX : started + duration;
    try
    {
        if (m_config.m_configureService != nullptr)
        {
            const int32_t configured = m_config.m_configureService(m_config.m_context, m_link);
            if (configured != NI_OK) { return configured < NI_OK ? configured : NI_INVALID_STATE; }
        }
        const int32_t prepared = m_link.prepareConnect(options, this);
        if (prepared != NI_OK) { return prepared; }
        m_used = true;
        if (NetInterface::monotonicMilliseconds() >= deadline) { m_link.shutdown(); return NI_TIMEOUT; }
        if (m_pid == 0)
        {
            if (m_prepared == NI_READY) { m_prepared = NetSenderGatewayLaunch::acquire(m_permit); }
            if (m_prepared != NI_OK || !m_permit)
            {
                m_link.shutdown();
                return m_prepared != NI_OK ? m_prepared : NI_INVALID_STATE;
            }
        }
        else
        {
            const int32_t connected = m_link.connectPrepared(m_pid, m_peer);
            if (connected != NI_OK) { m_link.shutdown(); return connected; }
        }
        if (NetInterface::monotonicMilliseconds() >= deadline) { m_link.shutdown(); return NI_TIMEOUT; }
        m_listener = listener;
        m_running = true;
        m_connectDeadline = deadline;
        peer = 1;
        NetExecution::progress();
        return NI_OK;
    }
    catch (const std::bad_alloc&)
    {
        m_link.shutdown();
        m_used = true;
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        m_link.shutdown();
        m_used = true;
        return NI_INVALID_STATE;
    }
}

bool NetSenderGatewayTransport::poll()
{
    if (!m_running) { return false; }
    if (m_polling) { return true; }
    m_polling = true;
    try
    {
        uint64_t now = NetInterface::monotonicMilliseconds();
        if (m_connectDeadline != 0 && now >= m_connectDeadline) { finishClosed(NI_TIMEOUT); }
        if (m_running && m_peer == 0)
        {
            NetSenderGatewayLaunch::advance();
            uint32_t pid = 0;
            const int32_t ready = m_permit ? m_permit->ready(pid) : NI_INVALID_STATE;
            now = NetInterface::monotonicMilliseconds();
            if (now >= m_connectDeadline) { finishClosed(NI_TIMEOUT); }
            else if (ready == NI_OK && pid != 0 && pid <= INT32_MAX)
            {
                const int32_t connected = m_link.connectPrepared(static_cast<int32_t>(pid), m_peer);
                if (connected != NI_OK) { finishClosed(connected); }
                else if (NetInterface::monotonicMilliseconds() >= m_connectDeadline) { finishClosed(NI_TIMEOUT); }
            }
            else if (ready != NI_READY) { finishClosed(ready == NI_OK ? NI_INVALID_STATE : ready); }
            else { NetExecution::deadline((std::min)(m_connectDeadline, now + 1), now); }
        }
        if (m_running && m_peer != 0)
        {
            if (m_connectDeadline != 0) { NetExecution::deadline(m_connectDeadline, now); }
            if (!m_link.poll() && m_running) { finishClosed(NI_INVALID_STATE); }
        }
    }
    catch (...) { finishClosed(NI_INVALID_STATE); }
    m_polling = false;
    return m_running;
}

int32_t NetSenderGatewayTransport::sendControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    return m_running && !m_stopping && peer == 1 && m_peer != 0 ? m_link.sendControl(m_peer, frame) : NI_INVALID_STATE;
}

int32_t NetSenderGatewayTransport::sendRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    return m_running && !m_stopping && peer == 1 && m_peer != 0 ? m_link.sendRecord(m_peer, record) : NI_INVALID_STATE;
}

void NetSenderGatewayTransport::finishClosed(int32_t reason)
{
    if (!m_running) { return; }
    m_running = false;
    m_connectDeadline = 0;
    NetLinkTransportListener* listener = m_listener;
    m_listener = nullptr;
    m_link.shutdown();
    if (listener != nullptr)
    {
        try { listener->onLinkClosed(1, reason); }
        catch (...) { /* 资源已收敛，回调故障不能重发终态或穿过运输析构。 */ }
    }
}

void NetSenderGatewayTransport::shutdown()
{
    m_used = true;
    m_stopping = true;
    if (m_running && m_peer == 0) { finishClosed(NI_CANCELLED); }
    else { m_link.shutdown(); }
}

int32_t NetSenderGatewayTransport::outputState(uint64_t peer) const
{
    return m_running && !m_stopping && peer == 1 && m_peer != 0 ? m_link.outputState(m_peer) : NI_INVALID_STATE;
}

void NetSenderGatewayTransport::onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity)
{
    if (!m_running || m_stopping || peer != m_peer || m_listener == nullptr) { return; }
    if (m_connectDeadline != 0 && NetInterface::monotonicMilliseconds() >= m_connectDeadline)
    {
        m_link.close(peer, NI_TIMEOUT);
        return;
    }
    m_connectDeadline = 0;
    m_listener->onLinkReady(1, identity);
}

bool NetSenderGatewayTransport::onLinkControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    return !m_running || m_stopping || peer != m_peer || m_listener == nullptr ? true : m_listener->onLinkControl(1, frame);
}

bool NetSenderGatewayTransport::onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    return !m_running || m_stopping || peer != m_peer || m_listener == nullptr ? true : m_listener->onLinkRecord(1, record);
}

void NetSenderGatewayTransport::onLinkClosed(uint64_t peer, int32_t reason)
{
    if (peer == m_peer) { finishClosed(m_stopping ? NI_CANCELLED : reason); }
}