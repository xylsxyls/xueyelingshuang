#include "SplitViewerGatewayTestConfig.h"

SplitViewerGatewayTestConfig::SplitViewerGatewayTestConfig() :
m_timeoutMs(15000),
m_recoveryTimeoutMs(45000),
m_stepMs(2),
m_requests(8),
m_cancelRounds(4),
m_bodyBytes(2048)
{

}

SplitViewerGatewayTestConfig& SplitViewerGatewayTestConfig::instance()
{
    static SplitViewerGatewayTestConfig s_config;
    return s_config;
}