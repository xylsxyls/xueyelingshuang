#include "BatchPrinter.h"
#include "BatchPrinterAccountBridge.h"
#include "BatchPrinterAccountPanel.h"
#include "BatchPrinterDiagnostics.h"
#include <QUuid>
#include <cstring>
#include "Config.h"
#include "CDump/CDumpAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <QApplication>
#include <QDir>
#include <QFont>
#if defined(Q_OS_MAC) && !defined(Q_OS_IOS)
#include "QtControls/ControlStyleManager.h"
#endif
#if defined(Q_OS_ANDROID) && defined(STATIC_LIB)
#include "CStringManager/CStringManagerAPI.h"

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*)
{
    CStringManager::SetAndroidJavaVM(vm);
    return JNI_VERSION_1_6;
}
#endif

/** 桌面启动入口
@param [in] argc 参数数量
@param [in] argv 参数数组
@return Qt事件循环退出码
*/
int main(int argc, char* argv[])
{
    // Qt 和业务库启动期间也可能调用日志宏，先关闭自动建档。
    LogManager::instance().set(false, false);
    Config::instance();
    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("BatchPrinter"));
    app.setApplicationName(QStringLiteral("BatchPrinter"));
#if defined(Q_OS_MAC)
    app.setFont(QFont(QStringLiteral("PingFang SC"), 10));
#else
    app.setFont(QFont(QStringLiteral("Microsoft YaHei"), 10));
#endif
#if defined(Q_OS_MAC) && !defined(Q_OS_IOS)
    const QDir resources(QCoreApplication::applicationDirPath() + QStringLiteral("/../Resources"));
    if (resources.exists(QStringLiteral("res")))
        ControlStyleManager::instance().setResourceRootPath(resources.canonicalPath());
#endif
    app.setApplicationVersion(QStringLiteral("1.1"));
    const QString directory = g_config.runtimeDirectory();
    const bool debugLogging = Config::debugLoggingEnabled(app.arguments());
    BatchPrinterDiagnostics diagnostics(directory, debugLogging);
#ifdef Q_OS_WIN
    // Windows 后端的空参数直接解析当前 EXE，支持系统 ANSI 代码页以外的安装路径。
    CDump::declareDumpFile();
#else
    if (QDir::isAbsolutePath(directory))
        CDump::declareDumpFile(directory.toUtf8().constData());
#endif
    int result = 0;
    {
        BatchPrinterAccountDialogs accountDialogs;
        BatchPrinterCoreAccountConfig config;
        const QUuid device = Config::loadDeviceId(directory);
        const QByteArray bytes = device.toRfc4122();
        std::memcpy(config.m_device, bytes.constData(), sizeof(config.m_device));
        BatchPrinterAccountBridge account(config, !device.isNull());
        BatchPrinter window(nullptr, &account);
        if (debugLogging && !diagnostics.ready())
            window.appendLog(QStringLiteral("无法在程序目录创建日志，请检查目录写权限：%1").arg(directory));
        if (device.isNull())
            window.appendLog(QStringLiteral("无法读取或保存程序目录中的设备标识，账号服务不可用，本地打印仍可使用。"));
        window.show();
        result = app.exec();
        account.stop();
    }
    return result;
}
