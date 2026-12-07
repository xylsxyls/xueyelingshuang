#include "SplitViewerLogicTask.h"
#include "SplitViewerWorkTask.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <exception>

SplitViewerLogicTask::SplitViewerLogicTask(const std::shared_ptr<SplitViewerTaskContext>& context,
    const std::shared_ptr<SplitViewerTaskRequest>& request, bool completion) :
m_context(context),
m_request(request),
m_completion(completion),
m_exit(false)
{

}

void SplitViewerLogicTask::stopTask()
{
    m_exit.store(true);
}

void SplitViewerLogicTask::doTask()
{
    if (m_exit.load() || m_context->m_exit.load())
    {
        return;
    }
    try
    {
        if (!m_completion && m_request->m_longRunning)
        {
            if (!m_context->beginDispatch())
            {
                return;
            }
            const std::unique_ptr<SplitViewerTaskContext, void (*)(SplitViewerTaskContext*)> admission(
                m_context.get(), &SplitViewerTaskContext::endDispatch);
            const std::shared_ptr<CTaskThread> execution =
                CTaskThreadManager::instance().getThreadInterface(m_context->m_executionId);
            if (execution)
            {
                const CTaskThreadResult submitted = execution->tryPostTaskResult(
                    std::make_shared<SplitViewerWorkTask>(m_context, m_request));
                if (submitted.m_committed)
                {
                    return;
                }
                LOGERROR("Execution admission rejected; request=%llu status=%d", m_request->m_id, submitted.m_status);
            }
            m_request->m_success = false;
        }
        else if (!m_completion)
        {
            m_request->m_success = m_request->m_work(m_exit);
        }
    }
    catch (const std::exception& error)
    {
        m_request->m_success = false;
        LOGERROR("Logic request failed; request=%llu error=%s", m_request->m_id, error.what());
    }
    catch (...)
    {
        m_request->m_success = false;
        LOGERROR("Logic request failed with unknown exception; request=%llu", m_request->m_id);
    }
    if (!m_context->m_exit.load())
    {
        m_request->m_finished.store(true, std::memory_order_release);
    }
}