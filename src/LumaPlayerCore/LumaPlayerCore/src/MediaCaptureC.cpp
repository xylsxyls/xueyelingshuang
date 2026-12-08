#include "LumaPlayerCoreC.h"
#include "LumaPlayerCore.h"
#include "ScreenRecorder.h"
#include <algorithm>
#include <cstring>

/** 把后台失败诊断复制到调用方缓冲区，不跨模块交付STL对象
@param [in] message 诊断字符串，不能为空
@param [out] error 调用方缓冲区，可空
@param [in] capacity 含终止符的容量
*/
static void MediaCaptureError(const char* message, char* error, size_t capacity)
{
    if (error && capacity)
    {
        const size_t size = (std::min)(capacity - 1, std::strlen(message));
        std::memcpy(error, message, size);
        error[size] = 0;
    }
}

int32_t lumaPlayerCoreCaptureDevices(LumaPlayerCoreCCaptureDeviceCallback callback, void* userData)
{
    try
    {
        return LumaPlayerCore::captureDevices(callback, userData);
    }
    catch (...)
    {
        return LumaPlayerCoreCResultInternalError;
    }
}

int32_t lumaPlayerCoreCropVideo(const char* source, const char* output, const LumaPlayerCoreCCropOptions* options,
    LumaPlayerCoreCaptureProgress progress, void* userData, char* error, size_t errorCapacity)
{
    MediaCaptureError("", error, errorCapacity);
    if (!options)
    {
        MediaCaptureError("Missing crop options", error, errorCapacity);
        return LumaPlayerCoreCResultInvalidParam;
    }
    try
    {
        std::string detail;
        const int32_t result = LumaPlayerCore::cropVideo(source, output, *options, progress, userData, detail);
        MediaCaptureError(detail.c_str(), error, errorCapacity);
        return result;
    }
    catch (...)
    {
        MediaCaptureError("Video extraction allocation failed", error, errorCapacity);
        return LumaPlayerCoreCResultInternalError;
    }
}

int32_t lumaPlayerCoreRecordScreen(const char* output, const LumaPlayerCoreCScreenOptions* options,
    LumaPlayerCoreCaptureProgress keepRecording, void* userData, char* error, size_t errorCapacity)
{
    MediaCaptureError("", error, errorCapacity);
    if (!options)
    {
        MediaCaptureError("Missing screen recording options", error, errorCapacity);
        return LumaPlayerCoreCResultInvalidParam;
    }
    try
    {
        std::string detail;
        const int32_t result = LumaPlayerCore::recordScreen(output, *options, keepRecording, userData, detail);
        MediaCaptureError(detail.c_str(), error, errorCapacity);
        return result;
    }
    catch (...)
    {
        MediaCaptureError("Screen recording allocation failed", error, errorCapacity);
        return LumaPlayerCoreCResultInternalError;
    }
}
int32_t lumaPlayerCoreRecordScreenEx(const char* output, const LumaPlayerCoreCScreenOptionsEx* options,
    LumaPlayerCoreCaptureProgress keepRecording, void* userData, char* error, size_t errorCapacity)
{
    MediaCaptureError("", error, errorCapacity);
    if (!options)
    {
        MediaCaptureError("Missing screen recording options", error, errorCapacity);
        return LumaPlayerCoreCResultInvalidParam;
    }
    try
    {
        std::string detail;
        const int32_t result = ScreenRecorder::record(output, options->m_base, keepRecording, userData, detail, options);
        MediaCaptureError(detail.c_str(), error, errorCapacity);
        return result;
    }
    catch (...)
    {
        MediaCaptureError("Screen recording allocation failed", error, errorCapacity);
        return LumaPlayerCoreCResultInternalError;
    }
}