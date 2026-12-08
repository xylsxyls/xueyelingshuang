#include "BatchPrinterAccountRuntime.h"
#include "BatchPrinterAccountTask.h"
#include "CSystem/CSystemAPI.h"
#include "LogManager/LogManagerAPI.h"
#include "BatchPrinterAccountNetworkHelper.h"
#include <algorithm>

BatchPrinterAccountRuntime::BatchPrinterAccountRuntime() : m_leases(0), m_exit(false), m_thread(0)
{
}

std::atomic<int32_t> BatchPrinterAccountRuntime::s_initialization(0);
std::shared_ptr<BatchPrinterAccountRuntime> BatchPrinterAccountRuntime::s_runtime;

std::shared_ptr<BatchPrinterAccountRuntime> BatchPrinterAccountRuntime::instance()
{
    if (s_initialization.load() != 2)
    {
        int32_t expected = 0;
        if (s_initialization.compare_exchange_strong(expected, 1))
        {
            try
            {
                s_runtime.reset(new BatchPrinterAccountRuntime);
                s_initialization.store(2);
            }
            catch (...)
            {
                s_initialization.store(0);
                throw;
            }
        }
        else if (expected != 2)
        {
            return std::shared_ptr<BatchPrinterAccountRuntime>();
        }
    }
    return s_runtime;
}

Semaphore& BatchPrinterAccountRuntime::wakeSignal()
{
    return m_wake;
}

int32_t BatchPrinterAccountRuntime::attach(const std::shared_ptr<BatchPrinterAccountTask>& session)
{
    if (m_wake.initializationResult().status != SEMAPHORE_OK) { return ACCOUNT_UNAVAILABLE; }
    int32_t leases = m_leases.load();
    do
    {
        if (leases < 0 || leases == INT32_MAX) { return ACCOUNT_BUSY; }
    } while (!m_leases.compare_exchange_weak(leases, leases == 0 ? -1 : leases + 1));

    if (leases == 0)
    {
        m_exit.store(false);
        try
        {
            m_thread = CTaskThreadManager::instance().init();
            const auto thread = CTaskThreadManager::instance().getThreadInterface(m_thread);
            if (!thread || !thread->tryPostTaskResult(instance(), 1).m_committed)
            {
                join();
                m_leases.store(0);
                return ACCOUNT_UNAVAILABLE;
            }
        }
        catch (...)
        {
            join();
            m_leases.store(0);
            return ACCOUNT_UNAVAILABLE;
        }
        m_leases.store(1);
    }
    if (m_incoming.tryPush(session, true, false) != LockFreeQueueSuccess)
    {
        detach();
        return ACCOUNT_BUSY;
    }
    m_wake.trySignal();
    return ACCOUNT_OK;
}

void BatchPrinterAccountRuntime::detach()
{
    int32_t leases = m_leases.load();
    while (!m_leases.compare_exchange_weak(leases, leases == 1 ? -1 : leases - 1)) {}
    if (leases == 1)
    {
        stopTask();
        join();
        m_leases.store(0);
    }
}

void BatchPrinterAccountRuntime::join()
{
    while (m_thread != 0)
    {
        const CTaskThreadResult result = CTaskThreadManager::instance().waitForEnd(m_thread);
        if (result.m_status == CTaskThreadOk || result.m_status == CTaskThreadNotFound)
        {
            m_thread = 0;
            return;
        }
        CSystem::sleepPrecise(1);
    }
}

void BatchPrinterAccountRuntime::stopTask()
{
    m_exit.store(true);
    m_wake.trySignal();
}

void BatchPrinterAccountRuntime::doTask()
{
    const int32_t configured = NetSender::configureWorkers(1);
    if (configured != NI_OK)
    {
        LOGERROR("BatchPrinter account executor configuration failed status=%d", configured);
    }
    NetExecution execution;
    NetExecutionScope localScope(execution);
    // 静态链接的桌面提供方也需绑定模块内的协议执行者；NetWork由自己的工作线程推进。
    typedef std::conditional<std::is_same<NetSenderBackend, NetSenderDesktopBackend>::value,
        NetSenderExecutionScope, NetExecutionScope>::type ProviderScope;
    ProviderScope providerScope(execution);
    uint32_t lastInterval = 1;
    int32_t lastControl = NI_OK;
    std::shared_ptr<BatchPrinterAccountTask> sessions;
    bool releaseRegistration = false;
    for (;;)
    {
        execution.beginLocal();
        const bool stopping = m_exit.load();
        const int32_t control = NetSender::instance().pollGatewayControl();
        if (control < 0 && control != lastControl)
        {
            LOGERROR("BatchPrinter gateway control poll failed status=%d", control);
        }
        lastControl = control;
        bool allClosed = true;
        uint32_t interval = 0;
        std::shared_ptr<BatchPrinterAccountTask> incoming;
        while (m_incoming.pop(&incoming))
        {
            incoming->m_next.swap(sessions);
            sessions.swap(incoming);
        }
        auto link = &sessions;
        while (*link)
        {
            const auto session = *link;
            if (session->done())
            {
                *link = std::move(session->m_next);
                continue;
            }
            link = &session->m_next;
            if (stopping || configured != NI_OK)
            {
                session->stopTask();
            }
            session->advance();
            releaseRegistration = releaseRegistration || session->usedAutomaticGateway();
            allClosed = false;
            interval = interval == 0 ? session->pollMs() : (std::min)(interval, session->pollMs());
        }
        if (stopping && allClosed && control == NI_OK)
        {
            if (!releaseRegistration)
            {
                return;
            }
            // 登记以业务进程为单位；最后一个会话关闭后解绑，其他进程继续使用驻留网关。
            const int32_t released = NetSender::instance().controlGateway(NET_SENDER_GATEWAY_DETACH);
            if (released != NI_OK)
            {
                LOGERROR("BatchPrinter gateway detach failed status=%d", released);
            }
            // 登记错误不再借用会话；下一轮仍须检查控制进程及接收器是否收尾。
            releaseRegistration = false;
        }
        if (interval != 0)
        {
            lastInterval = interval;
        }
        const uint32_t delay = execution.remainingWaitMs(lastInterval);
        if (!delay) { continue; }
        const SemaphoreResult waited = m_wake.waitResult(delay);
        if (waited.status != SEMAPHORE_OK && waited.status != SEMAPHORE_TIMEOUT)
        {
            CSystem::sleepPrecise(delay);
        }
    }
}