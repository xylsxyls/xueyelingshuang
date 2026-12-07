#include "SplitViewerCoreAccountConfig.h"

#include "CorrespondParam/CorrespondParamAPI.h"

SplitViewerCoreAccountConfig::SplitViewerCoreAccountConfig() :
m_refreshIntervalMs(10000),
m_maxEvents(32),
m_eventControlReserve(2),
m_eventProducers(8),
m_maxBodyBytes(8192),
m_observerContext(nullptr),
m_requestFinished(nullptr)
{
}

bool SplitViewerCoreAccountConfig::isValid() const
{
    return SplitViewerCoreGatewayConfig::isValid() && m_productId == PROJECT_SPLIT_VIEWER &&
        m_refreshIntervalMs >= 1000 && m_refreshIntervalMs <= 60000 &&
        m_maxEvents >= 4 && m_maxEvents <= 128 &&
        m_eventControlReserve > 0 && m_eventControlReserve < m_maxEvents &&
        m_eventProducers > 0 && m_eventProducers <= 128 && m_maxBodyBytes >= 1024 && m_maxBodyBytes <= 8192;
}