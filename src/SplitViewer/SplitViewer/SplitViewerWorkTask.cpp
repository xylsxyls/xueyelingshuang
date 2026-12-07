#include "SplitViewerWorkTask.h"
#include "SplitViewerLogicTask.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <exception>

SplitViewerWorkTask::SplitViewerWorkTask(
    const std::shared_ptr<SplitViewerTaskContext>& context, const std::shared_ptr<SplitViewerTaskRequest>& request) :
m_context(context),
m_request(request),
m_exit(false)
{

}

void SplitViewerWorkTask::stopTask()
{
    m_exit.store(true);
}

void SplitViewerWorkTask::doTask()
{
    if (m_exit.load() || m_context->m_exit.load())
    {
        return;
    }
    try
    {
        m_request->m_success = m_request->m_work(m_exit);
    }
    catch (const std::exception& error)
    {
        m_request->m_success = false;
        LOGERROR("Execution request failed; request=%llu error=%s", m_request->m_id, error.what());
    }
    catch (...)
    {
        m_request->m_success = false;
        LOGERROR("Execution request failed with unknown exception; request=%llu", m_request->m_id);
    }
    try
    {
        // 回收方先关闭入口再等提交登记归零；本路径不持互斥锁。
        if (m_context->beginDispatch())
        {
            const std::unique_ptr<SplitViewerTaskContext, void (*)(SplitViewerTaskContext*)> admission(
                m_context.get(), &SplitViewerTaskContext::endDispatch);
            const std::shared_ptr<CTaskThread> logic =
                CTaskThreadManager::instance().getThreadInterface(m_context->m_logicId);
            if (logic)
            {
                const CTaskThreadResult submitted = logic->tryPostTaskResult(
                    std::make_shared<SplitViewerLogicTask>(m_context, m_request, true));
                if (submitted.m_committed)
                {
                    return;
                }
                LOGERROR("Completion admission rejected; request=%llu status=%d", m_request->m_id, submitted.m_status);
            }
            // 业务已经执行，不重跑副作用；完成任务未接纳时发布同一真实结果
            m_request->m_finished.store(true, std::memory_order_release);
        }
    }
    catch (const std::exception& error)
    {
        LOGERROR("Completion delivery failed; request=%llu error=%s", m_request->m_id, error.what());
        // 最小失败边界保留真实执行结果；原子槽不再分配，也不触碰GUI
        if (!m_context->m_exit.load())
        {
            m_request->m_finished.store(true, std::memory_order_release);
        }
    }
    catch (...)
    {
        LOGERROR("Completion delivery failed with unknown exception; request=%llu", m_request->m_id);
        if (!m_context->m_exit.load())
        {
            m_request->m_finished.store(true, std::memory_order_release);
        }
    }
}