#pragma once
#include "BatchPrinterOfficeModel.h"

/** Linux desktop adapters shared by x86 and ARM builds. */
class BatchPrinterLinux
{
public:
    static BatchPrinterResult print(const BatchPrinterFileEntry& file, const BatchPrinterPrintSettings& settings,
        const BatchPrinterCoreConfig& config, const std::atomic<bool>& cancel, std::string* detail);
    static BatchPrinterResult loadImage(const std::string& path, uint64_t budget, const std::atomic<bool>& cancel,
        BatchPrinterRenderedPage* page);
    static BatchPrinterResult measure(const std::string& text, const BatchPrinterTextStyle& style, double* width);
    static BatchPrinterResult paint(const BatchPrinterOfficePage& source, const BatchPrinterPixelRect& rect,
        const std::atomic<bool>& cancel, BatchPrinterRenderedPage* page);
};
