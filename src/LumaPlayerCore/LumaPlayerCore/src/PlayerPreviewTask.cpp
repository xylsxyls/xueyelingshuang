#include "PlayerPreviewTask.h"
#include "PlayerEngine.h"

PlayerPreviewRequest::PlayerPreviewRequest() :
m_position100ns(0),
m_serial(0)
{

}

PlayerPreviewTask::PlayerPreviewTask(PlayerEngine* engine) :
CTask(PlayerPreviewTask::kTaskId),
m_engine(engine),
m_requests(false),
m_initialized(false),
m_requestSerial(0),
m_exit(false)
{
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 128;
    config.maximumCapacity = 128;
    config.maximumProducers = 16;
    m_initialized = m_requests.configurePool(config) == LockFreeQueueSuccess &&
        m_requests.tryInit() == LockFreeQueueSuccess;
}

PlayerPreviewTask::~PlayerPreviewTask()
{

}

bool PlayerPreviewTask::request(int64_t position100ns, uint64_t requestSerial,
    const std::shared_ptr<PlayerRequestCompletion>& completion)
{
    if (!m_initialized || m_exit.load(std::memory_order_acquire))
    {
        return false;
    }
    PlayerPreviewRequest value;
    value.m_position100ns = position100ns;
    value.m_serial = requestSerial;
    value.m_completion = completion;
    if (m_requests.tryPush(value) != LockFreeQueueSuccess)
    {
        return false;
    }
    m_requestReady.trySignal();
    return true;
}

void PlayerPreviewTask::doTask()
{
    while (m_engine && !m_exit.load(std::memory_order_acquire))
    {
        PlayerPreviewRequest latest;
        PlayerPreviewRequest value;
        bool pending = false;
        for (size_t index = 0; index < 128 && m_requests.pop(&value); ++index)
        {
            if (value.m_serial > m_requestSerial)
            {
                if (latest.m_completion)
                {
                    latest.m_completion->finish();
                }
                latest = value;
                m_requestSerial = value.m_serial;
                pending = true;
            }
            else if (value.m_completion)
            {
                value.m_completion->finish();
            }
        }
        if (pending && !m_exit.load(std::memory_order_acquire))
        {
            const LumaPlayerCoreResult result = m_engine->previewFrameFromTask(
                latest.m_position100ns, latest.m_serial, &m_exit);
            if (latest.m_completion)
            {
                latest.m_completion->m_delivery->m_completion.m_result = result;
                latest.m_completion->m_delivery->m_completion.m_snapshot = m_engine->snapshot();
                latest.m_completion->finish();
            }
        }
        else if (pending)
        {
            if (latest.m_completion)
            {
                latest.m_completion->finish();
            }
        }
        else
        {
            // 通知积存避免检查与睡眠之间丢唤醒；提示失败时10ms内复查。
            m_requestReady.waitResult(10);
        }
    }
    // 停止路径仍由唯一消费者回收，取消终态经完成派发器通知宿主。
    PlayerPreviewRequest canceled;
    while (m_requests.pop(&canceled))
    {
        if (canceled.m_completion)
        {
            canceled.m_completion->finish();
        }
    }
}

void PlayerPreviewTask::stopTask()
{
    m_exit.store(true, std::memory_order_release);
    m_requestReady.trySignal();
}