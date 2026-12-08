#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "LumaPlayer.h"
#include "Config.h"
#include "CDump/CDumpAPI.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "DialogManager/DialogManagerAPI.h"
#include "LogManager/LogManagerAPI.h"
#include "LumaPlayerHelper.h"
#include "LumaPlayerDialogSession.h"
#include "LumaPlayerAccount.h"

#include <QApplication>
#include <QFont>

#include <algorithm>
#include <cctype>
#include <exception>
#include <string>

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

int main(int argc, char* argv[])
{
    // 未初始化的日志通道会在首次写入时自动创建文件，先关闭进程级输出。
    LogManager::instance().set(false, false);
    const uint32_t karaokeRuntimeError = LumaPlayerHelper::prepareKaraokeRuntime();
    // 在Qt和工作线程启动前注册崩溃转储，默认写入EXE目录
    const bool dumpEnabled = CDump::declareDumpFile();
    Config::instance();
    CTaskThreadManager::instance();
    int result = -1;
    try
    {
        QApplication application(argc, argv);
        application.setApplicationVersion(QStringLiteral("1.1"));
        g_config.init(application.arguments());
        if (g_config.m_debugEnabled)
        {
            LogManager::instance().set(true, true);
            LogManagerConfig logConfig;
            logConfig.m_fileId = 0;
            logConfig.m_maxFileBytes = g_config.m_logMaxFileBytes;
            logConfig.m_maxFileCount = g_config.m_logMaxFileCount;
            logConfig.m_checkFileSizeInterval = 1;
            logConfig.m_outputConsole = false;
            logConfig.m_archiveOldLog = true;
            LogManager::instance().init(logConfig);
            DialogManager::setLogCallback(ForwardDialogLog);
            g_config.m_logInitialized.store(true);
            LOGINFO("LumaPlayer startup, debug=%d build=%s %s", g_config.m_debugEnabled ? 1 : 0, __DATE__, __TIME__);
            LOGINFO("CDump registration result=%d", dumpEnabled ? 1 : 0);
            LOGINFO("Karaoke CRT bootstrap Win32=%u", karaokeRuntimeError);
        }
        application.setFont(QFont(g_config.m_fontFamily, g_config.m_fontSize));
        LumaPlayerDialogSession dialogSession;
        const bool debugEnabled = g_config.m_debugEnabled;
        {
            LumaPlayerAccountSession account;
            LumaPlayer player(debugEnabled, nullptr, &account);
            player.show();
            player.loadMedia(g_config.m_startupMediaPath);
            result = application.exec();
        }
    }
    catch (const std::exception& exception)
    {
        LOGERROR("Unhandled std::exception in main: %s", exception.what());
        result = -2;
    }
    catch (...)
    {
        LOGERROR("Unhandled unknown exception in main");
        result = -3;
    }
    DialogManager::setLogCallback(nullptr);
    if (g_config.m_logInitialized.load())
    {
        LOGINFO("LumaPlayer log closing");
        LogManager::instance().uninit(0);
        g_config.m_logInitialized.store(false);
    }
    g_config.uninit();
    return result;
}