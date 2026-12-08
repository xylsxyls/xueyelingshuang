#include "BatchPrinterServerWorkTask.h"
#include "CorrespondParam/CorrespondParamAPI.h"

BatchPrinterServerWorkTask::BatchPrinterServerWorkTask(const std::shared_ptr<BatchPrinterServerState>& state,
                                                 const std::shared_ptr<BatchPrinterServerPacket>& packet) :
m_state(state), m_packet(packet), m_exit(false), m_delivered(false)
{

}

BatchPrinterServerWorkTask::~BatchPrinterServerWorkTask()
{
    if (!m_delivered)
    {
        // 未运行/未提交的Task也交回网络执行者；析构线程不直接修改预算和请求索引。
        m_packet->m_disposition = BatchPrinterServerDrop;
        if (!m_state->publish(m_packet))
        {
            m_state->m_failed.store(true);
        }
    }
}

void BatchPrinterServerWorkTask::withdraw()
{
    m_delivered = true;
}

void BatchPrinterServerWorkTask::stopTask()
{
    m_exit.store(true);
}

void BatchPrinterServerWorkTask::doTask()
{
    try
    {
        if (m_exit.load() || m_state->m_stopping.load() || m_packet->m_epoch != m_state->m_epoch.load())
        {
            m_packet->m_disposition = BatchPrinterServerDrop;
        }
        else if (m_packet->m_disposition == BatchPrinterServerForward ||
                 m_packet->m_disposition == BatchPrinterServerReject)
        {
            const NetInterfaceFrame frame = m_packet->view();
            if (frame.m_kind == NI_REQUEST)
            {
                NetInterfaceRpcView rpc = {};
                if (NetInterfaceRpc::parse(frame, rpc) != NI_OK)
                {
                    // 无法取得可信原期限的坏信封不进入待发队列。
                    m_packet->m_disposition = BatchPrinterServerDrop;
                }
                else
                {
                    m_packet->m_deadline = m_packet->m_receivedAt + rpc.m_value;
                    if (BatchPrinterServerState::now() >= m_packet->m_deadline)
                    {
                        m_packet->m_disposition = BatchPrinterServerDrop;
                    }
                    else if (frame.m_productId != PROJECT_BATCH_PRINTER ||
                             frame.m_messageType < ACCOUNT_REGISTER_PASSWORD ||
                             frame.m_messageType > ACCOUNT_RESET_PASSWORD ||
                             frame.m_messageType == ACCOUNT_EVENT_SESSION_REPLACED ||
                             rpc.m_parent != 0 || rpc.m_size > 8192 || m_packet->m_origin.m_endpoint == 0)
                    {
                        m_packet->m_disposition = BatchPrinterServerReject;
                    }
                }
            }
            else if (frame.m_kind != NI_RESPONSE && frame.m_kind != NI_CANCEL)
            {
                m_packet->m_disposition = BatchPrinterServerDrop;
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