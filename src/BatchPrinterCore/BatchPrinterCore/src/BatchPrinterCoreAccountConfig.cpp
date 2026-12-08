#include "BatchPrinterCoreAccountTypes.h"
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#include <cstring>

BatchPrinterCoreAccountConfig::BatchPrinterCoreAccountConfig() :
m_structSize(sizeof(BatchPrinterCoreAccountConfig)), m_gatewayPid(0),
#if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
m_platform(2),
#else
m_platform(1),
#endif
m_port(5203), m_requestTimeoutMs(10000), m_refreshMs(10000), m_pollMs(5), m_reconnectMs(5000),
m_callbackLimit(32), m_callbackBytes(262144), m_shutdownWarningMs(5000),
m_requestObserver(nullptr), m_requestObserverContext(nullptr)
{
    // VS2013不支持构造列表的数组花括号初始化；固定ABI数组在构造期间清零。
    std::memset(m_address, 0, sizeof(m_address));
    std::memset(m_device, 0, sizeof(m_device));
}