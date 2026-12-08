#include "BatchPrinterServerTestGateTask.h"

BatchPrinterServerTestGateTask::BatchPrinterServerTestGateTask() : m_exit(false)
{

}

void BatchPrinterServerTestGateTask::doTask()
{
    m_entered.signal();
    if (!m_exit.load())
    {
        m_release.wait(5000);
    }
}

void BatchPrinterServerTestGateTask::stopTask()
{
    m_exit.store(true);
    m_release.signal();
}