#include "PdfReaderAccountPlatformHelper.h"
#include "CSystem/CSystemAPI.h"
#include <QSettings>
#include <QUuid>
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
#include <QDir>
#include <QFileInfo>
#include <QTemporaryFile>
#include <QUrl>
#endif
#include <QByteArray>
#include <cstring>
#include <stdexcept>
#include <climits>

bool PdfReaderAccountPlatformHelper::takeDebugArgument(QStringList& arguments)
{
    const int separator = arguments.indexOf(QStringLiteral("--"), 1);
    bool enabled = false;
    for (int index = (separator < 0 ? arguments.size() : separator) - 1; index > 0; --index)
    {
        if (arguments.at(index).compare(QStringLiteral("debug"), Qt::CaseInsensitive) == 0)
        {
            arguments.removeAt(index);
            enabled = true;
        }
    }
    return enabled;
}

QString PdfReaderAccountPlatformHelper::startup(const QStringList& arguments, bool& startAccount)
{
    bool online = true;
    QString path;
    bool pathsOnly = false;
    int32_t gatewayPid = 0;
    for (int index = 1; index < arguments.size(); ++index)
    {
        const QString argument = arguments[index];
        if (!pathsOnly && argument == QStringLiteral("--"))
        {
            pathsOnly = true;
            continue;
        }
        if (!pathsOnly && argument == QStringLiteral("--account-offline"))
        {
            online = false;
            continue;
        }
        if (!pathsOnly && argument.startsWith(QStringLiteral("--account-gateway-pid=")))
        {
            bool ok = false;
            const qlonglong pid = argument.mid(QStringLiteral("--account-gateway-pid=").size()).toLongLong(&ok);
            if (!ok || pid <= 0 || pid > INT_MAX || gatewayPid != 0)
            {
                throw std::invalid_argument("invalid account gateway PID");
            }
            gatewayPid = static_cast<int32_t>(pid);
            continue;
        }
        if ((!pathsOnly && argument.startsWith(QStringLiteral("--"))) || !path.isEmpty())
        {
            throw std::invalid_argument("unexpected PdfReader startup argument");
        }
        path = argument;
    }
    if (gatewayPid && !online)
    {
        throw std::invalid_argument("conflicting account startup options");
    }
    if (gatewayPid) { g_config.m_account.m_gatewayPid = gatewayPid; }
    startAccount = online;
    return path;
}

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
// Qt 5.5.1's Unix QSettings writer can abort inside QLockFile::tryLock on
// fortified Qt builds. Publish the UUID once and read the winning file when
// multiple instances start together. Existing QSettings identities take priority.
static QUuid linuxDeviceId(const QSettings& settings, const QString& key)
{
    const QString path = settings.fileName() + "." + QString::fromLatin1(QUrl::toPercentEncoding(key));
    QFile saved(path);
    if (!saved.exists())
    {
        const QDir directory = QFileInfo(path).absoluteDir();
        if (!directory.mkpath(QStringLiteral("."))) return QUuid();
        QTemporaryFile candidate(directory.filePath(QStringLiteral(".PdfReader-device-XXXXXX")));
        const QUuid id(QString::fromStdString(CSystem::uuid()));
        const QByteArray encoded = id.toString().toLatin1();
        if (id.isNull() || !candidate.open() || candidate.write(encoded) != encoded.size() || !candidate.flush())
            return QUuid();
        if (!CSystem::publishFileUtf8(candidate.fileName().toUtf8().constData(), path.toUtf8().constData(), false)
            && !saved.exists()) return QUuid();
    }
    if (!saved.open(QIODevice::ReadOnly) || saved.size() != 38) return QUuid();
    return QUuid(QString::fromLatin1(saved.readAll()));
}
#endif

PdfReaderCoreAccountConfig PdfReaderAccountPlatformHelper::configuration()
{
    PdfReaderCoreAccountConfig config = g_config.m_account;
    uint8_t combined = 0;
    for (size_t index = 0; index < sizeof(config.m_device); ++index)
    {
        combined |= config.m_device[index];
    }
    if (combined != 0)
    {
        return config;
    }
    QSettings settings(g_config.m_accountSettingsOrganization, g_config.m_accountSettingsApplication);
    QUuid id(settings.value(g_config.m_accountDeviceKey).toString());
    if (id.isNull())
    {
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
        id = linuxDeviceId(settings, g_config.m_accountDeviceKey);
#else
        id = QUuid(QString::fromStdString(CSystem::uuid()));
        if (!id.isNull())
        {
            settings.setValue(g_config.m_accountDeviceKey, id.toString());
            settings.sync();
        }
#endif
    }
    const QByteArray bytes = id.toRfc4122();
    if (!id.isNull() && bytes.size() == sizeof(config.m_device))
    {
        std::memcpy(config.m_device, bytes.constData(), sizeof(config.m_device));
    }
    return config;
}