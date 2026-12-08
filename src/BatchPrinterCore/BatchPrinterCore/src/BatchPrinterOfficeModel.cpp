#include "BatchPrinterLinux.h"
#include "BatchPrinterOfficeModel.h"
#include "CStringManager/CStringManagerAPI.h"
#include <algorithm>
#include <cmath>
#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <limits.h>
#endif

BatchPrinterTextStyle::BatchPrinterTextStyle() :
font("SimSun"),
size(11),
color(0),
bold(false),
italic(false),
underline(false),
strike(false)
{
}

BatchPrinterOfficeMark::BatchPrinterOfficeMark() :
kind(0),
x(0),
y(0),
width(0),
height(0),
lineWidth(0.5),
fill(0xffffff)
{
}

BatchPrinterOfficePage::BatchPrinterOfficePage() :
width(595.275590551),
height(841.88976378)
{
}

#if defined(_WIN32)
/** 创建指定字号的字体，使用相同字体属性测量与绘制
@param [in] style 字符样式
@param [in] scale 每点像素数
@return 调用方释放的字体
*/
static HFONT OfficeFont(const BatchPrinterTextStyle& style, double scale)
{
    const std::wstring name = CStringManager::Utf8ToUnicode(style.font);
    return CreateFontW(-static_cast<int>((std::max)(1.0, floor(style.size * scale + 0.5))), 0, 0, 0,
        style.bold ? FW_BOLD : FW_NORMAL, style.italic, style.underline, style.strike,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
        DEFAULT_PITCH, name.c_str());
}

/** 转换文档RGB到GDI的COLORREF
@param [in] value 0xRRGGBB
@return GDI颜色
*/
static COLORREF OfficeColor(uint32_t value)
{
    return RGB((value >> 16) & 255, (value >> 8) & 255, value & 255);
}
#endif

#if defined(__APPLE__)
/** 使用系统字体后备链，保证 UTF-8 文本在 macOS 上可测量和绘制。 */
static CTFontRef MacOfficeFont(const BatchPrinterTextStyle& style, double scale)
{
    CFStringRef name = CFStringCreateWithBytes(kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(style.font.data()), static_cast<CFIndex>(style.font.size()),
        kCFStringEncodingUTF8, false);
    CTFontRef base = CTFontCreateWithName(name == nullptr ? CFSTR("Helvetica") : name,
        static_cast<CGFloat>(style.size * scale), nullptr);
    if (name != nullptr) CFRelease(name);
    if (base == nullptr) return nullptr;
    const CTFontSymbolicTraits traits = (style.bold ? kCTFontBoldTrait : 0) |
        (style.italic ? kCTFontItalicTrait : 0);
    if (traits == 0) return base;
    CTFontRef styled = CTFontCreateCopyWithSymbolicTraits(base, 0, nullptr, traits, traits);
    if (styled != nullptr) { CFRelease(base); return styled; }
    return base;
}

/** 为单个已定位文字创建 CoreText 行。 */
static CTLineRef MacOfficeLine(const std::string& text, CTFontRef font, uint32_t color)
{
    CFStringRef value = CFStringCreateWithBytes(kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(text.data()), static_cast<CFIndex>(text.size()),
        kCFStringEncodingUTF8, false);
    if (value == nullptr) return nullptr;
    CGColorRef ink = CGColorCreateGenericRGB(((color >> 16) & 255) / 255.0,
        ((color >> 8) & 255) / 255.0, (color & 255) / 255.0, 1);
    CFMutableDictionaryRef attributes = CFDictionaryCreateMutable(kCFAllocatorDefault, 2,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (attributes != nullptr)
    {
        CFDictionarySetValue(attributes, kCTFontAttributeName, font);
        if (ink != nullptr) CFDictionarySetValue(attributes, kCTForegroundColorAttributeName, ink);
    }
    CFAttributedStringRef attributed = attributes == nullptr ? nullptr :
        CFAttributedStringCreate(kCFAllocatorDefault, value, attributes);
    CTLineRef line = attributed == nullptr ? nullptr : CTLineCreateWithAttributedString(attributed);
    if (attributed != nullptr) CFRelease(attributed);
    if (attributes != nullptr) CFRelease(attributes);
    if (ink != nullptr) CGColorRelease(ink);
    CFRelease(value);
    return line;
}

static void MacOfficeColor(CGContextRef context, uint32_t color)
{
    CGContextSetRGBFillColor(context, ((color >> 16) & 255) / 255.0,
        ((color >> 8) & 255) / 255.0, (color & 255) / 255.0, 1);
    CGContextSetRGBStrokeColor(context, ((color >> 16) & 255) / 255.0,
        ((color >> 8) & 255) / 255.0, (color & 255) / 255.0, 1);
}
#endif

BatchPrinterResult BatchPrinterOfficeCanvas::measure(const std::string& text,
    const BatchPrinterTextStyle& style, double* width)
{
    if (width == nullptr || !(style.size > 0 && style.size <= 4096)) return BatchPrinterInvalidArgument;
#if defined(_WIN32)
    const std::wstring value = CStringManager::Utf8ToUnicode(text);
    HDC dc = CreateCompatibleDC(nullptr);
    if (dc == nullptr) return BatchPrinterRenderFailed;
    HFONT font = OfficeFont(style, 10.0);
    if (font == nullptr) { DeleteDC(dc); return BatchPrinterRenderFailed; }
    HGDIOBJ old = SelectObject(dc, font);
    SIZE size = {};
    const BOOL ok = GetTextExtentPoint32W(dc, value.c_str(), static_cast<int>(value.size()), &size);
    SelectObject(dc, old);
    DeleteObject(font);
    DeleteDC(dc);
    *width = size.cx / 10.0;
    return ok ? BatchPrinterSuccess : BatchPrinterRenderFailed;
#elif defined(__APPLE__)
    CTFontRef font = MacOfficeFont(style, 1.0);
    if (font == nullptr) return BatchPrinterRenderFailed;
    CTLineRef line = MacOfficeLine(text, font, style.color);
    CFRelease(font);
    if (line == nullptr) return BatchPrinterRenderFailed;
    *width = CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr);
    CFRelease(line);
    return BatchPrinterSuccess;
#elif defined(__linux__) && !defined(__ANDROID__)
    return BatchPrinterLinux::measure(text, style, width);
#else
    return BatchPrinterDependencyUnavailable;
#endif
}

BatchPrinterResult BatchPrinterOfficeCanvas::paint(const BatchPrinterOfficePage& source,
    const BatchPrinterPixelRect& available, const std::atomic<bool>& exitFlag,
    BatchPrinterRenderedPage* page, std::string* detail)
{
    if (page == nullptr || detail == nullptr || !(source.width > 0 && source.width < 10000) ||
        !(source.height > 0 && source.height < 10000)) return BatchPrinterInvalidArgument;
    BatchPrinterPixelRect rect;
    const BatchPrinterResult fitted = BatchPrinterPageLayout::fitContent(
        static_cast<uint32_t>(source.width * 1000), static_cast<uint32_t>(source.height * 1000), available, &rect);
    if (fitted != BatchPrinterSuccess) return fitted;
#if defined(_WIN32)
    HDC dc = CreateCompatibleDC(nullptr);
    if (dc == nullptr) return BatchPrinterRenderFailed;
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = rect.m_width;
    info.bmiHeader.biHeight = -static_cast<int32_t>(rect.m_height);
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (bitmap == nullptr) { DeleteDC(dc); return BatchPrinterRenderFailed; }
    HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
    const size_t bytes = static_cast<size_t>(rect.m_width) * rect.m_height * 4;
    memset(pixels, 255, bytes);
    SetBkMode(dc, TRANSPARENT);
    SetTextAlign(dc, TA_LEFT | TA_TOP);
    const double scale = rect.m_width / source.width;
    BatchPrinterResult result = BatchPrinterSuccess;
    try
    {
        for (size_t index = 0; index < source.marks.size(); ++index)
        {
            if (exitFlag.load()) { result = BatchPrinterCanceled; break; }
            const BatchPrinterOfficeMark& mark = source.marks[index];
            RECT target = { static_cast<LONG>(floor(mark.x * scale)), static_cast<LONG>(floor(mark.y * scale)),
                static_cast<LONG>(ceil((mark.x + mark.width) * scale)), static_cast<LONG>(ceil((mark.y + mark.height) * scale)) };
            if (mark.kind == 0)
            {
                const std::wstring text = CStringManager::Utf8ToUnicode(mark.text);
                HFONT font = OfficeFont(mark.style, scale);
                if (font == nullptr) { result = BatchPrinterRenderFailed; break; }
                HGDIOBJ previous = SelectObject(dc, font);
                SetTextColor(dc, OfficeColor(mark.style.color));
                const BOOL ok = ExtTextOutW(dc, target.left, target.top, ETO_CLIPPED, &target,
                    text.c_str(), static_cast<UINT>(text.size()), nullptr);
                SelectObject(dc, previous);
                DeleteObject(font);
                if (!ok) { result = BatchPrinterRenderFailed; break; }
            }
            else if (mark.kind == 1)
            {
                HBRUSH brush = CreateSolidBrush(OfficeColor(mark.fill));
                if (brush == nullptr || !FillRect(dc, &target, brush)) result = BatchPrinterRenderFailed;
                if (brush != nullptr) DeleteObject(brush);
            }
            else if (mark.kind == 2)
            {
                HPEN pen = CreatePen(PS_SOLID, (std::max)(1, static_cast<int>(mark.lineWidth * scale)), OfficeColor(mark.style.color));
                if (pen == nullptr) { result = BatchPrinterRenderFailed; break; }
                HGDIOBJ previousPen = SelectObject(dc, pen);
                HGDIOBJ previousBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
                if (!Rectangle(dc, target.left, target.top, target.right, target.bottom)) result = BatchPrinterRenderFailed;
                SelectObject(dc, previousBrush);
                SelectObject(dc, previousPen);
                DeleteObject(pen);
            }
            else { result = BatchPrinterUnsupportedFormat; break; }
            if (result != BatchPrinterSuccess) break;
        }
        if (result == BatchPrinterSuccess)
        {
            GdiFlush();
            BatchPrinterRenderedPage copy;
            copy.m_width = rect.m_width;
            copy.m_height = rect.m_height;
            copy.m_stride = rect.m_width * 4;
            copy.m_pixels.assign(static_cast<unsigned char*>(pixels), static_cast<unsigned char*>(pixels) + bytes);
            for (size_t alpha = 3; alpha < copy.m_pixels.size(); alpha += 4) copy.m_pixels[alpha] = 255;
            *page = std::move(copy);
        }
    }
    catch (...)
    {
        SelectObject(dc, oldBitmap);
        DeleteObject(bitmap);
        DeleteDC(dc);
        throw;
    }
    SelectObject(dc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
    return result;
#elif defined(__APPLE__)
    const size_t pixelWidth = static_cast<size_t>(rect.m_width);
    const size_t pixelHeight = static_cast<size_t>(rect.m_height);
    if (pixelWidth == 0 || pixelHeight == 0 || pixelWidth > INT32_MAX / 4 ||
        pixelHeight > SIZE_MAX / (pixelWidth * 4)) return BatchPrinterLimitExceeded;
    BatchPrinterRenderedPage copy;
    copy.m_pixels.assign(pixelWidth * pixelHeight * 4, 255);
    CGColorSpaceRef colorSpace = CGColorSpaceCreateDeviceRGB();
    CGContextRef context = colorSpace == nullptr ? nullptr : CGBitmapContextCreate(
        copy.m_pixels.data(), pixelWidth, pixelHeight, 8, pixelWidth * 4, colorSpace,
        kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    if (colorSpace != nullptr) CGColorSpaceRelease(colorSpace);
    if (context == nullptr) { *detail = "Cannot allocate Office rendering context"; return BatchPrinterRenderFailed; }
    const double scale = rect.m_width / source.width;
    BatchPrinterResult result = BatchPrinterSuccess;
    for (size_t index = 0; index < source.marks.size(); ++index)
    {
        if (exitFlag.load()) { result = BatchPrinterCanceled; break; }
        const BatchPrinterOfficeMark& mark = source.marks[index];
        const CGRect target = CGRectMake(mark.x * scale,
            pixelHeight - (mark.y + mark.height) * scale,
            mark.width * scale, mark.height * scale);
        if (mark.kind == 0)
        {
            CTFontRef font = MacOfficeFont(mark.style, scale);
            CTLineRef line = font == nullptr ? nullptr : MacOfficeLine(mark.text, font, mark.style.color);
            if (font == nullptr || line == nullptr) result = BatchPrinterRenderFailed;
            else
            {
                CGContextSaveGState(context);
                CGContextClipToRect(context, target);
                CGContextSetTextMatrix(context, CGAffineTransformIdentity);
                const CGFloat baseline = pixelHeight - mark.y * scale - CTFontGetAscent(font);
                CGContextSetTextPosition(context, mark.x * scale, baseline);
                CTLineDraw(line, context);
                MacOfficeColor(context, mark.style.color);
                if (mark.style.underline)
                    CGContextFillRect(context, CGRectMake(mark.x * scale,
                        baseline - (std::max)(1.0, scale), target.size.width, (std::max)(1.0, scale)));
                if (mark.style.strike)
                    CGContextFillRect(context, CGRectMake(mark.x * scale,
                        baseline + CTFontGetXHeight(font) / 2, target.size.width, (std::max)(1.0, scale)));
                CGContextRestoreGState(context);
            }
            if (line != nullptr) CFRelease(line);
            if (font != nullptr) CFRelease(font);
        }
        else if (mark.kind == 1)
        {
            MacOfficeColor(context, mark.fill);
            CGContextFillRect(context, target);
        }
        else if (mark.kind == 2)
        {
            MacOfficeColor(context, mark.style.color);
            CGContextSetLineWidth(context, (std::max)(1.0, mark.lineWidth * scale));
            CGContextStrokeRect(context, target);
        }
        else result = BatchPrinterUnsupportedFormat;
        if (result != BatchPrinterSuccess) break;
    }
    CGContextRelease(context);
    if (result == BatchPrinterSuccess)
    {
        copy.m_width = rect.m_width;
        copy.m_height = rect.m_height;
        copy.m_stride = rect.m_width * 4;
        *page = std::move(copy);
    }
    return result;
#elif defined(__linux__) && !defined(__ANDROID__)
    return BatchPrinterLinux::paint(source, rect, exitFlag, page);
#else
    return BatchPrinterDependencyUnavailable;
#endif
}