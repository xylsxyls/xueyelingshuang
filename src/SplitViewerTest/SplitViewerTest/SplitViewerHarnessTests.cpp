#include "SplitViewerHarnessTests.h"
#include "SplitViewerTest.h"
#include "QtControls/ComboBox.h"
#include "QtControls/PushButton.h"
#include "QtControls/PlainTextEdit.h"
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QTextStream>
#include <QtCore/QTimer>
#include <QtTest/QtTest>
#ifdef Q_OS_WIN
#include <QLibraryInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUuid>
#include <stdexcept>
#endif

bool SplitViewerHarnessTests::run(const QString& directory)
{
    SplitViewerTest window;
    window.show();
    QTest::qWait(40);
    ComboBox* choices = window.findChild<ComboBox*>(QStringLiteral("uiCases"));
    PushButton* run = window.findChild<PushButton*>(QStringLiteral("uiRun"));
    PushButton* core = window.findChild<PushButton*>(QStringLiteral("coreRun"));
    QPlainTextEdit* output = window.findChild<QPlainTextEdit*>(QStringLiteral("testOutput"));
    QProcess* process = window.findChild<QProcess*>();
    if (choices == nullptr || run == nullptr || core == nullptr || dynamic_cast<PlainTextEdit*>(output) == nullptr ||
        process == nullptr)
    {
        return false;
    }
    const int selected = choices->findData(194);
    if (selected < 0)
    {
        return false;
    }
    choices->setCurrentIndex(selected);
    const bool screenshot = window.grab().save(QDir(directory).filePath(QStringLiteral("test-harness.png")));
    QSignalSpy starts(process, SIGNAL(started()));
    int beats = 0;
    QTimer heartbeat;
    QObject::connect(&heartbeat, &QTimer::timeout,
        /** 累计GUI心跳次数，独立观察测试批次期间事件循环是否持续处理
        */
        [&beats]()
        {
            ++beats;
        });
    heartbeat.start(1);
    QTest::mouseClick(run, Qt::LeftButton);
    const bool locked = !run->isEnabled() && !core->isEnabled() && !choices->isEnabled() && !window.allTestsPassed();
    QTest::mouseClick(run, Qt::LeftButton);
    const bool waitsForClose = !window.close() && window.isVisible();
    QElapsedTimer elapsed;
    elapsed.start();
    while (window.isVisible() && elapsed.elapsed() < 15000)
    {
        QTest::qWait(10);
    }
    heartbeat.stop();
    const bool finished = process->state() == QProcess::NotRunning;
    const bool passed = screenshot && locked && waitsForClose && !window.isVisible() && finished &&
        starts.count() == 1 && beats > 0 && window.allTestsPassed() &&
        output->toPlainText().contains(QStringLiteral("194 ")) &&
        output->toPlainText().contains(QStringLiteral("total=1 failures=0"));
    if (!finished)
    {
        // 本项只启动纯数值解析194，不持有播放器，也不修改系统设置。
        process->kill();
        process->waitForFinished(2000);
    }
    QFile report(QDir(directory).filePath(QStringLiteral("harness-results.txt")));
    if (!report.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        return false;
    }
    QTextStream(&report) << "passed=" << passed << " locked=" << locked << " closeWait=" << waitsForClose
                         << " starts=" << starts.count() << " heartbeats=" << beats << " finished=" << finished << "\n"
                         << output->toPlainText();
    return passed;
}
#ifdef Q_OS_WIN
SplitViewerGatewayFixture::SplitViewerGatewayFixture(const QString& binary, const QString& output, const QString& mode)
    : m_bin(binary), m_output(output), m_mode(mode), m_env(QProcessEnvironment::systemEnvironment()), m_coldStarted(false)
{
    const QString qtBin = m_env.value("QT_BIN", QLibraryInfo::location(QLibraryInfo::BinariesPath));
    if (!qtBin.isEmpty()) { m_env.insert("PATH", qtBin + QLatin1Char(';') + m_env.value("PATH")); }
    m_clock.start();
    m_result["pass"] = false;
    m_result["product"] = 102;
    m_result["mode"] = mode;
    m_result["AccountServer"] = QStringLiteral("NOT_RUN");
}

void SplitViewerGatewayFixture::require(bool condition, const QString& message)
{
    if (!condition) { throw std::runtime_error(message.toUtf8().constData()); }
}

QByteArray SplitViewerGatewayFixture::read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void SplitViewerGatewayFixture::write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush(), path);
}

bool SplitViewerGatewayFixture::succeeded(QProcess& process)
{
    return process.state() == QProcess::NotRunning && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

QString SplitViewerGatewayFixture::stopFile(const QString& name) const
{
    return m_output.filePath(name + ".stop");
}

QProcess& SplitViewerGatewayFixture::launch(const QString& name, const QString& exe, const QStringList& args)
{
    require(!m_children.contains(name), name);
    auto proc = std::make_shared<QProcess>();
    proc->setWorkingDirectory(QFileInfo(exe).absolutePath());
    proc->setProcessEnvironment(m_env);
    proc->setProcessChannelMode(QProcess::MergedChannels);
    proc->setStandardOutputFile(m_output.filePath(name + ".log"));
    m_children.insert(name, proc);
    m_launchOrder << name;
    proc->start(exe, args);
    if (!proc->waitForStarted()) { require(false, exe + ": " + proc->errorString()); }
    QJsonObject record;
    record["name"] = name;
    record["pid"] = static_cast<double>(proc->processId());
    m_ownedProcesses.append(record);
    write(m_output.filePath("owned-processes.json"), QJsonDocument(m_ownedProcesses).toJson());
    return *proc;
}

QString SplitViewerGatewayFixture::ready(const QString& name, const QString& pattern, int timeout)
{
    QProcess& process = *m_children.value(name);
    QRegularExpression regex(pattern);
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeout)
    {
        const auto match = regex.match(QString::fromUtf8(read(m_output.filePath(name + ".log"))));
        if (match.hasMatch()) { return match.captured(1); }
        if (process.state() == QProcess::NotRunning || process.waitForFinished(50)) { break; }
    }
    require(false, "No ready receipt in " + m_output.filePath(name + ".log"));
    return QString();
}

QByteArray SplitViewerGatewayFixture::command(const QString& exe, const QStringList& args, int timeout) const
{
    QProcess process;
    process.setProcessEnvironment((exe == mysqlProgram("mysql") || exe == mysqlProgram("mysqladmin")) ? m_mysqlEnv : m_env);
    process.start(exe, args);
    if (!process.waitForStarted()) { require(false, exe + ": " + process.errorString()); }
    if (!process.waitForFinished(timeout))
    {
        process.kill();
        process.waitForFinished();
        require(false, exe + ": command timed out");
    }
    if (!succeeded(process)) { require(false, exe + ": " + QString::fromUtf8(process.readAllStandardError())); }
    return process.readAllStandardOutput().trimmed();
}

void SplitViewerGatewayFixture::verify(const QString& exe, const QString& role) const
{
    require(command(exe, QStringList() << "--fixture-selfcheck", 5000) ==
        "NET_GATEWAY_ISOLATED_FIXTURE " + role.toLatin1(), "Unexpected fixture: " + exe);
}

void SplitViewerGatewayFixture::prepare()
{
    require(!m_env.value("GATEWAY_TEST_HOSTS").isEmpty(), "Missing GATEWAY_TEST_HOSTS");
    m_hosts = QDir(QFileInfo(m_env.value("GATEWAY_TEST_HOSTS")).absoluteFilePath());
    require(m_output.mkdir("control"), "Create control directory");
    m_env.insert("NET_GATEWAY_TEST_SCOPE", QUuid::createUuid().toString().remove(QRegExp("[{}-]")));
    m_env.insert("NET_GATEWAY_TEST_CONTROL_ROOT", m_output.filePath("control"));
    verify(m_hosts.filePath("NetServerManager1.2.exe"), "Server");
    verify(m_hosts.filePath("NetClientManagerGuard1.2.exe"), "Guard");
    verify(m_hosts.filePath("NetClientManager1.2.exe"), "Client");
    if (m_mode != "--cold-transport")
    {
        m_stack = QFileInfo(m_env.value("GATEWAY_TEST_STACK_HOST")).absoluteFilePath();
        verify(m_stack, "Test");
    }
    else
    {
        const QDir sibling(m_bin.filePath("../NetClientManager"));
        require(!sibling.canonicalPath().isEmpty() && sibling == m_hosts, "Cold start requires verified sibling fixtures");
    }
    if (m_mode.isEmpty() || m_mode == "--trial")
    {
        m_account = QFileInfo(m_env.value("ACCOUNT_SERVER_EXE")).absoluteFilePath();
        verify(m_account, "Account");
        m_result["AccountServer"] = m_account;
    }
    QProcess& node = launch("node", m_hosts.filePath("NetServerManager1.2.exe"), QStringList() << "--protocol=3"
        << "--listen=127.0.0.1" << "--advertise=127.0.0.1" << "--port=0" << "--seeds=127.0.0.1:1"
        << "--identity-directory=" + m_output.filePath("identity") << "--stop-file=" + stopFile("node") << "--run-for-ms=900000");
    m_nodePort = ready("node", "GATEWAY_READY port=(\\d+) pid=\\d+");
    m_nodePid = QString::number(node.processId());
}

void SplitViewerGatewayFixture::startService(const QString& name)
{
    QString exe = m_bin.filePath("SplitViewerServer1.1.exe");
    if (m_mode.isEmpty() || m_mode == "--trial") { exe = m_env.value("SPLITVIEWER_SERVICE_EXE", exe); }
    launch(name, exe, QStringList() << "--gateway-pid=" + m_nodePid << "--stop-file=" + stopFile(name) << "--run-for-ms=900000");
    ready(name, "SPLITVIEWER_SERVICE_READY endpoint=");
}

void SplitViewerGatewayFixture::startClient()
{
    launch("client", m_stack, QStringList() << "--client-stack-host" << "--seeds=127.0.0.1:" + m_nodePort
        << "--protocol=3" << "--address=127.0.0.1" << "--port=" + m_nodePort << "--cache-file=" + m_output.filePath("client.cache")
        << "--stop-file=" + stopFile("client") << "--run-for-ms=900000");
    const QString pid = ready("client", "CLIENT_STACK_STARTED pid=(\\d+)");
    m_env.insert("SPLITVIEWER_ACCOUNT_GATEWAY_PID", pid);
    m_env.insert("SPLITVIEWER_TEST_GATEWAY_PID", pid);
}

int SplitViewerGatewayFixture::run(const QStringList& args)
{
    const QStringList modes = QStringList() << "--trial" << "--offline-trial" << "--transport-only" << "--cold-transport";
    if (args.size() < 2 || args.size() > 3 || (args.size() == 3 && !modes.contains(args.last())))
    {
        fprintf(stderr, "Usage: --verify-gateway <candidate-bin> <new-output-directory> [--trial|--offline-trial|--transport-only|--cold-transport]\n");
        return 2;
    }
    const QFileInfo output(args[1]);
    if (!QFileInfo(args[0]).isDir() || !QDir().mkpath(output.absolutePath()) || !output.dir().mkdir(output.fileName()))
    {
        fprintf(stderr, "Expected an existing candidate directory and a new output directory\n");
        return 2;
    }
    SplitViewerGatewayFixture fixture(QFileInfo(args[0]).absoluteFilePath(), output.absoluteFilePath(), args.value(2));
    try
    {
        if (fixture.m_mode == "--offline-trial") { fixture.trial(); }
        else
        {
            fixture.prepare();
            if (fixture.m_mode.isEmpty() || fixture.m_mode == "--trial") { fixture.account(); }
            else { fixture.transport(); }
        }
        fixture.m_result["pass"] = true;
    }
    catch (const std::exception& e)
    {
        fixture.m_result["error"] = QString::fromUtf8(e.what());
        fprintf(stderr, "%s\n", e.what());
    }
    fixture.finish();
    const QByteArray report = QJsonDocument(fixture.m_result).toJson();
    QFile result(fixture.m_output.filePath("result.json"));
    return result.open(QIODevice::WriteOnly) && result.write(report) == report.size() && result.flush()
        && fixture.m_result["pass"].toBool() ? 0 : 1;
}

void SplitViewerGatewayFixture::finish()
{
    if (m_coldStarted)
    {
        try
        {
            command(m_hosts.filePath("NetClientManagerGuard1.2.exe"), QStringList() << "--destroy");
            m_result["isolatedGuardCleanup"] = 0;
        }
        catch (const std::exception& e)
        {
            m_result["isolatedGuardCleanup"] = QString::fromUtf8(e.what());
            m_result["pass"] = false;
        }
    }
    QJsonObject codes;
    for (int i = m_launchOrder.size() - 1; i >= 0; --i)
    {
        const QString name = m_launchOrder[i];
        QProcess& proc = *m_children.value(name);
        if (proc.state() != QProcess::NotRunning)
        {
            if (name == "mysql")
            {
                try { command(mysqlProgram("mysqladmin"), QStringList() << "--no-defaults" << "--host=127.0.0.1"
                    << "--protocol=TCP" << "--port=" + m_mysqlPort << "--user=root" << "shutdown"); }
                catch (const std::exception&) { m_result["pass"] = false; }
            }
            else
            {
                QFile file(stopFile(name));
                if (!file.open(QIODevice::WriteOnly)) { m_result["pass"] = false; }
            }
            if (!proc.waitForFinished(10000) && proc.state() != QProcess::NotRunning)
            {
                m_result["pass"] = false;
                proc.kill();
                proc.waitForFinished(10000);
            }
        }
        codes[name] = proc.exitCode();
        if (!succeeded(proc)) { m_result["pass"] = false; }
    }
    m_result["ownedProcessExitCodes"] = codes;
    const QStringList privateFiles = QStringList() << "mysql/initialize.sql" << "AccountServer.ini";
    for (const QString& name : privateFiles)
    {
        const QString path = m_output.filePath(name);
        if (QFile::exists(path) && !QFile::remove(path)) { m_result["pass"] = false; }
    }
}
#endif
