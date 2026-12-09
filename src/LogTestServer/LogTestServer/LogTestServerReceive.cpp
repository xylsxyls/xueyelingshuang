#include "LogTestServerReceive.h"
#include "Cini/CiniAPI.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CSystem/CSystemAPI.h"
#include <cstdio>
#include <cstring>

LogTestServerReceive::LogTestServerReceive(NetSenderServiceGateway& service, bool lowMemory) :
    m_service(service), m_lowMemory(lowMemory), m_iniPath(CSystem::GetCurrentExePath() + "LogTestServerConfig.ini"),
    m_next(0), m_request(0), m_source(0), m_deadline(0), m_type(0), m_status(0), m_closed(false)
{
}

void LogTestServerReceive::onGatewayServiceReady()
{
    std::puts("LogTestServer ready");
    std::fflush(stdout);
}

void LogTestServerReceive::onGatewayClientReady(uint64_t, uint32_t, const NetInterfaceOrigin&)
{
}

bool LogTestServerReceive::onGatewayClientFrame(uint64_t channel, uint32_t role,
    const NetInterfaceFrame& frame, const NetInterfaceOrigin&)
{
    if (frame.m_kind == NI_CANCEL)
    {
        if (m_source == channel && frame.m_requestId == m_request)
        {
            finishRequest();
        }
        return true;
    }
    if (frame.m_kind != NI_REQUEST || role != NI_LINK_CLIENT || frame.m_productId != PROJECT_LOGTEST)
    {
        return true;
    }
    if (m_request)
    {
        return false;
    }
    NetInterfaceRpcView body = {};
    if (!frame.m_requestId || NetInterfaceRpc::parse(frame, body) != NI_OK || body.m_parent != 0)
    {
        m_service.close(channel, NI_PROTOCOL_ERROR);
        return true;
    }
    m_targets.clear();
    m_payload.clear();
    m_status = NI_RPC_FAILED;
    if (frame.m_messageType == LOGTEST_REGISTER && body.m_size && body.m_size <= 255 &&
        !std::memchr(body.m_data, 0, body.m_size))
    {
        const std::string name(reinterpret_cast<const char*>(body.m_data), body.m_size);
        m_clients.add(name, channel);
        m_status = NI_RPC_SUCCESS;
    }
    else if (frame.m_messageType == LOGTEST_SEND_MESSAGE && body.m_size)
    {
        m_status = NI_RPC_UNAUTHORIZED;
        if (m_clients.registered(channel))
        {
            Cini config(m_iniPath);
            m_targets = m_clients.collectors(config.readIni("CollectComputerName"));
            if (!m_targets.empty())
            {
                m_payload.assign(reinterpret_cast<const char*>(body.m_data), body.m_size);
            }
            m_status = NI_RPC_SUCCESS;
        }
    }
    m_source = channel;
    m_type = frame.m_messageType;
    m_next = 0;
    m_request = frame.m_requestId;
    m_deadline = NetInterface::monotonicMilliseconds() + body.m_value;
    return true;
}

void LogTestServerReceive::advance()
{
    if (!m_request) { return; }
    if (NetInterface::monotonicMilliseconds() >= m_deadline)
    {
        finishRequest();
        return;
    }
    NetInterfaceFrame frame = {};
    frame.m_productId = PROJECT_LOGTEST;
    frame.m_messageType = m_type;
    frame.m_requestId = m_request;
    frame.m_kind = NI_EVENT;
    frame.m_payload = reinterpret_cast<const uint8_t*>(m_payload.data());
    frame.m_payloadSize = static_cast<uint32_t>(m_payload.size());
    for (size_t budget = 32; m_next < m_targets.size() && budget; --budget)
    {
        const int32_t sent = m_service.send(m_targets[m_next], frame);
        if (sent == NI_LIMIT_EXCEEDED)
        {
            return;
        }
        if (sent != NI_OK)
        {
            m_status = NI_RPC_FAILED;
        }
        ++m_next;
    }
    if (m_next == m_targets.size())
    {
        uint8_t response[16];
        frame.m_kind = NI_RESPONSE;
        frame.m_payload = response;
        if (NetInterfaceRpc::encode(NI_RESPONSE, m_status, 0, nullptr, 0, response, sizeof(response),
            frame.m_payloadSize) != NI_OK)
        {
            m_service.close(m_source, NI_PROTOCOL_ERROR);
            finishRequest();
            return;
        }
        if (m_service.send(m_source, frame) != NI_LIMIT_EXCEEDED)
        {
            finishRequest();
        }
    }
}

void LogTestServerReceive::onGatewayClientClosed(uint64_t channel, int32_t)
{
    m_clients.remove(channel);
    if (m_source == channel)
    {
        finishRequest();
    }
}

void LogTestServerReceive::onGatewayServiceClosed(int32_t)
{
    m_closed = true;
    finishRequest();
}

void LogTestServerReceive::finishRequest()
{
    m_request = 0;
    // 转发及回执需要重试时继续持有正文，结算或取消后才归还大块缓冲。
    if (m_lowMemory && m_payload.capacity() > 64 * 1024)
    {
        std::string().swap(m_payload);
    }
}

bool LogTestServerReceive::closed() const
{
    return m_closed;
}