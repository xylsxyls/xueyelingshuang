#include "LogOutput.h"
#include <cstdio>

LogOutput::LogOutput() : m_records(false), m_stopping(false), m_dropped(0)
{
}

bool LogOutput::init()
{
    return m_records.init();
}

bool LogOutput::waitStarted()
{
    return m_started.wait(5000);
}

bool LogOutput::submit(const LogRecord& record)
{
    if (m_records.tryPush(record, true, false) != LockFreeQueueSuccess)
    {
        ++m_dropped;
        return false;
    }
    m_available.signal();
    return true;
}

void LogOutput::stopTask()
{
    const uint32_t dropped = m_dropped.load();
    if (dropped)
    {
        std::fprintf(stderr, "Log output queue rejected %u records\n", dropped);
    }
    m_stopping.store(true);
    m_available.signal();
}