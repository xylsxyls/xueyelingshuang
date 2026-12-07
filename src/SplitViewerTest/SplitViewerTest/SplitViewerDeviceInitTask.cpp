#include "SplitViewerDeviceInitTask.h"
#include "../../SplitViewer/SplitViewer/SplitViewerDeviceHelper.h"

SplitViewerDeviceInitTask::SplitViewerDeviceInitTask(const QString& fileName) :
m_passed(false),
m_done(false),
m_fileName(fileName),
m_exit(false)
{

}

void SplitViewerDeviceInitTask::stopTask()
{
    m_exit.store(true);
}

void SplitViewerDeviceInitTask::doTask()
{
    try
    {
        QString error;
        m_passed = !m_exit.load() && SplitViewerDeviceHelper::loadOrCreate(m_fileName, m_device, error);
    }
    catch (...)
    {
        m_passed = false;
    }
    m_done.store(true);
}