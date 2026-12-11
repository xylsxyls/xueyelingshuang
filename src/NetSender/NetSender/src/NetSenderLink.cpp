#include "NetSenderLink.h"
#include "NetSenderMacro.h"
#include "NetSenderLinkState.h"

#include "CSystem/CSystemAPI.h"

NetSenderLink::NetSenderLink(NetSenderLocalInbox& inbox) : m_state(new NetSenderLinkState(inbox)), m_prepared(false)
{

}

NetSenderLink::~NetSenderLink()
{
    shutdown();
    delete m_state;
}

int32_t NetSenderLink::configurePeerPool(const LockFreeHashMapPoolConfig& config)
{
    if (m_state->m_started || m_state->m_stopping) { return NI_INVALID_STATE; }
    try
    {
        std::unique_ptr<NetObjectPool<NetSenderLinkPeer>> pool(new NetObjectPool<NetSenderLinkPeer>(config));
        if (pool->status() != NI_OK) { return pool->status(); }
        m_state->m_peerPool.swap(pool);
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t NetSenderLink::configureRawPolicy(const NetSenderLocalPolicy& policy)
{
    if (m_state->m_started || m_state->m_stopping)
    {
        return NI_INVALID_STATE;
    }
    return m_state->m_raw.configurePolicy(policy);
}

int32_t NetSenderLink::configureRawPeerPool(const LockFreeHashMapPoolConfig& config)
{
    if (m_state->m_started || m_state->m_stopping)
    {
        return NI_INVALID_STATE;
    }
    return m_state->m_raw.configurePeerPool(config);
}

int32_t NetSenderLink::configureRawOutputPool(const NetBufferPoolConfig& config)
{
    if (m_state->m_started || m_state->m_stopping)
    {
        return NI_INVALID_STATE;
    }
    return m_state->m_raw.configureOutputPool(config);
}

int32_t NetSenderLink::configureRawProducers(const LockFreeMapConfig& config)
{
    if (m_state->m_started || m_state->m_stopping)
    {
        return NI_INVALID_STATE;
    }
    return m_state->m_raw.configureProducers(config);
}

int32_t NetSenderLink::configureLinkPools(const NetInterfaceLinkPools& pools)
{
    if (m_state->m_started || m_state->m_stopping)
    {
        return NI_INVALID_STATE;
    }
    if (pools.m_controlStepBudget == 0 || pools.m_pingIntervalMs == 0 || pools.m_pongTimeoutMs == 0 ||
        pools.m_drainTimeoutMs == 0 || !pools.m_controlConnection.validCodecSettings())
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        std::unique_ptr<NetInterfaceLinkPools> copy(new NetInterfaceLinkPools(pools));
        m_state->m_linkPools.swap(copy);
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t NetSenderLink::configurePoll(uint32_t steps, uint32_t backpressureMs)
{
    if (m_state->m_started || m_state->m_stopping)
    {
        return NI_INVALID_STATE;
    }
    if (steps == 0 || backpressureMs == 0)
    {
        return NI_INVALID_ARGUMENT;
    }
    m_state->m_steps = steps;
    m_state->m_backpressureMs = backpressureMs;
    return NI_OK;
}

int32_t NetSenderLink::configureRawIpcOptions(const NetSenderIpcOptions& options)
{
    if (m_state->m_started || m_state->m_stopping)
    {
        return NI_INVALID_STATE;
    }
    return m_state->m_raw.configureIpcOptions(options);
}

int32_t NetSenderLink::listen(const NetInterfaceLinkOptions& options, NetLinkTransportListener* listener, uint32_t maximum)
{
    if (maximum == 0 || options.m_tls.server != 1)
    {
        return NI_INVALID_ARGUMENT;
    }
    const int32_t configured = m_state->configure(options, listener);
    if (configured != NI_OK)
    {
        return configured;
    }
    int32_t result;
    try
    {
        result = m_state->m_raw.listenRaw(m_state->m_options.m_tls.entropy, m_state->m_options.m_tls.entropyContext, m_state, maximum);
    }
    catch (...)
    {
        result = NI_NO_MEMORY;
    }
    if (result != NI_OK)
    {
        m_state->wipePrivateKey();
    }
    return result;
}

int32_t NetSenderLink::connect(int32_t pid, const NetInterfaceLinkOptions& options, NetLinkTransportListener* listener, uint64_t& peer)
{
    peer = 0;
    if (pid <= 0 || static_cast<uint32_t>(pid) == CSystem::currentProcessPid()) { return NI_INVALID_ARGUMENT; }
    const int32_t configured = prepareConnect(options, listener);
    return configured != NI_OK ? configured : connectPrepared(pid, peer);
}

int32_t NetSenderLink::prepareConnect(const NetInterfaceLinkOptions& options, NetLinkTransportListener* listener)
{
    if (m_state->m_started || m_state->m_stopping) { return NI_INVALID_STATE; }
    if (options.m_tls.server != 0) { return NI_INVALID_ARGUMENT; }
    const int32_t result = m_state->configure(options, listener);
    m_prepared = result == NI_OK;
    return result;
}

int32_t NetSenderLink::connectPrepared(int32_t pid, uint64_t& peer)
{
    peer = 0;
    if (!m_prepared || m_state->m_stopping) { return NI_INVALID_STATE; }
    if (pid <= 0 || static_cast<uint32_t>(pid) == CSystem::currentProcessPid()) { return NI_INVALID_ARGUMENT; }
    m_prepared = false;
    const int32_t result = m_state->connectPeer(pid, peer);
    m_state->wipePrivateKey();
    return result;
}

bool NetSenderLink::poll()
{
    if (m_state->m_polling) { return !m_state->m_stopping; }
    m_state->m_polling = true;
    const bool active = m_state->m_raw.poll();
    for (auto& entry : m_state->m_peers)
    {
        try { m_state->pump(entry.first, *entry.second); }
        catch (...) { m_state->close(entry.first, NI_NO_MEMORY); }
    }
    m_state->collectClosed();
    m_state->m_polling = false;
    if (m_state->m_stopping) { shutdown(); }
    return (active || !m_state->m_peers.empty()) && !m_state->m_stopping;
}

int32_t NetSenderLink::sendControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    auto found = m_state->m_peers.find(peer);
    if (m_state->m_stopping || found == m_state->m_peers.end() || found->second->m_closing || found->second->m_closed)
    {
        return NI_INVALID_STATE;
    }
    NetSenderLinkPeer& entry = *found->second;
    const bool closeEvent = frame.m_kind == NI_EVENT && frame.m_messageType == NI_GATEWAY_CHANNEL_CLOSE &&
        frame.m_productId == 0 && frame.m_requestId == 0 && frame.m_payload != nullptr && frame.m_payloadSize > 0 &&
        frame.m_payloadSize <= NET_INTERFACE_TUNNEL_PAYLOAD_LIMIT;
    if (closeEvent && entry.m_pendingRecords != 0 && entry.m_link.status() == NI_READY)
    {
        entry.m_waitingClose = true;
        return NI_LIMIT_EXCEEDED;
    }
    const int32_t sent = entry.m_link.sendControl(frame);
    if (closeEvent && sent == NI_OK)
    {
        entry.m_waitingClose = false;
    }
    return sent;
}

int32_t NetSenderLink::sendRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    auto found = m_state->m_peers.find(peer);
    if (m_state->m_stopping || found == m_state->m_peers.end() || found->second->m_closing || found->second->m_closed)
    {
        return NI_INVALID_STATE;
    }
    if (found->second->m_waitingClose)
    {
        return NI_LIMIT_EXCEEDED;
    }
    const int32_t accepted = found->second->m_link.sendRecord(record);
    if (accepted == NI_OK)
    {
        ++found->second->m_pendingRecords;
    }
    return accepted;
}

int32_t NetSenderLink::serviceGrant(uint64_t peer, std::string& certificate) const
{
    certificate.clear();
    auto found = m_state->m_peers.find(peer);
    if (m_state->m_stopping || found == m_state->m_peers.end() || found->second->m_closing) { return NI_INVALID_STATE; }
    const uint8_t* bytes = nullptr;
    uint32_t size = 0;
    const int32_t ready = found->second->m_link.serviceGrant(bytes, size);
    if (ready == NI_READY)
    {
        try
        {
            certificate.assign(reinterpret_cast<const char*>(bytes), size);
        }
        catch (...)
        {
            certificate.clear();
            return NI_NO_MEMORY;
        }
    }
    return ready;
}

void NetSenderLink::close(uint64_t peer, int32_t reason)
{
    m_state->close(peer, reason);
}

void NetSenderLink::shutdown()
{
    m_state->m_stopping = true;
    if (m_state->m_polling) { return; }
    m_state->m_polling = true;
    for (auto& entry : m_state->m_peers) { m_state->close(entry.first, 0); }
    m_state->m_raw.shutdown();
    m_state->collectClosed();
    m_state->wipePrivateKey();
    m_state->m_polling = false;
}

int32_t NetSenderLink::outputState(uint64_t peer) const
{
    const auto found = m_state->m_peers.find(peer);
    if (found == m_state->m_peers.end() || found->second->m_closing || found->second->m_closed) { return NI_INVALID_STATE; }
    const int32_t local = found->second->m_link.outputState();
    return local == NI_OK ? m_state->m_raw.outputState(peer) : local;
}