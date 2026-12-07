#include "CookVoiceProcessTask.h"
#include "CookVoiceProcessManager.h"
#include "LogManager/LogManagerAPI.h"

CookVoiceProcessTask::CookVoiceProcessTask(int32_t operation, const std::string& body, const std::string& id,
    const std::string& uri, const std::shared_ptr<std::atomic<bool>>& cancelled, const std::string& grant) :
m_operation(operation),
m_body(body),
m_id(id),
m_uri(uri),
m_grant(grant),
m_exit(false),
m_cancelled(cancelled)
{
}

CookVoiceProcessTask::~CookVoiceProcessTask()
{
    if (m_operation != 1)
    {
        CookVoiceProcessManager::instance().release(m_operation == 2, m_body.size());
    }
}

void CookVoiceProcessTask::doTask()
{
    if (m_exit.load())
    {
        return;
    }
    try
    {
        CookVoiceProcessManager& manager = CookVoiceProcessManager::instance();
        if (m_operation == 0)
        {
            manager.incoming(m_body);
        }
        else if (m_operation == 1)
        {
            manager.execute(m_id, m_uri, m_body, m_cancelled, m_grant);
        }
        else
        {
            manager.sendReply(m_body);
        }
    }
    catch (...)
    {
        LOGERROR("Cook voice control Task failed operation=%d", m_operation);
    }
}

void CookVoiceProcessTask::stopTask()
{
    m_exit.store(true);
    if (m_cancelled)
    {
        m_cancelled->store(true);
    }
}