#include "SplitViewerServerTestEchoTask.h"
#include "SplitViewerServerDispatchHelper.h"
#include "NetInterface/NetInterfaceRpc.h"
#include <cstdio>

SplitViewerServerTestEchoTask::SplitViewerServerTestEchoTask(const std::shared_ptr<SplitViewerServerRequest>& request) :
m_request(request),
m_readyAt(0),
m_exit(false)
{

}

void SplitViewerServerTestEchoTask::stopTask()
{
    m_exit.store(true);
}

void SplitViewerServerTestEchoTask::doTask()
{
    m_request->m_result = SPLITVIEWER_SERVER_IGNORE;
    try
    {
        const NetInterfaceFrame& frame = m_request->m_frame;
        if (!m_exit.load() && frame.m_kind == NI_CANCEL)
        {
            m_request->m_result = SPLITVIEWER_SERVER_FORWARD;
        }
        else if (!m_exit.load() && frame.m_kind == NI_REQUEST)
        {
            NetInterfaceRpcView rpc = {};
            if (NetInterfaceRpc::parse(frame, rpc) == NI_OK && rpc.m_parent != 0 && rpc.m_size <= 8192 &&
                frame.m_productId == 102 && m_request->m_origin.m_endpoint != 0)
            {
                m_response.resize(rpc.m_size + 16);
                uint32_t required = 0;
                if (NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_SUCCESS, 0, rpc.m_data, rpc.m_size,
                    m_response.data(), static_cast<uint32_t>(m_response.size()), required) == NI_OK)
                {
                    m_response.resize(required);
                    const uint32_t marker = rpc.m_size == 0 ? 0 : rpc.m_data[0];
                    m_readyAt = SplitViewerServerDispatchHelper::now() +
                        (marker == 0xdd ? 700 : marker == 0xee ? 3000 : 0);
                    m_request->m_result = SPLITVIEWER_SERVER_FORWARD;
                    std::printf("TRANSPORT_STUB_REQUEST root=%llu request=%llu product=%u marker=%u\n",
                        static_cast<unsigned long long>(m_request->m_origin.m_endpoint),
                        static_cast<unsigned long long>(frame.m_requestId), frame.m_productId, marker);
                    std::fflush(stdout);
                }
            }
        }
    }
    catch (...)
    {
        m_request->m_result = SPLITVIEWER_SERVER_IGNORE;
    }
    if (m_exit.load())
    {
        m_request->m_result = SPLITVIEWER_SERVER_IGNORE;
    }
    m_request->m_done.store(true);
}