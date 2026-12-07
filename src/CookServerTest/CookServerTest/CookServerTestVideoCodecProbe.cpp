#include "CookServerTestVideoCodecProbe.h"
#include "FFmpegCpp/FFmpegCppAPI.h"
#include "RapidJsonCpp/RapidJsonCppAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <iostream>
#include <cmath>
#include <stdexcept>

int CookServerTestVideoCodecProbe::verify(const std::string& path)
{
    try
    {
        FFmpegCppPlaybackOpenOption options;
        FFmpegCpp metadata;
        if (!metadata.open(CStringManager::Utf8ToAnsi(path))) throw std::runtime_error(metadata.lastError());
        options.decodeAudio = false;
        FFmpegCppPlaybackReader video;
        if (!video.open(path, options)) throw std::runtime_error(video.lastError());
        const int64_t duration = video.duration100ns();
        if (duration <= 0) throw std::runtime_error("missing media duration");
        const int32_t fractions[] = {0, 75, 4, 50, 95, 10, 60, 20, 85, 1, 99, 30};
        for (size_t index = 0; index < sizeof(fractions) / sizeof(fractions[0]); ++index)
        {
            const int64_t position = duration * fractions[index] / 100;
            FFmpegCppPlaybackVideoFrame frame;
            FFmpegCppPlaybackPreviewOption preview;
            if (!video.seekVideoFrame(position, preview, &frame, nullptr) || frame.empty() ||
                frame.timestamp100ns > position + 10000 ||
                frame.timestamp100ns + frame.duration100ns < position - 10000)
                throw std::runtime_error("random seek returned the wrong presentation interval: " + video.lastError());
        }
        int64_t sampleBytes = 0, lastPts = -1, audioEnd = 0;
        if (metadata.hasAudio())
        {
            FFmpegCppPlaybackReader audio;
            options.decodeAudio = true;
            options.decodeVideo = false;
            if (!audio.open(path, options)) throw std::runtime_error(audio.lastError());
            FFmpegCppPlaybackFrame frame;
            while (true)
            {
                const auto read = audio.read(&frame);
                if (read == FFmpegCppPlaybackReadResultEnd) break;
                if (read != FFmpegCppPlaybackReadResultFrame || frame.type != FFmpegCppPlaybackFrameTypeAudio ||
                    frame.audioFrame.pcmData.empty() || frame.audioFrame.timestamp100ns < lastPts)
                    throw std::runtime_error("AAC decode or monotonic audio timestamp failed: " + audio.lastError());
                sampleBytes += frame.audioFrame.pcmData.size();
                lastPts = frame.audioFrame.timestamp100ns;
                audioEnd = lastPts + frame.audioFrame.duration100ns;
            }
            if (sampleBytes == 0 || std::llabs(audioEnd - duration) > 2500000)
                throw std::runtime_error("decoded audio end differs from video duration by over 250ms");
        }
        RapidJsonDocument result;
        result.addBool("pass", true);
        result.addInt("randomSeeks", 12);
        result.addString("decodedAudioBytes", std::to_string(sampleBytes));
        result.addString("duration100ns", std::to_string(duration));
        result.addString("audioEnd100ns", std::to_string(audioEnd));
        std::cout << result.toString() << std::endl;
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "VIDEO_CODEC_PROBE_FAILED " << error.what() << std::endl;
        return 1;
    }
    catch (...)
    {
        std::cerr << "VIDEO_CODEC_PROBE_FAILED unknown exception" << std::endl;
        return 1;
    }
}