#include "CookVideoOptimization.h"
#include "CookVideoOptimizationTask.h"
#include "CookVideoOptimizationFiles.h"
#include "CookStorageService.h"
#include "Config.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "RapidJsonCpp/RapidJsonCppAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <algorithm>
#include <cstdlib>
#include <ctime>

void CookVideoOptimization::execute(CookVideoOptimizationTask& task)
{
    const auto entry = task.m_entry;
    std::string temporary;
    bool complete = false;
    int64_t savedRetryAt = 0;
    std::string error;
    try
    {
        do
        {
            if (task.m_exit.load() || m_stopping.load())
            {
                error = "视频处理已取消";
                break;
            }
            std::string previous;
            if (!CookStorageService::instance().loadVideoOptimization(entry->m_key, previous))
            {
                error = "无法读取视频处理记录";
                break;
            }
            RapidJsonDocument saved;
            if (saved.parse(previous) && saved.getStringOrDefault("state", "") == "failed" &&
                std::strtoll(saved.getStringOrDefault("retryAt", "0").c_str(), nullptr, 10) > static_cast<int64_t>(std::time(nullptr)))
            {
                savedRetryAt = std::strtoll(saved.getStringOrDefault("retryAt", "0").c_str(), nullptr, 10);
                error = saved.getStringOrDefault("message", "视频处理失败，请稍后重试");
                break;
            }
            std::string digest;
            if (!CookVideoOptimizationFiles::hashFile(entry->m_source, entry->m_bytes, task.m_exit, digest))
            {
                error = "读取原视频或生成内容标识失败";
                break;
            }
            uint64_t bytes = 0, stamp = 0;
            if (!CSystem::fileStampUtf8(entry->m_source, &bytes, &stamp) || bytes != entry->m_bytes || stamp != entry->m_stamp)
            {
                error = "原视频已经变化，旧处理任务已停止";
                break;
            }
            const std::string contentKey = CookVideoOptimizationFiles::hash(digest + '|' + m_profile);
            const std::string output = CSystem::joinPath(m_directory, contentKey + ".mp4");
            m_owner.run([&] {
                entry->m_contentKey = contentKey;
                entry->m_state = "processing";
            });
            if (contentKey.empty() || !persist(entry))
            {
                error = "无法保存视频处理状态";
                break;
            }
            const std::string sourceAnsi = CStringManager::Utf8ToAnsi(entry->m_source);
            if (CStringManager::AnsiToUtf8(sourceAnsi) != entry->m_source)
            {
                error = "视频路径无法通过当前媒体接口读取";
                break;
            }
            FFmpegCpp source;
            FFmpegCppStreamInfo video, audio;
            if (!source.open(sourceAnsi) || !source.getMainVideoStreamInfo(&video) || source.durationMilliseconds() <= 0 ||
                source.durationMilliseconds() > INT64_C(1800000) || video.width < 2 || video.height < 2 ||
                video.width > 4096 || video.height > 4096)
            {
                error = "视频格式、时长或尺寸不符合处理范围";
                break;
            }
            const int64_t duration = source.durationMilliseconds();
            uint64_t outputBytes = 0, outputStamp = 0;
            bool usable = false;
            if (CSystem::fileStampUtf8(output, &outputBytes, &outputStamp) && outputBytes > 0)
            {
                FFmpegCpp existing;
                FFmpegCppStreamInfo stream;
                usable = existing.open(CStringManager::Utf8ToAnsi(output)) && existing.getMainVideoStreamInfo(&stream) &&
                    stream.codecName == "h264" && std::llabs(existing.durationMilliseconds() - duration) <= 250 &&
                    existing.hasAudio() == source.hasAudio();
            }
            if (!usable)
            {
                FFmpegCppTranscodeOption options;
                const int32_t width = video.rotationDegree == 90 || video.rotationDegree == 270 ? video.height : video.width;
                const int32_t height = video.rotationDegree == 90 || video.rotationDegree == 270 ? video.width : video.height;
                options.maxWidth = width > height ? g_config.m_videoOptimizeMaxEdge : g_config.m_videoOptimizeShortEdge;
                options.maxHeight = height > width ? g_config.m_videoOptimizeMaxEdge : g_config.m_videoOptimizeShortEdge;
                options.maxFrameRate = g_config.m_videoOptimizeFrameRate;
                options.videoBitRateKbps = video.bitRate > 0 ? (std::min)(g_config.m_videoOptimizeVideoKbps,
                    (std::max)(128, static_cast<int32_t>(video.bitRate * 85 / 100000))) : g_config.m_videoOptimizeVideoKbps;
                options.maxVideoBitRateKbps = g_config.m_videoOptimizeMaxKbps;
                options.audioBitRateKbps = g_config.m_videoOptimizeAudioKbps;
                options.keyFrameSeconds = g_config.m_videoOptimizeKeyFrameSeconds;
                options.codecThreads = 1;
                options.timeoutMilliseconds = g_config.m_videoOptimizeTimeoutMilliseconds;
                options.audioCodec = FFmpegCppAudioCodecAac;
                options.crf = 0;
                options.preset.clear();
                const double fps = video.frameRate.denominator > 0 ? static_cast<double>(video.frameRate.numerator) / video.frameRate.denominator : 0;
                const bool efficientAudio = !source.hasAudio() || (source.getMainAudioStreamInfo(&audio) && audio.codecName == "aac" &&
                    audio.bitRate > 0 && audio.bitRate <= static_cast<int64_t>(g_config.m_videoOptimizeAudioKbps) * 1050);
                if (video.codecName == "h264" && video.width <= options.maxWidth && video.height <= options.maxHeight &&
                    fps > 0 && fps <= options.maxFrameRate + 0.1 && video.bitRate > 0 &&
                    video.bitRate <= static_cast<int64_t>(g_config.m_videoOptimizeVideoKbps) * 1050 && efficientAudio)
                {
                    // Already efficient media only needs a fast-start remux; retain
                    // its quality and avoid increasing its bitrate through another encode.
                    options.videoCodec = FFmpegCppVideoCodecCopy;
                    options.audioCodec = FFmpegCppAudioCodecCopy;
                }
                temporary = output + "." + std::to_string(CSystem::currentProcessPid()) + ".part.mp4";
                CSystem::deleteFile(CStringManager::Utf8ToUnicode(temporary));
                const std::string destinationAnsi = CStringManager::Utf8ToAnsi(temporary);
                if (CStringManager::AnsiToUtf8(destinationAnsi) != temporary ||
                    !source.transcode(destinationAnsi, options, &CookVideoOptimizationTask::report, &task))
                {
                    LOGERROR("Video optimization encode failed key=%s error=%s", entry->m_key.c_str(), source.lastError().c_str());
                    error = "视频编码失败，请稍后重试";
                    break;
                }
                FFmpegCpp result;
                FFmpegCppStreamInfo stream;
                if (!result.open(destinationAnsi) || !result.getMainVideoStreamInfo(&stream) || stream.codecName != "h264" ||
                    result.hasAudio() != source.hasAudio() || std::llabs(result.durationMilliseconds() - duration) > 250 ||
                    stream.frameRate.denominator <= 0 || static_cast<double>(stream.frameRate.numerator) / stream.frameRate.denominator > options.maxFrameRate + 0.1)
                {
                    error = "视频处理结果校验失败";
                    break;
                }
                result.close();
                if (task.m_exit.load() || m_stopping.load() ||
                    !CSystem::fileStampUtf8(entry->m_source, &bytes, &stamp) || bytes != entry->m_bytes || stamp != entry->m_stamp)
                {
                    error = "视频处理已取消或源文件已变化";
                    break;
                }
                intptr_t file = CSystem::openFileHandle(temporary.c_str(), 3);
                const bool flushed = file != -1 && CSystem::fileHandleSize(file, &outputBytes) && outputBytes > 0 && CSystem::flushFileHandle(file);
                CSystem::closeFileHandle(&file);
                if (!flushed || !CSystem::replaceFile(CStringManager::Utf8ToUnicode(temporary), CStringManager::Utf8ToUnicode(output)))
                {
                    error = "无法完整保存处理后的视频";
                    break;
                }
                temporary.clear();
            }
            if (task.m_exit.load() || m_stopping.load() ||
                !CSystem::fileStampUtf8(entry->m_source, &bytes, &stamp) || bytes != entry->m_bytes || stamp != entry->m_stamp)
            {
                error = "原视频变化或处理已取消";
                break;
            }
            m_owner.run([&] {
                entry->m_output = output;
                entry->m_outputBytes = outputBytes;
                entry->m_progress = 100;
            });
            // Publish readiness only after MySQL acknowledges the completed
            // artifact. A crash after rename can adopt the validated file on restart.
            if (!persist(entry, "ready"))
            {
                error = "视频已生成，但处理结果保存失败";
                break;
            }
            complete = true;
            LOGINFO("Video optimization ready key=%s sourceBytes=%llu outputBytes=%llu reused=%d", entry->m_key.c_str(),
                entry->m_bytes, outputBytes, usable ? 1 : 0);
        } while (false);
    }
    catch (...)
    {
        error = "视频处理发生异常";
        LOGERROR("Video optimization Task exception key=%s", entry->m_key.c_str());
    }
    if (!temporary.empty())
    {
        CSystem::deleteFile(CStringManager::Utf8ToUnicode(temporary));
    }
    // A normal server stop leaves the unfinished job eligible on the next start.
    const bool interrupted = task.m_exit.load() || m_stopping.load();
    finish(entry, complete ? "ready" : interrupted ? "queued" : "failed", error, savedRetryAt);
}
