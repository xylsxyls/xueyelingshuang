#include "BatchPrinterModels.h"

BatchPrinterFileOptions::BatchPrinterFileOptions() :
m_copies(1),
m_orientation(BatchPrinterPortrait)
{

}

bool BatchPrinterFileOptions::isValid() const
{
    return m_copies >= 1 && m_copies <= 99 &&
        (m_orientation == BatchPrinterPortrait || m_orientation == BatchPrinterLandscape);
}

BatchPrinterPrintSettings::BatchPrinterPrintSettings() :
m_duplex(BatchPrinterSimplex),
m_color(false),
m_intervalMs(3000)
{

}

bool BatchPrinterPrintSettings::isValid() const
{
    return !m_printerId.empty() && m_printerId.find('\0') == std::string::npos &&
        m_duplex >= BatchPrinterSimplex && m_duplex <= BatchPrinterDuplexShortEdge &&
        m_intervalMs <= 120000;
}

BatchPrinterFileInfo::BatchPrinterFileInfo() :
m_type(BatchPrinterFileUnknown),
m_sizeBytes(0),
m_modifiedTimeMs(0)
{

}

BatchPrinterFileEntry::BatchPrinterFileEntry() :
m_fileId(0),
m_checked(true),
m_status(BatchPrinterFileReady),
m_result(BatchPrinterSuccess)
{

}

BatchPrinterImportItem::BatchPrinterImportItem() :
m_fileId(0),
m_result(BatchPrinterSuccess)
{

}

BatchPrinterBatchSnapshot::BatchPrinterBatchSnapshot() :
m_batchId(0)
{

}