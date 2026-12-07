#include "CookVideoOptimizationTask.h"
#include "Config.h"
#include "CSystem/CSystemAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <algorithm>

CookVideoOptimizationTask::CookVideoOptimizationTask(const std::shared_ptr<CookVideoOptimizationEntry>& entry) :
m_exit(false), m_entry(entry)
{
}

void CookVideoOptimizationTask::doTask()
{
    try
    {
        CookVideoOptimization::instance().execute(*this);
    }
    catch (...)
    {
        CookVideoOptimization::instance().m_stopping.store(true);
        CookVideoOptimization::instance().m_wake.signal();
        LOGERROR("Video optimization Task boundary failed; queue stopped");
    }
}

void CookVideoOptimizationTask::stopTask()
{
    m_exit.store(true);
}

bool CookVideoOptimizationTask::report(const FFmpegCppProgress& progress, void* context)
{
    CookVideoOptimizationTask* task = static_cast<CookVideoOptimizationTask*>(context);
    CookVideoOptimization& manager = CookVideoOptimization::instance();
    manager.progress(task->m_entry, (std::min)(99, (std::max)(0, static_cast<int32_t>(progress.percent))));
    if (g_config.m_videoOptimizeThrottleMilliseconds > 0 && !progress.finished)
    {
        CSystem::sleepPrecise(g_config.m_videoOptimizeThrottleMilliseconds);
    }
    return !task->m_exit.load() && !manager.m_stopping.load();
}

CookVideoOptimizationScanTask::CookVideoOptimizationScanTask() : m_exit(false)
{
}

void CookVideoOptimizationScanTask::doTask()
{
    CookVideoOptimization& manager = CookVideoOptimization::instance();
    try
    {
        while (!m_exit.load() && !manager.m_stopping.load())
        {
            manager.scan(m_exit);
            manager.m_wake.wait(static_cast<uint32_t>(g_config.m_videoOptimizeScanSeconds) * 1000);
        }
    }
    catch (...)
    {
        manager.m_stopping.store(true);
        LOGERROR("Video optimization scan Task failed");
    }
}

void CookVideoOptimizationScanTask::stopTask()
{
    m_exit.store(true);
    CookVideoOptimization::instance().m_wake.signal();
}