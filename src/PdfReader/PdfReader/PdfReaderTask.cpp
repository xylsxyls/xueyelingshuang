#include "PdfReaderTask.h"
#include <exception>
#include "LogManager/LogManagerAPI.h"

PdfReaderTask::PdfReaderTask(const std::function<void(const std::atomic<bool>&)>& action,
    const std::function<void(const char*)>& failure) :
m_exit(false), m_action(action), m_failure(failure)
{

}

void PdfReaderTask::doTask()
{
    try
    {
        m_action(m_exit);
    }
    catch (const std::exception& error)
    {
        try { m_failure(error.what()); }
        catch (...) { LOGERROR("PdfReader task failure callback threw"); }
    }
    catch (...)
    {
        try { m_failure("unknown task exception"); }
        catch (...) { LOGERROR("PdfReader task failure callback threw"); }
    }
}

void PdfReaderTask::stopTask()
{
    m_exit.store(true);
}