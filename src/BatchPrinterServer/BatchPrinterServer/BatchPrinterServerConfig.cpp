#include "BatchPrinterServerConfig.h"

BatchPrinterServerConfig::BatchPrinterServerConfig() :
m_workerCount(4), m_maxPending(128), m_maxPendingBytes(2 * 1024 * 1024), m_maxFrameBytes(8192 + 16), m_pollMs(2),
m_gatewayRetryMs(1000), m_requestLimit(32), m_channels(128), m_maxCancelled(1024), m_cancelRetentionMs(60000),
m_gatewayPid(0), m_runForMs(0)
{

}