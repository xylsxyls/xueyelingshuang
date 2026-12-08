#include "BatchPrinterMac.h"
#if defined(__APPLE__) && !defined(BATCHPRINTER_IOS)
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <cups/cups.h>
#include <algorithm>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/** 临时 PDF 在提交结束或任意失败路径均删除。 */
class BatchPrinterMacTempFile
{
public:
    BatchPrinterMacTempFile() : m_valid(false)
    {
        snprintf(m_path, sizeof(m_path), "/tmp/BatchPrinter-XXXXXX");
        const int descriptor = mkstemp(m_path);
        if (descriptor >= 0)
        {
            close(descriptor);
            m_valid = true;
        }
    }
    ~BatchPrinterMacTempFile() { if (m_valid) unlink(m_path); }
    bool valid() const { return m_valid; }
    const char* path() const { return m_path; }
private:
    char m_path[64];
    bool m_valid;
};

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
    BatchPrinterMacTempFile temporary;
    if (!temporary.valid()) { *detail = "Cannot create temporary PDF"; return BatchPrinterPrintFailed; }
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(temporary.path()), strlen(temporary.path()), false);
    if (url == nullptr) { *detail = "Cannot create PDF URL"; return BatchPrinterPrintFailed; }
    BatchPrinterPageSpec paper;
    if (file.m_options.m_orientation == BatchPrinterLandscape)
        std::swap(paper.m_widthUm, paper.m_heightUm);
    const CGRect pageRect = CGRectMake(0, 0, paper.m_widthUm * 72.0 / 25400.0,
        paper.m_heightUm * 72.0 / 25400.0);
    CGContextRef pdf = CGPDFContextCreateWithURL(url, &pageRect, nullptr);
    CFRelease(url);
    if (pdf == nullptr) { *detail = "Cannot create PDF print document"; return BatchPrinterPrintFailed; }
    BatchPrinterResult result = BatchPrinterSuccess;
    uint32_t count = 0;
    try
    {
        for (uint32_t index = 0; index == 0 || index < count; ++index)
        {
            if (exitFlag.load()) { result = BatchPrinterCanceled; break; }
            BatchPrinterRenderedPage page;
            result = BatchPrinterBackend::render(file, index, 200, settings.m_color, config,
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
    optionCount = cupsAddOption("media", "iso_a4_210x297mm", optionCount, &options);
    optionCount = cupsAddOption("print-color-mode", settings.m_color ? "color" : "monochrome",
        optionCount, &options);
    const int job = cupsPrintFile(settings.m_printerId.c_str(), temporary.path(),
        file.m_info.m_name.c_str(), optionCount, options);
    cupsFreeOptions(optionCount, options);
    if (job <= 0)
    {
        *detail = cupsLastErrorString();
        return BatchPrinterPrintFailed;
    }
    *detail = "Submitted job=" + std::to_string(job);
    return BatchPrinterSuccess;
}
#endif