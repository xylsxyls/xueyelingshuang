#include "Config.h"
#include <QStandardPaths>
#include <QDir>

Config::Config()
{
}

Config& Config::instance()
{
    static Config s_config;
    return s_config;
}

bool Config::init()
{
    m_logPath = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/logs");
    return QDir().mkpath(m_logPath);
}

QString Config::logPath() const
{
    return m_logPath;
}