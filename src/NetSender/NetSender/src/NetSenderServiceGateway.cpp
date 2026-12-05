#include "NetSenderServerLease.h"
#include "NetSenderServiceGateway.h"
#include "NetSenderServiceGatewayHelper.h"
#include "NetSenderMacro.h"
#include "CSystem/CSystemAPI.h"
#include "NetSenderServiceGatewayState.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "NetSenderServiceOutgoingTransport.h"
#include "ProtoMessageManager/ProtoMessageManagerAPI.h"
#include <algorithm>
#include <cstring>
#include "CStringManager/CStringManagerAPI.h"

NetSenderServiceGatewayConfig::NetSenderServiceGatewayConfig() :
m_context(nullptr), m_configureLink(nullptr), m_managementTlsMs(5000), m_registrationMs(5000), m_clientTlsMs(5000),
m_handshakeMs(5000), m_capabilities(31), m_chunk(65536), m_backpressureMs(5000), m_closeMs(2000),
m_idleMs(45000), m_readFrames(576), m_readBytes(2097152), m_writeRecords(32)
{

}

NetSenderServiceGatewayListener::~NetSenderServiceGatewayListener()
{

}

NetSenderServiceGateway::NetSenderServiceGateway(NetSenderLocalInbox& inbox) :
m_state(new NetSenderServiceGatewayState(inbox))
{

}

NetSenderServiceGateway::~NetSenderServiceGateway()
{
    shutdown();
    delete m_state;
}

int32_t NetSenderServiceGateway::configure(const NetSenderServiceGatewayConfig& config)
{
    if (m_state->m_phase != NET_SERVICE_IDLE)
    {
        return NI_INVALID_STATE;
    }
    if (!NetInterfaceHandshake::validLimits(config.m_capabilities, 1, config.m_chunk, config.m_handshakeMs) ||
        config.m_managementTlsMs < 100 || config.m_managementTlsMs > 60000 || !config.m_registrationMs ||
        config.m_clientTlsMs < 100 || config.m_clientTlsMs > 60000 || !config.m_backpressureMs ||
        !config.m_closeMs || !config.m_idleMs || !config.m_readFrames || !config.m_readBytes || !config.m_writeRecords)
    {
        return NI_INVALID_ARGUMENT;
    }
    m_state->m_config = config;
    return NI_OK;
}

int32_t NetSenderServiceGateway::configureConnectionPools(const NetConnectionPoolConfig& pools)
{
    if (m_state->m_phase != NET_SERVICE_IDLE)
    {
        return NI_INVALID_STATE;
    }
    if (!pools.validCodecSettings())
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        m_state->m_connectionPools.reset(new NetConnectionPoolConfig(pools));
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t NetSenderServiceGateway::configureTlsQueueLimits(const CEncodeDecodeTlsQueueLimits& limits)
{
    if (m_state->m_phase != NET_SERVICE_IDLE)
    {
        return NI_INVALID_STATE;
    }
    m_state->m_tlsLimits = limits;
    return NI_OK;
}

int32_t NetSenderServiceGateway::configureClientPool(const LockFreeHashMapPoolConfig& config)
{
    if (m_state->m_phase != NET_SERVICE_IDLE)
    {
        return NI_INVALID_STATE;
    }
    if (config.maximumCapacity == 0 || config.maximumCapacity > UINT32_MAX)
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        std::unique_ptr<NetObjectPool<NetSenderServiceGatewayClient>> pool(new NetObjectPool<NetSenderServiceGatewayClient>(config));
        if (pool->status() != NI_OK)
        {
            return pool->status();
        }
        m_state->m_clientPoolConfig.reset(new LockFreeHashMapPoolConfig(config));
        m_state->m_clientPool.swap(pool);
        m_state->m_channels = config.maximumCapacity < 0 ? UINT32_MAX : static_cast<uint32_t>(config.maximumCapacity);
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t NetSenderServiceGateway::configureReceiveWindow(uint32_t bytes)
{
    if (m_state->m_phase != NET_SERVICE_IDLE)
    {
        return NI_INVALID_STATE;
    }
    NetInterfaceCredit window;
    const int32_t result = window.configure(bytes);
    if (result == NI_OK)
    {
        m_state->m_window = bytes;
    }
    return result;
}

int32_t NetSenderServiceGateway::connect(int32_t pid, uint32_t product, NetInterfaceLinkServiceProof proof, void* context,
    NetSenderServiceGatewayListener* listener, uint32_t limit, uint32_t weight, uint32_t channels)
{
    if (m_state->m_phase != NET_SERVICE_IDLE || listener == nullptr || proof == nullptr || limit == 0 ||
        weight == 0 || weight > 1000) { return NI_INVALID_ARGUMENT; }
    if (m_state->m_config.m_configureLink)
    {
        try
        {
            const int32_t result = m_state->m_config.m_configureLink(m_state->m_config.m_context, m_state->m_link);
            if (result != NI_OK)
            {
                return result < 0 ? result : NI_INVALID_STATE;
            }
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
    std::unique_ptr<NetObjectPool<NetSenderServiceGatewayClient>> overridePool;
    try
    {
        int32_t discovered = 0;
        const int32_t ready = pid > 0 ? NetSenderServerLease::findReady(pid, discovered) : NI_NOT_FOUND;
        if (ready != NI_OK)
        {
            return ready;
        }
        if (channels != 0)
        {
            LockFreeHashMapPoolConfig config(*m_state->m_clientPoolConfig);
            config.maximumCapacity = channels;
            config.initialCapacity = (std::min)(config.initialCapacity, static_cast<size_t>(channels));
            overridePool.reset(new NetObjectPool<NetSenderServiceGatewayClient>(config));
        }
        const int32_t status = overridePool ? overridePool->status() : m_state->m_clientPool->status();
        if (status != NI_OK)
        {
            return status;
        }
        m_state->m_name = CStringManager::Format("service.%u", static_cast<unsigned>(product));
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
    m_state->wipePrivateKey();
    m_state->m_request.clear();
    uint8_t keyBytes[NET_INTERFACE_IDENTITY_PEM_BYTES] = {};
    uint8_t requestBytes[NET_INTERFACE_IDENTITY_PEM_BYTES] = {};
    uint32_t keySize = 0;
    uint32_t requestSize = 0;
    int32_t created = NI_NO_MEMORY;
    try
    {
        created = NetInterface::certificateCreateRequest(reinterpret_cast<const uint8_t*>(m_state->m_name.data()),
            static_cast<uint32_t>(m_state->m_name.size()), NetSenderServiceGatewayHelper::serviceGatewayEntropy, nullptr, keyBytes, sizeof(keyBytes),
            &keySize, requestBytes, sizeof(requestBytes), &requestSize);
        if (created == NI_OK)
        {
            m_state->m_key.assign(reinterpret_cast<const char*>(keyBytes), keySize - 1);
            m_state->m_request.assign(reinterpret_cast<const char*>(requestBytes), requestSize - 1);
        }
    }
    catch (...)
    {
        m_state->wipePrivateKey();
        m_state->m_request.clear();
        created = NI_NO_MEMORY;
    }
    NetInterface::wipe(keyBytes, sizeof(keyBytes));
    if (created != NI_OK) { return created; }
    if (overridePool)
    {
        m_state->m_clientPool.swap(overridePool);
        m_state->m_channels = channels;
    }
    m_state->m_phase = NET_SERVICE_CONNECTING;
    m_state->m_listener = listener;
    m_state->m_product = product;
    m_state->m_limit = limit;
    m_state->m_weight = weight;
    NetInterfaceLinkOptions options = {};
    options.m_version = 3;
    options.m_role = NI_LINK_SERVICE;
    options.m_name = m_state->m_name.c_str();
    options.m_tls.privateKey = reinterpret_cast<const uint8_t*>(m_state->m_key.c_str());
    options.m_tls.privateKeySize = static_cast<uint32_t>(m_state->m_key.size() + 1);
    options.m_tls.handshakeTimeoutMs = m_state->m_config.m_managementTlsMs;
    options.m_claims = reinterpret_cast<const uint8_t*>(m_state->m_request.data());
    options.m_claimsSize = static_cast<uint32_t>(m_state->m_request.size());
    options.m_serviceProof = proof;
    options.m_serviceContext = context;
    const int32_t connected = m_state->m_link.connect(pid, options, this, m_state->m_peer);
    if (connected != NI_OK)
    {
        m_state->m_phase = NET_SERVICE_CLOSED;
        m_state->m_listener = nullptr;
        m_state->m_link.shutdown();
        m_state->wipePrivateKey();
    }
    return connected;
}

void NetSenderServiceGateway::onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity)
{
    if (peer != m_state->m_peer || identity.m_role != NI_LINK_NODE || m_state->m_phase != NET_SERVICE_CONNECTING)
    {
        m_state->fail(NI_PROTOCOL_ERROR);
        return;
    }
    const int32_t granted = m_state->m_link.serviceGrant(peer, m_state->m_certificate);
    if (granted != NI_READY)
    {
        m_state->fail(granted < 0 ? granted : NI_PROTOCOL_ERROR);
        return;
    }
    m_state->m_nodeName = identity.m_name == nullptr ? "" : identity.m_name;
    if (identity.m_certificateSize != 0)
    {
        m_state->m_nodeCertificate.assign(reinterpret_cast<const char*>(identity.m_certificate), identity.m_certificateSize);
    }
    const uint64_t now = NetInterface::monotonicMilliseconds();
    m_state->m_registrationDeadline = now > UINT64_MAX - m_state->m_config.m_registrationMs ? UINT64_MAX : now + m_state->m_config.m_registrationMs;
    m_state->m_phase = NET_SERVICE_AUTHENTICATED;
}

bool NetSenderServiceGateway::onLinkControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (peer != m_state->m_peer || m_state->closing()) { return true; }
    const bool registering = m_state->m_phase == NET_SERVICE_REGISTERING || m_state->m_phase == NET_SERVICE_AUTHENTICATED;
    if (registering && NetInterface::monotonicMilliseconds() >= m_state->m_registrationDeadline)
    {
        m_state->fail(NI_TIMEOUT);
        return true;
    }
    ProtoMessage message;
    const bool parsed = frame.m_payloadSize != 0 && message.from(frame.m_payload, frame.m_payloadSize);
    // 解码也是登记操作的一部分，到期后既不发布就绪，也不以迟到的拒绝原因覆盖超时。
    if (registering && NetInterface::monotonicMilliseconds() >= m_state->m_registrationDeadline)
    {
        m_state->fail(NI_TIMEOUT);
        return true;
    }
    if (!parsed)
    {
        m_state->fail(NI_PROTOCOL_ERROR);
        return true;
    }
    if (frame.m_kind == NI_RESPONSE && frame.m_requestId == 1 && frame.m_messageType == NI_GATEWAY_SERVICE_READY &&
        m_state->m_phase == NET_SERVICE_REGISTERING)
    {
        const int32_t reason = message.hasResponseStatus() ? message.getCode() : NI_PROTOCOL_ERROR;
        if (reason != NI_OK)
        {
            m_state->fail(reason < NI_OK ? reason : NI_PROTOCOL_ERROR);
            return true;
        }
        m_state->m_phase = NET_SERVICE_READY;
        m_state->m_listener->onGatewayServiceReady();
        return true;
    }
    if (frame.m_kind == NI_RESPONSE && frame.m_messageType == NI_GATEWAY_OPEN && frame.m_requestId >= 2)
    {
        if (m_state->m_phase != NET_SERVICE_READY || frame.m_requestId > m_state->m_highestOutgoing + 1) { m_state->fail(NI_PROTOCOL_ERROR); return true; }
        if (m_state->m_outgoing != nullptr && frame.m_requestId == m_state->m_outgoing->request())
        {
            return m_state->m_outgoing->control(frame);
        }
        return true;
    }
    uint64_t channel = 0;
    if (m_state->m_phase != NET_SERVICE_READY || frame.m_kind != NI_EVENT || frame.m_requestId != 0 ||
        !NetInterfaceDirectory::number(message, NI_GATEWAY_CHANNEL, channel))
    {
        m_state->fail(NI_PROTOCOL_ERROR);
        return true;
    }
    if (channel < UINT64_C(0x8000000000000000))
    {
        if (channel == 0 || channel > m_state->m_highestOutgoing ||
            (frame.m_messageType != NI_GATEWAY_CREDIT && frame.m_messageType != NI_GATEWAY_CHANNEL_CLOSE))
        {
            m_state->fail(NI_PROTOCOL_ERROR);
            return true;
        }
        if (m_state->m_outgoing != nullptr && channel == m_state->m_outgoing->channel())
        {
            return m_state->m_outgoing->control(frame);
        }
        return true;
    }
    if (frame.m_messageType == NI_GATEWAY_CREDIT)
    {
        uint64_t amount = 0;
        auto client = m_state->m_clients.find(channel);
        if (client == m_state->m_clients.end()) { return true; }
        if (!NetInterfaceDirectory::number(message, NI_GATEWAY_CREDIT_BYTES, amount) || amount > client->second->m_credit.capacity() ||
            client->second->m_credit.grant(static_cast<uint32_t>(amount)) != NI_OK) { m_state->fail(NI_PROTOCOL_ERROR); }
        return true;
    }
    if (frame.m_messageType == NI_GATEWAY_CHANNEL_CLOSE)
    {
        Variant reason;
        if (!message.getKeyValue(NI_GATEWAY_REASON, reason) || reason.type() != Variant::INT32)
        {
            m_state->fail(NI_PROTOCOL_ERROR);
            return true;
        }
        m_state->endInput(channel, NetSenderServiceGatewayHelper::littleEndian(static_cast<int32_t>(reason)));
        return true;
    }
    uint64_t product = 0;
    uint64_t role = 0;
    if (frame.m_messageType != NI_GATEWAY_SERVICE_OPEN || channel < UINT64_C(0x8000000000000000) ||
        channel <= m_state->m_highestClient ||
        !NetInterfaceDirectory::number(message, NI_GATEWAY_TARGET_PRODUCT, product) || product != m_state->m_product ||
        !NetInterfaceDirectory::number(message, NI_GATEWAY_SOURCE_ROLE, role) || role < NI_LINK_CLIENT || role > NI_LINK_SERVICE ||
        (product == 0 && role != NI_LINK_SERVICE))
    {
        m_state->fail(NI_PROTOCOL_ERROR);
        return true;
    }
    uint32_t window = 0;
    if (NetInterfaceCredit::window(message, window) != NI_OK || window > m_state->m_window)
    {
        m_state->fail(NI_PROTOCOL_ERROR);
        return true;
    }
    NetInterfaceTlsOptions tls = {};
    tls.server = 1;
    tls.certificate = reinterpret_cast<const uint8_t*>(m_state->m_certificate.c_str());
    tls.certificateSize = static_cast<uint32_t>(m_state->m_certificate.size() + 1);
    tls.privateKey = reinterpret_cast<const uint8_t*>(m_state->m_key.c_str());
    tls.privateKeySize = static_cast<uint32_t>(m_state->m_key.size() + 1);
    tls.entropy = NetSenderServiceGatewayHelper::serviceGatewayEntropy;
    tls.handshakeTimeoutMs = m_state->m_config.m_clientTlsMs;
    NetObjectReference<NetSenderServiceGatewayClient> client;
    const int32_t allocated = m_state->m_clientPool->create(client, tls, static_cast<uint32_t>(role),
        *m_state->m_connectionPools, m_state->m_tlsLimits);
    if (allocated != NI_OK)
    {
        // CLOSE和替换OPEN可在同一次poll出现；等owner归还正在关闭的真实槽后重试。
        if (allocated == NI_LIMIT_EXCEEDED)
        {
            for (const auto& item : m_state->m_clients)
            {
                if (item.second->m_closing || item.second->m_draining)
                {
                    return false;
                }
            }
        }
        m_state->fail(allocated);
        return true;
    }
    if (client->m_credit.configure(window) != NI_OK)
    {
        m_state->fail(NI_PROTOCOL_ERROR); return true;
    }
    if (client->m_connection.status() < 0) { m_state->fail(client->m_connection.status()); return true; }
    m_state->m_clients.insert(std::make_pair(channel, std::move(client)));
    m_state->m_highestClient = channel;
    return true;
}

bool NetSenderServiceGateway::onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    if (peer != m_state->m_peer || m_state->closing()) { return true; }
    if (record.m_channel < UINT64_C(0x8000000000000000))
    {
        if (record.m_channel == 0 || record.m_channel > m_state->m_highestOutgoing) { m_state->fail(NI_PROTOCOL_ERROR); return true; }
        if (m_state->m_outgoing != nullptr && record.m_channel == m_state->m_outgoing->channel())
        {
            return m_state->m_outgoing->record(record);
        }
        return true;
    }
    auto found = m_state->m_clients.find(record.m_channel);
    if (found == m_state->m_clients.end() || found->second->m_closing || found->second->m_draining)
    {
        if (record.m_channel > m_state->m_highestClient) { m_state->fail(NI_PROTOCOL_ERROR); }
        return true;
    }
    if (record.m_product != m_state->m_product) { m_state->fail(NI_PROTOCOL_ERROR); return true; }
    if (record.m_kind == NI_TUNNEL_CLOSE)
    {
        m_state->endInput(record.m_channel, NetSenderServiceGatewayHelper::closeReason(record.m_data));
        return true;
    }
    NetSenderServiceGatewayClient& client = *found->second;
    const uint64_t now = NetSenderServiceGatewayHelper::serviceGatewayNow();
    if (now >= client.m_lastReceive && now - client.m_lastReceive >= m_state->m_config.m_idleMs)
    {
        m_state->close(record.m_channel, NI_TIMEOUT);
        return true;
    }
    if (!client.m_input.empty())
    {
        if (client.m_input.size() + record.m_size > client.m_credit.capacity() || client.m_credit.received(record.m_size) != NI_OK)
        {
            m_state->close(record.m_channel, NI_LIMIT_EXCEEDED);
            return true;
        }
        client.m_input.insert(client.m_input.end(), record.m_data, record.m_data + record.m_size);
        client.m_lastReceive = (std::max)(now, client.m_lastReceive);
        return true;
    }
    if (client.m_credit.received(record.m_size) != NI_OK) { m_state->close(record.m_channel, NI_PROTOCOL_ERROR); return true; }
    uint32_t consumed = 0;
    const int32_t fed = client.m_connection.feed(record.m_data, record.m_size, consumed);
    if (fed < 0) { m_state->close(record.m_channel, fed); return true; }
    if (consumed != record.m_size) { client.m_input.assign(record.m_data + consumed, record.m_data + record.m_size); }
    client.m_lastReceive = (std::max)(now, client.m_lastReceive);
    return true;
}

void NetSenderServiceGateway::onLinkClosed(uint64_t peer, int32_t reason)
{
    if (peer != m_state->m_peer || m_state->closing())
    {
        return;
    }
    m_state->m_reason = reason > 0 ? NI_PROTOCOL_ERROR : reason;
    m_state->m_phase = NET_SERVICE_DRAINING;
    for (const auto& item : m_state->m_clients)
    {
        m_state->endInput(item.first, m_state->m_reason);
    }
}

bool NetSenderServiceGateway::poll()
{
    return m_state->poll();
}

int32_t NetSenderServiceGateway::configureCompression(const uint32_t* types, uint32_t count)
{
    if (m_state->closing() || !m_state->m_clients.empty())
    {
        return NI_INVALID_STATE;
    }
    return NetSenderServiceGatewayHelper::copyCompression(m_state->m_compressionTypes, types, count);
}

int32_t NetSenderServiceGateway::send(uint64_t channel, const NetInterfaceFrame& frame)
{
    auto found = m_state->m_clients.find(channel);
    if (m_state->m_phase != NET_SERVICE_READY || found == m_state->m_clients.end() || !found->second->m_ready ||
        found->second->m_closing || found->second->m_draining) { return NI_INVALID_STATE; }
    if ((frame.m_productId == 0 && !(m_state->m_product == 0 && frame.m_kind == NI_EVENT)) ||
        (m_state->m_product != 0 && frame.m_productId != m_state->m_product) ||
        frame.m_kind == NI_HELLO || frame.m_kind == NI_HELLO_REPLY) { return NI_INVALID_ARGUMENT; }
    return found->second->m_connection.send(frame);
}

void NetSenderServiceGateway::close(uint64_t channel, int32_t reason)
{
    if (m_state->close(channel, reason))
    {
        NetExecution::progress();
    }
}

void NetSenderServiceGateway::shutdown()
{
    if (m_state->m_phase == NET_SERVICE_IDLE || m_state->m_phase == NET_SERVICE_CLOSED) { return; }
    m_state->fail(0);
    if (!m_state->m_polling) { poll(); }
}

bool NetSenderServiceGateway::ready() const
{
    return m_state->m_phase == NET_SERVICE_READY;
}

int32_t NetSenderServiceGateway::clientInfo(uint64_t channel, uint32_t fields[4]) const
{
    if (fields == nullptr) { return NI_INVALID_ARGUMENT; }
    std::memset(fields, 0, sizeof(uint32_t) * 4);
    const auto found = m_state->m_clients.find(channel);
    if (found == m_state->m_clients.end()) { return NI_NOT_FOUND; }
    if (!found->second->m_ready || found->second->m_closing || !found->second->m_handshake) { return NI_INVALID_STATE; }
    uint8_t nonce[16] = {};
    uint8_t device[16] = {};
    return found->second->m_handshake->peerInfo(fields, nonce, device);
}

NetSenderServiceGatewayState* NetSenderServiceGateway::outgoingState()
{
    return m_state;
}