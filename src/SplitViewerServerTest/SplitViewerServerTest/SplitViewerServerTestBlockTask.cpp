#include "SplitViewerServerTestBlockTask.h"

SplitViewerServerTestBlockTask::SplitViewerServerTestBlockTask(Semaphore& started, Semaphore& release) :
m_started(started),
m_release(release),
m_exit(false)
{
}

void SplitViewerServerTestBlockTask::doTask()
{
    m_started.signal();
    while (!m_exit.load() && !m_release.wait(100))
    {
    }
}

void SplitViewerServerTestBlockTask::stopTask()
{
    m_exit.store(true);
    m_release.signal();
}