#include "SplitViewerDeviceHelper.h"
#include "SplitViewerCore/SplitViewerCoreAPI.h"
#include "CSystem/CSystemAPI.h"
#include <QDir>
#include <QFileInfo>
#include <QUuid>
#include <QSettings>

bool SplitViewerDeviceHelper::loadOrCreate(const QString& fileName, std::string& device, QString& error)
{
    const QFileInfo location(fileName);
    if (fileName.isEmpty() || !location.isAbsolute() || !QDir().mkpath(location.absolutePath()))
    {
        error = QStringLiteral("Device directory is unavailable");
        return false;
    }
    const auto readPublished = [&]() -> bool
    {
        QSettings settings(location.absoluteFilePath(), QSettings::IniFormat);
        const std::string saved = settings.value(QStringLiteral("device/id")).toString().toStdString();
        if (settings.status() != QSettings::NoError || !SplitViewerCoreGatewayConfig::isDeviceValid(saved))
        {
            error = QStringLiteral("Existing device identity is invalid; file preserved");
            return false;
        }
        device = saved;
        error.clear();
        return true;
    };
    if (location.exists())
    {
        return readPublished();
    }
    uint8_t bytes[16] = {};
    if (!CSystem::secureRandomBytes(bytes, sizeof(bytes)))
    {
        error = QStringLiteral("Secure device entropy is unavailable");
        return false;
    }
    const QByteArray encoded = QByteArray(reinterpret_cast<const char*>(bytes), sizeof(bytes)).toHex();
    const std::string created(encoded.constData(), static_cast<size_t>(encoded.size()));
    if (!SplitViewerCoreGatewayConfig::isDeviceValid(created))
    {
        error = QStringLiteral("Secure device identity is invalid");
        return false;
    }
    const QByteArray content = QByteArray("[device]\nid=") + encoded + '\n';
    const QString temporary = location.absoluteFilePath() + QLatin1Char('.') +
        QUuid::createUuid().toString();
    const std::wstring staging = temporary.toStdWString();
    const std::wstring destination = location.absoluteFilePath().toStdWString();
    FILE* output = CSystem::openPrivateBinaryOutputFile(staging);
    if (!output)
    {
        error = QStringLiteral("Device identity could not be created");
        return false;
    }
    const bool written = CSystem::writeBinaryOutputFile(output, content.constData(), content.size()) &&
        CSystem::flushBinaryOutputFile(output);
    const bool closed = CSystem::closeBinaryOutputFile(output);
    if (!written || !closed || !CSystem::installFileIfAbsent(staging, destination))
    {
        CSystem::deleteFile(staging);
        if (QFileInfo(location.absoluteFilePath()).exists())
        {
            return readPublished();
        }
        error = QStringLiteral("Device identity could not be published");
        return false;
    }
    device = created;
    error.clear();
    return true;
}