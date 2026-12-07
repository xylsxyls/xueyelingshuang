#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "LumaPlayerTest.h"
#include "CoreTestTask.h"
#include "GuiTestRunner.h"
#include "TestResults.h"
#include "TestCaseRegistry.h"
#include "TestMediaHelper.h"
#include "LumaPlayer.h"
#include "LumaPlayerHelper.h"
#include "Config.h"
#include "LumaPlayerDialogSession.h"
#include "LumaAccountGuiProbe.h"
#include "CDump/CDumpAPI.h"
#include "CSystem/CSystemAPI.h"
#include "DialogManager/DialogManagerAPI.h"
#include "FFmpegCpp/FFmpegCppAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <QApplication>
#include <QDir>
#include <QTimer>
#include <QSaveFile>
#include <QLibrary>
#include <QProcess>
#include <memory>
#include <exception>

/** 将DialogManager日志回调交给LogManager
@param [in] level DialogManager日志级别
@param [in] message 借用的诊断文本，空值使用入口约定的默认文本
*/
static void ForwardDialogLog(DialogLogLevel level, const char* message)
{
    if (message == nullptr)
    {
        return;
    }
    switch (level)
    {
    case DIALOG_LOG_ERROR:
    {
        LOGERROR("%s", message);
        break;
    }
    case DIALOG_LOG_WARNING:
    {
        LOGWARNING("%s", message);
        break;
    }
    default:
    {
        LOGINFO("%s", message);
        break;
    }
    }
}

/** 读取命令行选项的后继值，缺失时使用默认值
@param [in] arguments 命令行参数列表
@param [in] name 要查找的参数名称
@param [in] fallback 未提供参数时的默认值
@return 选项值或调用方给定的默认值
*/
static QString ReadOption(const QStringList& arguments, const QString& name, const QString& fallback)
{
    const int32_t index = arguments.indexOf(name);
    return index >= 0 && index + 1 < arguments.size() ? arguments[index + 1] : fallback;
}

/** 通过 Guard 命令查询本进程的当前登记票据
@param [in] guard 与测试发送器使用同一隔离目录的 Guard 夹具
@param [out] ticket 有效票据，无登记时为零
@return 查询成功或明确无登记时为 true
*/
static bool ReadAccountGatewayTicket(const QString& guard, uint64_t& ticket)
{
    ticket = 0;
    const uint32_t pid = CSystem::currentProcessPid();
    uint64_t birth = 0;
    if (!CSystem::processIdentity(pid, birth) || birth == 0)
    {
        return false;
    }
    QProcess query;
    query.start(guard, QStringList() << "--ticket" << QStringLiteral("--business-pid=%1").arg(pid)
        << QStringLiteral("--business-identity=%1").arg(birth));
    if (!query.waitForFinished(5000) || query.exitStatus() != QProcess::NormalExit)
    {
        return false;
    }
    const QByteArray reply = query.readAllStandardOutput().trimmed();
    if (query.exitCode() == 1 && reply.isEmpty())
    {
        return true;
    }
    const QByteArray prefix("CLIENT_GATEWAY_TICKET ticket=");
    bool valid = false;
    if (query.exitCode() == 0 && reply.startsWith(prefix))
    {
        ticket = reply.mid(prefix.size()).toULongLong(&valid);
    }
    return valid && ticket != 0;
}

int main(int argc, char* argv[])
{
    const uint32_t karaokeRuntimeError = LumaPlayerHelper::prepareKaraokeRuntime();
    // Optional regression fixture: a native file-dialog extension can load its private old CRT.
    const QByteArray shellRuntimePath = qgetenv("LUMAPLAYER_TEST_SHELL_RUNTIME");
    QLibrary shellRuntime(QString::fromUtf8(shellRuntimePath));
    if (!shellRuntimePath.isEmpty() && !shellRuntime.load())
    {
        return 3;
    }
    const bool dump = CDump::declareDumpFile();
    QApplication app(argc, argv);
    app.setApplicationVersion(QStringLiteral("1.1"));
    app.setQuitOnLastWindowClosed(false);
    const QStringList args = app.arguments();
    const QString root = ReadOption(args, "--output", QApplication::applicationDirPath());
    const QString media = ReadOption(args, "--media", QString());
    const QString fixture = ReadOption(args, "--fixture", QString());
    const QString mode = ReadOption(args, "--mode", "runner");
    const int32_t caseId = ReadOption(args, "--case", "0").toInt();
    if (mode == "case" && kTestCases.count(static_cast<TestCaseId>(caseId)) == 0)
    {
        return 2;
    }
    QDir().mkpath(root);
    LogManagerConfig log;
#ifdef _WIN32
    // 既有LogManager目录契约是Windows本机多字节；Qt文件路径/JSON仍保持Unicode。
    log.m_path = root.toLocal8Bit().constData();
#else
    log.m_path = root.toUtf8().constData();
#endif
    log.m_outputConsole = false;
    log.m_archiveOldLog = true;
    LogManager::instance().init(log);
    DialogManager::setLogCallback(ForwardDialogLog);
    LOGINFO("LumaPlayerTest1.1 startup mode=%s dump=%d", mode.toUtf8().constData(), dump ? 1 : 0);
    LOGINFO("Karaoke CRT bootstrap Win32=%u shellFixture=%s", karaokeRuntimeError, shellRuntimePath.constData());
    int result = 1;
    uint32_t threadId = 0;
    try
    {
        // Expected failures leave this block and still run the shared shutdown below.
        do
        {
            if (mode == "runner")
            {
                LumaPlayerDialogSession dialogs;
                LumaPlayerTest window(root, media, fixture, args.contains("--self-check"));
                window.show();
                QTimer::singleShot(0, &window, [&window]()
                    {
                        window.start();
                    });
                result = app.exec();
            }
            else if (mode == "account-state")
            {
                result = LumaAccountGuiProbe::runStateTests(root);
            }
            else if (mode == "account-load")
            {
                g_config.init(QStringList());
                bool validPid = false;
                bool validClients = false;
                bool validSeconds = false;
                const int32_t pid = ReadOption(args, "--account-gateway-pid", "0").toInt(&validPid);
                const int32_t clients = ReadOption(args, "--clients", "1").toInt(&validClients);
                const int32_t seconds = ReadOption(args, "--seconds", "30").toInt(&validSeconds);
                if (!validPid || pid <= 0 || !validClients || !validSeconds)
                {
                    break;
                }
                g_config.m_accountGatewayPid = pid;
                g_config.m_accountDeviceFile = root + QStringLiteral("/device.ini");
                result = LumaAccountGuiProbe::runLoad(clients, seconds, root);
            }
            else if (mode == "account" || mode == "account-recovery" || mode == "account-reopen")
            {
                g_config.init(QStringList());
                bool validPid = false;
                const int32_t gatewayPid = ReadOption(args, "--account-gateway-pid", "0").toInt(&validPid);
                const bool reopen = mode == "account-reopen";
                if (!validPid || gatewayPid < 0 || (reopen && gatewayPid != 0))
                {
                    LOGERROR("Invalid diagnostic account gateway PID");
                    break;
                }
                const QString guard = ReadOption(args, "--account-guard", QString());
                if (reopen)
                {
                    QProcess fixture;
                    if (guard.isEmpty())
                    {
                        LOGERROR("Missing --account-guard for account reopen test");
                        break;
                    }
                    fixture.start(guard, QStringList() << "--fixture-selfcheck");
                    if (!fixture.waitForFinished(5000) || fixture.exitStatus() != QProcess::NormalExit ||
                        fixture.exitCode() != 0 || fixture.readAllStandardOutput().trimmed() != "NET_GATEWAY_ISOLATED_FIXTURE Guard")
                    {
                        LOGERROR("Account reopen test requires the isolated Guard fixture");
                        break;
                    }
                }
                g_config.m_accountGatewayPid = gatewayPid;
                g_config.m_accountDeviceFile = root + QStringLiteral("/device.ini");
                app.setQuitOnLastWindowClosed(true);
                LumaPlayerDialogSession dialogs;
                // 第一轮作用域结束后账号任务会解绑；第二轮在同一进程重新登记。
                const int32_t sessions = reopen ? 2 : 1;
                uint64_t previousTicket = 0;
                for (int32_t index = 0; index < sessions; ++index)
                {
                    const QString output = reopen ? QDir(root).filePath(QString::number(index + 1)) : root;
                    if (!QDir().mkpath(output))
                    {
                        result = 1;
                        break;
                    }
                    {
                        LumaPlayerAccountSession account;
                        LumaPlayer player(false, nullptr, &account);
                        LumaAccountGuiProbe probe(&player, account.task(), output, mode == "account-recovery");
                        player.show();
                        probe.start();
                        result = app.exec();
                        uint64_t currentTicket = 0;
                        if (result != 0 || !probe.completed() || (reopen &&
                            (!ReadAccountGatewayTicket(guard, currentTicket) || currentTicket == 0 || currentTicket == previousTicket)))
                        {
                            result = 1;
                            break;
                        }
                        previousTicket = currentTicket;
                    }
                    uint64_t releasedTicket = 0;
                    if (reopen && (!ReadAccountGatewayTicket(guard, releasedTicket) || releasedTicket != 0))
                    {
                        LOGERROR("Account session exited with an active or unreadable gateway registration");
                        result = 1;
                        break;
                    }
                }
            }
            else if (mode == "media-probe")
            {
                FFmpegCpp video;
                result = video.open(media.toUtf8().constData()) && video.hasVideo() &&
                        video.durationMilliseconds() > 0
                    ? 0
                    : 1;
                video.close();
            }
            else if (mode.startsWith("self-"))
            {
                TestResults report(root);
                if (mode == "self-timeout")
                {
                    QTimer timer;
                    timer.start(1000);
                    result = app.exec();
                }
                else
                {
                    report.check(21, mode == "self-pass", "test runner intentional self-check");
                    result = mode == "self-pass" ? 0 : 7;
                }
            }
            else if (mode == "case" && kTestCases.at(static_cast<TestCaseId>(caseId)).m_engine == "gui")
            {
                QString guiFixture = fixture;
                const bool highDefinition = caseId == CasePlayback1440 || caseId == CasePlayback2160;
                if (highDefinition && args.contains("--hd-h264") && guiFixture.isEmpty())
                {
                    guiFixture = root + "/fixture.mp4";
                    if (!TestMediaHelper::writeHdMp4(guiFixture, caseId == CasePlayback1440 ? QSize(2560, 1440) : QSize(3840, 2160)))
                    {
                        break;
                    }
                }
                else if (guiFixture.isEmpty() || (highDefinition && !args.contains("--hd-h264")))
                {
                    const std::atomic<bool> canceled(false);
                    const QSize hd = !highDefinition ? QSize() : caseId == CasePlayback1440 ? QSize(2560, 1440) : QSize(3840, 2160);
                    const QByteArray data = TestMediaHelper::generate(canceled, false, false, hd);
                    guiFixture = root + "/fixture.avi";
                    QSaveFile file(guiFixture);
                    if (data.isEmpty() || !file.open(QIODevice::WriteOnly) ||
                        file.write(data) != data.size() || !file.commit())
                    {
                        LOGERROR("Cannot generate GUI fixture");
                        break;
                    }
                }
                g_config.init(QStringList());
                if (caseId == CaseKaraokeDeviceMonitor && args.contains("--microphone-buffer-ms"))
                {
                    bool valid = false;
                    const int32_t bufferMs = ReadOption(args, "--microphone-buffer-ms", "").toInt(&valid);
                    if (!valid || bufferMs < 10 || bufferMs > 200)
                    {
                        LOGERROR("Microphone buffer comparison range is 10..200 ms");
                        break;
                    }
                    g_config.m_microphoneDeviceBufferMs = bufferMs;
                }
                if (caseId == CaseFractionalKeys)
                {
                    g_config.m_keyboardSeekSeconds = 0.5;
                }
                g_config.m_logInitialized.store(true);
                LumaPlayerDialogSession dialogs;
                LumaPlayer player;
                GuiTestRunner runner(&player, guiFixture, root, QString::number(caseId));
                player.show();
                runner.start();
                result = app.exec();
                if (!runner.completed())
                {
                    result = 1;
                }
                g_config.m_logInitialized.store(false);
            }
            else
            {
                std::shared_ptr<TestRunState> state(new TestRunState());
                std::shared_ptr<CoreTestTask> task(new CoreTestTask(QString::number(caseId), media, fixture, root, state));
                threadId = CTaskThreadManager::instance().init();
                std::shared_ptr<CTaskThread> thread = CTaskThreadManager::instance().getThreadInterface(threadId);
                if (thread == nullptr)
                {
                    LOGERROR("Test worker creation failed");
                    break;
                }
                thread->tryPostTaskResult(task, 1);
                thread.reset();
                QTimer timer;
                QObject::connect(&timer, &QTimer::timeout, &app, [state]()
                    {
                        if (state->m_done.load())
                        {
                            QApplication::exit(state->m_result.load());
                        }
                    });
                timer.start(20);
                result = app.exec();
                task->stopTask();
                // 事件循环已经结束，工作任务已发布实际完成；最终按管理器ID回收，不UninitAll
                CTaskThreadManager::instance().uninit(threadId);
                threadId = 0;
            }
        } while (false);
    }
    catch (const std::exception& error)
    {
        LOGERROR("Test main exception: %s", error.what());
    }
    catch (...)
    {
        LOGERROR("Test main unknown exception");
    }
    if (threadId != 0)
    {
        CTaskThreadManager::instance().uninit(threadId);
    }
    LOGINFO("LumaPlayerTest finish result=%d", result);
    DialogManager::setLogCallback(nullptr);
    LogManager::instance().uninit(0);
    return result;
}
