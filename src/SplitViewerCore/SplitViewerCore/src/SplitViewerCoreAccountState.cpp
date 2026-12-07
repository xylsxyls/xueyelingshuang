#include "SplitViewerCoreAccountState.h"
#include "SplitViewerCoreAccountSdk.h"

SplitViewerCoreAccountState::SplitViewerCoreAccountState() :
m_connected(false),
m_authenticated(false),
m_busy(false),
m_networkStopped(true),
m_networkError(0),
m_networkDetail(0),
m_mathEnabled(false),
m_orderReady(false),
m_orderFulfilled(false),
m_orderDurationSeconds(0),
m_result(ACCOUNT_UNAVAILABLE),
m_vipLevel(0),
m_vipUntil(0),
m_serverUtc(0),
m_observedAgeSeconds(0),
m_questionExpires(0),
m_revision(0),
m_completedAction(SPLITVIEWER_ACCOUNT_NONE)
{
}