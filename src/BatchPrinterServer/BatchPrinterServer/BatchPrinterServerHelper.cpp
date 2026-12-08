#include "BatchPrinterServerHelper.h"

bool BatchPrinterServerHelper::number(const std::string& text, uint32_t maximum, uint32_t& value)
{
    value = 0;
    if (text.empty() || text.size() > 10 || text.find_first_not_of("0123456789") != std::string::npos)
    {
        return false;
    }
    uint64_t parsed = 0;
    for (char c : text)
    {
        parsed = parsed * 10 + c - '0';
    }
    if (parsed > maximum)
    {
        return false;
    }
    value = static_cast<uint32_t>(parsed);
    return true;
}

bool BatchPrinterServerHelper::arguments(const std::vector<std::string>& arguments, BatchPrinterServerConfig& config)
{
    for (const std::string& option : arguments)
    {
        uint32_t value = 0;
        if (option.compare(0, 14, "--gateway-pid=") == 0)
        {
            if (!number(option.substr(14), INT32_MAX, value))
            {
                return false;
            }
            config.m_gatewayPid = static_cast<int32_t>(value);
        }
        else if (option.compare(0, 13, "--run-for-ms=") == 0)
        {
            if (!number(option.substr(13), 86400000, config.m_runForMs))
            {
                return false;
            }
        }
        else if (option.compare(0, 12, "--stop-file=") == 0)
        {
            config.m_stopFile = option.substr(12);
        }
        else
        {
            return false;
        }
    }
    return true;
}