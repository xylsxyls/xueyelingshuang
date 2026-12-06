#include "LumaPlayerCore.h"
#include "MediaCapture.h"
#include "ScreenRecorder.h"
#include "ScreenAudio.h"

int32_t LumaPlayerCore::captureDevices(LumaPlayerCoreCCaptureDeviceCallback callback, void* userData)
{
    return ScreenAudio::enumerate(callback, userData);
}

int32_t LumaPlayerCore::cropVideo(const char* source, const char* output, const LumaPlayerCoreCCropOptions& options,
    LumaPlayerCoreCaptureProgress progress, void* userData, std::string& error)
{
    return MediaCapture::crop(source, output, options, progress, userData, error);
}

int32_t LumaPlayerCore::recordScreen(const char* output, const LumaPlayerCoreCScreenOptions& options,
    LumaPlayerCoreCaptureProgress keepRecording, void* userData, std::string& error)
{
    return ScreenRecorder::record(output, options, keepRecording, userData, error);
}