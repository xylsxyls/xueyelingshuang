#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "LumaPlayerAccountDevice.h"
#include "CSystem/CSystemAPI.h"
#include <QDir>
#include <QFileInfo>
#include <QTemporaryFile>
#include <QSettings>
#include <cstring>

bool LumaPlayerAccountDevice::load(const QString& filePath, uint8_t (&device)[16])
{
    if (filePath.isEmpty())
    {
        return false;
    }
    const QFileInfo location(filePath);
    if (!location.isAbsolute())
    {
        return false;
    }
    if (!QDir().mkpath(location.absolutePath()))
    {
        return false;
    }
    const QString key = QStringLiteral("account/device-v1");
    QString identityPath = location.absoluteFilePath();
    if (location.exists())
    {
        if (!location.isFile())
        {
            return false;
        }
        QSettings existing(identityPath, QSettings::IniFormat);
        const bool contains = existing.contains(key);
        if (existing.status() != QSettings::NoError)
        {
            return false;
        }
        if (!contains)
        {
            // 保留旧配置里的其他项；同目录独立身份文件由多进程竞争一次发布。
            identityPath += QStringLiteral(".identity");
        }
    }
    if (!QFileInfo::exists(identityPath))
    {
        uint8_t generated[16] = {};
        if (!CSystem::secureRandomBytes(generated, sizeof(generated)) ||
            QByteArray(reinterpret_cast<const char*>(generated), sizeof(generated)) == QByteArray(16, 0))
        {
            return false;
        }
        QString candidate;
        {
            QTemporaryFile temporary(location.absolutePath() + QStringLiteral("/.luma-device-XXXXXX"));
            if (!temporary.open())
            {
                return false;
            }
            const QByteArray contents = QByteArray("[account]\ndevice-v1=") +
                QByteArray(reinterpret_cast<const char*>(generated), sizeof(generated)).toHex() + "\n";
            if (temporary.write(contents) != contents.size() || !temporary.flush())
            {
                return false;
            }
            candidate = temporary.fileName();
            temporary.setAutoRemove(false);
        }
        if (!CSystem::publishFileUtf8(candidate.toUtf8().constData(), identityPath.toUtf8().constData(), false))
        {
            QFile::remove(candidate);
            // 另一个进程先发布时，下方统一校验胜出者的内容。
            if (!QFileInfo::exists(identityPath))
            {
                return false;
            }
        }
    }
    QSettings identity(identityPath, QSettings::IniFormat);
    const QByteArray encoded = identity.value(key).toByteArray();
    if (identity.status() != QSettings::NoError)
    {
        return false;
    }
    if (encoded.size() != sizeof(device) * 2)
    {
        return false;
    }
    for (int index = 0; index < encoded.size(); ++index)
    {
        const char value = encoded.at(index);
        if (!((value >= '0' && value <= '9') || (value >= 'a' && value <= 'f') ||
            (value >= 'A' && value <= 'F')))
        {
            return false;
        }
    }
    const QByteArray decoded = QByteArray::fromHex(encoded);
    uint8_t combined = 0;
    for (int index = 0; index < decoded.size(); ++index)
    {
        combined |= static_cast<uint8_t>(decoded.at(index));
    }
    if (decoded.size() != sizeof(device) || combined == 0)
    {
        return false;
    }
    std::memcpy(device, decoded.constData(), sizeof(device));
    return true;
}

#if 0 // ACCOUNT_DEVICE_UNIT_TEST_BEGIN
#include "LumaPlayerAccountDevice.h"
#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QTemporaryDir>
#include <cstdio>
#include <cstring>
#include <future>

int main(int argc, char** argv)
{
    QCoreApplication application(argc, argv);
    QTemporaryDir temporary;
    unsigned checks = 0;
#define DEVICE_CHECK(value) { ++checks; if (!(value)) { std::printf("FAIL %u: %s\n", checks, #value); return 1; } }
    DEVICE_CHECK(temporary.isValid());
    const QString path = temporary.path() + QStringLiteral("/product101/device.ini");
    uint8_t first[16] = {};
    DEVICE_CHECK(LumaPlayerAccountDevice::load(path, first));
    uint8_t combined = 0;
    for (unsigned index = 0; index < sizeof(first); ++index) { combined |= first[index]; }
    DEVICE_CHECK(combined != 0);
    uint8_t second[16] = {};
    DEVICE_CHECK(LumaPlayerAccountDevice::load(path, second));
    DEVICE_CHECK(std::memcmp(first, second, sizeof(first)) == 0);
    QSettings settings(path, QSettings::IniFormat);
    const QString key = QStringLiteral("account/device-v1");
    const QByteArray saved = settings.value(key).toByteArray();
    DEVICE_CHECK(saved.size() == 32);
    settings.setValue(key, saved.toUpper()); settings.sync();
    DEVICE_CHECK(LumaPlayerAccountDevice::load(path, second));
    DEVICE_CHECK(std::memcmp(first, second, sizeof(first)) == 0);
    const QByteArray malformed[] = { QByteArray(32, '0'), QByteArray(31, 'a'), QByteArray(32, 'g'), QByteArray() };
    for (unsigned index = 0; index < sizeof(malformed) / sizeof(malformed[0]); ++index)
    {
        settings.setValue(key, malformed[index]); settings.sync();
        std::memset(second, 0x5a, sizeof(second));
        DEVICE_CHECK(!LumaPlayerAccountDevice::load(path, second));
        for (unsigned byte = 0; byte < sizeof(second); ++byte) { DEVICE_CHECK(second[byte] == 0x5a); }
    }
    DEVICE_CHECK(!LumaPlayerAccountDevice::load(QString(), second));
    DEVICE_CHECK(!LumaPlayerAccountDevice::load(QStringLiteral("relative.ini"), second));
    DEVICE_CHECK(!LumaPlayerAccountDevice::load(temporary.path(), second));
    const QString concurrent = temporary.path() + QStringLiteral("/concurrent/device.ini");
    uint8_t left[16] = {};
    uint8_t right[16] = {};
    std::future<bool> leftResult = std::async(std::launch::async, [&]() { return LumaPlayerAccountDevice::load(concurrent, left); });
    std::future<bool> rightResult = std::async(std::launch::async, [&]() { return LumaPlayerAccountDevice::load(concurrent, right); });
    DEVICE_CHECK(leftResult.get());
    DEVICE_CHECK(rightResult.get());
    DEVICE_CHECK(std::memcmp(left, right, sizeof(left)) == 0);
    DEVICE_CHECK(std::memcmp(first, left, sizeof(first)) != 0);
    std::printf("PASS account device %u checks\n", checks);
    return 0;
}
#endif // ACCOUNT_DEVICE_UNIT_TEST_END