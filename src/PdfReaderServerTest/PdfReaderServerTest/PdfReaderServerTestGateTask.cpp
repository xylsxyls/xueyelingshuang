#include "PdfReaderServerTestGateTask.h"

PdfReaderServerTestGateTask::PdfReaderServerTestGateTask() : m_exit(false)
{

}

void PdfReaderServerTestGateTask::doTask()
{
    m_entered.signal();
    if (!m_exit.load())
    {
        m_release.wait(5000);
    }
}

void PdfReaderServerTestGateTask::stopTask()
{
    m_exit.store(true);
    m_release.signal();
}