#include "BatchPrinterTest.h"
#include "BatchPrinterTestRunner.h"
#include "../../BatchPrinter/BatchPrinter/BatchPrinterAccountPanel.h"
#include "../../BatchPrinter/BatchPrinter/BatchPrinterDiagnostics.h"
#include "../../BatchPrinter/BatchPrinter/Config.h"
#include "DialogManager/DialogManagerAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <QtWidgets/QApplication>
#include <iostream>

int main(int argc, char* argv[])
{
    QApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    if (arguments.size() >= 3 && arguments[1] == QStringLiteral("--probe-local-diagnostics"))
    {
        // Direct any implicit session opened by a logging macro to the test directory.
        LogManagerConfig fallback;
        fallback.m_path = arguments[2].toLocal8Bit().constData();
        LogManager::instance().setDefaultConfig(fallback);
        const bool enabled = Config::debugLoggingEnabled(arguments);
        BatchPrinterDiagnostics diagnostics(arguments[2], enabled);
        if (diagnostics.ready() != enabled) return 2;
        LOGINFO("BatchPrinter application diagnostic probe");
        qWarning("BatchPrinter Qt diagnostic probe");
        BatchPrinterAccountDialogs dialogs;
        CustomDialogParam missing(static_cast<DialogType>(28955));
        DialogManager::instance().makeDialog(missing);
        return missing.m_dialogId == 0 ? 0 : 2;
    }
    BatchPrinterAccountDialogs accountDialogs;
    application.setApplicationVersion(QStringLiteral("1.1"));
    std::string mode;
    std::string release;
    std::string report;
    std::string selection;
    for (int index = 1; index < arguments.size(); ++index)
    {
        const std::string option = arguments[index].toUtf8().constData();
        if (index + 1 >= arguments.size())
        {
            std::cerr << "Missing option value: " << option << std::endl;
            return 2;
        }
        if (option == "--mode")
        {
            mode = arguments[++index].toUtf8().constData();
        }
        else if (option == "--release-dir")
        {
            release = arguments[++index].toUtf8().constData();
        }
        else if (option == "--report-root")
        {
            report = arguments[++index].toUtf8().constData();
        }
        else if (option == "--ids")
        {
            selection = arguments[++index].toUtf8().constData();
        }
        else
        {
            std::cerr << "Unknown option: " << option << std::endl;
            return 2;
        }
    }
    if (!mode.empty())
    {
        BatchPrinterTestRunner runner;
        const TestSummary summary = runner.run(mode, release, report, selection);
        std::cout << summary.message << std::endl;
        return summary.failed == 0 && summary.passed > 0 ? 0 : 2;
    }
    BatchPrinterTest window;
    window.show();
    return application.exec();
}
