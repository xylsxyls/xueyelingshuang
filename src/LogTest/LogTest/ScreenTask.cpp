#include "ScreenTask.h"
#ifdef __unix__
#include "SendToMessageTest.h"
#endif

void ScreenTask::doTask()
{
    m_started.signal();
    LogRecord record;
    for (;;)
    {
        m_available.wait();
        if (!m_records.pop(&record))
        {
            if (m_stopping.load())
            {
                break;
            }
            continue;
        }
        if (record.m_kind == LogRemote)
        {
            if (m_message.ParseFromString(record.m_bytes))
            {
#ifdef _MSC_VER
                RCSend("NET %s %s %s", m_message.logloginname().c_str(), m_message.logprocessname().c_str(), m_message.logbuffer().c_str());
#elif __unix__
                RCSend(m_message.logpeopleid(), m_message.logthreadid(), "NET %s %s %s", m_message.logloginname().c_str(), m_message.logprocessname().c_str(), m_message.logbuffer().c_str());
#endif
            }
            continue;
        }
        if (m_message.ParseFromString(record.m_bytes))
        {
#ifdef _MSC_VER
            RCSend("LOG %s", m_message.logbuffer().c_str());
#elif __unix__
            RCSend(m_message.logpeopleid(), m_message.logthreadid(), m_message.logprocesspid(), "LOG %s", m_message.logbuffer().c_str());
#endif
        }
    }
}