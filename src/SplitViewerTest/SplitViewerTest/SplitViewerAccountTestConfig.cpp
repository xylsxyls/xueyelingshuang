#include "SplitViewerAccountTestConfig.h"

SplitViewerAccountTestConfig::SplitViewerAccountTestConfig() :
m_timeoutMs(15000),
m_closeTimeoutMs(5000),
m_eventStepMs(20),
m_maxLatencyRecords(4096),
m_stressIdleMs(5000),
m_stressDurationMs(60000),
m_stressIntervalMs(100),
m_stressMinSamples(100),
m_stressP95Ms(1000),
m_password(QStringLiteral("SplitViewer_LocalFixture_Only_2026!")),
m_fixtureLoginFile(QStringLiteral("account-fixture-login.txt")),
m_fixtureReadyFile(QStringLiteral("account-fixture-ready"))
{
}

SplitViewerAccountTestConfig& SplitViewerAccountTestConfig::instance()
{
    static SplitViewerAccountTestConfig s_config;
    return s_config;
}