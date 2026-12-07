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
    const bool dumpEnabled = CDump::declareDumpFile();
    bool logInitialized = false;
    int result = -1;
    std::unique_ptr<PdfReaderAccountBridge> account;
    try
    {
        QApplication app(argc, argv);

        Config::instance();
        bool startAccount = true;
        const QString startupPath = PdfReaderAccountPlatformHelper::startup(app.arguments(), startAccount);
        LogManager::instance().init(g_config.m_log);
        DialogManager::setLogCallback(PdfReaderLogHelper::forward);
        logInitialized = true;
        LOGINFO("PdfReader startup, build=%s %s", __DATE__, __TIME__);
        LOGINFO("CDump registration result=%d", dumpEnabled ? 1 : 0);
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
    }
    return result;
}