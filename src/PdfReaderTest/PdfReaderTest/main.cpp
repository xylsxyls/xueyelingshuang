#include "../../PdfReader/PdfReader/PdfReaderLogHelper.h"
#include "PdfReaderTest.h"
#include "../../PdfReader/PdfReader/Config.h"
#include "PdfReaderRegression.h"
#include "PdfReaderAccountTests.h"
#include "PdfReaderTestHelper.h"
#include "../../PdfReader/PdfReader/PdfReaderAccountBridge.h"
#include "../../PdfReader/PdfReader/PdfReaderDialogRuntime.h"
#include "../../PdfReader/PdfReader/PdfReaderTaskManager.h"
#include "DialogManager/DialogManagerAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <QtWidgets/QApplication>
#include <exception>
#include <stdexcept>

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    Config::instance();
    LogManager::instance().init(g_config.m_log);
    DialogManager::setLogCallback(PdfReaderLogHelper::forward);
    const int32_t initialThreads = CTaskThreadManager::instance().count();
    int result = 0;
    std::unique_ptr<PdfReaderAccountBridge> account;
    PdfReaderAccountTestInput accountInput = {};
    try
    {
        if (!PdfReaderTaskManager::instance().init())
        {
            throw std::runtime_error("PDF task dispatcher initialization failed");
        }
        PdfReaderDialogRuntime dialogs;
        const QStringList args = app.arguments();
        const int gatewayOption = args.indexOf(QStringLiteral("--account-gateway-pid"));
        if (gatewayOption >= 0)
        {
            bool valid = false;
            const int32_t gatewayPid = args.value(gatewayOption + 1).toInt(&valid);
            if (!valid || gatewayPid <= 0) throw std::runtime_error("invalid isolated gateway PID");
            const int loginOption = args.indexOf(QStringLiteral("--account-login"));
            const int passwordOption = args.indexOf(QStringLiteral("--account-password-file"));
            if (loginOption < 0 || passwordOption < 0) throw std::invalid_argument("missing isolated credentials");
            accountInput.m_login = args.value(loginOption + 1);
            const QString passwordPath = args.value(passwordOption + 1);
            accountInput.m_password = QString::fromUtf8(PdfReaderTestHelper::bytes(passwordPath));
            PdfReaderCoreAccountConfig config = g_config.m_account;
            config.m_gatewayPid = gatewayPid;
            for (uint32_t i = 0; i < sizeof(config.m_device); ++i) config.m_device[i] = static_cast<uint8_t>(i + 65);
            account.reset(new PdfReaderAccountBridge(config));
            accountInput.m_account = account.get();
        }
        if (args.contains(QStringLiteral("--regression")))
        {
            const int at = args.indexOf(QStringLiteral("--cases"));
            const int report = args.indexOf(QStringLiteral("--reports"));
            result = PdfReaderRegression::run(at >= 0 ? args.value(at + 1) : QString(),
                report >= 0 ? args.value(report + 1) : QString(), account ? &accountInput : nullptr);
        }
        else
        {
            PdfReaderTest window;
            window.show();
            result = app.exec();
        }
    }
    catch (const std::invalid_argument&)
    {
        result = 2;
    }
    catch (...)
    {
        result = 4;
    }
    if (account) { account->stop(); account.reset(); }
    accountInput.m_password.fill(QChar(0)); accountInput.m_password.clear();
    PdfReaderTaskManager::instance().finish();
    DialogManager::setLogCallback(nullptr);
    if (CTaskThreadManager::instance().count() != initialThreads)
    {
        LogManager::instance().uninit(0);
        return 5;
    }
    LogManager::instance().uninit(0);
    return result;
}