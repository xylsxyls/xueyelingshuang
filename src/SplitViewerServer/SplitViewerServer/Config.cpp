#include "Config.h"
#include "CStringManager/CStringManagerAPI.h"

Config::Config() :
m_gatewayPid(0),
m_runForMs(0),
m_workerCount(2),
m_maxPending(64),
m_maxPayload(8208),
m_maxPendingBytes(static_cast<size_t>(m_maxPending) * m_maxPayload),
m_controlReserve(16),
m_pollMs(5),
m_stopPollMs(100),
m_retireRetryMs(20),
m_retryMs(1000),
m_channels(128),
m_help(false)
{
}

Config& Config::instance()
{
    static Config s_config;
    return s_config;
}

bool Config::load(const std::vector<std::string>& arguments)
{
    for (const std::string& argument : arguments)
    {
        if (argument == "--help")
        {
            m_help = true;
            continue;
        }
        const size_t separator = argument.find('=');
        if (separator == std::string::npos)
        {
            return false;
        }
        const std::string name = argument.substr(0, separator);
        const std::string value = argument.substr(separator + 1);
        if (name == "--stop-file")
        {
            if (value.empty() || value.size() > 4096)
            {
                return false;
            }
            m_stopFile = value;
            continue;
        }
        if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos)
        {
            return false;
        }
        const int32_t number = CStringManager::parseInt32(CStringManager::Utf8ToUnicode(value), -1);
        if (number < 0)
        {
            return false;
        }
        if (name == "--gateway-pid")
        {
            m_gatewayPid = number;
        }
        else if (name == "--protocol" && number == 3)
        {
            // 当前只接安全网关3，不保留旧明文/authority/secret参数
        }
        else if (name == "--run-for-ms" && number <= 86400000)
        {
            m_runForMs = static_cast<uint32_t>(number);
        }
        else if (name == "--workers" && number >= 2 && number <= 8)
        {
            m_workerCount = static_cast<uint32_t>(number);
        }
        else
        {
            return false;
        }
    }
    return true;
}