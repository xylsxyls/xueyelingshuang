#include "CookVideoHttpNetworkTask.h"
#include "CookVideoHttpServer.h"
#include "CSystem/CSystemAPI.h"
#include "LogManager/LogManagerAPI.h"

CookVideoHttpRuntime::CookVideoHttpRuntime() :
m_stop(false), m_done(false), m_port(0), m_failed(false), m_threadId(0), m_posted(false), m_authority(nullptr)
{
}

CookVideoHttpRuntime::~CookVideoHttpRuntime()
{
    stop();
}

bool CookVideoHttpRuntime::start(const std::string& directory, CookVideoHttpAuthority* authority)
{
    if (m_threadId != 0 || m_posted || m_done.load())
    {
        return false;
    }
    m_authority = authority;
    try
    {
        const std::shared_ptr<CookVideoHttpNetworkTask> task(new CookVideoHttpNetworkTask(*this, directory));
        m_threadId = CTaskThreadManager::instance().init();
        const auto thread = CTaskThreadManager::instance().getThreadInterface(m_threadId);
        if (!thread)
        {
            return false;
        }
        m_posted = thread->tryPostTask(task, 1);
        return m_posted;
    }
    catch (...)
    {
        LOGERROR("Cook media HTTP network submission failed");
        return false;
    }
}

void CookVideoHttpRuntime::stop()
{
    if (!m_threadId)
    {
        return;
    }
    m_stop.store(true);
    if (m_posted)
    {
        while (!m_done.load())
        {
            CSystem::Sleep(1);
        }
    }
    CTaskThreadManager::instance().uninit(m_threadId);
    m_threadId = 0;
    m_authority = nullptr;
}

CookVideoHttpNetworkTask::CookVideoHttpNetworkTask(CookVideoHttpRuntime& runtime, const std::string& directory) :
m_runtime(runtime), m_directory(directory), m_exit(false)
{
}

void CookVideoHttpNetworkTask::doTask()
{
    try
    {
        CookVideoHttpServer server(m_runtime.m_authority);
        if (!server.start(m_directory, m_runtime.m_startError))
        {
            m_runtime.m_failed.store(true);
        }
        else
        {
            m_runtime.m_port.store(server.port());
            while (!m_exit.load() && !m_runtime.m_stop.load() && !server.failed())
            {
                server.poll();
                CSystem::sleepPrecise(1);
            }
            if (server.failed())
            {
                m_runtime.m_failed.store(true);
            }
        }
    }
    catch (...)
    {
        LOGERROR("Cook media HTTP network Task failed");
        if (!m_runtime.m_port.load()) m_runtime.m_startError = "network task initialization threw an exception";
        m_runtime.m_failed.store(true);
    }
    m_runtime.m_done.store(true);
}

void CookVideoHttpNetworkTask::stopTask()
{
    m_exit.store(true);
    m_runtime.m_stop.store(true);
}
