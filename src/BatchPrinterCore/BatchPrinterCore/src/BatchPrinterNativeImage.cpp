#include "BatchPrinterLinux.h"
#include "BatchPrinterNativeImage.h"
#include "CStringManager/CStringManagerAPI.h"
#include <memory>
#if defined(_WIN32)
#include <atlbase.h>
#include <wincodec.h>
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#endif

BatchPrinterResult BatchPrinterNativeImage::load(const std::string& path, uint64_t maxPixels,
    const std::atomic<bool>& exitFlag, BatchPrinterRenderedPage* image)
{
    if (image == nullptr || maxPixels == 0)
    {
        return BatchPrinterInvalidArgument;
    }
    if (exitFlag.load())
    {
        return BatchPrinterCanceled;
    }
#if defined(_WIN32)
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(apartment))
    {
        return BatchPrinterRenderFailed;
    }
    BatchPrinterResult result = BatchPrinterRenderFailed;
    try
    {
        // COM对象在CoUninitialize之前释放，即使中间分配抛异常也有RAII兜底
        CComPtr<IWICImagingFactory> factory;
        CComPtr<IWICBitmapDecoder> decoder;
        CComPtr<IWICBitmapFrameDecode> frame;
        CComPtr<IWICFormatConverter> converter;
        HRESULT code = factory.CoCreateInstance(CLSID_WICImagingFactory);
        if (SUCCEEDED(code))
        {
            const std::wstring wide = CStringManager::Utf8ToUnicode(path);
            code = factory->CreateDecoderFromFilename(wide.c_str(), nullptr, GENERIC_READ,
                WICDecodeMetadataCacheOnDemand, &decoder);
        }
        if (SUCCEEDED(code))
        {
            code = decoder->GetFrame(0, &frame);
        }
        UINT width = 0;
        UINT height = 0;
        if (SUCCEEDED(code))
        {
            code = frame->GetSize(&width, &height);
        }
        if (SUCCEEDED(code) && (width == 0 || height == 0 ||
            static_cast<uint64_t>(width) * height > maxPixels ||
            static_cast<uint64_t>(width) * height > 0x3fffffffULL))
        {
            result = BatchPrinterLimitExceeded;
            code = E_INVALIDARG;
        }
        if (SUCCEEDED(code))
        {
            code = factory->CreateFormatConverter(&converter);
        }
        if (SUCCEEDED(code))
        {
            code = converter->Initialize(frame, GUID_WICPixelFormat32bppBGRA,
                WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
        }
        if (SUCCEEDED(code))
        {
            BatchPrinterRenderedPage copy;
            copy.m_width = static_cast<int32_t>(width);
            copy.m_height = static_cast<int32_t>(height);
            copy.m_stride = static_cast<int32_t>(width * 4);
            copy.m_pageCount = 1;
            copy.m_pixels.resize(static_cast<size_t>(width) * height * 4);
            code = converter->CopyPixels(nullptr, width * 4,
                static_cast<UINT>(copy.m_pixels.size()), copy.m_pixels.data());
            if (SUCCEEDED(code))
            {
                *image = std::move(copy);
                result = BatchPrinterSuccess;
            }
        }
    }
    catch (...)
    {
        CoUninitialize();
        throw;
    }
    CoUninitialize();
    return exitFlag.load() ? BatchPrinterCanceled : result;
#elif defined(__APPLE__)
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(path.data()), static_cast<CFIndex>(path.size()), false);
    if (url == nullptr)
    {
        return BatchPrinterNotFound;
    }
    CGImageSourceRef source = CGImageSourceCreateWithURL(url, nullptr);
    CFRelease(url);
    if (source == nullptr)
    {
        return BatchPrinterRenderFailed;
    }
    CGImageRef frame = CGImageSourceCreateImageAtIndex(source, 0, nullptr);
    CFRelease(source);
    if (frame == nullptr)
    {
        return BatchPrinterRenderFailed;
    }
    const size_t width = CGImageGetWidth(frame);
    const size_t height = CGImageGetHeight(frame);
    if (width == 0 || height == 0 || width > maxPixels / height || width * height > 0x3fffffffULL)
    {
        CGImageRelease(frame);
        return BatchPrinterLimitExceeded;
    }
    BatchPrinterRenderedPage copy;
    try
    {
        copy.m_pixels.resize(width * height * 4, 255);
    }
    catch (...)
    {
        CGImageRelease(frame);
        throw;
    }
    CGColorSpaceRef colorSpace = CGColorSpaceCreateDeviceRGB();
    if (colorSpace == nullptr)
    {
        CGImageRelease(frame);
        return BatchPrinterRenderFailed;
    }
    CGContextRef context = CGBitmapContextCreate(copy.m_pixels.data(), width, height, 8, width * 4,
        colorSpace, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(colorSpace);
    if (context == nullptr)
    {
        CGImageRelease(frame);
        return BatchPrinterRenderFailed;
    }
    CGContextTranslateCTM(context, 0, static_cast<CGFloat>(height));
    CGContextScaleCTM(context, 1, -1);
    CGContextDrawImage(context, CGRectMake(0, 0, width, height), frame);
    CGContextRelease(context);
    CGImageRelease(frame);
    copy.m_width = static_cast<int32_t>(width);
    copy.m_height = static_cast<int32_t>(height);
    copy.m_stride = static_cast<int32_t>(width * 4);
    copy.m_pageCount = 1;
    *image = std::move(copy);
    return exitFlag.load() ? BatchPrinterCanceled : BatchPrinterSuccess;
#elif defined(__linux__) && !defined(__ANDROID__)
    return BatchPrinterLinux::loadImage(path, maxPixels, exitFlag, image);
#else
    return BatchPrinterDependencyUnavailable;
#endif
}