#include "SplitViewerAccountTests.h"
#include "Account/AccountTypes.h"
#include "SplitViewerAccountTestConfig.h"
#include "SplitViewerAccountLatency.h"
#include "../../SplitViewer/SplitViewer/SplitViewer.h"
#include "../../SplitViewer/SplitViewer/Config.h"
#include "../../SplitViewer/SplitViewer/SplitViewerAccountController.h"
#include "QtControls/WindowTitleBar.h"
#include "QtControls/PushButton.h"
#include "QtControls/Label.h"
#include "QtControls/LineEdit.h"
#include "CSystem/CSystemAPI.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QScopedValueRollback>
#include <QTextStream>
#include <QTimer>
#include <QtTest/QtTest>
#include <sstream>
#ifdef Q_OS_WIN
#include "SplitViewerHarnessTests.h"
#include <QtNetwork/QTcpServer>
#include <QJsonArray>
#include <QRegularExpression>
#include <QUuid>
#include <windows.h>
#include <exception>
#endif

bool SplitViewerAccountTests::wait(const std::function<bool()>& condition, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < timeoutMs)
    {
        QTest::qWait(g_accountTestConfig.m_eventStepMs);
    }
    return condition();
}

SplitViewerAccountController* SplitViewerAccountTests::controller(QWidget& window)
{
    for (QObject* child : window.children())
    {
        auto* account = dynamic_cast<SplitViewerAccountController*>(child);
        if (account != nullptr)
        {
            return account;
        }
    }
    return nullptr;
}

QWidget* SplitViewerAccountTests::dialog()
{
    for (QWidget* window : QApplication::topLevelWidgets())
    {
        if (window->isVisible() && window->findChild<QWidget*>(QStringLiteral("splitViewerAccountView")) != nullptr)
        {
            return window;
        }
    }
    return nullptr;
}

bool SplitViewerAccountTests::integration(const QString& directory)
{
    if (g_config.m_accountConfig.m_gatewayPid <= 0)
    {
        return false;
    }
    QScopedValueRollback<SplitViewerCoreAccountConfig> original(g_config.m_accountConfig);
    SplitViewerAccountLatency& latency = SplitViewerAccountLatency::instance();
    latency.begin(g_config.m_accountConfig);
    QScopedValueRollback<bool> enabled(g_config.m_accountEnabled, true);
    QScopedValueRollback<std::string> device(g_config.m_accountConfig.m_deviceHex, CSystem::uuid(0));
    SplitViewer window;
    window.resize(1000, 760);
    window.show();
    SplitViewerAccountController* account = controller(window);
    QFile evidence(QDir(directory).filePath(QStringLiteral("account-evidence.txt")));
    if (account == nullptr || !evidence.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        return false;
    }
    QTextStream log(&evidence);
    log.setCodec("UTF-8");
    const bool passed = integrationFlow(account, directory, log);
    window.close();
    const bool closed = wait(
        /** 保持事件循环到本实例线程和窗口实际收敛。 */
        [&window, account]()
        {
            return !window.isVisible() && !account->closingBusy();
        }, g_accountTestConfig.m_closeTimeoutMs);
    const bool measured = latency.write(directory, closed);
    return passed && closed && measured;
}

bool SplitViewerAccountTests::integrationFlow(
    SplitViewerAccountController* account, const QString& directory, QTextStream& log)
{
    const bool connected = wait(
        /** 等真实握手和渠道查询完成，不能把init成功当ready。 */
        [account]()
        {
            return account->state().m_connected && !account->state().m_busy;
        }, g_accountTestConfig.m_timeoutMs);
    log << "connected=" << connected << "\n";
    log.flush();
    if (!connected || account->state().m_authenticated)
    {
        return false;
    }
    account->show(false);
    QWidget* loginDialog = dialog();
    if (loginDialog == nullptr)
    {
        return false;
    }
    LineEdit* login = loginDialog->findChild<LineEdit*>(QStringLiteral("account.login"));
    LineEdit* password = loginDialog->findChild<LineEdit*>(QStringLiteral("account.password"));
    PushButton* registration = loginDialog->findChild<PushButton*>(QStringLiteral("account.register"));
    if (login == nullptr || password == nullptr || registration == nullptr)
    {
        return false;
    }
    const QString username = QStringLiteral("sv_test_") + QString::fromStdString(CSystem::uuid(0));
    login->setText(username);
    password->setText(g_accountTestConfig.m_password);
    QTest::mouseClick(registration, Qt::LeftButton);
    const bool registered = wait(
        /** 等Account实际确认注册/身份，不用按钮状态推断。 */
        [account]()
        {
            return account->state().m_authenticated && !account->state().m_busy;
        }, g_accountTestConfig.m_timeoutMs);
    log << "registered=" << registered << " result=" << account->state().m_result << "\n";
    log.flush();
    if (!registered || account->state().m_vipLevel != 0)
    {
        return false;
    }
    /** 使用同一个实际控制器及Account接线，不直接伪造账号响应
    @param [in] action 已接入的Core账号动作
    @return 原动作完成、业务成功并且后续查询结束为true
    */
    const auto request = [account](SplitViewerCoreAccountAction action) -> bool
    {
        SplitViewerCoreAccountCommand command;
        command.m_action = action;
        return account->submit(command) && wait(
            /** 以原动作及真实Account结果判定，不用网络ready冒充业务完成
            @return 本动作已结算为true
            */
            [account, action]()
            {
                const auto state = account->state();
                return !state.m_busy && state.m_completedAction == action;
            }, g_accountTestConfig.m_timeoutMs) && account->state().m_result == ACCOUNT_OK;
    };
    if (!request(SPLITVIEWER_ACCOUNT_RENEW_SESSION))
    {
        return false;
    }
    QFile fixture(QDir(directory).filePath(g_accountTestConfig.m_fixtureLoginFile));
    if (!fixture.open(QIODevice::WriteOnly) || fixture.write(username.toUtf8()) <= 0)
    {
        return false;
    }
    fixture.close();
    const QString ready = QDir(directory).filePath(g_accountTestConfig.m_fixtureReadyFile);
    if (!wait(
        /** 外层只向本轮独占MySQL插入其他产品VIP，不操作真实数据。 */
        [ready]()
        {
            return QFile::exists(ready);
        }, g_accountTestConfig.m_timeoutMs))
    {
        return false;
    }
    SplitViewerCoreAccountCommand refresh;
    refresh.m_action = SPLITVIEWER_ACCOUNT_REFRESH;
    if (!account->submit(refresh) || !wait(
        /** 其他项目已有VIP后，102再次查询仍应为普通账户。 */
        [account]()
        {
            return !account->state().m_busy && account->state().m_completedAction == SPLITVIEWER_ACCOUNT_REFRESH;
        }, g_accountTestConfig.m_timeoutMs) || account->state().m_vipLevel != 0)
    {
        return false;
    }
    loginDialog->grab().save(QDir(directory).filePath(QStringLiteral("account-authenticated.png")));
    QTest::keyClick(loginDialog, Qt::Key_Escape);
    QTest::qWait(g_accountTestConfig.m_eventStepMs);
    account->show(true);
    const bool questionReady = wait(
        /** 等服务端返回题目及订单，不在产品中生成替代题目。 */
        [account]()
        {
            return account->state().m_orderReady && !account->state().m_busy;
        }, g_accountTestConfig.m_timeoutMs);
    log << "questionReady=" << questionReady << " result=" << account->state().m_result << "\n";
    log.flush();
    if (!questionReady)
    {
        return false;
    }
    // 延迟覆盖所有11个已接入接口；题目仍只做一次正确答案，不展开题库测试
    if (!request(SPLITVIEWER_ACCOUNT_REFRESH_QUESTION) || !request(SPLITVIEWER_ACCOUNT_QUERY_ORDER) ||
        !request(SPLITVIEWER_ACCOUNT_CANCEL_ORDER) || !request(SPLITVIEWER_ACCOUNT_CREATE_ORDER) ||
        !account->state().m_orderReady)
    {
        return false;
    }
    const auto before = account->state();
    log << "question=" << QString::fromUtf8(before.m_question.c_str()) << "\n";
    log.flush();
    int left = 0;
    int right = 0;
    char operation = 0;
    std::istringstream question(before.m_question);
    if (!(question >> left >> operation >> right) || (operation != '+' && operation != '-' && operation != '*'))
    {
        return false;
    }
    const int expected = operation == '+' ? left + right : operation == '-' ? left - right : left * right;
    QWidget* recharge = dialog();
    LineEdit* answer = recharge ? recharge->findChild<LineEdit*>(QStringLiteral("account.answer")) : nullptr;
    PushButton* submit = recharge ? recharge->findChild<PushButton*>(QStringLiteral("account.answerSubmit")) : nullptr;
    if (answer == nullptr || submit == nullptr || !wait(
        /** 快照先于100ms界面刷新到达，等实际按钮可操作。 */
        [submit]()
        {
            return submit->isEnabled();
        }, g_accountTestConfig.m_closeTimeoutMs))
    {
        return false;
    }
    recharge->grab().save(QDir(directory).filePath(QStringLiteral("account-question.png")));
    answer->setText(QString::number(expected));
    QTest::mouseClick(submit, Qt::LeftButton);
    const bool fulfilled = wait(
        /** 等查单成功及后续身份查询完成，不能凭本地答案推断VIP。 */
        [account]()
        {
            const auto state = account->state();
            return state.m_orderFulfilled && !state.m_busy && state.m_authenticated && state.m_vipLevel == 1;
        }, g_accountTestConfig.m_timeoutMs);
    const auto after = account->state();
    log << "fulfilled=" << fulfilled << " duration=" << after.m_orderDurationSeconds << " level=" << after.m_vipLevel <<
        " serverUtc=" << after.m_serverUtc << " vipUntil=" << after.m_vipUntil << "\n";
    log.flush();
    if (!fulfilled || after.m_orderDurationSeconds != 180 || after.m_vipUntil <= after.m_serverUtc ||
        after.m_vipUntil - after.m_serverUtc > 180)
    {
        return false;
    }
    recharge->grab().save(QDir(directory).filePath(QStringLiteral("account-vip.png")));
    SplitViewerCoreAccountCommand logout;
    logout.m_action = SPLITVIEWER_ACCOUNT_LOGOUT;
    if (!account->submit(logout) || !wait(
        /** 退出后由Account清除在线资格。 */
        [account]()
        {
            return !account->state().m_authenticated && !account->state().m_busy;
        }, g_accountTestConfig.m_timeoutMs))
    {
        return false;
    }
    QTest::keyClick(recharge, Qt::Key_Escape);
    account->show(false);
    QWidget* restored = dialog();
    LineEdit* restoredLogin = restored ? restored->findChild<LineEdit*>(QStringLiteral("account.login")) : nullptr;
    LineEdit* restoredPassword = restored ? restored->findChild<LineEdit*>(QStringLiteral("account.password")) : nullptr;
    PushButton* signIn = restored ? restored->findChild<PushButton*>(QStringLiteral("account.signIn")) : nullptr;
    if (restoredLogin == nullptr || restoredPassword == nullptr || signIn == nullptr || !wait(
        /** 退出后的GUI输入组已经恢复，不能直接绕过实际登录按钮。 */
        [signIn]()
        {
            return signIn->isEnabled();
        }, g_accountTestConfig.m_closeTimeoutMs))
    {
        return false;
    }
    restoredLogin->setText(username);
    restoredPassword->setText(g_accountTestConfig.m_password);
    QTest::mouseClick(signIn, Qt::LeftButton);
    const bool signedIn = wait(
        /** 重新密码登录仍读取本项目已发放的VIP。 */
        [account]()
        {
            return account->state().m_authenticated && !account->state().m_busy && account->state().m_vipLevel == 1;
        }, g_accountTestConfig.m_timeoutMs);
    log << "passwordLogin=" << signedIn << "\n";
    log.flush();
    if (!signedIn)
    {
        return false;
    }
    return true;
}

bool SplitViewerAccountTests::run(int id, const QString& directory)
{
    if (id == 229)
    {
        SplitViewerCoreAccountClient client;
        SplitViewerCoreAccountConfig invalid;
        SplitViewerCoreAccountCommand command;
        command.m_action = SPLITVIEWER_ACCOUNT_LOGIN;
        client.poll();
        return !client.state().m_authenticated && !client.state().m_connected && !invalid.isValid() &&
            !client.init(invalid) && !client.submit(command);
    }
    if (id == 233)
    {
        return integration(directory);
    }
    QScopedValueRollback<bool> enabled(g_config.m_accountEnabled, id == 234);
    QScopedValueRollback<std::string> device(g_config.m_accountConfig.m_deviceHex, CSystem::uuid(0));
    QScopedValueRollback<int32_t> gateway(g_config.m_accountConfig.m_gatewayPid, INT32_MAX);
    SplitViewer window;
    window.resize(1000, 760);
    window.show();
    QTest::qWait(g_accountTestConfig.m_eventStepMs);
    auto* account = controller(window);
    auto* login = window.findChild<PushButton*>(QStringLiteral("splitViewer.accountEntry"));
    auto* vip = window.findChild<PushButton*>(QStringLiteral("splitViewer.rechargeEntry"));
    QFile evidence(QDir(directory).filePath(QStringLiteral("account-checks.txt")));
    if (!evidence.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        return false;
    }
    QTextStream log(&evidence);
    bool timedOut = false;
    QTimer watchdog;
    watchdog.setSingleShot(true);
    QObject::connect(&watchdog, &QTimer::timeout,
        /** 非模态路由回归时，也能关闭本测试进程的账户窗并记录失败。 */
        [&timedOut]()
        {
            timedOut = true;
            QWidget* accountDialog = dialog();
            if (accountDialog != nullptr)
            {
                accountDialog->close();
            }
        });
    watchdog.start(g_accountTestConfig.m_timeoutMs);
    bool passed = account != nullptr && login != nullptr && vip != nullptr && login->isVisible() && vip->isVisible();
    if (passed && id == 230)
    {
        auto* maximize = window.findChild<PushButton*>(QStringLiteral("windowMaximize"));
        passed = maximize != nullptr;
        if (passed)
        {
            QTest::mouseClick(maximize, Qt::LeftButton);
            passed = wait(
                /** 系统状态已成为最大化才继续。 */
                [&window]()
                {
                    return window.isMaximized();
                }, g_accountTestConfig.m_closeTimeoutMs);
            QTest::mouseClick(maximize, Qt::LeftButton);
            passed = passed && wait(
                /** 第二次操作恢复普通窗口。 */
                [&window]()
                {
                    return !window.isMaximized();
                }, g_accountTestConfig.m_closeTimeoutMs);
            window.grab().save(QDir(directory).filePath(QStringLiteral("title-account-entry.png")));
        }
    }
    if (passed && (id == 231 || id == 232))
    {
        QTest::mouseClick(id == 231 ? login : vip, Qt::LeftButton);
        QWidget* first = dialog();
        passed = first != nullptr;
        if (passed)
        {
            QTest::qWait(g_accountTestConfig.m_eventStepMs);
            const auto* summary = first->findChild<Label*>(QStringLiteral("accountSummary"));
            passed = summary != nullptr && summary->text().contains(g_config.m_accountInvalidText);
            log << "summary=" << passed << "\n";
            if (id == 231)
            {
                QTest::mouseClick(login, Qt::LeftButton);
                passed = passed && dialog() == first;
                log << "reuse=" << passed << "\n";
                const QPoint center = window.centralWidget()->mapToGlobal(window.centralWidget()->rect().center());
                passed = passed && (first->frameGeometry().center() - center).manhattanLength() <= 4;
                log << "centerDistance=" << (first->frameGeometry().center() - center).manhattanLength() << "\n";
            }
            else
            {
                const auto* password = first->findChild<LineEdit*>(QStringLiteral("account.password"));
                const auto* qr = first->findChild<Label*>(QStringLiteral("account.qr"));
                passed = passed && password != nullptr && password->isVisible() && password->echoMode() == QLineEdit::Password &&
                    qr != nullptr && !qr->isVisible();
            }
            first->grab().save(QDir(directory).filePath(QStringLiteral("account-initial-dialog.png")));
            log << "beforeClose=" << passed << "\n";
            QTest::keyClick(first, Qt::Key_Escape);
            const bool closed = wait(
                /** 托管窗口已关闭，主窗口仍保持可用。 */
                []()
                {
                    return dialog() == nullptr;
                }, g_accountTestConfig.m_closeTimeoutMs);
            log << "closed=" << closed << "\n";
            passed = passed && closed;
        }
    }
    window.close();
    passed = passed && wait(
        /** 关闭包含无网关网络任务时也必须完成所属回收。 */
        [&window, account]()
        {
            return !window.isVisible() && account != nullptr && !account->closingBusy();
        }, g_accountTestConfig.m_closeTimeoutMs);
    log << "closedAll=" << passed << " timeout=" << timedOut << "\n";
    return passed && !timedOut;
}
#ifdef Q_OS_WIN
QString SplitViewerGatewayFixture::mysqlProgram(const QString& name) const
{
    return QDir(m_env.value("MYSQL_HOME", "C:/mysql-8.4.13-winx64")).absoluteFilePath("bin/" + name + ".exe");
}

QByteArray SplitViewerGatewayFixture::sql(const QString& statement) const
{
    return command(mysqlProgram("mysql"), QStringList() << "--no-defaults" << "--host=127.0.0.1" << "--protocol=TCP"
        << "--port=" + m_mysqlPort << "--user=root" << "--batch" << "--skip-column-names" << "--database=splitviewer_test"
        << "--execute=" + statement);
}

void SplitViewerGatewayFixture::sampleResources()
{
    QFile report(m_output.filePath("resources.csv"));
    require(report.open(QIODevice::WriteOnly | QIODevice::Append), report.fileName());
    QTextStream stream(&report);
    if (report.size() == 0) { stream << "monotonic_s,process,pid,private_bytes,working_set,handles,cpu_s,threads\n"; }
    for (const QString& name : m_launchOrder)
    {
        const QProcess& proc = *m_children.value(name);
        if (proc.state() == QProcess::NotRunning || !proc.pid()) { continue; }
        uint64_t bytes = 0, working = 0, cpu = 0;
        uint32_t handles = 0, threads = 0;
        require(CSystem::queryProcessResources(reinterpret_cast<uintptr_t>(proc.pid()->hProcess), bytes, working,
            cpu, handles, threads), "Resource query failed: " + name);
        stream << m_clock.elapsed() / 1000.0 << ',' << name << ',' << proc.processId() << ',' << bytes << ',' << working
            << ',' << handles << ',' << cpu / 10000000.0 << ',' << threads << '\n';
    }
    stream.flush();
    require(report.flush(), report.fileName());
}

void SplitViewerGatewayFixture::account()
{
    const QDir mysql(QFileInfo(mysqlProgram("mysql")).absolutePath() + "/..");
    const QDir db(m_output.filePath("mysql"));
    require(db.mkpath("data") && db.mkpath("tmp"), "Create private MySQL directory");
    QTcpServer probe;
    require(probe.listen(QHostAddress::LocalHost, 0), "Allocate loopback port");
    m_mysqlPort = QString::number(probe.serverPort());
    probe.close();
    m_password = QUuid::createUuid().toString().remove(QRegExp("[{}-]"));
    m_mysqlEnv = m_env;
    m_mysqlEnv.insert("MYSQL_PWD", m_password);
    QStringList args = QStringList() << "--no-defaults" << "--basedir=" + mysql.absolutePath()
        << "--datadir=" + db.filePath("data") << "--tmpdir=" + db.filePath("tmp") << "--innodb-buffer-pool-size=32M" << "--console";
    const QString server = mysqlProgram("mysqld");
    QProcess bootstrap;
    bootstrap.setProcessEnvironment(m_env);
    bootstrap.setProcessChannelMode(QProcess::MergedChannels);
    bootstrap.setStandardOutputFile(m_output.filePath("mysql-bootstrap.log"));
    bootstrap.start(server, args + QStringList("--initialize-insecure"));
    require(bootstrap.waitForStarted() && bootstrap.waitForFinished(120000) && succeeded(bootstrap), "MySQL bootstrap failed");
    const QString init = db.filePath("initialize.sql");
    write(init, "ALTER USER 'root'@'localhost' IDENTIFIED BY '" + m_password.toLatin1() +
        "';\nCREATE DATABASE splitviewer_test;\n");
    QProcess& database = launch("mysql", server, args << "--bind-address=127.0.0.1" << "--port=" + m_mysqlPort
        << "--mysqlx=OFF" << "--init-file=" + init << "--pid-file=" + db.filePath("owned.pid"));
    QElapsedTimer timer;
    timer.start();
    for (;;)
    {
        try { if (sql("SELECT 1") == "1") { break; } }
        catch (const std::exception&) {}
        require(timer.elapsed() < 20000 && !database.waitForFinished(100), "Private database did not become ready");
    }
    require(QFile::remove(init), init);
    const QString config = m_output.filePath("AccountServer.ini");
    write(config, "[MySQL]\nHost=127.0.0.1\nPort=" + m_mysqlPort.toLatin1() + "\nUser=root\nPassword=" +
        m_password.toLatin1() + "\nDatabase=splitviewer_test\n");
    launch("account", m_account, QStringList() << "--protocol=3" << "--gateway-pid=" + m_nodePid << "--database=" + config
        << "--math-vip=1" << "--stop-file=" + stopFile("account") << "--run-for-ms=900000");
    ready("account", "ACCOUNT_READY endpoint=");
    startService("service");
    startClient();
    m_env.insert("SPLITVIEWER_ACCOUNT_DEVICE_FILE", m_output.filePath("device.ini"));
    if (m_mode == "--trial") { trial(); return; }
    const QDir gui(m_output.filePath("ui"));
    QProcess& test = launch("gui", m_bin.filePath("SplitViewerTest1.1.exe"),
        QStringList() << "--ui-audit" << gui.absolutePath() << "--cases=233,241");
    QByteArray before;
    QString query;
    timer.restart();
    qint64 nextSample = 0;
    while (!test.waitForFinished(50) && test.state() != QProcess::NotRunning)
    {
        require(timer.elapsed() < 180000, "Account GUI batch timeout");
        if (timer.elapsed() >= nextSample)
        {
            sampleResources();
            nextSample = timer.elapsed() + 500;
        }
        if (!before.isEmpty()) { continue; }
        const QByteArray login = read(gui.filePath("233/account-fixture-login.txt"));
        if (login.isEmpty()) { continue; }
        const QString user = QString::fromLatin1(login);
        require(QRegularExpression("\\Asv_test_[0-9a-f]{32}\\z").match(user).hasMatch(), "Invalid fixture user");
        const QString predicate = " FROM account_users WHERE login='" + user + "'";
        sql("INSERT INTO account_vip(user_id,product,until_utc,level) SELECT user_id,101,UNIX_TIMESTAMP()+3600,3" + predicate);
        query = "SELECT product,level,until_utc FROM account_vip WHERE user_id=(SELECT user_id" + predicate + ")";
        before = sql(query + " AND product=101");
        require(!before.isEmpty(), "Other-product fixture not created");
        write(gui.filePath("233/account-fixture-ready"), "owned database only");
    }
    require(succeeded(test) && !before.isEmpty() && read(gui.filePath("ui-results.txt")).trimmed().endsWith("total=2 failures=0"),
        "Account GUI cases failed");
    // 延迟及成功次数在生成 CSV 的用例内断言；汇总报告保留逐接口数据。
    const auto rows = read(gui.filePath("233/account-latency-summary.csv")).trimmed().split('\n');
    require(rows.size() > 1, "Missing account latency samples");
    const auto columns = rows.first().trimmed().split(',');
    QJsonObject latency;
    for (int i = 1; i < rows.size(); ++i)
    {
        const auto cells = rows[i].trimmed().split(',');
        require(cells.size() == columns.size() && cells.size() >= 2, "Invalid latency CSV");
        QJsonObject row;
        for (int j = 0; j < columns.size(); ++j) { row[QString::fromLatin1(columns[j])] = QString::fromLatin1(cells[j]); }
        latency[QString::fromLatin1(cells[1])] = row;
    }
    const QByteArray after = sql(query + " AND product=101");
    const QByteArray vip = sql(query + " AND product=102");
    require(before == after && vip.startsWith("102\t1\t"), "Product VIP isolation failed");
    m_result["accountLatency"] = latency;
    m_result["otherProductBefore"] = QString::fromUtf8(before);
    m_result["otherProductAfter"] = QString::fromUtf8(after);
    m_result["splitViewerVip"] = QString::fromUtf8(vip);
    m_result["guiExit"] = test.exitCode();
}
#endif
