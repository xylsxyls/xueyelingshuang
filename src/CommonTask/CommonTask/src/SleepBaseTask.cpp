#include "SleepBaseTask.h"

SleepBaseTask::SleepBaseTask():
m_exit(false)
{

}

void SleepBaseTask::stopTask()
{
	m_exit = true;
	m_sleep.signal();
}

void SleepBaseTask::Sleep(int32_t time)
{
    waitWhileRunning(time);
}

bool SleepBaseTask::waitWhileRunning(int32_t milliseconds)
{
    if (!m_exit.load())
    {
        m_sleep.wait(milliseconds);
    }
    return !m_exit.load();
}