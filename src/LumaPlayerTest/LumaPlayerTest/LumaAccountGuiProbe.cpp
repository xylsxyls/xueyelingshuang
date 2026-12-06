#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "LumaAccountGuiProbe.h"
#include "LumaPlayer.h"
#include "Config.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <QApplication>
#include <QMouseEvent>
#include <QLineEdit>
#include <QPushButton>
#include <QLabel>
#include <QSaveFile>
#include <QJsonObject>
#include <QJsonArray>
#include <QEventLoop>
#include <algorithm>
#include <QJsonDocument>
#include <QUuid>
#include <QRegExp>
#include <QDateTime>
#include <QFileInfo>
#include <QDir>
#include <QProcess>
#include <QTemporaryDir>
#include <cstring>
#include <new>

LumaAccountGuiProbe::LumaAccountGuiProbe(LumaPlayer* player, const std::shared_ptr<LumaPlayerAccountTask>& task, const QString& output,
    bool connectionRecovery) :
    m_player(player), m_task(task), m_output(output), m_login(QStringLiteral("gui_") + QUuid::createUuid().toString().remove('{').remove('}').remove('-')),
    m_stage(0), m_entered(0), m_completed(false), m_answerSubmittedUtc(0), m_grantedUntil(0),
    m_recoveryStage(connectionRecovery ? 0 : 2)
{
    QObject::connect(&m_timer, &QTimer::timeout, this, [this]() { tick(); });
}
void LumaAccountGuiProbe::start()
{
    LumaPlayerAccountTask startup;
    if (!startup.snapshot().m_connecting || startup.snapshot().m_category != 0)
    {
        finish(false, QStringLiteral("Queued account startup must show connecting without authorizing identity"));
        return;
    }
    // Dirty storage exposes missing scalar initialization before networking can overwrite it.
    void* memory = ::operator new(sizeof(LumaPlayerAccountState));
    std::memset(memory, 0x5a, sizeof(LumaPlayerAccountState));
    LumaPlayerAccountState* state = new(memory) LumaPlayerAccountState();
    const bool initialized = !state->m_connected && !state->m_connecting && state->m_networkResult == NI_OK &&
        state->m_networkDetail == 0 && !state->m_busy && state->m_category == 0 &&
        state->m_level == 0 && state->m_result == 0 && state->m_revision == 0 &&
        state->m_login.empty() && state->m_question.empty() && !state->m_mathEnabled &&
        state->m_orderState == ACCOUNT_ORDER_CANCELLED && state->m_vipUntil == 0 && state->m_fulfilledUntil == 0;
    state->~LumaPlayerAccountState();
    ::operator delete(memory);
    if (!initialized) { finish(false, QStringLiteral("Account state initialization regression")); return; }
    m_elapsed.start();
    m_player->resize(g_config.m_minWindowWidth, m_player->height());
    if (m_recoveryStage == 0)
    {
        QEvent enter(QEvent::Enter);
        QApplication::sendEvent(m_player, &enter);
        const QPoint top(m_player->width() / 2, 1);
        QMouseEvent move(QEvent::MouseMove, top, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(m_player, &move);
    }
    m_timer.start(50);
}
bool LumaAccountGuiProbe::completed() const { return m_completed; }

void LumaAccountGuiProbe::finish(bool success, const QString& reason)
{
    m_timer.stop();
    m_completed = success;
    QJsonObject result;
    result[QStringLiteral("pass")] = success;
    result[QStringLiteral("stage")] = m_stage;
    result[QStringLiteral("reason")] = reason;
    result[QStringLiteral("realQtDialog")] = true;
    result[QStringLiteral("realAccountServer")] = true;
    result[QStringLiteral("connectionRecovery")] = QFileInfo::exists(m_output + QStringLiteral("/reconnect.ready"));
    QJsonArray requests;
    const std::vector<LumaPlayerAccountSample> samples = m_task->takeRequestSamples();
    for (const LumaPlayerAccountSample& sample : samples)
    {
        QJsonObject request;
        request.insert(QLatin1String("id"), QString::fromStdString(std::to_string(sample.m_id)));
        request.insert(QLatin1String("generation"), QString::fromStdString(std::to_string(sample.m_generation)));
        request.insert(QLatin1String("operation"), static_cast<int>(sample.m_operation));
        request.insert(QLatin1String("transport"), sample.m_transport);
        request.insert(QLatin1String("accountResult"), sample.m_result);
        request.insert(QLatin1String("microseconds"), static_cast<double>(sample.m_microseconds));
        requests.append(request);
    }
    result[QStringLiteral("requests")] = requests;
    QSaveFile file(m_output + QStringLiteral("/account-gui.json"));
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(result).toJson()) < 0 || !file.commit()) { m_completed = false; }
    QWidget* modal = QApplication::activeModalWidget();
    if (modal) { modal->close(); }
    m_player->close();
    if (!m_completed) { QTimer::singleShot(2000, qApp, []() { QCoreApplication::exit(1); }); }
}

void LumaAccountGuiProbe::tick()
{
    if (m_elapsed.elapsed() > 90000) { finish(false, QStringLiteral("Account GUI deadline")); return; }
    const LumaPlayerAccountState state = m_task->snapshot();
    if (m_recoveryStage == 0)
    {
        if (m_elapsed.elapsed() < 500)
        {
            return;
        }
        m_recoveryStage = 1;
        clickTitle(false);
        return;
    }
    if (m_recoveryStage == 1)
    {
        QWidget* dialog = QApplication::activeModalWidget();
        if (!dialog || state.m_connecting)
        {
            return;
        }
        QLabel* status = dialog->findChild<QLabel*>(QStringLiteral("account.status"));
        QPushButton* retry = dialog->findChild<QPushButton*>(QStringLiteral("account.refresh"));
        if (state.m_connected || state.m_networkResult != NI_TIMEOUT || !status || !retry ||
            state.m_category != 0 || state.m_level != 0)
        {
            finish(false, QStringLiteral("Connection terminal state still waiting, retry unavailable, or offline identity leaked"));
            return;
        }
        if (!retry->isEnabled() || retry->text() != g_config.m_accountReconnect ||
            status->text().contains(g_config.m_accountConnecting))
        {
            return;
        }
        const QString marker = m_output + QStringLiteral("/reconnect.ready");
        if (!QFileInfo::exists(marker))
        {
            dialog->grab().save(m_output + QStringLiteral("/connection-failed.png"));
            QSaveFile signal(marker);
            if (!signal.open(QIODevice::WriteOnly) || signal.write("ready") != 5 || !signal.commit())
            {
                finish(false, QStringLiteral("Cannot signal connection retry fixture"));
            }
            return;
        }
        if (!QFileInfo::exists(m_output + QStringLiteral("/service.ready")))
        {
            return;
        }
        retry->click();
        const LumaPlayerAccountState retried = m_task->snapshot();
        if (!retried.m_connecting && !retried.m_connected)
        {
            finish(false, QStringLiteral("Retry did not schedule connection on original task"));
            return;
        }
        m_recoveryStage = 2;
        dialog->findChild<QPushButton*>(QStringLiteral("account.close"))->click();
        return;
    }
    if (m_stage == 0)
    {
        if (state.m_category != 0) { finish(false, QStringLiteral("Client did not initialize as illegal")); return; }
        QEvent enter(QEvent::Enter);
        QApplication::sendEvent(m_player, &enter);
        const QPoint point(m_player->width() / 2, 1);
        QMouseEvent move(QEvent::MouseMove, point, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(m_player, &move);
        m_entered = m_elapsed.elapsed();
        m_stage = 1;
        return;
    }
    if (m_stage == 1)
    {
        if (!state.m_connected || state.m_busy || m_elapsed.elapsed() - m_entered < 500) { return; }
        m_stage = 2; // DialogManager进入模态事件循环前推进阶段。
        m_player->grab().save(m_output + QStringLiteral("/title-entries-minimum.png"));
        clickTitle(false);
        return;
    }
    if (m_stage == 6)
    {
        if (QApplication::activeModalWidget())
        {
            return;
        }
        m_stage = 7;
        clickTitle(true);
        return;
    }
    QWidget* modal = QApplication::activeModalWidget();
    if (!modal) { return; }
    if (m_stage >= 7)
    {
        QLabel* identity = modal->findChild<QLabel*>(QStringLiteral("account.identity"));
        QLabel* qr = modal->findChild<QLabel*>(QStringLiteral("account.demoQr"));
        QLineEdit* answer = modal->findChild<QLineEdit*>(QStringLiteral("account.answer"));
        QPushButton* submit = modal->findChild<QPushButton*>(QStringLiteral("account.answerSubmit"));
        QPushButton* question = modal->findChild<QPushButton*>(QStringLiteral("account.recharge"));
        if (!identity || !qr || !answer || !submit || !question || !qr->isVisible() ||
            !qr->pixmap() || qr->pixmap()->isNull() || !modal->rect().contains(qr->mapTo(modal, QPoint(0, 0))))
        {
            finish(false, QStringLiteral("Independent recharge controls or QR missing"));
            return;
        }
        if (m_stage == 7 && question->isEnabled())
        {
            m_stage = 8;
            question->click();
        }
        else if (m_stage == 8 && !state.m_busy && !state.m_question.empty() && submit->isEnabled())
        {
            QRegExp expression(QStringLiteral("^(-?[0-9]+)\\s*([+*\\-])\\s*(-?[0-9]+)\\s*=\\s*\\?$"));
            if (!expression.exactMatch(QString::fromUtf8(state.m_question.c_str())))
            {
                finish(false, QStringLiteral("Unexpected server question"));
                return;
            }
            const int32_t left = expression.cap(1).toInt();
            const int32_t right = expression.cap(3).toInt();
            const QString operation = expression.cap(2);
            const int32_t expected = operation == QStringLiteral("+") ? left + right :
                operation == QStringLiteral("-") ? left - right : left * right;
            m_answer = QString::number(expected);
            answer->setText(QString::number(expected + 1));
            m_stage = 9;
            submit->click();
        }
        else if (m_stage == 9 && !state.m_busy && state.m_result == ACCOUNT_WRONG_ANSWER && submit->isEnabled())
        {
            if (state.m_category != 1 || state.m_level != 0 || state.m_vipUntil != 0)
            {
                finish(false, QStringLiteral("Wrong answer granted VIP"));
                return;
            }
            answer->setText(m_answer);
            m_answerSubmittedUtc = static_cast<uint64_t>(QDateTime::currentMSecsSinceEpoch() / 1000);
            m_stage = 10;
            submit->click();
        }
        else if (m_stage == 10 && !state.m_busy && state.m_category == 2 && identity->text().contains(QStringLiteral("VIP1")))
        {
            const uint64_t now = static_cast<uint64_t>(QDateTime::currentMSecsSinceEpoch() / 1000);
            if (state.m_level != 1 || state.m_vipUntil < m_answerSubmittedUtc + 180 || state.m_vipUntil > now + 180 ||
                state.m_orderState != ACCOUNT_ORDER_FULFILLED || state.m_fulfilledUntil != state.m_vipUntil || submit->isEnabled())
            {
                finish(false, QStringLiteral("Server VIP duration or fulfilled order mismatch"));
                return;
            }
            m_grantedUntil = state.m_vipUntil;
            modal->grab().save(m_output + QStringLiteral("/recharge-vip1.png"));
            LumaPlayerAccountCommand repeated = {};
            repeated.m_operation = ACCOUNT_ANSWER_QUESTION;
            repeated.m_answer = m_answer.toStdString();
            m_stage = 11;
            if (!m_task->submit(repeated))
            {
                finish(false, QStringLiteral("Cannot submit duplicate-order regression"));
            }
        }
        else if (m_stage == 11 && !state.m_busy)
        {
            if (state.m_result != ACCOUNT_OK || state.m_vipUntil != m_grantedUntil ||
                state.m_fulfilledUntil != m_grantedUntil || state.m_level != 1)
            {
                finish(false, QStringLiteral("Duplicate order changed entitlement"));
                return;
            }
            LumaPlayerAccountCommand command = {};
            command.m_operation = ACCOUNT_REFRESH_SESSION;
            m_stage = 12;
            if (!m_task->submit(command)) { finish(false, QStringLiteral("Cannot refresh session")); }
        }
        else if (m_stage >= 12 && m_stage <= 16 && !state.m_busy)
        {
            if (state.m_result != ACCOUNT_OK || state.m_category != 2 || state.m_vipUntil != m_grantedUntil)
            {
                finish(false, QStringLiteral("Order/session operation lost identity or VIP"));
                return;
            }
            if (m_stage == 16)
            {
                finish(state.m_orderState == ACCOUNT_ORDER_CANCELLED,
                    QStringLiteral("Real login/VIP/180s/idempotence/refresh/query/new-question/cancel and request timings"));
                return;
            }
            LumaPlayerAccountCommand command = {};
            command.m_operation = m_stage == 12 ? ACCOUNT_QUERY_ORDER : m_stage == 13 ? ACCOUNT_CREATE_MATH_ORDER :
                m_stage == 14 ? ACCOUNT_REFRESH_QUESTION : ACCOUNT_CANCEL_ORDER;
            ++m_stage;
            if (!m_task->submit(command)) { finish(false, QStringLiteral("Cannot submit order boundary operation")); }
        }
        return;
    }
    QLineEdit* login = modal->findChild<QLineEdit*>(QStringLiteral("account.login"));
    QLineEdit* password = modal->findChild<QLineEdit*>(QStringLiteral("account.password"));
    QLabel* identity = modal->findChild<QLabel*>(QStringLiteral("account.identity"));
    if (!login || !password || !identity) { finish(false, QStringLiteral("Account dialog controls missing")); return; }
    if (m_stage == 2)
    {
        login->setText(m_login);
        password->setText(QStringLiteral("gui-test-password-123"));
        m_stage = 3;
        modal->findChild<QPushButton*>(QStringLiteral("account.register"))->click();
    }
    else if (m_stage == 3 && !state.m_busy && state.m_category == 1)
    {
        if (state.m_level != 0 || QString::fromUtf8(state.m_login.c_str()) != m_login || !identity->text().contains(QStringLiteral("VIP0"))) { return; }
        modal->grab().save(m_output + QStringLiteral("/account-vip0.png"));
        m_stage = 4;
        modal->findChild<QPushButton*>(QStringLiteral("account.logout"))->click();
    }
    else if (m_stage == 4 && !state.m_busy && state.m_category == 0 &&
        modal->findChild<QPushButton*>(QStringLiteral("account.signIn"))->isEnabled())
    {
        login->setText(m_login);
        password->setText(QStringLiteral("gui-test-password-123"));
        m_stage = 5;
        modal->findChild<QPushButton*>(QStringLiteral("account.signIn"))->click();
    }
    else if (m_stage == 5 && !state.m_busy && state.m_category == 1 && state.m_level == 0)
    {
        m_stage = 6;
        modal->findChild<QPushButton*>(QStringLiteral("account.close"))->click();
    }
}

void LumaAccountGuiProbe::clickTitle(bool recharge)
{
    QEvent enter(QEvent::Enter);
    QApplication::sendEvent(m_player, &enter);
    const QPoint top(m_player->width() / 2, 1);
    QMouseEvent move(QEvent::MouseMove, top, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(m_player, &move);
    // Closing a modal may hide the title; let its real reveal animation finish before clicking.
    QTimer::singleShot(500, this, [this, recharge]() {
        if (m_completed) { return; }
        int32_t x = m_player->width() - g_config.m_titleMargin - 5 * g_config.m_titleButtonSize -
            5 * g_config.m_titleButtonGap - g_config.m_windowButtonGroupGap - g_config.m_accountTitleWidth / 2;
        if (recharge)
        {
            x -= g_config.m_accountTitleWidth / 2 + g_config.m_titleButtonGap + g_config.m_rechargeTitleWidth / 2;
        }
        const QPoint point(x, g_config.m_topOverlayHeight / 2);
        QMouseEvent press(QEvent::MouseButtonPress, point, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease, point, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(m_player, &press);
        QApplication::sendEvent(m_player, &release);
    });
}

/** 并发启动独立播放器测试进程，每个进程只有一个网关生命周期执行者。
@param [in] clients 同时启动的进程数
@param [in] seconds 每个进程的负载窗口秒数
@param [in] output 本批汇总报告目录
@return 所有进程完成并通过请求数、延迟与退出状态检查时返回0
*/
static int32_t RunAccountLoadProcesses(int32_t clients, int32_t seconds, const QString& output)
{
    QTemporaryDir batch(QDir(output).absoluteFilePath(QStringLiteral("load-XXXXXX")));
    if (!batch.isValid())
    {
        return 1;
    }
    std::vector<std::unique_ptr<QProcess>> workers;
    QElapsedTimer deadline;
    deadline.start();
    for (int32_t i = 0; i < clients; ++i)
    {
        const QString folder = QDir(batch.path()).filePath(QString::number(i));
        if (!QDir().mkpath(folder))
        {
            return 1;
        }
        QStringList arguments;
        arguments << "--mode" << "account-load" << "--clients" << "1" << "--seconds" << QString::number(seconds)
            << "--account-gateway-pid" << QString::number(g_config.m_accountGatewayPid) << "--output" << folder;
        workers.push_back(std::unique_ptr<QProcess>(new QProcess()));
        workers.back()->start(QCoreApplication::applicationFilePath(), arguments);
    }
    QJsonArray samples;
    std::vector<int64_t> latency;
    int64_t submitted = 0;
    bool passed = true;
    for (int32_t i = 0; i < clients; ++i)
    {
        QProcess& worker = *workers[i];
        const int remaining = static_cast<int>(qMax<qint64>(0, (seconds + 50) * 1000 - deadline.elapsed()));
        if ((worker.state() != QProcess::NotRunning && !worker.waitForFinished(remaining)) ||
            worker.exitStatus() != QProcess::NormalExit || worker.exitCode() != 0)
        {
            passed = false;
        }
        QFile file(QDir(batch.path()).filePath(QString::number(i) + QStringLiteral("/account-load.json")));
        if (!file.open(QIODevice::ReadOnly))
        {
            passed = false;
            continue;
        }
        const QJsonObject report = QJsonDocument::fromJson(file.readAll()).object();
        passed = report.value("pass").toBool() && passed;
        submitted += static_cast<int64_t>(report.value("submitted").toDouble());
        const QJsonArray rows = report.value("samples").toArray();
        for (int j = 0; j < rows.size(); ++j)
        {
            QJsonObject row = rows.at(j).toObject();
            row.insert("client", i);
            samples.append(row);
            latency.push_back(static_cast<int64_t>(row.value("microseconds").toDouble()));
        }
    }
    passed = passed && samples.size() == submitted + clients && !latency.empty();
    std::sort(latency.begin(), latency.end());
    QJsonObject report;
    report.insert("pass", passed);
    report.insert("clients", clients);
    report.insert("windowSeconds", seconds);
    report.insert("submitted", static_cast<double>(submitted));
    report.insert("settledIncludingInitialChannels", samples.size());
    if (!latency.empty())
    {
        report.insert("p95Microseconds", static_cast<double>(latency[(latency.size() - 1) * 95 / 100]));
        report.insert("p99Microseconds", static_cast<double>(latency[(latency.size() - 1) * 99 / 100]));
    }
    report.insert("samples", samples);
    const QByteArray bytes = QJsonDocument(report).toJson();
    QSaveFile file(QDir(output).filePath(QStringLiteral("account-load.json")));
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit() && passed ? 0 : 1;
}

int32_t LumaAccountGuiProbe::runLoad(int32_t clients, int32_t seconds, const QString& output)
{
    if (clients < 1 || clients > 8 || seconds < 1 || seconds > 30)
    {
        return 1;
    }
    if (clients > 1)
    {
        return RunAccountLoadProcesses(clients, seconds, output);
    }
    LumaPlayerAccountSession session;
    QEventLoop loop;
    QTimer timer;
    QElapsedTimer elapsed;
    elapsed.start();
    int64_t windowStart = -1;
    bool failed = false;
    uint64_t submitted = 0;
    uint64_t settled = 0;
    std::vector<int64_t> latencies;
    QJsonArray samples;
    QObject::connect(&timer, &QTimer::timeout, &loop, [&]() {
        const std::shared_ptr<LumaPlayerAccountTask> task = session.task();
        const std::vector<LumaPlayerAccountSample> measured = task->takeRequestSamples();
        for (const LumaPlayerAccountSample& item : measured)
        {
            ++settled;
            if (item.m_transport != NI_RPC_SUCCESS || item.m_result != ACCOUNT_OK || item.m_microseconds < 0)
            {
                failed = true;
            }
            latencies.push_back(item.m_microseconds);
            QJsonObject row;
            row.insert(QLatin1String("client"), 0);
            row.insert(QLatin1String("operation"), static_cast<int>(item.m_operation));
            row.insert(QLatin1String("microseconds"), static_cast<double>(item.m_microseconds));
            row.insert(QLatin1String("transport"), item.m_transport);
            row.insert(QLatin1String("result"), item.m_result);
            samples.append(row);
        }
        const LumaPlayerAccountState state = task->snapshot();
        if (!state.m_connected && !state.m_connecting && elapsed.elapsed() > 1000)
        {
            failed = true;
        }
        if (windowStart >= 0 && elapsed.elapsed() - windowStart < seconds * 1000 && state.m_connected && !state.m_busy)
        {
            LumaPlayerAccountCommand command = {};
            command.m_operation = ACCOUNT_QUERY_CHANNELS;
            if (task->submit(command))
            {
                ++submitted;
            }
        }
        if (windowStart < 0 && state.m_connected && !state.m_busy)
        {
            windowStart = elapsed.elapsed();
        }
        if (failed || (windowStart >= 0 && elapsed.elapsed() - windowStart >= seconds * 1000 && !state.m_busy) ||
            elapsed.elapsed() > (seconds + 40) * 1000)
        {
            loop.quit();
        }
    });
    timer.start(20);
    loop.exec();
    timer.stop();
    const bool balanced = settled == submitted + static_cast<uint64_t>(clients);
    std::sort(latencies.begin(), latencies.end());
    const int64_t p95 = latencies.empty() ? INT64_MAX : latencies[(latencies.size() - 1) * 95 / 100];
    const int64_t p99 = latencies.empty() ? INT64_MAX : latencies[(latencies.size() - 1) * 99 / 100];
    const bool passed = !failed && balanced && windowStart >= 0 && elapsed.elapsed() - windowStart >= seconds * 1000 &&
        submitted >= static_cast<uint64_t>(clients * seconds) && p95 <= 500000 && p99 <= 1000000;
    QJsonObject report;
    report.insert(QLatin1String("pass"), passed);
    report.insert(QLatin1String("clients"), clients);
    report.insert(QLatin1String("windowSeconds"), seconds);
    report.insert(QLatin1String("submitted"), static_cast<double>(submitted));
    report.insert(QLatin1String("settledIncludingInitialChannels"), static_cast<double>(settled));
    report.insert(QLatin1String("p95Microseconds"), static_cast<double>(p95));
    report.insert(QLatin1String("p99Microseconds"), static_cast<double>(p99));
    report.insert(QLatin1String("samples"), samples);
    QSaveFile file(output + QStringLiteral("/account-load.json"));
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(report).toJson()) < 0 || !file.commit())
    {
        return 1;
    }
    return passed ? 0 : 1;
}

int32_t LumaAccountGuiProbe::runStateTests(const QString& output)
{
    // 此任务不启动线程；仅测试构建开放访问权限，以推进单调时间而不等待真实会话过期。
    LumaPlayerAccountTask task;
    NetInterfaceMessageHandle message = nullptr;
    bool passed = accountClientCreate(101, &task.m_account) == ACCOUNT_OK;
    passed = passed && accountClientSetConnection(task.m_account, 1) == ACCOUNT_OK;
    passed = passed && NetInterface::messageCreate(&message) == NI_OK;
    const auto text = [&](uint32_t field, const std::string& value) -> bool {
        return NetInterface::messageSetValue(message, 0, field, 4,
            reinterpret_cast<const uint8_t*>(value.data()), static_cast<uint32_t>(value.size())) == NI_OK;
    };
    const auto number = [&](uint32_t field, uint64_t value, uint32_t size) -> bool {
        uint8_t bytes[8] = {};
        for (uint32_t index = 0; index < size; ++index)
        {
            bytes[index] = static_cast<uint8_t>(value >> (index * 8));
        }
        return NetInterface::messageSetValue(message, 0, field, size == 4 ? 1 : 2, bytes, size) == NI_OK;
    };
    // BuildRequest只用于本地协议夹具登记请求；产品路径仍调用绑定发送器的Request。
    const auto reply = [&](uint64_t id, uint32_t operation, int32_t code) -> bool {
        uint8_t bytes[8192] = {};
        uint8_t request[8192] = {};
        uint32_t size = 0;
        uint32_t requestSize = 0;
        if (!number(ACCOUNT_FIELD_RESULT, code, 4) || NetInterface::messageSetCode(message, code, nullptr, 0) != NI_OK ||
            NetInterface::messageEncode(message, bytes, sizeof(bytes), &size) != NI_OK ||
            accountClientBuildRequest(task.m_account, operation, id, bytes, size,
                request, sizeof(request), &requestSize) != NI_OK)
        {
            return false;
        }
        task.m_request = id;
        task.m_requestGeneration = 1;
        task.m_operation = operation;
        task.m_requestStarted = std::chrono::steady_clock::now();
        task.result(1, id, operation, NI_RPC_SUCCESS, bytes, size);
        NetInterface::wipe(bytes, sizeof(bytes));
        NetInterface::wipe(request, sizeof(request));
        return task.snapshot().m_result == code;
    };
    passed = passed && number(ACCOUNT_FIELD_PRODUCT, 101, 4) &&
        text(ACCOUNT_FIELD_USER_ID, "audit-user") && text(ACCOUNT_FIELD_LOGIN, "audit-login") &&
        text(ACCOUNT_FIELD_PHONE, "") && text(ACCOUNT_FIELD_GENERATION, std::string(32, 'a')) &&
        text(ACCOUNT_FIELD_TOKEN, std::string(64, 'b')) && number(ACCOUNT_FIELD_SERVER_UTC, 1000, 8) &&
        number(ACCOUNT_FIELD_SESSION_EXPIRES, 1200, 8) && number(ACCOUNT_FIELD_VIP_UNTIL, 1010, 8) &&
        number(ACCOUNT_FIELD_VIP_LEVEL, 1, 4) && reply(1, ACCOUNT_LOGIN_PASSWORD, ACCOUNT_OK);
    passed = passed && task.snapshot().m_category == 2;
    task.m_proofAt -= std::chrono::seconds(20);
    const std::chrono::steady_clock::time_point proof = task.m_proofAt;
    const std::chrono::steady_clock::time_point refresh = task.m_refreshAt;
    passed = passed && reply(2, ACCOUNT_QUERY_CHANNELS, ACCOUNT_OK) && task.m_proofAt == proof &&
        task.m_refreshAt == refresh && task.snapshot().m_category == 1 && task.snapshot().m_level == 0;
    const bool cachedTime = passed;
    passed = passed && reply(3, ACCOUNT_ANSWER_QUESTION, ACCOUNT_WRONG_ANSWER) &&
        task.m_proofAt == proof && task.m_refreshAt == refresh && task.snapshot().m_category == 1;
    const bool errorTime = passed;
    task.m_proofAt -= std::chrono::seconds(200);
    task.updateIdentity();
    passed = passed && task.snapshot().m_category == 0 && task.snapshot().m_level == 0;
    const bool sessionExpired = passed;
    passed = passed && number(ACCOUNT_FIELD_SERVER_UTC, 1400, 8) &&
        number(ACCOUNT_FIELD_SESSION_EXPIRES, 1600, 8) && number(ACCOUNT_FIELD_VIP_UNTIL, UINT64_MAX, 8);
    // SDK拒绝负时间：响应码仍为OK，ApplyResponse应独立返回INVALID并撤销身份。
    if (passed)
    {
        reply(4, ACCOUNT_LOGIN_PASSWORD, ACCOUNT_OK);
        passed = task.snapshot().m_result == ACCOUNT_INVALID && task.snapshot().m_category == 0 && task.snapshot().m_level == 0;
    }
    const bool negativeExpiry = passed;
    passed = passed && number(ACCOUNT_FIELD_SERVER_UTC, 1401, 8) && number(ACCOUNT_FIELD_VIP_UNTIL, 1500, 8) &&
        reply(5, ACCOUNT_LOGIN_PASSWORD, ACCOUNT_OK) && task.snapshot().m_category == 2 && task.snapshot().m_vipUntil == 1500;
    const bool freshProof = passed;
    task.m_serverUtc = UINT64_MAX - 2;
    task.m_proofAt = std::chrono::steady_clock::now() - std::chrono::seconds(10);
    passed = passed && task.currentServerUtc() == UINT64_MAX;
    NetInterface::messageDestroy(message);
    accountClientDestroy(task.m_account);
    task.m_account = nullptr;
    const bool timeSaturates = passed;
    LumaPlayerAccountTask unavailable;
    const QString savedPath = g_config.m_accountDeviceFile;
    g_config.m_accountDeviceFile = QCoreApplication::applicationFilePath() + QStringLiteral("/device.ini");
    unavailable.doTask();
    g_config.m_accountDeviceFile = savedPath;
    const LumaPlayerAccountState stopped = unavailable.snapshot();
    const bool terminal = stopped.m_stopped && !stopped.m_connected && !stopped.m_connecting &&
        stopped.m_networkResult == NI_INVALID_STATE && !unavailable.retryConnection();
    passed = passed && terminal;
    QJsonObject report;
    report.insert(QLatin1String("pass"), passed);
    report.insert(QLatin1String("cachedResponseDoesNotRenewTime"), cachedTime);
    report.insert(QLatin1String("wrongAnswerDoesNotRenewTime"), errorTime);
    report.insert(QLatin1String("cachedIdentityCannotRestoreExpiredSession"), sessionExpired);
    report.insert(QLatin1String("negativeVipExpiryDoesNotAuthorize"), negativeExpiry);
    report.insert(QLatin1String("freshServerProofUpdatesIdentity"), freshProof);
    report.insert(QLatin1String("estimatedTimeSaturates"), timeSaturates);
    report.insert(QLatin1String("terminalDeviceErrorClearsConnectionWait"), terminal);
    QSaveFile file(output + QStringLiteral("/account-state.json"));
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(report).toJson()) < 0 || !file.commit())
    {
        return 1;
    }
    return passed ? 0 : 1;
}
