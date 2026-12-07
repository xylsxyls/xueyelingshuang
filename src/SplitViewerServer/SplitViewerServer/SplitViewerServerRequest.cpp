#include "SplitViewerServerRequest.h"
#include "SplitViewerServerDispatchHelper.h"

SplitViewerServerRequest::SplitViewerServerRequest(const NetInterfaceFrame& frame,
    const NetInterfaceOrigin& origin, uint64_t generation, size_t worker) :
m_frame(frame),
m_origin(origin),
m_generation(generation),
m_receivedMs(SplitViewerServerDispatchHelper::now()),
m_deadlineMs(m_receivedMs + 60000),
m_worker(worker),
m_result(SPLITVIEWER_SERVER_PENDING),
m_rejectOnly(false),
m_drop(false),
m_done(false)
{
    if (frame.m_payloadSize != 0)
    {
        m_payload.assign(frame.m_payload, frame.m_payload + frame.m_payloadSize);
    }
    m_frame.m_payload = m_payload.empty() ? nullptr : m_payload.data();
}

SplitViewerServerRequest::~SplitViewerServerRequest()
{
    if (!m_payload.empty())
    {
        NetInterface::wipe(m_payload.data(), static_cast<uint32_t>(m_payload.size()));
    }
}