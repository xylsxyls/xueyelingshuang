#include "SplitViewerCoreAccountClient.h"
#include "SplitViewerCoreAccountSession.h"
#include <memory>

SplitViewerCoreAccountClient::SplitViewerCoreAccountClient() :
m_session(nullptr)
{
}

SplitViewerCoreAccountClient::~SplitViewerCoreAccountClient()
{
    delete m_session;
}

bool SplitViewerCoreAccountClient::init(const SplitViewerCoreAccountConfig& config)
{
    if (m_session != nullptr || !config.isValid())
    {
        return false;
    }
    try
    {
        std::unique_ptr<SplitViewerCoreAccountSession> session(new SplitViewerCoreAccountSession(config));
        if (!session->init())
        {
            return false;
        }
        m_session = session.release();
        return true;
    }
    catch (...)
    {
        return false;
    }
}

void SplitViewerCoreAccountClient::poll()
{
    if (m_session != nullptr)
    {
        m_session->poll();
    }
}

bool SplitViewerCoreAccountClient::submit(const SplitViewerCoreAccountCommand& command)
{
    return m_session != nullptr && m_session->submit(command);
}

void SplitViewerCoreAccountClient::close()
{
    if (m_session != nullptr)
    {
        m_session->close();
    }
}

bool SplitViewerCoreAccountClient::stopped() const
{
    return m_session == nullptr || m_session->stopped();
}

uint64_t SplitViewerCoreAccountClient::revision() const
{
    return m_session ? m_session->m_state.m_revision : 0;
}

bool SplitViewerCoreAccountClient::busy() const
{
    return m_session && m_session->m_state.m_busy;
}

SplitViewerCoreAccountState SplitViewerCoreAccountClient::state() const
{
    return m_session != nullptr ? m_session->m_state : SplitViewerCoreAccountState();
}