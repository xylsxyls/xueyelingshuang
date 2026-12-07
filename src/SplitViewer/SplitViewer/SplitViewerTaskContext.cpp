#include "SplitViewerTaskContext.h"

SplitViewerTaskRequest::SplitViewerTaskRequest() :
m_id(0),
m_longRunning(false),
m_success(false),
m_finished(false)
{

}

SplitViewerTaskContext::SplitViewerTaskContext() :
m_logicId(0),
m_executionId(0),
m_exit(false),
m_retired(false),
m_retirePosted(false),
m_dispatchers(0)
{

}

bool SplitViewerTaskContext::beginDispatch()
{
    m_dispatchers.fetch_add(1);
    if (m_exit.load())
    {
        m_dispatchers.fetch_sub(1);
        return false;
    }
    return true;
}

void SplitViewerTaskContext::endDispatch(SplitViewerTaskContext* context)
{
    context->m_dispatchers.fetch_sub(1);
}