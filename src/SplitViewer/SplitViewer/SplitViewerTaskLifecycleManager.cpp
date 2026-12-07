#include "SplitViewerTaskLifecycleManager.h"
#include "SplitViewerRetireTask.h"
#include "Config.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <QtCore/QTimer>
#include <algorithm>
#include <exception>

SplitViewerTaskLifecycleManager::SplitViewerTaskLifecycleManager() :
m_retireId(0)
{

}

SplitViewerTaskLifecycleManager::~SplitViewerTaskLifecycleManager()
{

}

SplitViewerTaskLifecycleManager& SplitViewerTaskLifecycleManager::instance()
{
    static SplitViewerTaskLifecycleManager s_manager;
    return s_manager;
}

bool SplitViewerTaskLifecycleManager::init()
{
    if (!m_retireId)
    {
        try
        {
            if (!m_timer)
            {
                m_timer.reset(new QTimer);
                m_timer->setInterval(g_config.m_taskRetireRetryMs);
                // 无输入，GUI定时重试未接纳的清理任务，不在此等待线程
                QObject::connect(m_timer.get(), &QTimer::timeout, m_timer.get(), [this]() { poll(); });
            }
            m_retireId = CTaskThreadManager::instance().init();
        }
        catch (const std::exception& error)
        {
            LOGERROR("Task coordinator initialization failed; error=%s", error.what());
            return false;
        }
    }
    return m_retireId != 0;
}

bool SplitViewerTaskLifecycleManager::prepare(const std::shared_ptr<SplitViewerTaskContext>& context)
{
    if (!context || context->m_exit.load() || !init())
    {
        return false;
    }
    if (std::find(m_contexts.begin(), m_contexts.end(), context) != m_contexts.end())
    {
        return true;
    }
    try
    {
        m_contexts.push_back(context);
        return true;
    }
    catch (const std::exception& error)
    {
        LOGERROR("Task lifecycle registration failed; error=%s", error.what());
        return false;
    }
}

void SplitViewerTaskLifecycleManager::retire(const std::shared_ptr<SplitViewerTaskContext>& context)
{
    context->m_exit.store(true);
    if (!context->m_logicId && !context->m_executionId)
    {
        context->m_retired.store(true);
        return;
    }
    if (m_timer)
    {
        m_timer->start();
    }
}

void SplitViewerTaskLifecycleManager::poll()
{
    bool pending = false;
    for (auto item = m_contexts.begin(); item != m_contexts.end();)
    {
        const auto& context = *item;
        if (context->m_retired.load())
        {
            item = m_contexts.erase(item);
            continue;
        }
        if (context->m_exit.load())
        {
            pending = true;
            if (!context->m_retirePosted)
            {
                try
                {
                    const auto coordinator = CTaskThreadManager::instance().getThreadInterface(m_retireId);
                    if (coordinator)
                    {
                        const CTaskThreadResult submitted = coordinator->tryPostTaskResult(
                            std::make_shared<SplitViewerRetireTask>(context, g_config.m_taskRetireRetryMs));
                        context->m_retirePosted = submitted.m_committed;
                    }
                }
                catch (const std::exception& error)
                {
                    LOGERROR("Task retirement admission failed; error=%s", error.what());
                }
            }
        }
        ++item;
    }
    if (!pending && m_timer)
    {
        m_timer->stop();
    }
}

void SplitViewerTaskLifecycleManager::finish()
{
    if (m_timer)
    {
        m_timer->stop();
    }
    // 仅事件循环结束后的外层清理调用；GUI不再提交或取出结果
    for (const auto& context : m_contexts)
    {
        retire(context);
    }
    while (!m_contexts.empty())
    {
        poll();
        if (!m_contexts.empty())
        {
            CSystem::sleepPrecise(g_config.m_taskRetireRetryMs);
        }
    }
    if (m_retireId)
    {
        CTaskThreadResult result = CTaskThreadManager::instance().waitForEnd(m_retireId);
        while (result.m_status != CTaskThreadOk && result.m_status != CTaskThreadNotFound)
        {
            CSystem::sleepPrecise(g_config.m_taskRetireRetryMs);
            result = CTaskThreadManager::instance().waitForEnd(m_retireId);
        }
        m_retireId = 0;
    }
    m_timer.reset();
}