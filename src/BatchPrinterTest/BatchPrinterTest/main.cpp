#include "BatchPrinterTest.h"
#include "BatchPrinterTestRunner.h"
#include <QtWidgets/QApplication>
#include <iostream>

int main(int argc, char* argv[])
{
    QApplication application(argc, argv);
    application.setApplicationVersion(QStringLiteral("1.1"));
    std::string mode;
    std::string release;
    std::string report;
    std::string selection;
    const QStringList arguments = application.arguments();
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