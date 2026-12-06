#include "AccountFrameTask.h"
#include "CSystem/CSystemAPI.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <cstring>

AccountFrameTask::AccountFrameTask(const std::shared_ptr<AccountServerRequest>& request, AccountServerState& state) :
m_request(request),
m_state(&state),
m_exit(false)
{
}

void AccountFrameTask::doTask()
{
    try
    {
        if (m_exit.load() || m_state->m_stop.load())
        {
            return;
        }
        NetInterfaceFrame frame = m_request->m_frame;
        frame.m_payload = m_request->m_input.empty() ? nullptr : m_request->m_input.data();
        frame.m_payloadSize = static_cast<uint32_t>(m_request->m_input.size());
        NetInterfaceRpcView rpc = {};
        if (m_request->m_frame.m_payloadSize > 8208)
        {
            m_request->m_validation = NI_PROTOCOL_ERROR;
        }
        else if (frame.m_kind == NI_CANCEL)
        {
            NetInterfaceFrame unused = {};
            m_request->m_validation = NetInterfaceRpc::control(frame, unused);
        }
        else if (frame.m_kind == NI_REQUEST && NetInterfaceRpc::parse(frame, rpc) == NI_OK && rpc.m_parent != 0 &&
            frame.m_productId != 0 && frame.m_productId <= INT32_MAX && rpc.m_size <= 8192 &&
            frame.m_messageType >= ACCOUNT_REGISTER_PASSWORD && frame.m_messageType <= ACCOUNT_RESET_PASSWORD &&
            frame.m_messageType != ACCOUNT_EVENT_SESSION_REPLACED)
        {
            // 原收帧时刻加剩余期限，入口排队不重新计时。
            m_request->m_deadline += rpc.m_value;
            // 在拥有的RPC缓冲内移去信封，避免再分配并复制第二份密码/令牌正文。
            const size_t originalSize = m_request->m_input.size();
            if (rpc.m_size != 0)
            {
                std::memmove(m_request->m_input.data(), rpc.m_data, rpc.m_size);
            }
            if (originalSize > rpc.m_size)
            {
                NetInterface::wipe(m_request->m_input.data() + rpc.m_size,
                    static_cast<uint32_t>(originalSize - rpc.m_size));
            }
            m_request->m_input.resize(rpc.m_size);
            m_request->m_validation = NI_OK;
        }
        // 已接纳的帧保留到发布成功或停止，瞬时资源压力不能丢帧或切断所有用户。
        while (!m_exit.load() && !m_state->m_stop.load())
        {
            if (m_exit.load() || m_state->m_stop.load())
            {
                return;
            }
            const LockFreeQueueResult queued = m_state->m_frames.tryPush(m_request, true, false);
            if (queued == LockFreeQueueSuccess)
            {
                m_state->wakeNetwork();
                return;
            }
            if (queued != LockFreeQueueBusy && queued != LockFreeQueueCapacityLimit && queued != LockFreeQueueResourceUnavailable)
            {
                m_state->fail(NI_NO_MEMORY);
                return;
            }
            m_state->wakeNetwork();
            CSystem::sleepPrecise(1);
        }

    }
    catch (...)
    {
        m_state->fail(NI_NO_MEMORY);
    }
}

void AccountFrameTask::stopTask()
{
    m_exit.store(true);
}