#include "BatchPrinterCoreConfig.h"

BatchPrinterCoreConfig::BatchPrinterCoreConfig() :
m_maxFiles(10000),
m_maxScanEntries(100000),
m_maxDirectoryDepth(64),
m_maxPendingRequests(64),
m_maxPageCacheBytes(128ULL * 1024 * 1024),
m_maxPagePixels(32000000),
m_documentTimeoutMs(120000)
{

}

bool BatchPrinterCoreConfig::isValid() const
{
    return m_maxFiles > 0 && m_maxFiles <= 100000 &&
        m_maxScanEntries >= m_maxFiles && m_maxScanEntries <= 1000000 &&
        m_maxDirectoryDepth <= 128 &&
        m_maxPendingRequests > 0 && m_maxPendingRequests <= 1024 &&
        m_maxPageCacheBytes >= 4ULL * 1024 * 1024 &&
        m_maxPageCacheBytes <= 1024ULL * 1024 * 1024 &&
        m_maxPagePixels > 0 && m_maxPagePixels <= 100000000 &&
        m_documentTimeoutMs >= 1000 && m_documentTimeoutMs <= 600000;
}