#include "MediaCapture.h"
#include "FFmpegCpp/FFmpegCppAPI.h"
#include <algorithm>
#include <cstring>
#include <vector>

int32_t MediaCapture::crop(const char* source, const char* output, const LumaPlayerCoreCCropOptions& options,
    LumaPlayerCoreCaptureProgress progress, void* user, std::string& error)
{
    FFmpegCppPlaybackReader reader;
    FFmpegCppPlaybackOpenOption open;
    open.outputSampleRate = 48000;
    open.outputChannels = 2;
    if (!source || !output || !*source || !*output || std::strcmp(source, output) == 0 ||
        options.m_x < 0 || options.m_y < 0 || options.m_width < 2 || options.m_height < 2 ||
        options.m_width > 16384 || options.m_height > 16384 ||
        static_cast<uint64_t>(options.m_width) * options.m_height > 67108864 ||
        options.m_width % 2 || options.m_height % 2 || options.m_start100ns < 0 || options.m_end100ns < 0)
    {
        error = "Invalid source, output, crop rectangle or start time";
        return LumaPlayerCoreResultInvalidParam;
    }
    if (!reader.open(source, open))
    {
        error = reader.lastError();
        return LumaPlayerCoreResultOpenFailed;
    }
    int32_t width = 0;
    int32_t height = 0;
    const int64_t duration = reader.duration100ns();
    const int64_t start = options.m_start100ns;
    const int64_t end = options.m_end100ns > 0 ? (std::min)(duration, options.m_end100ns) : duration;
    if (!reader.getVideoSize(&width, &height) || width > INT32_MAX / 4 || width < options.m_width || height < options.m_height ||
        options.m_x > width - options.m_width || options.m_y > height - options.m_height ||
        end <= start || end > INT64_MAX / 48000)
    {
        error = "Crop rectangle or AB range is outside the source video";
        return LumaPlayerCoreResultInvalidParam;
    }
    if (!reader.seek(start))
    {
        error = reader.lastError();
        return LumaPlayerCoreResultOpenFailed;
    }
    FFmpegCppMediaWriter writer;
    if (!writer.open(output, true, options.m_width, options.m_height))
    {
        error = writer.error();
        return LumaPlayerCoreResultOpenFailed;
    }
    const int64_t totalAudio = (end - start) * 48000 / 10000000;
    int64_t audioWritten = 0;
    int64_t lastVideo = -1;
    int32_t percentage = 0;
    bool videoEnded = false;
    bool audioEnded = !reader.hasAudio();
    std::vector<unsigned char> pixels(static_cast<size_t>(options.m_width) * options.m_height * 4);
    std::vector<int16_t> samples(4800 * 2, 0);
    FFmpegCppPlaybackFrame frame;
    while (!videoEnded || !audioEnded)
    {
        percentage = static_cast<int32_t>((std::max<int64_t>)(0, lastVideo) * 99 / (end - start));
        if (progress && !progress(percentage, user))
        {
            error = "Video extraction canceled";
            return LumaPlayerCoreResultCanceled;
        }
        const FFmpegCppPlaybackReadResult result = reader.read(&frame);
        if (result == FFmpegCppPlaybackReadResultEnd)
        {
            break;
        }
        if (result != FFmpegCppPlaybackReadResultFrame)
        {
            error = reader.lastError();
            return LumaPlayerCoreResultOpenFailed;
        }
        if (frame.type == FFmpegCppPlaybackFrameTypeVideo && !videoEnded)
        {
            const FFmpegCppPlaybackVideoFrame& video = frame.videoFrame;
            if (video.timestamp100ns >= end)
            {
                videoEnded = true;
                continue;
            }
            if (video.timestamp100ns < start && video.duration100ns <= start - video.timestamp100ns)
            {
                continue;
            }
            if (video.width != width || video.height != height || video.stride < width * 4 ||
                static_cast<size_t>(video.stride) > video.bgraPixels.size() / static_cast<size_t>(height))
            {
                error = "Source video changed size during extraction";
                return LumaPlayerCoreResultInvalidParam;
            }
            const int64_t time = (std::max<int64_t>)(0, video.timestamp100ns - start);
            if (time <= lastVideo)
            {
                continue;
            }
            for (int row = 0; row < options.m_height; ++row)
            {
                std::memcpy(pixels.data() + static_cast<size_t>(row) * options.m_width * 4,
                    video.bgraPixels.data() + static_cast<size_t>(row + options.m_y) * video.stride + options.m_x * 4,
                    static_cast<size_t>(options.m_width) * 4);
            }
            const int64_t frameDuration = (std::min<int64_t>)(end - start - time,
                (std::max<int64_t>)(1, video.duration100ns - (std::max<int64_t>)(0, start - video.timestamp100ns)));
            if (!writer.video(pixels.data(), pixels.size(), time, frameDuration))
            {
                error = writer.error();
                return LumaPlayerCoreResultOpenFailed;
            }
            lastVideo = time;
            if (!reader.hasAudio())
            {
                // 没有音轨时与视频交织补静音，避免封装器积压整段视频包。
                const int64_t wanted = (time + frameDuration) * 48000 / 10000000;
                while (audioWritten < wanted)
                {
                    const size_t amount = static_cast<size_t>((std::min<int64_t>)(4800, wanted - audioWritten));
                    if (!writer.audio(samples.data(), amount))
                    {
                        error = writer.error();
                        return LumaPlayerCoreResultOpenFailed;
                    }
                    audioWritten += amount;
                    if (progress && !progress(percentage, user))
                    {
                        error = "Video extraction canceled";
                        return LumaPlayerCoreResultCanceled;
                    }
                }
            }
        }
        else if (frame.type == FFmpegCppPlaybackFrameTypeAudio && !audioEnded)
        {
            const FFmpegCppPlaybackAudioFrame& audio = frame.audioFrame;
            if (audio.timestamp100ns >= end)
            {
                audioEnded = true;
                continue;
            }
            if (audio.sampleRate != 48000 || audio.channels != 2 || audio.bitsPerSample != 16 ||
                audio.timestamp100ns < 0 || audio.timestamp100ns > INT64_MAX / 48000 || audio.pcmData.size() % 4)
            {
                error = "Unexpected source PCM format";
                return LumaPlayerCoreResultInvalidParam;
            }
            const int64_t at = (audio.timestamp100ns - start) * 48000 / 10000000;
            const int64_t count = static_cast<int64_t>(audio.pcmData.size() / 4);
            int64_t offset = (std::max<int64_t>)(0, audioWritten - at);
            while (audioWritten < (std::min)(at, totalAudio))
            {
                const size_t gap = static_cast<size_t>((std::min<int64_t>)(4800, (std::min)(at, totalAudio) - audioWritten));
                std::fill(samples.begin(), samples.end(), 0);
                if (!writer.audio(samples.data(), gap))
                {
                    error = writer.error();
                    return LumaPlayerCoreResultOpenFailed;
                }
                audioWritten += gap;
                if (progress && !progress(percentage, user))
                {
                    return LumaPlayerCoreResultCanceled;
                }
            }
            while (offset < count && audioWritten < totalAudio)
            {
                const size_t amount = static_cast<size_t>((std::min<int64_t>)(4800,
                    (std::min)(count - offset, totalAudio - audioWritten)));
                std::memcpy(samples.data(), audio.pcmData.data() + offset * 4, amount * 4);
                if (!writer.audio(samples.data(), amount))
                {
                    error = writer.error();
                    return LumaPlayerCoreResultOpenFailed;
                }
                offset += amount;
                audioWritten += amount;
            }
        }
    }
    if (lastVideo < 0)
    {
        error = "No video frame in selected interval";
        return LumaPlayerCoreResultOpenFailed;
    }
    // 无音轨及音频提前结束均补齐静音，输出保持原时间段而不是缩短。
    std::fill(samples.begin(), samples.end(), 0);
    while (audioWritten < totalAudio)
    {
        if (progress && !progress(99, user))
        {
            return LumaPlayerCoreResultCanceled;
        }
        const size_t amount = static_cast<size_t>((std::min<int64_t>)(4800, totalAudio - audioWritten));
        if (!writer.audio(samples.data(), amount))
        {
            error = writer.error();
            return LumaPlayerCoreResultOpenFailed;
        }
        audioWritten += amount;
    }
    if (!writer.finish())
    {
        error = writer.error();
        return LumaPlayerCoreResultOpenFailed;
    }
    return LumaPlayerCoreResultSuccess;
}