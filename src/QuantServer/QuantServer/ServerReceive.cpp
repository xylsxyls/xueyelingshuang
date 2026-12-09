#include "ServerReceive.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <cstdio>
#include <cstring>
#include <new>

ServerReceive::ServerReceive(NetSenderService& service) :
m_service(service), m_next(m_clients.clients().end()), m_request(0), m_sender(0), m_type(0),
m_status(NI_RPC_SUCCESS), m_closed(false)
{
}

void ServerReceive::onServiceReady(uint64_t)
{
    std::puts("QuantServer 1.1 ready");
    std::fflush(stdout);
}

bool ServerReceive::onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    if (frame.m_kind == NI_CANCEL)
    {
        if (frame.m_requestId == m_request && origin.m_endpoint == m_sender)
        {
            m_request = 0;
        }
        return true;
    }
    if (frame.m_kind != NI_REQUEST || m_closed)
    {
        return true;
    }
    if (m_request != 0)
    {
        return false;
    }
    NetInterfaceRpcView body = {};
    if (NetInterfaceRpc::parse(frame, body) != NI_OK)
    {
        m_closed = true;
        return true;
    }
    uint32_t status = NI_RPC_FAILED;
    m_next = m_clients.clients().end();
    try
    {
        if (frame.m_productId == PROJECT_QUANT_GATEWAY && origin.m_endpoint != 0 && body.m_parent == 0)
        {
            if (frame.m_messageType == QUANT_REGISTER && body.m_size > 0 && body.m_size <= 255 &&
                !std::memchr(body.m_data, 0, body.m_size))
            {
                m_clients.registerClient(std::string(reinterpret_cast<const char*>(body.m_data), body.m_size), origin.m_endpoint);
                status = NI_RPC_SUCCESS;
            }
            else if (frame.m_messageType == QUANT_PRINT && body.m_size == 0)
            {
                status = NI_RPC_UNAUTHORIZED;
                if (m_clients.contains(origin.m_endpoint))
                {
                    m_next = m_clients.clients().begin();
                    status = NI_RPC_SUCCESS;
                }
            }
        }
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
    m_type = frame.m_messageType;
    m_sender = origin.m_endpoint;
    m_request = frame.m_requestId;
    m_status = status;
    m_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(body.m_value);
    return true;
}

void ServerReceive::advance()
{
    if (!m_request || m_closed)
    {
        return;
    }
    if (std::chrono::steady_clock::now() >= m_deadline)
    {
        m_request = 0;
        return;
    }
    const auto end = m_clients.clients().end();
    for (size_t budget = 32; m_next != end && budget != 0; --budget)
    {
        const uint64_t target = m_next->second;
        if (target == m_sender)
        {
            ++m_next;
            continue;
        }
        const int32_t result = m_service.sendEvent(target, PROJECT_QUANT_GATEWAY, m_type, nullptr, 0);
        if (result == NI_LIMIT_EXCEEDED)
        {
            return;
        }
        if (result == NI_NOT_FOUND)
        {
            m_next = m_clients.remove(m_next);
            continue;
        }
        else if (result != NI_OK)
        {
            m_status = NI_RPC_FAILED;
        }
        ++m_next;
    }
    if (m_next == end)
    {
        uint8_t bytes[16];
        uint32_t size = 0;
        NetInterfaceFrame response = {};
        response.m_kind = NI_RESPONSE;
        response.m_productId = PROJECT_QUANT_GATEWAY;
        response.m_messageType = m_type;
        response.m_requestId = m_request;
        if (NetInterfaceRpc::encode(NI_RESPONSE, m_status, 0, nullptr, 0, bytes, sizeof(bytes), size) != NI_OK)
        {
            m_closed = true;
            return;
        }
        response.m_payload = bytes;
        response.m_payloadSize = size;
        const int32_t result = m_service.send(response);
        if (result != NI_LIMIT_EXCEEDED)
        {
            m_request = 0;
            m_closed = result != NI_OK && result != NI_NOT_FOUND;
        }
    }
}

bool ServerReceive::closed() const
{
    return m_closed;
}

void ServerReceive::onServiceClosed(int32_t)
{
    m_closed = true;
    m_request = 0;
    m_clients.clear();
}
