#include "SplitViewerNativeMouseManager.h"
#include "SplitViewerNativeHookTask.h"
#include "SplitViewerTaskLifecycleManager.h"
#include "Config.h"
#include "SplitViewerNativeMouseHelper.h"
#include "CSystem/CSystemAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <algorithm>
#include <QtCore/QTimer>
#include <QtCore/QScopedValueRollback>
#include <QtWidgets/QApplication>
#ifdef Q_OS_WIN
SplitViewerNativeMouseManager::SplitViewerNativeMouseManager() :
m_clickTimeoutMs(g_config.m_nativeClickTimeoutMs),
m_dragDistance(g_config.m_nativeDragDistance),
m_eventBudget(g_config.m_nativeEventBudget),
m_controlReserve(g_config.m_nativeControlReserve),
m_windowProperty(L"SplitViewer.Embedded." + std::to_wstring(GetCurrentProcessId())),
m_nextWindowToken(0),
m_subscription(0),
m_hasMove(false),
m_clientGeneration(0),
m_suppressRightButtonUp(false),
m_events((std::max)(1u, m_eventBudget)),
m_write(0),
m_read(0),
m_discardBefore(0),
m_eventTimer(new QTimer(qApp)),
m_dispatching(false)
{
    m_eventTimer->setInterval(g_config.m_nativeDispatchIntervalMs);
    QObject::connect(m_eventTimer, &QTimer::timeout, qApp,
        /** 通知分派只在GUI事件循环执行，支持菜单进入嵌套事件循环。 */
        [this]()
        {
            dispatch();
        });
}

void SplitViewerNativeMouseManager::dispatch()
{
    if (m_dispatching)
    {
        return;
    }
    QScopedValueRollback<bool> dispatching(m_dispatching, true);
    for (uint32_t step = 0; step < g_config.m_nativeDispatchSteps; ++step)
    {
        quint64 read = m_read.load(std::memory_order_relaxed);
        const quint64 discard = m_discardBefore.load(std::memory_order_acquire);
        SplitViewerNativeEvent event = {};
        if (discard > read)
        {
            m_read.store(discard, std::memory_order_release);
            event.m_generation = m_clientGeneration;
        }
        else
        {
            if (read == m_write.load(std::memory_order_acquire))
            {
                break;
            }
            event = m_events[read % m_events.size()];
            m_read.store(read + 1, std::memory_order_release);
        }
        const QMap<QObject*, quint64> listeners = m_clientGenerations;
        for (auto it = listeners.constBegin(); it != listeners.constEnd(); ++it)
        {
            if (it.value() <= event.m_generation && m_clientGenerations.value(it.key()) == it.value())
            {
                const auto callback = m_mouseClients.value(it.key());
                if (callback)
                {
                    callback(event.m_event, event.m_point, event.m_window);
                }
            }
        }
    }
}

void SplitViewerNativeMouseManager::enqueue(const SplitViewerNativeEvent& event)
{
    const quint64 write = m_write.load(std::memory_order_relaxed);
    const quint64 used = write - m_read.load(std::memory_order_acquire);
    const size_t capacity = m_events.size();
    if (event.m_event == 2 && used >= capacity - (std::min)(capacity, static_cast<size_t>(m_controlReserve)))
    {
        return;
    }
    if (used == capacity)
    {
        m_discardBefore.store(write, std::memory_order_release);
        return;
    }
    m_events[write % capacity] = event;
    m_write.store(write + 1, std::memory_order_release);
}

bool SplitViewerNativeMouseManager::start()
{
    if (m_context && !m_context->m_exit.load())
    {
        return true;
    }
    if (m_context && !m_context->m_retired.load())
    {
        return false;
    }
    try
    {
        m_context = std::make_shared<SplitViewerTaskContext>();
        if (!SplitViewerTaskLifecycleManager::instance().prepare(m_context))
        {
            m_context.reset();
            return false;
        }
        m_hookTask = std::make_shared<SplitViewerNativeHookTask>(g_config.m_nativeHookPollMs,
            g_config.m_nativeDispatchSteps);
        m_context->m_executionId = CTaskThreadManager::instance().init();
        const auto executor = CTaskThreadManager::instance().getThreadInterface(m_context->m_executionId);
        if (executor && executor->tryPostTaskResult(m_hookTask).m_committed)
        {
            return true;
        }
    }
    catch (...)
    {
        LOGERROR("Native hook task initialization failed");
    }
    if (m_context)
    {
        SplitViewerTaskLifecycleManager::instance().retire(m_context);
    }
    m_hookTask.reset();
    return false;
}

void SplitViewerNativeMouseManager::updateTimer()
{
    if (m_mouseClients.isEmpty())
    {
        m_eventTimer->stop();
    }
    else if (!m_eventTimer->isActive())
    {
        m_eventTimer->start();
    }
}

SplitViewerNativeMouseManager::~SplitViewerNativeMouseManager()
{
    // 执行者已由主入口的生命周期finish回收；静态析构不再访问线程管理器。
}

SplitViewerNativeMouseManager& SplitViewerNativeMouseManager::instance()
{
    static SplitViewerNativeMouseManager s_manager;
    return s_manager;
}
#endif