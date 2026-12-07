#include "SplitViewerCoreGatewayConfig.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "SplitViewerCoreGatewaySdk.h"

SplitViewerCoreGatewayConfig::SplitViewerCoreGatewayConfig() :
m_productId(PROJECT_SPLIT_VIEWER),
m_gatewayPid(0),
m_serverPort(0),
m_maxRequests(8),
m_maxChunk(65536),
m_handshakeTimeoutMs(5000),
m_requestTimeoutMs(10000),
m_prepareTimeoutMs(3000),
m_prepareRetryMs(50),
m_closeTimeoutMs(6000),
#if defined(SPLITVIEWER_WASM_ACCOUNT)
m_platform(3),
#elif defined(SPLITVIEWER_MOBILE_ACCOUNT)
m_platform(2),
#else
m_platform(1),
#endif
m_prepareHost(nullptr),
m_hostContext(nullptr)
{

}

bool SplitViewerCoreGatewayConfig::isValid() const
{
#if defined(SPLITVIEWER_IN_PROCESS_GATEWAY)
    if (m_serverAddress.empty() || m_serverAddress.size() > 255 || m_serverPort == 0 ||
        m_serverPort > 65535 || m_gatewayPid != 0 || m_prepareHost == nullptr)
    {
        return false;
    }
#endif
    return m_productId != 0 && m_productId <= INT32_MAX && m_gatewayPid >= 0 &&
        isDeviceValid(m_deviceHex) &&
        m_maxRequests >= 1 && m_maxRequests <= 128 && m_maxChunk >= 1024 && m_maxChunk <= 65536 &&
        m_handshakeTimeoutMs >= 100 && m_handshakeTimeoutMs <= 60000 &&
        m_requestTimeoutMs >= 1 && m_requestTimeoutMs <= 60000 &&
        m_prepareTimeoutMs >= 1 && m_prepareTimeoutMs <= 60000 &&
        m_prepareRetryMs >= 1 && m_prepareRetryMs <= m_prepareTimeoutMs &&
        m_closeTimeoutMs >= 1 && m_closeTimeoutMs <= 60000 && (m_platform >= 1 && m_platform <= 3);
}

bool SplitViewerCoreGatewayConfig::isDeviceValid(const std::string& value)
{
    return value.size() == 32 && value.find_first_not_of("0123456789abcdef") == std::string::npos &&
        value.find_first_not_of('0') != std::string::npos;
}