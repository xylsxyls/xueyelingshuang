#include "BatchPrinter.h"
#include "BatchPrinterAccountBridge.h"
#include <QSettings>
#include <QUuid>
#include <cstring>
#include "Config.h"
#include "CDump/CDumpAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <QApplication>
#include <QFont>

/** 桌面启动入口
@param [in] argc 参数数量
@param [in] argv 参数数组
@return Qt事件循环退出码
*/
int main(int argc, char* argv[])
{
    Config::instance();
    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("BatchPrinter"));
    app.setApplicationName(QStringLiteral("BatchPrinter"));
#if defined(Q_OS_MAC)
    app.setFont(QFont(QStringLiteral("PingFang SC"), 10));
#else
    app.setFont(QFont(QStringLiteral("Microsoft YaHei"), 10));
#endif
    app.setApplicationVersion(QStringLiteral("1.1"));
    g_config.init();
    CDump::declareDumpFile(g_config.logPath().toLocal8Bit().constData());
    LogManager::instance();
    LogManagerConfig log;
    log.m_path = g_config.logPath().toUtf8().constData();
    log.m_maxFileBytes = 10 * 1024 * 1024;
    log.m_maxFileCount = 5;
    LogManager::instance().init(log);
    int result = 0;
    {
        BatchPrinterCoreAccountConfig config;
        QSettings settings;
        const QString key = QStringLiteral("account/device");
        QUuid device(settings.value(key).toString());
        if (device.isNull())
        {
            device = QUuid::createUuid();
            settings.setValue(key, device.toString());
            settings.sync();
        }
        const QByteArray bytes = device.toRfc4122();
        std::memcpy(config.m_device, bytes.constData(), sizeof(config.m_device));
        BatchPrinterAccountBridge account(config, settings.status() == QSettings::NoError);
        BatchPrinter window(nullptr, &account);
        window.show();
        result = app.exec();
        account.stop();
    }
    LogManager::instance().uninit(0);
    return result;
}