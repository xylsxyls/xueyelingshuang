#include "SplitViewerGatewayTests.h"
#include "SplitViewerGatewayTestTask.h"
#include "../../SplitViewer/SplitViewer/SplitViewerTaskLifecycleManager.h"
#include <QElapsedTimer>
#include <QtTest/QTest>
#ifdef Q_OS_WIN
#include "SplitViewerHarnessTests.h"
#include <QFile>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#endif

bool SplitViewerGatewayTests::run(int id, const QString& directory)
{
    bool valid = false;
    const int32_t pid = QString::fromLatin1(qgetenv("SPLITVIEWER_TEST_GATEWAY_PID")).toInt(&valid);
    const QString control = QString::fromLocal8Bit(qgetenv("SPLITVIEWER_TEST_GATEWAY_CONTROL"));
    // 只有隔离联测入口会显式传入 0；直接运行网络用例且未选择目标仍然失败。
    if (id >= 237 && (!valid || pid < 0 || (pid == 0 &&
        (qgetenv("NET_GATEWAY_TEST_SCOPE").size() != 32 || qgetenv("NET_GATEWAY_TEST_CONTROL_ROOT").isEmpty()))))
    {
        return false;
    }
    const auto context = std::make_shared<SplitViewerTaskContext>();
    const auto task = std::make_shared<SplitViewerGatewayTestTask>(id, directory, valid ? pid : 0, control);
    bool completed = false;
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
            while (!task->m_done.load() && timer.elapsed() < g_gatewayTestConfig.m_recoveryTimeoutMs +
                g_gatewayTestConfig.m_timeoutMs)
            {
                QTest::qWait(10);
            }
            completed = task->m_done.load() && task->m_passed;
        }
    }
    catch (...)
    {
        completed = false;
    }
    task->stopTask();
    if (context->m_logicId != 0)
    {
        SplitViewerTaskLifecycleManager::instance().retire(context);
        QElapsedTimer timer;
        timer.start();
        while (!context->m_retired.load() && timer.elapsed() < g_gatewayTestConfig.m_timeoutMs)
        {
            QTest::qWait(10);
        }
        return completed && context->m_retired.load();
    }
    return false;
}

#ifdef Q_OS_WIN
void SplitViewerGatewayFixture::transport()
{
    launch("stub", m_bin.filePath("SplitViewerServerTest1.1.exe"), QStringList() << "--transport-fixture"
        << "--gateway-pid=" + m_nodePid << "--stop-file=" + stopFile("stub"));
    ready("stub", "SPLITVIEWER_TRANSPORT_STUB_READY endpoint=");
    startService("service-0");
    if (m_mode == "--cold-transport")
    {
        m_coldStarted = true;
        m_env.insert("NET_GATEWAY_TEST_PORT", m_nodePort);
        m_env.insert("NET_GATEWAY_TEST_PROTOCOL", "3");
        m_env.insert("SPLITVIEWER_TEST_GATEWAY_PID", "0");
    }
    else { startClient(); }
    m_env.insert("SPLITVIEWER_TEST_GATEWAY_CONTROL", m_output.absolutePath());
    const QString gui = m_output.filePath("ui");
    QProcess& test = launch("gui", m_bin.filePath("SplitViewerTest1.1.exe"), QStringList() << "--ui-audit" << gui << "--cases=235-240");
    QElapsedTimer timer;
    timer.start();
    bool restarted = false;
    while (!test.waitForFinished(20) && test.state() != QProcess::NotRunning)
    {
        require(timer.elapsed() < 150000, "Transport batch timeout");
        if (restarted || !QFile::exists(m_output.filePath("restart.request"))) { continue; }
        // 只在内部端点实际收到在途请求后触发服务重启。
        ready("stub", "marker=238", 5000);
        write(stopFile("service-0"), QByteArray());
        QProcess& first = *m_children.value("service-0");
        require(first.waitForFinished(10000) && succeeded(first), "Service did not stop normally");
        startService("service-1");
        restarted = true;
    }
    require(succeeded(test) && restarted && read(QDir(gui).filePath("ui-results.txt")).trimmed().endsWith("total=6 failures=0"),
        "Transport cases failed");
    const QString log = QString::fromUtf8(read(m_output.filePath("stub.log")));
    QRegularExpression pattern("TRANSPORT_STUB_REQUEST root=(\\d+) request=(\\d+) product=(\\d+) marker=(\\d+)");
    auto matches = pattern.globalMatch(log);
    QSet<QString> requests;
    while (matches.hasNext())
    {
        const auto match = matches.next();
        const QString key = match.captured(1) + "/" + match.captured(2);
        require(match.captured(3) == "102" && !requests.contains(key), "Duplicate request or wrong product");
        requests.insert(key);
    }
    require(!requests.isEmpty(), "No requests observed at the internal endpoint");
    QJsonArray cases;
    for (int id = 235; id <= 240; ++id) { cases.append(id); }
    m_result["cases"] = cases;
    m_result["serviceRestarted"] = restarted;
    m_result["transportRequestsObserved"] = requests.size();
}
#endif
