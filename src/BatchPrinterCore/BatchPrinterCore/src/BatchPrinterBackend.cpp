#include "BatchPrinterLinux.h"
#include "BatchPrinterBackend.h"
#include "BatchPrinterNativeImage.h"
#include "BatchPrinterOffice.h"
#include "BatchPrinterFileSystem.h"
#include "CStringManager/CStringManagerAPI.h"
#if defined(__APPLE__) && !defined(BATCHPRINTER_IOS)
#include "BatchPrinterMac.h"
#endif
#include "PdfEngine/PdfEngineAPI.h"
#include <algorithm>
#include <memory>
#include <atomic>
#include <string.h>
#if defined(_WIN32)
#include <windows.h>
#include <winspool.h>
#include <shellapi.h>
#pragma comment(lib, "winspool.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#elif !defined(__ANDROID__) && !defined(BATCHPRINTER_IOS)
#include <cups/cups.h>
#if defined(__APPLE__)
#include <CoreServices/CoreServices.h>
#else
#include <gio/gio.h>
#endif
#endif

BatchPrinterDevice::BatchPrinterDevice() :
m_default(false)
{

}

BatchPrinterRenderedPage::BatchPrinterRenderedPage() :
m_width(0),
m_height(0),
m_stride(0),
m_pageCount(0)
{

}

BatchPrinterResult BatchPrinterBackend::printers(std::vector<BatchPrinterDevice>* devices, std::string* detail)
{
    if (devices == nullptr || detail == nullptr)
    {
        return BatchPrinterInvalidArgument;
    }
    devices->clear();
    detail->clear();
#if defined(_WIN32)
    DWORD defaultLength = 0;
    GetDefaultPrinterW(nullptr, &defaultLength);
    std::vector<wchar_t> defaultName(defaultLength == 0 ? 1 : defaultLength);
    const bool hasDefault = defaultLength != 0 && GetDefaultPrinterW(defaultName.data(), &defaultLength) != FALSE;
    DWORD needed = 0;
    DWORD count = 0;
    const DWORD flags = PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS;
    if (!EnumPrintersW(flags, nullptr, 4, nullptr, 0, &needed, &count) &&
        GetLastError() != ERROR_INSUFFICIENT_BUFFER)
    {
        *detail = CStringManager::Format("EnumPrinters error=%lu", GetLastError());
        return BatchPrinterPrintFailed;
    }
    if (needed == 0)
    {
        return BatchPrinterSuccess;
    }
    std::vector<unsigned char> buffer(needed);
    if (!EnumPrintersW(flags, nullptr, 4, buffer.data(), needed, &needed, &count))
    {
        *detail = CStringManager::Format("EnumPrinters error=%lu", GetLastError());
        return BatchPrinterPrintFailed;
    }
    const PRINTER_INFO_4W* entries = reinterpret_cast<const PRINTER_INFO_4W*>(buffer.data());
    for (DWORD index = 0; index < count; ++index)
    {
        if (entries[index].pPrinterName == nullptr)
        {
            continue;
        }
        BatchPrinterDevice device;
        device.m_id = CStringManager::UnicodeToUtf8(entries[index].pPrinterName);
        device.m_default = hasDefault && _wcsicmp(entries[index].pPrinterName, defaultName.data()) == 0;
        devices->push_back(device);
    }
    return BatchPrinterSuccess;
#elif !defined(__ANDROID__) && !defined(BATCHPRINTER_IOS)
    cups_dest_t* destinations = nullptr;
    const int count = cupsGetDests(&destinations);
    try
    {
        for (int index = 0; index < count; ++index)
        {
            BatchPrinterDevice device;
            device.m_id = destinations[index].name;
            device.m_default = destinations[index].is_default != 0;
            devices->push_back(device);
        }
    }
    catch (...)
    {
        cupsFreeDests(count, destinations);
        throw;
    }
    cupsFreeDests(count, destinations);
    return BatchPrinterSuccess;
#else
    *detail = "Native mobile print service must be supplied by the host";
    return BatchPrinterDependencyUnavailable;
#endif
}

/** 串行读取一个PDF页面；局部引擎与文档在锁释放前关闭
@param [in] file 目标文件
@param [in] pageIndex 0基页号
@param [in] available 允许的最大像素矩形
@param [in] exitFlag 协作取消
@param [out] image 非空页面缓冲
@param [out] detail 非空错误说明
@return PDF实际渲染结果
*/
static BatchPrinterResult RenderPdfPage(const BatchPrinterFileEntry& file, uint32_t pageIndex,
    const BatchPrinterPixelRect& available, const std::atomic<bool>& exitFlag,
    BatchPrinterRenderedPage* image, std::string* detail)
{
    // PDFium is process-wide. A competing preview may retry; never block a GUI or hold a lock.
    static std::atomic_flag rendering = ATOMIC_FLAG_INIT;
    if (rendering.test_and_set())
    {
        *detail = "PDF renderer is busy";
        return BatchPrinterBusy;
    }
    struct ReleaseRenderer
    {
        ~ReleaseRenderer() { rendering.clear(); }
    } release;
    if (exitFlag.load())
    {
        return BatchPrinterCanceled;
    }
    PdfEngine engine;
    if (!engine.init(detail))
    {
        return BatchPrinterDependencyUnavailable;
    }
    PdfDocument document;
    if (!document.open(CStringManager::Utf8ToUnicode(file.m_info.m_path), detail))
    {
        return BatchPrinterRenderFailed;
    }
    if (document.pageCount() <= 0 || pageIndex >= static_cast<uint32_t>(document.pageCount()))
    {
        return BatchPrinterInvalidArgument;
    }
    PdfEnginePageSize dimensions;
    if (!document.getPageSize(static_cast<int32_t>(pageIndex), &dimensions, detail) ||
        !(dimensions.width > 0 && dimensions.width < 100000) ||
        !(dimensions.height > 0 && dimensions.height < 100000))
    {
        return BatchPrinterRenderFailed;
    }
    BatchPrinterPixelRect destination;
    const BatchPrinterResult fitted = BatchPrinterPageLayout::fitContent(
        (std::max<uint32_t>)(1, static_cast<uint32_t>(dimensions.width * 1000)),
        (std::max<uint32_t>)(1, static_cast<uint32_t>(dimensions.height * 1000)), available, &destination);
    if (fitted != BatchPrinterSuccess)
    {
        return fitted;
    }
    PdfEngineBitmap bitmap;
    if (!document.renderPageToBgra(static_cast<int32_t>(pageIndex), destination.m_width,
        destination.m_height, &bitmap, detail))
    {
        return BatchPrinterRenderFailed;
    }
    if (exitFlag.load())
    {
        return BatchPrinterCanceled;
    }
    image->m_width = bitmap.width;
    image->m_height = bitmap.height;
    image->m_stride = bitmap.stride;
    image->m_pageCount = static_cast<uint32_t>(document.pageCount());
    image->m_pixels.swap(bitmap.pixels);
    return BatchPrinterSuccess;
}

/** 将已解码图片居中合成到白纸；预览与系统打印共享该页面生成函数
@param [in] file 文件及方向
@param [in] pageIndex 页面索引
@param [in] dpi 目标DPI
@param [in] color 是否保留颜色
@param [in] paper 已定方向的纸张
@param [in] config 资源预算
@param [in] exitFlag 协作取消
@param [out] page 非空输出
@param [out] detail 非空动态错误
@return 实际页面生成结果
*/
static BatchPrinterResult RenderOnPaper(const BatchPrinterFileEntry& file, uint32_t pageIndex,
    uint32_t dpi, bool color, const BatchPrinterPageSpec& paper, const BatchPrinterCoreConfig& config,
    const std::atomic<bool>& exitFlag, BatchPrinterRenderedPage* page, std::string* detail)
{
    BatchPrinterPageGeometry geometry;
    BatchPrinterResult result = BatchPrinterPageLayout::calculate(paper, dpi, config.m_maxPagePixels, &geometry);
    if (result != BatchPrinterSuccess)
    {
        return result;
    }
    BatchPrinterRenderedPage source;
    if (file.m_info.m_type == BatchPrinterFilePdf)
    {
        result = RenderPdfPage(file, pageIndex, geometry.m_content, exitFlag, &source, detail);
    }
    else if (file.m_info.m_type == BatchPrinterFileImage)
    {
        if (pageIndex != 0)
        {
            return BatchPrinterInvalidArgument;
        }
        result = BatchPrinterNativeImage::load(file.m_info.m_path, config.m_maxPagePixels, exitFlag, &source);
    }
    else
    {
        result = BatchPrinterOffice::render(file, pageIndex, geometry.m_content, config, exitFlag, &source, detail);
    }
    if (result != BatchPrinterSuccess)
    {
        return result;
    }
    BatchPrinterPixelRect destination;
    result = BatchPrinterPageLayout::fitContent(source.m_width, source.m_height, geometry.m_content, &destination);
    if (result != BatchPrinterSuccess)
    {
        return result;
    }
    BatchPrinterRenderedPage copy;
    copy.m_width = geometry.m_width;
    copy.m_height = geometry.m_height;
    copy.m_stride = geometry.m_width * 4;
    copy.m_pageCount = source.m_pageCount;
    const uint64_t bytes = static_cast<uint64_t>(copy.m_stride) * copy.m_height;
    if (bytes > config.m_maxPageCacheBytes)
    {
        return BatchPrinterLimitExceeded;
    }
    copy.m_pixels.assign(static_cast<size_t>(bytes), 255);
    // 列采样位置与行无关，预计算一次，避免每个目标像素重复进行整数除法。
    std::vector<size_t> sourceOffsets(static_cast<size_t>(destination.m_width));
    for (int32_t x = 0; x < destination.m_width; ++x)
    {
        sourceOffsets[x] = static_cast<size_t>(static_cast<int64_t>(x) * source.m_width / destination.m_width) * 4;
    }
    int32_t previousSourceY = -1;
    for (int32_t y = 0; y < destination.m_height; ++y)
    {
        if (exitFlag.load())
        {
            return BatchPrinterCanceled;
        }
        const int32_t sourceY = static_cast<int32_t>(static_cast<int64_t>(y) * source.m_height / destination.m_height);
        unsigned char* output = copy.m_pixels.data() + static_cast<size_t>(y + destination.m_y) * copy.m_stride + destination.m_x * 4;
        if (sourceY == previousSourceY)
        {
            // 放大时相邻目标行可能来自同一源行，复用本页已合成的像素。
            memcpy(output, output - copy.m_stride, static_cast<size_t>(destination.m_width) * 4);
            continue;
        }
        previousSourceY = sourceY;
        const unsigned char* sourceRow = source.m_pixels.data() + static_cast<size_t>(sourceY) * source.m_stride;
        for (int32_t x = 0; x < destination.m_width; ++x)
        {
            const unsigned char* input = sourceRow + sourceOffsets[x];
            const uint32_t alpha = input[3];
            uint32_t blue = (input[0] * alpha + 255 * (255 - alpha) + 127) / 255;
            uint32_t green = (input[1] * alpha + 255 * (255 - alpha) + 127) / 255;
            uint32_t red = (input[2] * alpha + 255 * (255 - alpha) + 127) / 255;
            if (!color)
            {
                const uint32_t gray = (red * 299 + green * 587 + blue * 114 + 500) / 1000;
                red = green = blue = gray;
            }
            output[x * 4] = static_cast<unsigned char>(blue);
            output[x * 4 + 1] = static_cast<unsigned char>(green);
            output[x * 4 + 2] = static_cast<unsigned char>(red);
        }
    }
    *page = std::move(copy);
    return BatchPrinterSuccess;
}

BatchPrinterPageSpec BatchPrinterBackend::paperForPrinter(const std::string& printer,
    BatchPrinterOrientation orientation, std::string* media)
{
    BatchPrinterPageSpec paper;
    if (media != nullptr) media->clear();
    if (!printer.empty())
    {
#if defined(_WIN32)
        const std::wstring name = CStringManager::Utf8ToUnicode(printer);
        HDC dc = CreateICW(L"WINSPOOL", name.c_str(), nullptr, nullptr);
        if (dc != nullptr)
        {
            const int dpiX = GetDeviceCaps(dc, LOGPIXELSX);
            const int dpiY = GetDeviceCaps(dc, LOGPIXELSY);
            if (dpiX > 0 && dpiY > 0)
            {
                paper.m_widthUm = static_cast<int64_t>(GetDeviceCaps(dc, PHYSICALWIDTH)) * 25400 / dpiX;
                paper.m_heightUm = static_cast<int64_t>(GetDeviceCaps(dc, PHYSICALHEIGHT)) * 25400 / dpiY;
            }
            DeleteDC(dc);
        }
#elif !defined(__ANDROID__) && !defined(BATCHPRINTER_IOS)
        cups_dest_t* dest = cupsGetNamedDest(CUPS_HTTP_DEFAULT, printer.c_str(), nullptr);
        if (dest != nullptr)
        {
            cups_size_t size = {};
            bool found = false;
            cups_dinfo_t* info = cupsCopyDestInfo(CUPS_HTTP_DEFAULT, dest);
            if (info != nullptr)
            {
                const char* selected = cupsGetOption("media", dest->num_options, dest->options);
                if (selected == nullptr) selected = cupsGetOption("PageSize", dest->num_options, dest->options);
                if ((selected != nullptr && cupsGetDestMediaByName(CUPS_HTTP_DEFAULT, dest, info,
                    selected, CUPS_MEDIA_FLAGS_DEFAULT, &size)) ||
                    cupsGetDestMediaDefault(CUPS_HTTP_DEFAULT, dest, info, CUPS_MEDIA_FLAGS_DEFAULT, &size))
                {
                    paper.m_widthUm = static_cast<int64_t>(size.width) * 10;
                    paper.m_heightUm = static_cast<int64_t>(size.length) * 10;
                    found = size.width > 0 && size.length > 0;
                }
                cupsFreeDestInfo(info);
            }
            cupsFreeDests(1, dest);
            if (media != nullptr && found) *media = size.media;
        }
#endif
    }
    if (paper.m_widthUm <= 0 || paper.m_heightUm <= 0) paper = BatchPrinterPageSpec();
    if ((orientation == BatchPrinterLandscape) != (paper.m_widthUm > paper.m_heightUm))
        std::swap(paper.m_widthUm, paper.m_heightUm);
    return paper;
}

BatchPrinterResult BatchPrinterBackend::render(const BatchPrinterFileEntry& file, uint32_t pageIndex,
    uint32_t dpi, bool color, const BatchPrinterPageSpec& paper, const BatchPrinterCoreConfig& config, const std::atomic<bool>& exitFlag,
    BatchPrinterRenderedPage* page, std::string* detail)
{
    if (page == nullptr || detail == nullptr)
    {
        return BatchPrinterInvalidArgument;
    }
    BatchPrinterFileInfo current;
    const BatchPrinterResult exists = BatchPrinterFileSystem::inspectFile(file.m_info.m_path, &current);
    if (exists != BatchPrinterSuccess)
    {
        return exists;
    }
    return RenderOnPaper(file, pageIndex, dpi, color, paper, config, exitFlag, page, detail);
}

#if defined(_WIN32)
/** 释放借入唯一所有者的打印机句柄
@param [in] handle 有效打印机句柄
@return 无
*/
static void ClosePrinterHandle(void* handle)
{
    ClosePrinter(handle);
}

/** 释放打印设备上下文
@param [in] context 有效DC
@return 无
*/
static void ClosePrinterDc(void* context)
{
    DeleteDC(static_cast<HDC>(context));
}
#endif

BatchPrinterResult BatchPrinterBackend::print(const BatchPrinterFileEntry& file,
    const BatchPrinterPrintSettings& settings, const BatchPrinterCoreConfig& config,
    const std::atomic<bool>& exitFlag, std::string* detail)
{
    if (detail == nullptr || !settings.isValid() || !file.m_options.isValid())
    {
        return BatchPrinterInvalidArgument;
    }
    if (exitFlag.load())
    {
        return BatchPrinterCanceled;
    }
#if defined(_WIN32)
    std::wstring printerName = CStringManager::Utf8ToUnicode(settings.m_printerId);
    if (printerName.empty() || CStringManager::UnicodeToUtf8(printerName) != settings.m_printerId)
    {
        *detail = "Printer ID is not valid UTF-8";
        return BatchPrinterInvalidArgument;
    }
    HANDLE rawPrinter = nullptr;
    if (!OpenPrinterW(&printerName[0], &rawPrinter, nullptr))
    {
        *detail = CStringManager::Format("OpenPrinter error=%lu", GetLastError());
        return BatchPrinterPrintFailed;
    }
    std::unique_ptr<void, void(*)(void*)> printer(rawPrinter, &ClosePrinterHandle);
    const LONG modeBytes = DocumentPropertiesW(nullptr, rawPrinter, &printerName[0], nullptr, nullptr, 0);
    if (modeBytes < static_cast<LONG>(sizeof(DEVMODEW)))
    {
        return BatchPrinterPrintFailed;
    }
    std::vector<unsigned char> storage(static_cast<size_t>(modeBytes));
    DEVMODEW* mode = reinterpret_cast<DEVMODEW*>(storage.data());
    if (DocumentPropertiesW(nullptr, rawPrinter, &printerName[0], mode, nullptr, DM_OUT_BUFFER) != IDOK)
    {
        return BatchPrinterPrintFailed;
    }
    mode->dmFields |= DM_ORIENTATION | DM_COPIES | DM_DUPLEX | DM_COLOR;
    mode->dmOrientation = file.m_options.m_orientation == BatchPrinterLandscape ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
    mode->dmCopies = static_cast<short>(file.m_options.m_copies);
    mode->dmDuplex = settings.m_duplex == BatchPrinterSimplex ? DMDUP_SIMPLEX :
        (settings.m_duplex == BatchPrinterDuplexLongEdge ? DMDUP_VERTICAL : DMDUP_HORIZONTAL);
    mode->dmColor = settings.m_color ? DMCOLOR_COLOR : DMCOLOR_MONOCHROME;
    if (DocumentPropertiesW(nullptr, rawPrinter, &printerName[0], mode, mode, DM_IN_BUFFER | DM_OUT_BUFFER) != IDOK)
    {
        return BatchPrinterPrintFailed;
    }
    HDC rawDc = CreateDCW(L"WINSPOOL", printerName.c_str(), nullptr, mode);
    if (rawDc == nullptr)
    {
        return BatchPrinterPrintFailed;
    }
    std::unique_ptr<void, void(*)(void*)> context(rawDc, &ClosePrinterDc);
    const int deviceDpiX = GetDeviceCaps(rawDc, LOGPIXELSX);
    const int deviceDpiY = GetDeviceCaps(rawDc, LOGPIXELSY);
    const int physicalWidth = GetDeviceCaps(rawDc, PHYSICALWIDTH);
    const int physicalHeight = GetDeviceCaps(rawDc, PHYSICALHEIGHT);
    if (deviceDpiX <= 0 || deviceDpiY <= 0 || physicalWidth <= 0 || physicalHeight <= 0)
    {
        return BatchPrinterPrintFailed;
    }
    BatchPrinterPageSpec paper;
    paper.m_widthUm = static_cast<int64_t>(physicalWidth) * 25400 / deviceDpiX;
    paper.m_heightUm = static_cast<int64_t>(physicalHeight) * 25400 / deviceDpiY;
    BatchPrinterRenderedPage page;
    BatchPrinterResult result = RenderOnPaper(file, 0, 200, settings.m_color, paper, config, exitFlag, &page, detail);
    if (result != BatchPrinterSuccess)
    {
        return result;
    }
    const std::wstring title = CStringManager::Utf8ToUnicode(file.m_info.m_name);
    DOCINFOW doc;
    memset(&doc, 0, sizeof(doc));
    doc.cbSize = sizeof(doc);
    doc.lpszDocName = title.c_str();
    if (exitFlag.load())
    {
        return BatchPrinterCanceled;
    }
    const int job = StartDocW(rawDc, &doc);
    if (job <= 0)
    {
        *detail = CStringManager::Format("StartDoc error=%lu", GetLastError());
        return BatchPrinterPrintFailed;
    }
    try
    {
        const uint32_t count = page.m_pageCount;
        for (uint32_t index = 0; index < count; ++index)
        {
            if (exitFlag.load())
            {
                AbortDoc(rawDc);
                return BatchPrinterCanceled;
            }
            if (index != 0)
            {
                result = RenderOnPaper(file, index, 200, settings.m_color, paper, config, exitFlag, &page, detail);
                if (result != BatchPrinterSuccess)
                {
                    AbortDoc(rawDc);
                    return result;
                }
            }
            if (StartPage(rawDc) <= 0)
            {
                AbortDoc(rawDc);
                return BatchPrinterPrintFailed;
            }
            BITMAPINFO bitmap;
            memset(&bitmap, 0, sizeof(bitmap));
            bitmap.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bitmap.bmiHeader.biWidth = page.m_width;
            bitmap.bmiHeader.biHeight = -page.m_height;
            bitmap.bmiHeader.biPlanes = 1;
            bitmap.bmiHeader.biBitCount = 32;
            bitmap.bmiHeader.biCompression = BI_RGB;
            SetStretchBltMode(rawDc, HALFTONE);
            const int drawn = StretchDIBits(rawDc, -GetDeviceCaps(rawDc, PHYSICALOFFSETX),
                -GetDeviceCaps(rawDc, PHYSICALOFFSETY), physicalWidth, physicalHeight,
                0, 0, page.m_width, page.m_height, page.m_pixels.data(), &bitmap, DIB_RGB_COLORS, SRCCOPY);
            if (drawn == GDI_ERROR || drawn == 0 || EndPage(rawDc) <= 0)
            {
                AbortDoc(rawDc);
                return BatchPrinterPrintFailed;
            }
        }
        if (exitFlag.load())
        {
            AbortDoc(rawDc);
            return BatchPrinterCanceled;
        }
        if (EndDoc(rawDc) <= 0)
        {
            *detail = CStringManager::Format("EndDoc failed, job=%d; check the system queue", job);
            return BatchPrinterSubmissionUnknown;
        }
        *detail = CStringManager::Format("Submitted job=%d", job);
        return BatchPrinterSuccess;
    }
    catch (...)
    {
        AbortDoc(rawDc);
        throw;
    }
#elif defined(__APPLE__) && !defined(BATCHPRINTER_IOS)
    return BatchPrinterMac::print(file, settings, config, exitFlag, detail);
#elif defined(__linux__) && !defined(__ANDROID__)
    return BatchPrinterLinux::print(file, settings, config, exitFlag, detail);
#else
    *detail = "Native mobile print service must be supplied by the host";
    return BatchPrinterDependencyUnavailable;
#endif
}

BatchPrinterResult BatchPrinterBackend::openForEditing(const std::string& path, std::string* detail)
{
    if (detail == nullptr)
    {
        return BatchPrinterInvalidArgument;
    }
    BatchPrinterFileInfo info;
    const BatchPrinterResult exists = BatchPrinterFileSystem::inspectFile(path, &info);
    if (exists != BatchPrinterSuccess)
    {
        return exists;
    }
#if defined(_WIN32)
    const std::wstring wide = CStringManager::Utf8ToUnicode(info.m_path);
    const INT_PTR result = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    if (result <= 32)
    {
        *detail = CStringManager::Format("ShellExecute result=%lld", static_cast<int64_t>(result));
        return BatchPrinterAccessDenied;
    }
    return BatchPrinterSuccess;
#elif defined(__APPLE__) && !defined(BATCHPRINTER_IOS)
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(info.m_path.data()), static_cast<CFIndex>(info.m_path.size()), false);
    if (!url) return BatchPrinterInvalidArgument;
    const OSStatus opened = LSOpenCFURLRef(url, nullptr);
    CFRelease(url);
    if (opened == noErr) return BatchPrinterSuccess;
    *detail = CStringManager::Format("Launch Services error=%d", static_cast<int>(opened));
    return BatchPrinterAccessDenied;
#elif defined(__linux__) && !defined(__ANDROID__)
    // Delegate the local URI to the desktop without waiting for the editor to exit.
    GFile* file = g_file_new_for_path(info.m_path.c_str());
    gchar* uri = g_file_get_uri(file);
    g_object_unref(file);
    GError* error = nullptr;
    const gboolean opened = uri && g_app_info_launch_default_for_uri(uri, nullptr, &error);
    g_free(uri);
    if (error)
    {
        detail->assign(error->message);
        g_error_free(error);
    }
    return opened ? BatchPrinterSuccess : BatchPrinterAccessDenied;
#else
    *detail = "Native mobile editor service must be supplied by the host";
    return BatchPrinterDependencyUnavailable;
#endif
}
