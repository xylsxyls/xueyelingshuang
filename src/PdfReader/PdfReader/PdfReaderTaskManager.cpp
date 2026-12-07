#include "PdfReaderTaskManager.h"
#include "PdfReaderSessionState.h"
#include "Config.h"
#include "LogManager/LogManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include <algorithm>

PdfReaderTaskManager::PdfReaderTaskManager() :
m_nextSessionId(0), m_worker(0), m_cleanupPosted(false)
{

}

PdfReaderTaskManager& PdfReaderTaskManager::instance()
{
    static PdfReaderTaskManager s_runtime;
    return s_runtime;
}

bool PdfReaderTaskManager::init()
{
    CTaskThreadManager& manager = CTaskThreadManager::instance();
    if (!m_cleanup)
    {
        m_cleanup.reset(new PdfReaderTask([this](const std::atomic<bool>&) {
            for (const auto& state : m_sessions)
            {
                state->closeCore();
            }
        }, [](const char* error) { LOGERROR("PdfReader final cleanup failed: %s", error); }));
        m_cleanupPosted = false;
    }
    if (!m_worker)
    {
        m_worker = manager.init();
        m_workerThread = manager.getThreadInterface(m_worker);
    }
    return m_workerThread != nullptr;
}

void PdfReaderTaskManager::retainSession(const std::shared_ptr<PdfReaderSessionState>& state)
{
    m_sessions.erase(std::remove_if(m_sessions.begin(), m_sessions.end(),
        [](const std::shared_ptr<PdfReaderSessionState>& item) { return item->m_closed.load(); }), m_sessions.end());
    m_sessions.push_back(state);
}

bool PdfReaderTaskManager::postWork(const std::shared_ptr<CTask>& task)
{
    return m_workerThread && m_workerThread->tryPostTaskResult(task, 1, false, false).m_committed;
}

void PdfReaderTaskManager::finish()
{
    // GUI生产者已销毁，预创建的清理任务排在全部PDF操作之后；拒绝时不进入排空。
    if (m_workerThread && !m_cleanupPosted && !m_sessions.empty())
    {
        for (;;)
        {
            const CTaskThreadResult posted = m_workerThread->postTaskResult(m_cleanup, 1);
            if (posted.m_committed)
            {
                m_cleanupPosted = true;
                break;
            }
            if (posted.m_status != CTaskThreadRetry && posted.m_status != CTaskThreadCapacity &&
                posted.m_status != CTaskThreadNoMemory)
            {
                LOGERROR("PdfReader cleanup admission failed status=%d", posted.m_status);
                return;
            }
            CSystem::sleepPrecise(g_config.m_taskRetryDelayMs);
        }
    }
    while (m_worker != 0)
    {
        const CTaskThreadResult result = CTaskThreadManager::instance().waitForEnd(m_worker);
        if (result.m_status == CTaskThreadOk || result.m_status == CTaskThreadNotFound)
        {
            m_worker = 0;
            break;
        }
        if (result.m_status != CTaskThreadRetry && result.m_status != CTaskThreadBusy &&
            result.m_status != CTaskThreadNoMemory)
        {
            LOGERROR("PdfReader thread drain failed id=%u status=%d", m_worker, result.m_status);
            return;
        }
        CSystem::sleepPrecise(g_config.m_taskRetryDelayMs);
    }
    m_sessions.clear();
    m_workerThread.reset();
    m_cleanup.reset();
}

uint64_t PdfReaderTaskManager::nextSessionId()
{
    return ++m_nextSessionId;
}