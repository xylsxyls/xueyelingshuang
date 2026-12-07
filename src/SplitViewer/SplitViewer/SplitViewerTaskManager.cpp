#include "SplitViewerTaskManager.h"
#include "SplitViewerTaskLifecycleManager.h"
#include "SplitViewerLogicTask.h"
#include "Config.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <exception>
#include <limits>

SplitViewerTaskManager::SplitViewerTaskManager(QObject* parent) :
QObject(parent),
m_context(std::make_shared<SplitViewerTaskContext>()),
m_timer(new QTimer(this)),
m_busy(false),
m_stopping(false),
m_nextId(0)
{
    m_timer->setInterval(g_config.m_taskPollIntervalMs);
    connect(m_timer, &QTimer::timeout, this, &SplitViewerTaskManager::poll);
}

SplitViewerTaskManager::~SplitViewerTaskManager()
{
    stop();
}

bool SplitViewerTaskManager::init()
{
    if (m_stopping || !SplitViewerTaskLifecycleManager::instance().prepare(m_context))
    {
        return false;
    }
    try
    {
        if (!m_context->m_logicId)
        {
            m_context->m_logicId = CTaskThreadManager::instance().init();
        }
        if (!m_context->m_executionId)
        {
            m_context->m_executionId = CTaskThreadManager::instance().init();
        }
        if (!m_context->m_logicId || !m_context->m_executionId)
        {
            stop();
            return false;
        }
        return true;
    }
    catch (const std::exception& error)
    {
        LOGERROR("Window task initialization failed; error=%s", error.what());
        stop();
        return false;
    }
}

bool SplitViewerTaskManager::submit(bool longRunning, const std::function<bool(const std::atomic<bool>&)>& work,
    const std::function<void(bool)>& complete)
{
    if (m_stopping || m_busy || !work || !complete || !m_context->m_logicId || !m_context->m_executionId ||
        m_nextId == (std::numeric_limits<uint64_t>::max)())
    {
        return false;
    }
    const std::shared_ptr<CTaskThread> logic = CTaskThreadManager::instance().getThreadInterface(m_context->m_logicId);
    if (!logic)
    {
        return false;
    }
    try
    {
        const std::shared_ptr<SplitViewerTaskRequest> request = std::make_shared<SplitViewerTaskRequest>();
        request->m_id = ++m_nextId;
        request->m_longRunning = longRunning;
        request->m_work = work;
        request->m_complete = complete;
        const CTaskThreadResult submitted = logic->tryPostTaskResult(std::make_shared<SplitViewerLogicTask>(m_context, request));
        if (!submitted.m_committed)
        {
            LOGERROR("Request admission rejected; request=%llu status=%d", request->m_id, submitted.m_status);
            return false;
        }
        m_active = request;
        m_busy = true;
        m_timer->start();
        LOGINFO("Request accepted; request=%llu logic=%u execution=%u", request->m_id, m_context->m_logicId,
            m_context->m_executionId);
    }
    catch (const std::exception& error)
    {
        m_busy = false;
        LOGERROR("Request admission failed; error=%s", error.what());
        return false;
    }
    return true;
}

void SplitViewerTaskManager::stop()
{
    if (!m_stopping)
    {
        m_stopping = true;
        m_timer->stop();
        SplitViewerTaskLifecycleManager::instance().retire(m_context);
    }
}

bool SplitViewerTaskManager::busy() const
{
    return m_stopping ? !m_context->m_retired.load() : m_busy;
}

void SplitViewerTaskManager::poll()
{
    if (m_active && m_active->m_finished.load(std::memory_order_acquire))
    {
        std::shared_ptr<SplitViewerTaskRequest> request;
        request.swap(m_active);
        m_busy = false;
        // 先停止本次轮询；完成回调若提交新任务，会按新请求重新启动
        m_timer->stop();
        LOGINFO("Request completed; request=%llu success=%d", request->m_id, request->m_success);
        if (!m_stopping)
        {
            request->m_complete(request->m_success);
        }
    }
}