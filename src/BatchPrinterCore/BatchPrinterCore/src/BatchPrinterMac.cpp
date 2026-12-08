#include "BatchPrinterMac.h"
#if defined(__APPLE__) && !defined(BATCHPRINTER_IOS)
#include "BatchPrinterPrintSpool.h"
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <cups/cups.h>

namespace
{
size_t appendPdf(void* context, const void* bytes, size_t size)
{
    return static_cast<BatchPrinterPrintSpool*>(context)->append(bytes, size) ? size : 0;
}
}

BatchPrinterResult BatchPrinterMac::print(const BatchPrinterFileEntry& file,
    const BatchPrinterPrintSettings& settings, const BatchPrinterCoreConfig& config,
    const std::atomic<bool>& exitFlag, std::string* detail)
{
    if (detail == nullptr || !settings.isValid() || !file.m_options.isValid())
        return BatchPrinterInvalidArgument;
    CFStringRef printer = CFStringCreateWithBytes(kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(settings.m_printerId.data()),
        static_cast<CFIndex>(settings.m_printerId.size()), kCFStringEncodingUTF8, false);
    if (printer == nullptr) { *detail = "Printer ID is not valid UTF-8"; return BatchPrinterInvalidArgument; }
    CFRelease(printer);
    if (exitFlag.load()) return BatchPrinterCanceled;
    BatchPrinterPrintSpool output(config.m_maxPageCacheBytes);
    std::string media;
    const BatchPrinterPageSpec paper = BatchPrinterBackend::paperForPrinter(settings.m_printerId,
        file.m_options.m_orientation, &media);
    const CGDataConsumerCallbacks callbacks = { &appendPdf, nullptr };
    CGDataConsumerRef target = CGDataConsumerCreate(&output, &callbacks);
    if (target == nullptr) { *detail = "Cannot create PDF output"; return BatchPrinterPrintFailed; }
    const CGRect pageRect = CGRectMake(0, 0, paper.m_widthUm * 72.0 / 25400.0,
        paper.m_heightUm * 72.0 / 25400.0);
    CGContextRef pdf = CGPDFContextCreate(target, &pageRect, nullptr);
    CGDataConsumerRelease(target);
    if (pdf == nullptr) { *detail = "Cannot create PDF print document"; return BatchPrinterPrintFailed; }
    BatchPrinterResult result = BatchPrinterSuccess;
    uint32_t count = 0;
    try
    {
        for (uint32_t index = 0; index == 0 || index < count; ++index)
        {
            if (exitFlag.load()) { result = BatchPrinterCanceled; break; }
            BatchPrinterRenderedPage page;
            result = BatchPrinterBackend::render(file, index, 200, settings.m_color, paper, config,
                exitFlag, &page, detail);
            if (result != BatchPrinterSuccess) break;
            if (index == 0) count = page.m_pageCount;
            if (count == 0 || count > 10000) { result = BatchPrinterLimitExceeded; break; }
            CGDataProviderRef provider = CGDataProviderCreateWithData(nullptr, page.m_pixels.data(),
                page.m_pixels.size(), nullptr);
            CGColorSpaceRef colorSpace = CGColorSpaceCreateDeviceRGB();
            CGImageRef picture = provider == nullptr || colorSpace == nullptr ? nullptr : CGImageCreate(
                page.m_width, page.m_height, 8, 32, page.m_stride, colorSpace,
                kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little, provider,
                nullptr, false, kCGRenderingIntentDefault);
            if (picture == nullptr)
            {
                result = BatchPrinterPrintFailed;
                *detail = "Cannot encode rendered page into print PDF";
            }
            else
            {
                CGPDFContextBeginPage(pdf, nullptr);
                CGContextDrawImage(pdf, pageRect, picture);
                CGPDFContextEndPage(pdf);
            }
            if (picture != nullptr) CGImageRelease(picture);
            if (colorSpace != nullptr) CGColorSpaceRelease(colorSpace);
            if (provider != nullptr) CGDataProviderRelease(provider);
            if (result != BatchPrinterSuccess) break;
        }
    }
    catch (...)
    {
        CGPDFContextClose(pdf);
        CGContextRelease(pdf);
        throw;
    }
    CGPDFContextClose(pdf);
    CGContextRelease(pdf);
    if (result != BatchPrinterSuccess) return result;
    if (exitFlag.load()) return BatchPrinterCanceled;
    cups_option_t* options = nullptr;
    int optionCount = 0;
    const std::string copies = std::to_string(file.m_options.m_copies);
    optionCount = cupsAddOption("copies", copies.c_str(), optionCount, &options);
    const char* sides = settings.m_duplex == BatchPrinterSimplex ? "one-sided" :
        (settings.m_duplex == BatchPrinterDuplexLongEdge ? "two-sided-long-edge" : "two-sided-short-edge");
    optionCount = cupsAddOption("sides", sides, optionCount, &options);
    if (!media.empty()) optionCount = cupsAddOption("media", media.c_str(), optionCount, &options);
    optionCount = cupsAddOption("print-color-mode", settings.m_color ? "color" : "monochrome",
        optionCount, &options);
    const int job = output.submit(settings.m_printerId.c_str(), file.m_info.m_name.c_str(), optionCount, options);
    cupsFreeOptions(optionCount, options);
    if (job <= 0)
    {
        *detail = output.error();
        return BatchPrinterPrintFailed;
    }
    *detail = "Submitted job=" + std::to_string(job);
    return BatchPrinterSuccess;
}
#endif
