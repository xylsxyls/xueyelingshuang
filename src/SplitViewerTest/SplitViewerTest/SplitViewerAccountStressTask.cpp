#include "SplitViewerAccountStressTask.h"
#include "SplitViewerAccountTestConfig.h"
#include "../../SplitViewer/SplitViewer/SplitViewerTaskLifecycleManager.h"
#include "Account/AccountTypes.h"
#include "NetInterface/NetInterfaceTypes.h"
#include "CSystem/CSystemAPI.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTextStream>
#include <QtTest/QTest>
#include <algorithm>

SplitViewerAccountStressTask::SplitViewerAccountStressTask(const QString& directory, int32_t gatewayPid) :
m_directory(directory), m_gatewayPid(gatewayPid), m_exit(false), m_done(false), m_passed(false)
{
    m_samples[0].m_failed = false;
    m_samples[1].m_failed = false;
}

void SplitViewerAccountStressTask::stopTask()
{
    m_exit.store(true);
}

bool SplitViewerAccountStressTask::wait(const std::function<bool()>& condition, uint32_t timeoutMs)
{
    const uint32_t start = CSystem::GetTickCount();
    while (!m_exit.load())
    {
        m_clients[0].poll();
        m_clients[1].poll();
        if (condition())
        {
            return true;
        }
        if (static_cast<uint32_t>(CSystem::GetTickCount() - start) >= timeoutMs)
        {
            break;
        }
        CSystem::sleepPrecise(2);
    }
    return false;
}

void SplitViewerAccountStressTask::finished(void* context, uint64_t generation, uint64_t request,
    uint32_t operation, uint32_t transport, int32_t result, uint64_t elapsedMs)
{
    auto* samples = static_cast<Samples*>(context);
    try
    {
        if (request == 0 || samples->m_seen.size() >= g_accountTestConfig.m_maxLatencyRecords ||
            !samples->m_seen.insert(std::make_pair(generation, request)).second ||
            transport != NI_RPC_SUCCESS || result != ACCOUNT_OK)
        {
            samples->m_failed = true;
            return;
        }
        if (operation == ACCOUNT_QUERY_STATE)
        {
            samples->m_times.push_back(elapsedMs);
        }
    }
    catch (...)
    {
        // 诊断分配失败必须使本例失败，不能仅依赖Core隔离异常后漏掉样本。
        samples->m_failed = true;
    }
}

bool SplitViewerAccountStressTask::exercise()
{
    for (uint32_t index = 0; index < 2; ++index)
    {
        SplitViewerCoreAccountConfig config;
        config.m_gatewayPid = m_gatewayPid;
        config.m_deviceHex = CSystem::uuid(0);
        config.m_observerContext = &m_samples[index];
        config.m_requestFinished = finished;
        if (index == 0)
        {
            config.m_prepareTimeoutMs = 150;
        }
        if (!m_clients[index].init(config))
        {
            return false;
        }
        if (index == 0)
        {
            // 模拟启动后执行者被暂挂；本代确实超时，恢复后由同一账号自动接入。
            CSystem::sleepPrecise(config.m_prepareTimeoutMs + 50);
            m_clients[index].poll();
            if (!m_clients[index].state().m_networkStopped || m_clients[index].state().m_networkError != NI_TIMEOUT)
            {
                return false;
            }
        }
    }
    if (!wait(
        /** 两条真实链路完成初次渠道查询后才注册。 */
        [this]()
        {
            return m_clients[0].state().m_connected && !m_clients[0].state().m_busy &&
                m_clients[1].state().m_connected && !m_clients[1].state().m_busy;
        }, g_accountTestConfig.m_timeoutMs))
    {
        return false;
    }
    for (uint32_t index = 0; index < 2; ++index)
    {
        SplitViewerCoreAccountCommand command;
        command.m_action = SPLITVIEWER_ACCOUNT_REGISTER;
        command.m_login = "sv_stress_" + CSystem::uuid(0);
        command.m_password = g_accountTestConfig.m_password.toStdString();
        if (!m_clients[index].submit(command))
        {
            return false;
        }
    }
    if (!wait(
        /** 两个账户必须由真实AccountServer确认，不能复用同账户的旧token。 */
        [this]()
        {
            return m_clients[0].state().m_authenticated && !m_clients[0].state().m_busy &&
                m_clients[1].state().m_authenticated && !m_clients[1].state().m_busy;
        }, g_accountTestConfig.m_timeoutMs))
    {
        return false;
    }
    const uint32_t warm = CSystem::GetTickCount();
    if (!wait(
        /** 固定空闲预热阶段仍推进网络。 */
        [warm]()
        {
            return static_cast<uint32_t>(CSystem::GetTickCount() - warm) >= g_accountTestConfig.m_stressIdleMs;
        }, g_accountTestConfig.m_timeoutMs))
    {
        return false;
    }
    const uint32_t start = CSystem::GetTickCount();
    while (!m_exit.load() && static_cast<uint32_t>(CSystem::GetTickCount() - start) <
        g_accountTestConfig.m_stressDurationMs)
    {
        for (uint32_t index = 0; index < 2; ++index)
        {
            SplitViewerCoreAccountCommand command;
            command.m_action = SPLITVIEWER_ACCOUNT_REFRESH;
            if (!m_clients[index].submit(command))
            {
                return false;
            }
        }
        if (!wait(
            /** 同时在途的两请求均成功，慢一条不能伪装另一条完成。 */
            [this]()
            {
                return !m_clients[0].state().m_busy && !m_clients[1].state().m_busy;
            }, g_accountTestConfig.m_timeoutMs) || m_samples[0].m_failed || m_samples[1].m_failed)
        {
            return false;
        }
        CSystem::sleepPrecise(g_accountTestConfig.m_stressIntervalMs);
    }
    const uint32_t idle = CSystem::GetTickCount();
    if (!wait(
        /** 撤压后保留连接并观察资源回落。 */
        [idle]()
        {
            return static_cast<uint32_t>(CSystem::GetTickCount() - idle) >= g_accountTestConfig.m_stressIdleMs;
        }, g_accountTestConfig.m_timeoutMs))
    {
        return false;
    }
    QFile file(QDir(m_directory).filePath(QStringLiteral("account-stress.csv")));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        return false;
    }
    QTextStream out(&file);
    out << "client,operation,count,p50_ms,p95_ms,p99_ms,max_ms\n";
    bool passed = true;
    for (uint32_t index = 0; index < 2; ++index)
    {
        auto& times = m_samples[index].m_times;
        if (times.size() < g_accountTestConfig.m_stressMinSamples || m_samples[index].m_failed)
        {
            passed = false;
            continue;
        }
        std::sort(times.begin(), times.end());
        const uint64_t p95 = times[(times.size() * 95 + 99) / 100 - 1];
        passed = passed && p95 <= g_accountTestConfig.m_stressP95Ms && times.back() <= 10000;
        out << index << ",40002," << times.size() << ',' << times[(times.size() * 50 + 99) / 100 - 1]
            << ',' << p95 << ',' << times[(times.size() * 99 + 99) / 100 - 1] << ',' << times.back() << '\n';
    }
    out.flush();
    return passed && file.flush() && out.status() == QTextStream::Ok && file.error() == QFile::NoError;
}

void SplitViewerAccountStressTask::doTask()
{
    try
    {
        m_passed = exercise();
    }
    catch (...)
    {
        m_passed = false;
    }
    m_clients[0].close();
    m_clients[1].close();
    // 停止标志不阻止正常收尾推进，最多固定关闭预算。
    const uint32_t start = CSystem::GetTickCount();
    while ((!m_clients[0].stopped() || !m_clients[1].stopped()) &&
        static_cast<uint32_t>(CSystem::GetTickCount() - start) < static_cast<uint32_t>(g_accountTestConfig.m_closeTimeoutMs))
    {
        m_clients[0].poll();
        m_clients[1].poll();
        CSystem::sleepPrecise(2);
    }
    m_passed = m_passed && m_clients[0].stopped() && m_clients[1].stopped();
    m_done.store(true);
}

bool SplitViewerAccountStressTask::run(const QString& directory)
{
    bool valid = false;
    const int32_t pid = QString::fromLatin1(qgetenv("SPLITVIEWER_ACCOUNT_GATEWAY_PID")).toInt(&valid);
    if (!valid || pid <= 0)
    {
        return false;
    }
    const auto context = std::make_shared<SplitViewerTaskContext>();
    const auto task = std::make_shared<SplitViewerAccountStressTask>(directory, pid);
    bool passed = false;
    try
    {
        if (!SplitViewerTaskLifecycleManager::instance().prepare(context))
        {
            return false;
        }
        context->m_logicId = CTaskThreadManager::instance().init();
        const auto executor = CTaskThreadManager::instance().getThreadInterface(context->m_logicId);
        if (executor && executor->tryPostTaskResult(task).m_committed)
        {
            QElapsedTimer timer;
            timer.start();
            const uint32_t limit = g_accountTestConfig.m_stressDurationMs +
                2 * g_accountTestConfig.m_stressIdleMs + 3 * g_accountTestConfig.m_timeoutMs;
            while (!task->m_done.load() && timer.elapsed() < limit)
            {
                QTest::qWait(g_accountTestConfig.m_eventStepMs);
            }
            passed = task->m_done.load() && task->m_passed;
        }
    }
    catch (...)
    {
        passed = false;
    }
    task->stopTask();
    if (context->m_logicId != 0)
    {
        SplitViewerTaskLifecycleManager::instance().retire(context);
        QElapsedTimer timer;
        timer.start();
        while (!context->m_retired.load() && timer.elapsed() < static_cast<uint32_t>(g_accountTestConfig.m_closeTimeoutMs))
        {
            QTest::qWait(g_accountTestConfig.m_eventStepMs);
        }
        passed = passed && context->m_retired.load();
    }
    return passed;
}