#include "SplitViewerCoreAccountCommand.h"

SplitViewerCoreAccountCommand::SplitViewerCoreAccountCommand() :
m_action(SPLITVIEWER_ACCOUNT_NONE),
m_answer(0)
{
}

SplitViewerCoreAccountCommand::~SplitViewerCoreAccountCommand()
{
    volatile char* bytes = m_password.empty() ? nullptr : &m_password[0];
    for (size_t index = 0; index < m_password.size(); ++index)
    {
        bytes[index] = 0;
    }
}