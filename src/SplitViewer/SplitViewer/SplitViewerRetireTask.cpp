#include "SplitViewerRetireTask.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include "LogManager/LogManagerAPI.h"

SplitViewerRetireTask::SplitViewerRetireTask(const std::shared_ptr<SplitViewerTaskContext>& context, uint32_t retryMs) :
m_context(context),
m_exit(false),
m_retryMs(retryMs)
{

}

void SplitViewerRetireTask::stopTask()
{
    m_exit.store(true);
}

void SplitViewerRetireTask::doTask()
{
    // 停止入口后，新提交只会登记再立即退出；已通过入口的提交归零才允许回收ID。
    while (m_context->m_dispatchers.load() != 0)
    {
        CSystem::sleepPrecise(m_retryMs);
    }
    // 以下等待仅在专用回收任务中执行。
    const uint32_t ids[] = { m_context->m_logicId, m_context->m_executionId };
    for (size_t index = 0; index < sizeof(ids) / sizeof(ids[0]); ++index)
    {
        retireThread(ids[index], m_retryMs);
    }
    m_context->m_retired.store(true);
}


void SplitViewerRetireTask::retireThread(uint32_t id, uint32_t retryMs)
{
    if (id == 0)
    {
        return;
    }
    CTaskThreadResult released = CTaskThreadManager::instance().uninit(id);
    if (released.m_status != CTaskThreadOk && released.m_status != CTaskThreadNotFound)
    {
        LOGERROR("Task retirement pending; thread=%u status=%d native=%d",
            id, released.m_status, released.m_nativeError);
    }
    while (released.m_status != CTaskThreadOk && released.m_status != CTaskThreadNotFound)
    {
        // committed只表示底层可能已停止；登记尚未移除时不能假报全部回收
        CSystem::sleepPrecise(retryMs);
        released = CTaskThreadManager::instance().uninit(id);
    }
}