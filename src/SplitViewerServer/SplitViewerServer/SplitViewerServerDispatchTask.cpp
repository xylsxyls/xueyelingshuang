#include "SplitViewerServerDispatchTask.h"
#include "SplitViewerServerDispatchHelper.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "NetInterface/NetInterfaceRpc.h"

SplitViewerServerDispatchTask::SplitViewerServerDispatchTask(
    const std::shared_ptr<SplitViewerServerRequest>& request, const std::shared_ptr<Semaphore>& wake) :
m_request(request),
m_wake(wake),
m_exit(false)
{
}

void SplitViewerServerDispatchTask::stopTask()
{
    m_exit.store(true);
}

void SplitViewerServerDispatchTask::doTask()
{
    m_request->m_result = SPLITVIEWER_SERVER_IGNORE;
    try
    {
        const NetInterfaceFrame& frame = m_request->m_frame;
        if (!m_exit.load() && frame.m_productId == PROJECT_SPLIT_VIEWER)
        {
            if (m_request->m_rejectOnly)
            {
                m_request->m_result = frame.m_kind == NI_REQUEST ?
                    SPLITVIEWER_SERVER_REJECT : SPLITVIEWER_SERVER_IGNORE;
            }
            else if (frame.m_kind == NI_CANCEL)
            {
                NetInterfaceFrame unused = {};
                if (NetInterfaceRpc::control(frame, unused) == NI_OK)
                {
                    m_request->m_result = SPLITVIEWER_SERVER_FORWARD;
                }
            }
            else if (frame.m_kind == NI_REQUEST || frame.m_kind == NI_RESPONSE)
            {
                NetInterfaceRpcView rpc = {};
                m_request->m_result = frame.m_kind == NI_REQUEST ?
                    SPLITVIEWER_SERVER_REJECT : SPLITVIEWER_SERVER_IGNORE;
                if (NetInterfaceRpc::parse(frame, rpc) == NI_OK && rpc.m_size <= 8192 &&
                    SplitViewerServerDispatchHelper::supported(frame.m_messageType) &&
                    (frame.m_kind == NI_RESPONSE || (rpc.m_parent == 0 && m_request->m_origin.m_endpoint != 0)))
                {
                    m_request->m_deadlineMs = frame.m_kind == NI_REQUEST ?
                        m_request->m_receivedMs + rpc.m_value : 0;
                    m_request->m_result = SPLITVIEWER_SERVER_FORWARD;
                }
            }
        }
    }
    catch (...)
    {
        m_request->m_result = m_request->m_frame.m_kind == NI_REQUEST ?
            SPLITVIEWER_SERVER_REJECT : SPLITVIEWER_SERVER_IGNORE;
    }
    if (m_exit.load())
    {
        m_request->m_result = SPLITVIEWER_SERVER_IGNORE;
    }
    m_request->m_done.store(true, std::memory_order_release);
    if (m_wake)
    {
        m_wake->trySignal();
    }
}