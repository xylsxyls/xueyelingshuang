#include "CookVoiceServiceState.h"

CookVoicePreparedJob::CookVoicePreparedJob() :
m_status("pending"), m_required(false), m_order(0), m_queued(false), m_priority(0), m_terminal(false)
{
}

CookVoicePreparedPlan::CookVoicePreparedPlan() :
m_backgroundQueued(false)
{
}

CookVoiceServiceState::CookVoiceServiceState() :
m_tempSerial(0), m_nextWorkerIndex(0), m_workersInitialized(false)
{
}

CookVoiceGenerateTask::CookVoiceGenerateTask(const std::string& voiceId) :
CTask(5207001), m_voiceId(voiceId), m_cancelToken(new std::atomic<bool>(false)),
m_requeueToken(new std::atomic<bool>(false))
{
}

void CookVoiceGenerateTask::doTask()
{
    CookVoiceService::instance().executePreparedVoiceJob(m_voiceId, m_cancelToken, m_requeueToken);
}

void CookVoiceGenerateTask::stopTask()
{
    m_cancelToken->store(true);
}

bool CookVoiceGenerateTask::reExecute()
{
    m_requeueToken->store(true);
    return true;
}