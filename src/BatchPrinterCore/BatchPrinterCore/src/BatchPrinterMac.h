#ifndef BATCH_PRINTER_MAC_H
#define BATCH_PRINTER_MAC_H

#include "BatchPrinterBackend.h"

/** macOS 临时 PDF 作业生成与 CUPS 打印适配；不依赖 Qt 或办公软件。 */
class BatchPrinterMac
{
public:

    static BatchPrinterResult print(const BatchPrinterFileEntry& file,
        const BatchPrinterPrintSettings& settings, const BatchPrinterCoreConfig& config,
        const std::atomic<bool>& exitFlag, std::string* detail);
};

#endif