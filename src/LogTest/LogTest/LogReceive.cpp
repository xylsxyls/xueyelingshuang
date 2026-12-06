#include "LogReceive.h"
#include "LogOutput.h"
#include "NetReceive.h"
#include "ProtoMessageManager/ProtoMessageManagerAPI.h"

LogReceive::LogReceive(LogOutput& screen, LogOutput& file, NetReceive& network, std::atomic<bool>& stopping) :
    m_screen(screen), m_file(file), m_network(network), m_stopping(stopping)
{
}

void LogReceive::receive(int32_t, const char* buffer, int32_t length, MessageType type)
{
    if (buffer == nullptr || length <= 0 || m_stopping.load())
    {
        return;
    }
    if (type == LOGTEST_MESSAGE)
    {
        ProtoMessage control;
        if (!control.from(buffer, length))
        {
            return;
        }
        const Variant* close = control.findValue(LOG_CLOSE);
        const Variant* set = control.findValue(LOG_SET);
        const Variant* enabled = control.findValue(LOG_SET_DEAL_LOG);
        if (close && static_cast<int32_t>(*close) == 1)
        {
            m_stopping.store(true);
        }
        else if (set && static_cast<int32_t>(*set) == 1 && enabled)
        {
            const LogRecord setting = {std::string(), static_cast<int32_t>(*enabled) == 1 ? LogEnableFile : LogDisableFile};
            m_file.submit(setting);
        }
        return;
    }
    if (type != LOGTEST_SEND_MESSAGE && type != LOGTEST_LOCAL_MESSAGE && type != LOGTEST_FILE_MESSAGE)
    {
        return;
    }
    const LogRecord record = {std::string(buffer, length), LogLocal};
    m_file.submit(record);
    if (type != LOGTEST_FILE_MESSAGE)
    {
        m_screen.submit(record);
    }
    if (type == LOGTEST_SEND_MESSAGE)
    {
        m_network.submit(record.m_bytes);
    }
}