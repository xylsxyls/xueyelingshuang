#include "BatchPrinterDiagnostics.h"
#include "DialogManager/DialogManagerAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <QDir>
#ifdef Q_OS_WIN
#include <windows.h>
#include <vector>
#endif

namespace
{
QByteArray logDirectoryBytes(const QString& directory)
{
#ifdef Q_OS_WIN
    // 当前 LogManager 的 Windows 路径接口使用系统 ANSI 代码页。禁止用替换字符创建另一个目录。
    const QString native = QDir::toNativeSeparators(directory);
    const QByteArray bytes = native.toLocal8Bit();
    if (QString::fromLocal8Bit(bytes) == native) return bytes;
    const LPCWSTR full = reinterpret_cast<LPCWSTR>(native.utf16());
    const DWORD needed = GetShortPathNameW(full, nullptr, 0);
    if (!needed) return QByteArray();
    std::vector<wchar_t> buffer(needed);
    const DWORD size = GetShortPathNameW(full, buffer.data(), needed);
    if (!size || size >= needed) return QByteArray();
    const QString shortName = QString::fromWCharArray(buffer.data(), size);
    const QByteArray shortBytes = shortName.toLocal8Bit();
    return QString::fromLocal8Bit(shortBytes) == shortName ? shortBytes : QByteArray();
#else
    return directory.toUtf8();
#endif
}

void forwardDialogLog(DialogLogLevel level, const char* message)
{
    if (!message) return;
    switch (level)
    {
    case DIALOG_LOG_ERROR:   LOGERROR("DialogManager: %s", message); break;
    case DIALOG_LOG_WARNING: LOGWARNING("DialogManager: %s", message); break;
    default:                 LOGINFO("DialogManager: %s", message); break;
    }
}

void forwardQtLog(QtMsgType level, const QMessageLogContext& context, const QString& message)
{
    const QByteArray bytes = message.toUtf8();
    const char* category = context.category ? context.category : "default";
    switch (level)
    {
    case QtCriticalMsg:
    case QtFatalMsg:    LOGERROR("Qt[%s]: %s", category, bytes.constData()); break;
    case QtWarningMsg:  LOGWARNING("Qt[%s]: %s", category, bytes.constData()); break;
    default:            LOGINFO("Qt[%s]: %s", category, bytes.constData()); break;
    }
}
}

BatchPrinterDiagnostics::BatchPrinterDiagnostics(const QString& directory, bool enabled) : m_ready(false), m_previous(nullptr)
{
    LogManager& logger = LogManager::instance();
    if (!enabled)
    {
        logger.set(false, false);
        return;
    }
    const QByteArray bytes = logDirectoryBytes(directory);
    if (!bytes.isEmpty() && QDir::isAbsolutePath(directory))
    {
        LogManagerConfig config;
        config.m_path = bytes.constData();
        config.m_maxFileBytes = 10 * 1024 * 1024;
        config.m_maxFileCount = 5;
        logger.setDefaultConfig(config);
        logger.set(true, true);
        logger.init(config);
        m_ready = logger.findFileId(config.m_path) == config.m_fileId;
    }
    if (!m_ready)
    {
        // 防止其他日志宏按缺省路径重新开启文件。
        logger.set(false, false);
        return;
    }
    m_previous = qInstallMessageHandler(forwardQtLog);
    DialogManager::setLogCallback(forwardDialogLog);
    LOGINFO("BatchPrinter 1.1 started");
}

BatchPrinterDiagnostics::~BatchPrinterDiagnostics()
{
    if (m_ready)
    {
        DialogManager::setLogCallback(nullptr);
        qInstallMessageHandler(m_previous);
        LOGINFO("BatchPrinter 1.1 stopped");
        LogManager::instance().uninit(0);
        LogManager::instance().set(false, false);
    }
}
