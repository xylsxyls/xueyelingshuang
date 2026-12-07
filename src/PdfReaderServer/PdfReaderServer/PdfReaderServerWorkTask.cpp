#include "PdfReaderServerWorkTask.h"
#include "CorrespondParam/CorrespondParamAPI.h"

PdfReaderServerWorkTask::PdfReaderServerWorkTask(const std::shared_ptr<PdfReaderServerState>& state,
                                                 const std::shared_ptr<PdfReaderServerPacket>& packet) :
m_state(state), m_packet(packet), m_exit(false), m_delivered(false)
{

}

PdfReaderServerWorkTask::~PdfReaderServerWorkTask()
{
    if (!m_delivered)
    {
        // 未运行/未提交的Task也交回网络执行者；析构线程不直接修改预算和请求索引。
        m_packet->m_disposition = PdfReaderServerDrop;
        if (!m_state->publish(m_packet))
        {
            m_state->m_failed.store(true);
        }
    }
}

void PdfReaderServerWorkTask::withdraw()
{
    m_delivered = true;
}

void PdfReaderServerWorkTask::stopTask()
{
    m_exit.store(true);
}

void PdfReaderServerWorkTask::doTask()
{
    try
    {
        if (m_exit.load() || m_state->m_stopping.load() || m_packet->m_epoch != m_state->m_epoch.load())
        {
            m_packet->m_disposition = PdfReaderServerDrop;
        }
        else if (m_packet->m_disposition == PdfReaderServerForward ||
                 m_packet->m_disposition == PdfReaderServerReject)
        {
            const NetInterfaceFrame frame = m_packet->view();
            if (frame.m_kind == NI_REQUEST)
            {
                NetInterfaceRpcView rpc = {};
                if (NetInterfaceRpc::parse(frame, rpc) != NI_OK)
                {
                    // 无法取得可信原期限的坏信封不进入待发队列。
                    m_packet->m_disposition = PdfReaderServerDrop;
                }
                else
                {
                    m_packet->m_deadline = m_packet->m_receivedAt + rpc.m_value;
                    if (PdfReaderServerState::now() >= m_packet->m_deadline)
                    {
                        m_packet->m_disposition = PdfReaderServerDrop;
                    }
                    else if (frame.m_productId != PROJECT_PDF_READER ||
                             frame.m_messageType < ACCOUNT_REGISTER_PASSWORD ||
                             frame.m_messageType > ACCOUNT_RESET_PASSWORD ||
                             frame.m_messageType == ACCOUNT_EVENT_SESSION_REPLACED ||
                             rpc.m_parent != 0 || rpc.m_size > 8192 || m_packet->m_origin.m_endpoint == 0)
                    {
                        m_packet->m_disposition = PdfReaderServerReject;
                    }
                }
            }
            else if (frame.m_kind != NI_RESPONSE && frame.m_kind != NI_CANCEL)
            {
                m_packet->m_disposition = PdfReaderServerDrop;
            }
        }
        m_delivered = m_state->publish(m_packet);
        if (!m_delivered)
        {
            // 任务已有接纳责任，不能丢掉终态继续维持虚假的健康连接。
            m_state->m_failed.store(true);
        }
    }
    catch (...)
    {
        m_state->m_failed.store(true);
    }
}