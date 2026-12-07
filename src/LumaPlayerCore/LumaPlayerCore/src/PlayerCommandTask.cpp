#include "PlayerCommandTask.h"
#include "PlayerEngine.h"

PlayerCommandTask::PlayerCommandTask(PlayerEngine* engine, const PlayerCommand& command, bool prepareLoop) :
CTask(static_cast<int32_t>(command.m_type) + kTaskIdBase),
m_engine(engine),
m_command(command),
m_exit(false),
m_prepareLoop(prepareLoop)
{

}

void PlayerCommandTask::doTask()
{
    if (m_exit.load())
    {
        if (m_command.m_completion)
        {
            m_command.m_completion->finish();
        }
        if (m_command.m_syncResult != nullptr)
        {
            m_command.m_syncResult->m_result = LumaPlayerCoreResultCanceled;
            m_command.m_syncResult->m_semaphore.signal();
        }
        return;
    }
    if (m_engine != nullptr)
    {
        if (m_prepareLoop)
        {
            m_engine->prepareLoopCommand(m_command, &m_exit);
        }
        else
        {
            m_engine->executeCommandTask(m_command, &m_exit);
        }
    }
}

void PlayerCommandTask::stopTask()
{
    m_exit.store(true);
}