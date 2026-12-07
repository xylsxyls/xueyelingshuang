#include "CookGatewayEventTask.h"
#include "CookGatewayNetwork.h"
#include <chrono>

CookGatewayEventTask::CookGatewayEventTask(const std::shared_ptr<CookGatewayNetwork>& owner,
    const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin, uint64_t connection) :
m_owner(owner),
m_frame(frame),
m_origin(origin),
m_isFrame(true),
m_endpoint(0),
m_receivedAt(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
    std::chrono::steady_clock::now().time_since_epoch()).count())),
m_connection(connection),
m_exit(false)
{
    if (frame.m_payloadSize)
    {
        m_payload.assign(frame.m_payload, frame.m_payload + frame.m_payloadSize);
    }
    m_frame.m_payload = m_payload.empty() ? nullptr : m_payload.data();
}

CookGatewayEventTask::CookGatewayEventTask(const std::shared_ptr<CookGatewayNetwork>& owner, uint64_t endpoint, uint64_t connection) :
m_owner(owner),
m_frame(),
m_origin(),
m_isFrame(false),
m_endpoint(endpoint),
m_receivedAt(0),
m_connection(connection),
m_exit(false)
{
}

CookGatewayEventTask::~CookGatewayEventTask()
{
    NetInterface::wipe(m_payload.empty() ? nullptr : m_payload.data(), static_cast<uint32_t>(m_payload.size()));
}

void CookGatewayEventTask::doTask()
{
    const bool completed = m_owner->processEvent(m_isFrame, m_endpoint, m_frame, m_origin,
        m_receivedAt, m_connection, m_exit.load());
    if (!completed && m_owner->postEvent(shared_from_this(), false))
    {
        return;
    }
    m_owner->eventFinished(m_isFrame ? &m_frame : nullptr);
}

void CookGatewayEventTask::stopTask()
{
    m_exit.store(true);
}