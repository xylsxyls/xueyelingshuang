#include "PdfReaderLogHelper.h"
#include "PdfReaderTaskManager.h"
#include "PdfReader.h"
#include "Config.h"
#include "PdfReaderDialogRuntime.h"
#include "PdfReaderAccountBridge.h"
#include "PdfReaderAccountPlatformHelper.h"
#include "CDump/CDumpAPI.h"
#include "DialogManager/DialogManagerAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <QApplication>
#include <QTimer>
#include <exception>

int main(int argc, char* argv[])
{
    LogManager::instance().set(false, false);
    const bool dumpEnabled = CDump::declareDumpFile();
    bool logInitialized = false;
    int result = -1;
    std::unique_ptr<PdfReaderAccountBridge> account;
    try
    {
        QApplication app(argc, argv);

        Config::instance();
        QStringList arguments = app.arguments();
        if (PdfReaderAccountPlatformHelper::takeDebugArgument(arguments))
        {
            LogManager::instance().set(true, true);
            LogManager::instance().init(g_config.m_log);
            logInitialized = true;
            DialogManager::setLogCallback(PdfReaderLogHelper::forward);
            LOGINFO("PdfReader startup, build=%s %s", __DATE__, __TIME__);
            LOGINFO("CDump registration result=%d", dumpEnabled ? 1 : 0);
        }
        bool startAccount = true;
        const QString startupPath = PdfReaderAccountPlatformHelper::startup(arguments, startAccount);
        if (PdfReaderTaskManager::instance().init())
        {
            PdfReaderDialogRuntime dialogs;
            account.reset(new PdfReaderAccountBridge(PdfReaderAccountPlatformHelper::configuration(), startAccount));
            PdfReader window(nullptr, account.get());
            window.show();
            if (!startupPath.isEmpty())
            {
                QTimer::singleShot(0, &window, [&window, startupPath]() { window.openFile(startupPath); });
            }
            result = app.exec();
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
    if (account) { account->stop(); account.reset(); }
    PdfReaderTaskManager::instance().finish();
    DialogManager::setLogCallback(nullptr);
    if (logInitialized)
    {
        LOGINFO("PdfReader log closing, exitCode=%d", result);
        LogManager::instance().uninit(0);
        LogManager::instance().set(false, false);
    }
    return result;
}