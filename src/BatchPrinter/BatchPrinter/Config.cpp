#include "Config.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryFile>
#include "CSystem/CSystemAPI.h"
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace
{
QUuid previousDeviceId()
{
#ifdef Q_OS_WIN
    // 只读已有注册表项。QSettings 的 Windows 后端也可按可写方式打开键。
    wchar_t value[64] = {};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BatchPrinter\\BatchPrinter\\account", L"device",
        RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS) return QUuid();
    return QUuid(QString::fromWCharArray(value));
#else
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    const QString oldDirectory = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
#else
    const QString oldDirectory = QCoreApplication::applicationDirPath();
#endif
    const QString oldPath = QDir(oldDirectory).filePath(QStringLiteral("BatchPrinter.ini"));
    if (!oldDirectory.isEmpty() && QFileInfo::exists(oldPath))
    {
        QSettings existing(oldPath, QSettings::IniFormat);
        const QUuid id(existing.value(QStringLiteral("account/device")).toString());
        if (!id.isNull()) return id;
    }
    QSettings previous(QSettings::NativeFormat, QSettings::UserScope, QStringLiteral("BatchPrinter"),
        QStringLiteral("BatchPrinter"));
    previous.setFallbacksEnabled(false);
    return QUuid(previous.value(QStringLiteral("account/device")).toString());
#endif
}
}

Config::Config()
{
}

Config& Config::instance()
{
    static Config s_config;
    return s_config;
}

bool Config::debugLoggingEnabled(const QStringList& arguments)
{
    for (int i = 1; i < arguments.size(); ++i)
    {
        if (arguments.at(i).compare(QStringLiteral("debug"), Qt::CaseInsensitive) == 0) return true;
    }
    return false;
}

QString Config::runtimeDirectory() const
{
    const QString directory = QCoreApplication::applicationDirPath();
#if defined(Q_OS_UNIX) && (!defined(Q_OS_LINUX) || defined(Q_OS_ANDROID))
    // App bundles may require a writable runtime directory outside the bundle.
    if (!QFileInfo(directory).isWritable())
    {
        const QString data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        if (!data.isEmpty() && QDir().mkpath(data)) return data;
    }
#endif
    return directory;
}

QUuid Config::loadDeviceId(const QString& directory)
{
    if (directory.isEmpty() || !QDir::isAbsolutePath(directory)) return QUuid();
    const QString path = QDir(directory).filePath(QStringLiteral("BatchPrinter.ini"));
    if (!QFileInfo::exists(path))
    {
        QUuid id = previousDeviceId();
        if (id.isNull()) id = QUuid::createUuid();
        QString candidatePath;
        {
            QTemporaryFile candidate(QDir(directory).filePath(QStringLiteral(".BatchPrinter-device-XXXXXX")));
            const QByteArray contents = "[account]\ndevice=" + id.toString().toLatin1() + "\n";
            if (!candidate.open() || candidate.write(contents) != contents.size() || !candidate.flush()) return QUuid();
            candidatePath = candidate.fileName();
            candidate.setAutoRemove(false);
        }
        // 同时首次启动时只发布一个完整文件，所有进程读取胜出者的标识。
        if (!CSystem::publishFileUtf8(candidatePath.toUtf8().constData(), path.toUtf8().constData(), false))
        {
            QFile::remove(candidatePath);
            if (!QFileInfo::exists(path)) return QUuid();
        }
    }
    QSettings local(path, QSettings::IniFormat);
    local.setFallbacksEnabled(false);
    const QUuid id(local.value(QStringLiteral("account/device")).toString());
    return local.status() == QSettings::NoError ? id : QUuid();
}
