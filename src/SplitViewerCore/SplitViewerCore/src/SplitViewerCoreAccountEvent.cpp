#include "SplitViewerCoreAccountEvent.h"
#include "SplitViewerCoreAccountSdk.h"

SplitViewerCoreAccountEvent::SplitViewerCoreAccountEvent() :
m_kind(0),
m_generation(0),
m_request(0),
m_product(0),
m_operation(0),
m_status(0)
{
}

SplitViewerCoreAccountEvent::~SplitViewerCoreAccountEvent()
{
    if (!m_body.empty())
    {
        NetInterface::wipe(m_body.data(), static_cast<uint32_t>(m_body.size()));
    }
}