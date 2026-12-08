#include "ScreenRecorder.h"
#include "ScreenAudio.h"
#include "ScreenCaptureSource.h"
#include "FFmpegCpp/FFmpegCppAPI.h"
#include "CSystem/CSystemAPI.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <vector>

int32_t ScreenRecorder::record(const char* output, const LumaPlayerCoreCScreenOptions& options,
    LumaPlayerCoreCaptureProgress keepRecording, void* user, std::string& error,
        const LumaPlayerCoreCScreenOptionsEx* multi)
{
    if (!output || !*output || !keepRecording ||
        (!multi && !options.m_source && (!options.m_outputDevice || !*options.m_outputDevice)) || options.m_width < 2 || options.m_height < 2 ||
        options.m_width > 16384 || options.m_height > 16384 || options.m_width % 2 || options.m_height % 2 ||
        static_cast<uint64_t>(options.m_width) * options.m_height > 67108864 ||
        options.m_framesPerSecond < 1 || options.m_framesPerSecond > 60)
    {
        error = "Invalid recording region, output or frame rate";
        return LumaPlayerCoreResultInvalidParam;
    }
    const char* inputs[] = { options.m_outputDevice, options.m_microphoneDevice,
        multi ? multi->m_extraMicrophones[0] : nullptr, multi ? multi->m_extraMicrophones[1] : nullptr };
    for (int i = 1; i < 4; ++i)
    {
        for (int j = 1; j < i; ++j)
        {
            if (inputs[i] && *inputs[i] && inputs[j] && std::strcmp(inputs[i], inputs[j]) == 0)
            {
                error = "A microphone cannot be recorded twice";
                return LumaPlayerCoreResultInvalidParam;
            }
        }
    }
    FFmpegCppMediaWriter writer;
    if (!writer.open(output, true, options.m_width, options.m_height))
    {
        error = writer.error();
        return LumaPlayerCoreResultOpenFailed;
    }
    // 编码器预热完成后再启动采集，避免将初始化期间的声音写到时间轴零点。
    ScreenCaptureSource surface;
    if (!surface.open(options, multi, error))
    {
        return LumaPlayerCoreResultOpenFailed;
    }
    ScreenAudio audio;
    bool ok = true;
    bool hasVideo = false;
    const int64_t period = 10000000 / options.m_framesPerSecond;
    int64_t nextVideo = 0;
    int64_t audioFrames = 0;
    int64_t elapsed = 0;
    int16_t samples[4800 * 2];
    // 系统句柄必须在异常路径也回收；仅包住会分配的编码库边界。
    try
    {
        if (ok)
        {
            ok = options.m_source || audio.open(inputs, error);
        }
        const auto start = std::chrono::steady_clock::now();
        while (ok)
        {
            elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - start).count() / 100;
            if (!keepRecording(static_cast<int>((std::min<int64_t>)(INT32_MAX, elapsed / 10000000)), user))
            {
                break;
            }
            // 延后100ms写音频，吸收设备启动及周期抖动，不影响实时麦克风监听。
            const int64_t wanted = (std::max<int64_t>)(0, elapsed / 10000 - 100) * 48;
            while (ok && audioFrames < wanted)
            {
                const size_t amount = static_cast<size_t>((std::min<int64_t>)(4800, wanted - audioFrames));
                ok = options.m_source ? surface.audio(samples, amount, error) : audio.read(samples, amount);
                if (!ok)
                {
                    if (error.empty())
                    {
                        error = "Recording audio device stopped or capture queue overflowed";
                    }
                }
                else if (!(ok = writer.audio(samples, amount)))
                {
                    error = writer.error();
                }
                audioFrames += amount;
            }
            if (ok && elapsed >= nextVideo)
            {
                const unsigned char* pixels = nullptr;
                const int captured = surface.read(pixels, error);
                if (captured < 0)
                {
                    ok = false;
                }
                else if (captured == 1)
                {
                    ok = writer.video(pixels, static_cast<size_t>(options.m_width) * options.m_height * 4, elapsed, period);
                    if (!ok)
                    {
                        error = writer.error();
                    }
                    hasVideo = hasVideo || ok;
                }
                else if (!hasVideo && elapsed >= 50000000)
                {
                    error = "Screen source produced no frame within five seconds";
                    ok = false;
                }
                // 落后时跳过过期采集时隙，不补拍历史画面，不产生无界帧队列。
                nextVideo = (elapsed / period + 1) * period;
            }
            CSystem::sleepPrecise(2);
        }
        audio.stop();
        if (ok && !hasVideo)
        {
            error = "Recording stopped before the first frame";
            ok = false;
        }
        const int64_t wanted = elapsed / 10000 * 48;
        while (ok && audioFrames < wanted)
        {
            const size_t amount = static_cast<size_t>((std::min<int64_t>)(4800, wanted - audioFrames));
            ok = (options.m_source ? surface.audio(samples, amount, error) : audio.read(samples, amount)) && writer.audio(samples, amount);
            if (!ok)
            {
                if (error.empty())
                {
                    error = writer.error().empty() ? "Recording audio queue overflowed" : writer.error();
                }
            }
            audioFrames += amount;
        }
        if (ok && !(ok = writer.finish()))
        {
            error = writer.error();
        }
    }
    catch (...)
    {
        error = "Screen recording encoder allocation failed";
        ok = false;
    }
    return ok ? LumaPlayerCoreResultSuccess : LumaPlayerCoreResultOpenFailed;
}