#include "NetGatewayLocalServer.h"
#include "CSystem/CSystemAPI.h"
#include <algorithm>
#include <cstring>

NetGatewayServiceCredential::~NetGatewayServiceCredential()
{
    NetInterface::wipe(m_secret, sizeof(m_secret));
}

NetGatewayLocalServer::NetGatewayLocalServer() :
NetGatewayLocalServer(NetGatewayLegacyConfig(), NetGatewayReceiveConfig())
{

}

NetGatewayLocalServer::NetGatewayLocalServer(const NetGatewayLegacyConfig& config, const NetGatewayReceiveConfig& receive) :
m_receiveConfig(receive),
m_localPeers(config.m_localPeers),
m_localHandshakeMs(config.m_localHandshakeMs),
m_serviceAuthMs(config.m_serviceAuthMs),
m_configureLocal(config.m_configureLocal),
m_status(NI_OK),
m_local(m_inbox),
m_wrapCapacity(0),
m_gateway(new NetGatewayServer(this, nullptr, config.m_direct)),
m_receiving(false),
m_stopping(false)
{
    if (config.m_configureRouter)
    {
        m_status = config.m_configureRouter(*m_gateway);
        if (m_status > NI_OK)
        {
            m_status = NI_INVALID_STATE;
        }
    }
}

int32_t NetGatewayLocalServer::status() const
{
    return m_status;
}

NetGatewayLocalServer::~NetGatewayLocalServer()
{
    shutdown();
    // 接收回调仍借用收件箱；登记器短暂耗尽时必须等注销成功后才能释放成员。
    while (m_receiving)
    {
        CSystem::Sleep(1);
        shutdown();
    }
}

int32_t NetGatewayLocalServer::entropy(void* context, uint8_t* output, uint32_t size)
{
    (void)context;
    return NetTransport::randomBytes(output, size);
}

uint64_t NetGatewayLocalServer::now()
{
    return NetInterface::monotonicMilliseconds();
}

int32_t NetGatewayLocalServer::startLocal(const NetInterfaceTlsOptions& tls, const std::vector<NetGatewayServiceCredential>& credentials)
{
    if (m_status != NI_OK)
    {
        return m_status;
    }
    if (m_receiving || m_stopping || !m_credentials.empty() || credentials.empty() || credentials.size() > 32 ||
        m_localPeers == 0 || m_serviceAuthMs == 0 || !m_receiveConfig.valid())
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        std::map<uint32_t, NetGatewayServiceCredential> checked;
        for (const NetGatewayServiceCredential& credential : credentials)
        {
            if (NetInterfaceService::hello(credential.m_secret, 32, nullptr, 0) != NI_BUFFER_TOO_SMALL ||
                !checked.insert(std::make_pair(credential.m_product, credential)).second)
            {
                return NI_INVALID_ARGUMENT;
            }
        }
        NetInterfaceTlsOptions options = tls;
        if (m_localHandshakeMs != -1 && !options.setHandshakeTimeout(static_cast<uint32_t>(m_localHandshakeMs)))
        {
            return NI_INVALID_ARGUMENT;
        }
        if (options.entropy == nullptr)
        {
            options.entropy = &NetGatewayLocalServer::entropy;
            options.entropyContext = nullptr;
        }
        ProcessWork& work = NetSenderDesktopBackend::processWork();
        if (!work.canStartExclusiveReceive())
        {
            return NI_INVALID_STATE;
        }
        if (m_configureLocal)
        {
            const int32_t configured = m_configureLocal(m_inbox, m_local);
            if (configured != NI_OK)
            {
                return configured < 0 ? configured : NI_INVALID_STATE;
            }
        }
        if (m_configureLocal && !work.canStartExclusiveReceive())
        {
            return NI_INVALID_STATE;
        }
        if (!work.addProcessReceiveCallback(&m_inbox))
        {
            return NI_NO_MEMORY;
        }
        if (!m_receiveConfig.start())
        {
            m_local.shutdown();
            m_receiving = !work.uninitReceiveCallback(&m_inbox);
            return NI_INVALID_STATE;
        }
        m_receiving = true;
        // 接收器先就绪，再开放本地TLS；失败只回收本对象刚取得的资源。
        const int32_t opened = m_local.listen(options, this, m_localPeers);
        if (opened != NI_OK)
        {
            shutdown();
            return opened;
        }
        m_credentials.swap(checked);
        return NI_OK;
    }
    catch (...)
    {
        shutdown();
        return NI_NO_MEMORY;
    }
}

bool NetGatewayLocalServer::poll()
{
    if (m_stopping)
    {
        if (m_receiving)
        {
            shutdown();
        }
        return m_receiving;
    }
    if (m_receiving)
    {
        uint64_t current = 0;
        for (const auto& entry : m_peers)
        {
            if (entry.second.m_endpoint == 0)
            {
                // 仅在本轮还有未认证连接时读钟，所有待认证代次共享本次采样。
                if (current == 0)
                {
                    current = now();
                }
                NetExecution::deadline(entry.second.m_deadline, current);
                if (current >= entry.second.m_deadline)
                {
                    m_local.close(entry.first, NI_TIMEOUT);
                }
            }
        }
        if (!m_local.poll())
        {
            shutdown();
            return false;
        }
    }
    return m_gateway->poll();
}

void NetGatewayLocalServer::onLocalReady(uint64_t peer, int32_t pid)
{
    (void)pid;
    NetGatewayLocalPeer state = {};
    state.m_deadline = now() + m_serviceAuthMs;
    if (!m_peers.insert(std::make_pair(peer, state)).second)
    {
        m_local.close(peer, NI_PROTOCOL_ERROR);
    }
}

bool NetGatewayLocalServer::onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    const auto found = m_peers.find(peer);
    if (found == m_peers.end() || m_stopping)
    {
        m_local.close(peer, NI_INVALID_STATE);
        return true;
    }
    if (found->second.m_endpoint == 0)
    {
        const auto credential = m_credentials.find(frame.m_productId);
        uint32_t limit = 0;
        if (now() >= found->second.m_deadline)
        {
            m_local.close(peer, NI_TIMEOUT);
            return true;
        }
        if (credential == m_credentials.end() ||
            NetInterfaceService::authenticate(frame, credential->second.m_secret, limit) != NI_OK)
        {
            m_local.close(peer, NI_PROTOCOL_ERROR);
            return true;
        }
        uint64_t endpoint = 0;
        const int32_t added = m_gateway->addService(frame.m_productId, frame.m_productId == 0, limit, endpoint);
        if (added != NI_OK)
        {
            m_local.close(peer, added);
            return true;
        }
        found->second.m_endpoint = endpoint;
        m_routes.insert(std::make_pair(endpoint, peer));
        NetInterfaceFrame response = {};
        response.m_kind = NI_HELLO_REPLY;
        response.m_messageType = 3;
        response.m_productId = frame.m_productId;
        response.m_requestId = endpoint;
        const int32_t sent = m_local.send(peer, response);
        if (sent != NI_OK)
        {
            m_gateway->closeEndpoint(endpoint, sent);
        }
        return true;
    }
    const int32_t received = m_gateway->receiveService(found->second.m_endpoint, frame);
    if (received == NI_LIMIT_EXCEEDED && (frame.m_kind == NI_DATA || frame.m_kind == NI_DATA_ACK || frame.m_kind == NI_EVENT))
    {
        return false;
    }
    if (received != NI_OK)
    {
        m_local.close(peer, received);
    }
    return true;
}

void NetGatewayLocalServer::onLocalClosed(uint64_t peer, int32_t reason)
{
    const auto found = m_peers.find(peer);
    if (found != m_peers.end())
    {
        const uint64_t endpoint = found->second.m_endpoint;
        m_peers.erase(found);
        if (endpoint != 0)
        {
            m_routes.erase(endpoint);
            m_gateway->closeEndpoint(endpoint, reason);
        }
    }
}

int32_t NetGatewayLocalServer::send(uint64_t endpoint, const NetInterfaceFrame& frame, const NetGatewayOrigin& origin)
{
    const auto found = m_routes.find(endpoint);
    if (m_stopping || found == m_routes.end() || frame.m_payloadSize > NET_INTERFACE_DEFAULT_PAYLOAD_LIMIT)
    {
        return NI_NOT_FOUND;
    }
    const uint64_t peer = found->second;
    const uint32_t needed = frame.m_payloadSize + 32;
    // 从实例取走空闲区，直到运输已复制本帧。下层池回调即使重入也不会覆盖这次提交。
    std::unique_ptr<uint8_t[]> payload = std::move(m_wrapBuffer);
    uint32_t capacity = m_wrapCapacity;
    m_wrapCapacity = 0;
    int32_t result = NI_NO_MEMORY;
    uint32_t written = 0;
    try
    {
        if (needed > capacity)
        {
            const uint32_t maximum = NET_INTERFACE_DEFAULT_PAYLOAD_LIMIT + 32;
            const uint32_t grown = (std::max)(needed, (std::min)(capacity * 2, maximum));
            payload.reset(new uint8_t[grown]);
            capacity = grown;
        }
        uint32_t required = 0;
        result = NetInterfaceService::wrap(origin, frame.m_payload, frame.m_payloadSize, payload.get(), needed, required);
        if (result == NI_OK)
        {
            written = required;
            NetInterfaceFrame wrapped = frame;
            wrapped.m_payload = payload.get();
            wrapped.m_payloadSize = required;
            result = m_local.send(peer, wrapped);
        }
    }
    catch (...)
    {
        result = NI_NO_MEMORY;
    }
    if (written != 0) { NetInterface::wipe(payload.get(), written); }
    // 失败也归还可用缓冲。重入返回时保留较大的那一块，防止外层覆盖已经形成的新高水位。
    if (capacity > m_wrapCapacity)
    {
        m_wrapBuffer = std::move(payload);
        m_wrapCapacity = capacity;
    }
    return result;
}

void NetGatewayLocalServer::close(uint64_t endpoint)
{
    const auto found = m_routes.find(endpoint);
    if (found != m_routes.end())
    {
        m_local.close(found->second, NI_CANCELLED);
    }
}

void NetGatewayLocalServer::shutdown()
{
    if (!m_stopping)
    {
        m_stopping = true;
        m_gateway->shutdown();
        m_local.shutdown();
    }
    if (m_receiving)
    {
        m_receiving = !NetSenderDesktopBackend::processWork().uninitReceiveCallback(&m_inbox);
    }
}

NetGatewayServer& NetGatewayLocalServer::gateway()
{
    return *m_gateway;
}

uint32_t NetGatewayLocalServer::serviceCount() const
{
    return static_cast<uint32_t>(m_routes.size());
}