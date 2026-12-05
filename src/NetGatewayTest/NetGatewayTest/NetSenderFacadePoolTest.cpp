#include "NetSenderFacadePoolTest.h"
#include "NetGatewaySuiteCases.h"
#include "LibuvTcp/LibuvTcpAPI.h"
#include <cstring>
#include <stdexcept>

std::atomic<uint64_t> NetSenderFacadePoolHost::m_creates(0);
std::atomic<uint64_t> NetSenderFacadePoolHost::m_connects(0);
std::atomic<uint64_t> NetSenderFacadePoolHost::m_entropy(0);
std::atomic<uint64_t> NetSenderFacadePoolHost::m_loops(0);

int32_t NetSenderFacadePoolHost::create(void* providerContext, void* observerContext, NetHostConnected connected,
    NetHostData data, NetHostWritable writable, NetHostClosed closed, void** instance)
{
    m_creates.fetch_add(1);
    return LibuvTcp::hostCreate(providerContext, observerContext, connected, data, writable, closed, instance);
}

int32_t NetSenderFacadePoolHost::connect(void* instance, const char* address, uint32_t port, uint64_t* peer)
{
    m_connects.fetch_add(1);
    return LibuvTcp::hostConnect(instance, address, port, peer);
}

int32_t NetSenderFacadePoolHost::entropy(void* context, uint8_t* bytes, uint32_t size)
{
    m_entropy.fetch_add(1);
    return CSystem::secureRandomBytesCallback(context, bytes, size);
}

int32_t NetSenderFacadePoolHost::createLoop(void** instance)
{
    m_loops.fetch_add(1);
    return LibuvTcp::hostLoopCreate(instance);
}

int32_t NetSenderFacadePoolSink::send(uint64_t endpoint, const NetInterfaceFrame& frame, const NetEndpointOrigin& origin)
{
    (void)origin;
    NetSenderFacadePoolMessage copy = {};
    copy.m_endpoint = endpoint;
    copy.m_frame = frame;
    if (frame.m_payloadSize != 0)
    {
        copy.m_bytes.assign(frame.m_payload, frame.m_payload + frame.m_payloadSize);
    }
    m_messages.push_back(copy);
    return NI_OK;
}

void NetSenderFacadePoolSink::close(uint64_t endpoint)
{
    (void)endpoint;
}

void NetSenderFacadePoolSink::respond(NetPeerEndpointRouter& router)
{
    uint32_t seen[2] = {};
    for (size_t index = 0; index < m_messages.size(); ++index)
    {
        netTestCheckpoint();
        NetSenderFacadePoolMessage& message = m_messages[index];
        message.m_frame.m_payload = message.m_bytes.data();
        NetInterfaceRpcView rpc = {};
        if (message.m_frame.m_kind != NI_REQUEST || NetInterfaceRpc::parse(message.m_frame, rpc) != NI_OK ||
            rpc.m_size != 3 || rpc.m_data[0] < 1 || rpc.m_data[0] > 2 ||
            rpc.m_data[1] >= rpc.m_data[0] + 1U || rpc.m_data[2] != 0xa7 ||
            (seen[rpc.m_data[0] - 1] & (1U << rpc.m_data[1])) != 0)
        {
            throw std::runtime_error("facade pool actual request identity/body/duplicate");
        }
        seen[rpc.m_data[0] - 1] |= 1U << rpc.m_data[1];
        uint8_t payload[19] = {};
        uint32_t required = 0;
        if (NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_SUCCESS, 0, rpc.m_data, rpc.m_size,
            payload, sizeof(payload), required) != NI_OK)
        {
            throw std::runtime_error("facade pool response encoding");
        }
        message.m_frame.m_kind = NI_RESPONSE;
        message.m_frame.m_payload = payload;
        message.m_frame.m_payloadSize = required;
        if (router.receiveService(message.m_endpoint, message.m_frame) != NI_OK)
        {
            throw std::runtime_error("facade pool actual response admission");
        }
    }
    if (seen[0] != 3 || seen[1] != 7)
    {
        throw std::runtime_error("facade pool independent delivery sets");
    }
    m_messages.clear();
}

NetSenderFacadePoolListener::NetSenderFacadePoolListener() :
m_identity(0), m_seen(0), m_ready(0), m_results(0), m_closed(0), m_bad(false)
{
    std::memset(m_ids, 0, sizeof(m_ids));
}

void NetSenderFacadePoolListener::onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk)
{
    if (generation != 1 || requests != 8 || chunk != 4096 || m_ready.fetch_add(1) != 0)
    {
        m_bad.store(true);
    }
}

void NetSenderFacadePoolListener::onSessionResult(uint64_t generation, uint64_t request, uint32_t product,
    uint32_t type, uint32_t status, const uint8_t* bytes, uint32_t size)
{
    uint32_t index = 0;
    while (index < 3 && m_ids[index] != request)
    {
        ++index;
    }
    if (generation != 1 || product != 101 || type != 700 || status != NI_RPC_SUCCESS || index >= m_identity + 1U ||
        (m_seen & (1U << index)) != 0 || bytes == nullptr || size != 3 ||
        bytes[0] != m_identity || bytes[1] != index || bytes[2] != 0xa7)
    {
        m_bad.store(true);
    }
    m_seen |= 1U << index;
    m_results.fetch_add(1);
}

bool NetSenderFacadePoolListener::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    (void)generation;
    (void)frame;
    m_bad.store(true);
    return true;
}

void NetSenderFacadePoolListener::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    (void)detail;
    if (generation != 1 || reason != NI_OK || m_closed.fetch_add(1) != 0)
    {
        m_bad.store(true);
    }
}