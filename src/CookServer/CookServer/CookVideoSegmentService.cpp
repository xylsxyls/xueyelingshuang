#include "CookVideoSegmentService.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "CookHelper.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
extern "C"
{
#include <ffmpeg/libavcodec/avcodec.h>
#include <ffmpeg/libavformat/avformat.h>
#include <ffmpeg/libavutil/error.h>
#include <ffmpeg/libavutil/mathematics.h>
}
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include "CookMediaJobs.h"
#include <sstream>
#include <vector>
namespace
{
struct SegmentResult
{
    SegmentResult() : ok(false), start(0), duration(0) {}
    bool ok;
    int32_t start;
    int32_t duration;
    std::string message;
};
CookMediaJobs<SegmentResult> s_segments;

std::string ffmpegErrorText(int error)
{
	char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
	if (av_strerror(error, buffer, sizeof(buffer)) < 0)
	{
		return "FFmpeg error " + std::to_string(error);
	}
	return buffer;
}

std::string safePathPart(const std::string& value)
{
	static const char hex[] = "0123456789abcdef";
	std::string result;
	for (size_t i = 0; i < value.size(); ++i)
	{
		unsigned char ch = static_cast<unsigned char>(value[i]);
		if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
		    (ch >= '0' && ch <= '9') || ch == '-' || ch == '_')
		{
			result.push_back(static_cast<char>(ch));
		}
		else
		{
			result.push_back('_');
			result.push_back(hex[(ch >> 4) & 0x0f]);
			result.push_back(hex[ch & 0x0f]);
		}
	}
	return result.empty() ? "video" : result;
}

int64_t packetTimestampUs(const AVPacket* packet, const AVStream* stream)
{
	int64_t timestamp = packet->dts != AV_NOPTS_VALUE ? packet->dts : packet->pts;
	return timestamp == AV_NOPTS_VALUE ? AV_NOPTS_VALUE : av_rescale_q(timestamp, stream->time_base, AV_TIME_BASE_Q);
}

/** 释放已复制的包，vector本身不拥有FFmpeg资源
@param [in,out] packets 释放后清空的包集合
*/
void freeBufferedPackets(std::vector<AVPacket*>& packets)
{
	for (size_t i = 0; i < packets.size(); ++i)
	{
		av_packet_free(&packets[i]);
	}
	packets.clear();
}

bool writePacket(AVFormatContext* outputContext,
	             AVFormatContext* inputContext,
	             const std::vector<int>& streamMapping,
	             AVPacket* packet,
	             int64_t segmentStartUs,
	             std::string& errorMessage)
{
	const int inputIndex = packet->stream_index;
	if (inputIndex < 0 || inputIndex >= static_cast<int>(streamMapping.size()) || streamMapping[inputIndex] < 0)
	{
		return true;
	}
	AVStream* inputStream = inputContext->streams[inputIndex];
	AVStream* outputStream = outputContext->streams[streamMapping[inputIndex]];
	int64_t offset = av_rescale_q(segmentStartUs, AV_TIME_BASE_Q, outputStream->time_base);
	if (packet->pts != AV_NOPTS_VALUE)
	{
		packet->pts = av_rescale_q_rnd(packet->pts, inputStream->time_base, outputStream->time_base,
			static_cast<AVRounding>(AV_ROUND_NEAR_INF | AV_ROUND_PASS_MINMAX)) - offset;
	}
	if (packet->dts != AV_NOPTS_VALUE)
	{
		packet->dts = av_rescale_q_rnd(packet->dts, inputStream->time_base, outputStream->time_base,
			static_cast<AVRounding>(AV_ROUND_NEAR_INF | AV_ROUND_PASS_MINMAX)) - offset;
	}
	packet->duration = av_rescale_q(packet->duration, inputStream->time_base, outputStream->time_base);
	packet->pos = -1;
	packet->stream_index = streamMapping[inputIndex];
	int result = av_interleaved_write_frame(outputContext, packet);
	if (result < 0)
	{
		errorMessage = "write MP4 segment packet failed: " + ffmpegErrorText(result);
		return false;
	}
	return true;
}

/** 仅查询调用者的取消标志，FFmpeg回调中不做业务处理
@param [in] opaque 借用的原子取消标志，可空
@return 非零表示中止读取
*/
int segmentInterrupted(void* opaque)
{
    const std::atomic<bool>* cancelled = static_cast<const std::atomic<bool>*>(opaque);
    return cancelled != nullptr && cancelled->load() ? 1 : 0;
}

/** 从实际关键帧开始复制有界媒体包，返回与源视频一致的时间映射
@param [in] sourcePath 源文件路径
@param [in] temporaryPath 本次独占的临时输出
@param [in] startMilliseconds 目标起点
@param [in] durationMilliseconds 目标时长
@param [out] actualStartMilliseconds 实际呈现起点
@param [out] mediaDurationMilliseconds 源视频总长
@param [out] errorMessage 失败说明
@param [in] maxSegmentBytes 输出及初始包预算
@param [in] cancelled 借用的取消标志，可空
@return 输出是否完整，调用者负责发布或删除临时文件
*/
bool extractSegment(const std::string& sourcePath,
	                const std::string& temporaryPath,
	                int32_t startMilliseconds,
	                int32_t durationMilliseconds,
	                int32_t& actualStartMilliseconds,
	                int32_t& mediaDurationMilliseconds,
                    std::string& errorMessage, int64_t maxSegmentBytes, const std::atomic<bool>* cancelled)
{
	AVFormatContext* inputContext = nullptr;
	AVFormatContext* outputContext = nullptr;
	AVPacket* packet = nullptr;
	AVDictionary* muxOptions = nullptr;
	std::vector<AVPacket*> initialPackets;
	std::vector<int> streamMapping;
	bool outputOpened = false;
	bool headerWritten = false;
	bool resultOk = false;
	int videoStreamIndex = -1;
    int result = 0;
    try
    {
        initialPackets.reserve(2048);
        streamMapping.reserve(32);
    }
    catch (...)
    {
        errorMessage = "allocate bounded segment packet table failed";
        return false;
    }
    inputContext = avformat_alloc_context();
    if (inputContext == nullptr)
    {
        errorMessage = "allocate segment input failed";
        goto cleanup;
    }
    inputContext->interrupt_callback.callback = segmentInterrupted;
    inputContext->interrupt_callback.opaque = const_cast<std::atomic<bool>*>(cancelled);
    result = avformat_open_input(&inputContext, CStringManager::AnsiToUtf8(sourcePath).c_str(), nullptr, nullptr);
	if (result < 0)
	{
		errorMessage = "open source video failed: " + ffmpegErrorText(result);
		goto cleanup;
	}
	result = avformat_find_stream_info(inputContext, nullptr);
	if (result < 0)
	{
		errorMessage = "read source video metadata failed: " + ffmpegErrorText(result);
		goto cleanup;
	}
    if (inputContext->nb_streams > 32)
    {
        errorMessage = "source video has too many streams";
        goto cleanup;
    }
	if (inputContext->duration <= 0)
	{
		errorMessage = "source video duration is unavailable";
		goto cleanup;
	}
	mediaDurationMilliseconds = static_cast<int32_t>(std::min<int64_t>(INT32_MAX, inputContext->duration / 1000));
	for (unsigned int i = 0; i < inputContext->nb_streams; ++i)
	{
		AVStream* stream = inputContext->streams[i];
		if (stream != nullptr && stream->codecpar != nullptr && stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO)
		{
			videoStreamIndex = static_cast<int>(i);
			break;
		}
	}
	if (videoStreamIndex < 0 || mediaDurationMilliseconds <= 0)
	{
		errorMessage = "source video has no playable video stream";
		goto cleanup;
	}
	if (startMilliseconds < 0 || startMilliseconds >= mediaDurationMilliseconds || durationMilliseconds <= 0)
	{
		errorMessage = "requested video segment is outside media duration";
		goto cleanup;
	}
	{
		AVStream* videoStream = inputContext->streams[videoStreamIndex];
		const int64_t origin = inputContext->start_time == AV_NOPTS_VALUE ? 0 : inputContext->start_time;
        int64_t seekTimestamp = av_rescale_q(origin + static_cast<int64_t>(startMilliseconds) * 1000, AV_TIME_BASE_Q, videoStream->time_base);
		result = av_seek_frame(inputContext, videoStreamIndex, seekTimestamp, AVSEEK_FLAG_BACKWARD);
		if (result < 0)
		{
			errorMessage = "seek source video failed: " + ffmpegErrorText(result);
			goto cleanup;
		}
		avformat_flush(inputContext);
	}

	streamMapping.assign(inputContext->nb_streams, -1);
	result = avformat_alloc_output_context2(&outputContext, nullptr, "mp4", CStringManager::AnsiToUtf8(temporaryPath).c_str());
	if (result < 0 || outputContext == nullptr)
	{
		errorMessage = result < 0 ? "create MP4 segment failed: " + ffmpegErrorText(result) : "create MP4 segment failed";
		goto cleanup;
	}
	for (unsigned int i = 0; i < inputContext->nb_streams; ++i)
	{
		AVStream* inputStream = inputContext->streams[i];
		if (inputStream == nullptr || inputStream->codecpar == nullptr)
		{
			continue;
		}
		AVMediaType type = inputStream->codecpar->codec_type;
		if (type != AVMEDIA_TYPE_VIDEO && type != AVMEDIA_TYPE_AUDIO)
		{
			continue;
		}
		AVStream* outputStream = avformat_new_stream(outputContext, nullptr);
		if (outputStream == nullptr)
		{
			errorMessage = "create MP4 segment stream failed";
			goto cleanup;
		}
		streamMapping[i] = outputStream->index;
		result = avcodec_parameters_copy(outputStream->codecpar, inputStream->codecpar);
		if (result < 0)
		{
			errorMessage = "copy MP4 segment stream metadata failed: " + ffmpegErrorText(result);
			goto cleanup;
		}
		outputStream->codecpar->codec_tag = 0;
		outputStream->time_base = inputStream->time_base;
        outputStream->sample_aspect_ratio = inputStream->sample_aspect_ratio;
        result = av_dict_copy(&outputStream->metadata, inputStream->metadata, 0);
        if (result < 0)
        {
            errorMessage = "copy segment stream metadata failed";
            goto cleanup;
        }
	}
	if ((outputContext->oformat->flags & AVFMT_NOFILE) == 0)
	{
		result = avio_open(&outputContext->pb, CStringManager::AnsiToUtf8(temporaryPath).c_str(), AVIO_FLAG_WRITE);
		if (result < 0)
		{
			errorMessage = "open MP4 segment output failed: " + ffmpegErrorText(result);
			goto cleanup;
		}
		outputOpened = true;
	}
	av_dict_set(&muxOptions, "movflags", "faststart", 0);
    // Present time zero at the actual keyframe. The client seeks by the returned
    // actualStartMilliseconds; an edit list is used only for codec reordering delay.
	av_dict_set(&muxOptions, "use_editlist", "1", 0);
	outputContext->avoid_negative_ts = AVFMT_AVOID_NEG_TS_DISABLED;

	packet = av_packet_alloc();
	if (packet == nullptr)
	{
		errorMessage = "allocate video segment packet failed";
		goto cleanup;
	}
	{
		const int64_t origin = inputContext->start_time == AV_NOPTS_VALUE ? 0 : inputContext->start_time;
        const int64_t endUs = origin + (static_cast<int64_t>(startMilliseconds) + durationMilliseconds) * 1000;
		int64_t segmentStartUs = AV_NOPTS_VALUE;
		bool foundVideoKeyFrame = false;
		int packetCount = 0;
        int64_t initialBytes = 0;
		while (!foundVideoKeyFrame && packetCount < 2048)
		{
            if (cancelled != nullptr && cancelled->load())
            {
                errorMessage = "video segment cancelled";
                goto cleanup;
            }
			result = av_read_frame(inputContext, packet);
			if (result < 0)
			{
				errorMessage = "read source video segment failed: " + ffmpegErrorText(result);
				goto cleanup;
			}
			++packetCount;
			int streamIndex = packet->stream_index;
			AVStream* stream = streamIndex >= 0 && streamIndex < static_cast<int>(inputContext->nb_streams) ? inputContext->streams[streamIndex] : nullptr;
			if (stream == nullptr || (stream->codecpar->codec_type != AVMEDIA_TYPE_VIDEO && stream->codecpar->codec_type != AVMEDIA_TYPE_AUDIO))
			{
				av_packet_unref(packet);
				continue;
			}
			if (streamIndex == videoStreamIndex && (packet->flags & AV_PKT_FLAG_KEY) == 0)
			{
				av_packet_unref(packet);
				continue;
			}
			int64_t timestampUs = packetTimestampUs(packet, stream);
			if (timestampUs == AV_NOPTS_VALUE)
			{
				av_packet_unref(packet);
				continue;
			}
			if (segmentStartUs == AV_NOPTS_VALUE || timestampUs < segmentStartUs) segmentStartUs = timestampUs;
            initialBytes += (std::max)(0, packet->size);
            if (initialBytes > maxSegmentBytes)
            {
                errorMessage = "video keyframe preroll exceeds byte limit";
                goto cleanup;
            }
            AVPacket* saved = av_packet_clone(packet);
			av_packet_unref(packet);
			if (saved == nullptr)
			{
				errorMessage = "copy initial video segment packet failed";
				goto cleanup;
			}
			initialPackets.push_back(saved);
            if (streamIndex == videoStreamIndex)
            {
                foundVideoKeyFrame = true;
                segmentStartUs = saved->pts == AV_NOPTS_VALUE ? timestampUs :
                    av_rescale_q(saved->pts, stream->time_base, AV_TIME_BASE_Q);
            }
		}
		if (!foundVideoKeyFrame || segmentStartUs == AV_NOPTS_VALUE)
		{
			errorMessage = "no key frame found near requested video segment";
			goto cleanup;
		}
        actualStartMilliseconds = static_cast<int32_t>((std::max<int64_t>)(0, (segmentStartUs - origin) / 1000));
        if (actualStartMilliseconds > startMilliseconds)
        {
            errorMessage = "keyframe starts after requested position";
            goto cleanup;
        }
        const int64_t presentationStartUs = origin + static_cast<int64_t>(actualStartMilliseconds) * 1000;
		result = avformat_write_header(outputContext, &muxOptions);
		if (result < 0)
		{
			errorMessage = "write MP4 segment header failed: " + ffmpegErrorText(result);
			goto cleanup;
		}
		headerWritten = true;
		for (size_t i = 0; i < initialPackets.size(); ++i)
		{
            AVPacket* initial = initialPackets[i];
            const int64_t timestamp = packetTimestampUs(initial, inputContext->streams[initial->stream_index]);
            if (timestamp <= endUs &&
                !writePacket(outputContext, inputContext, streamMapping, initial, presentationStartUs, errorMessage))
			{
				goto cleanup;
			}
		}
        if (outputContext->pb != nullptr && avio_tell(outputContext->pb) > maxSegmentBytes)
        {
            errorMessage = "video segment exceeds configured byte limit";
            goto cleanup;
        }
		freeBufferedPackets(initialPackets);

		while (true)
		{
            if (cancelled != nullptr && cancelled->load())
            {
                errorMessage = "video segment cancelled";
                goto cleanup;
            }
			result = av_read_frame(inputContext, packet);
			if (result == AVERROR_EOF) break;
			if (result < 0)
			{
				errorMessage = "read source video segment failed: " + ffmpegErrorText(result);
				goto cleanup;
			}
			int streamIndex = packet->stream_index;
			AVStream* stream = streamIndex >= 0 && streamIndex < static_cast<int>(inputContext->nb_streams) ? inputContext->streams[streamIndex] : nullptr;
			if (stream == nullptr || streamMapping[streamIndex] < 0)
			{
				av_packet_unref(packet);
				continue;
			}
			int64_t timestampUs = packetTimestampUs(packet, stream);
			if (timestampUs != AV_NOPTS_VALUE && timestampUs >= endUs)
			{
				av_packet_unref(packet);
				if (streamIndex == videoStreamIndex) break;
				continue;
			}
			if (!writePacket(outputContext, inputContext, streamMapping, packet, presentationStartUs, errorMessage))
			{
				av_packet_unref(packet);
				goto cleanup;
			}
            av_packet_unref(packet);
            if (outputContext->pb != nullptr && avio_tell(outputContext->pb) > maxSegmentBytes)
            {
                errorMessage = "video segment exceeds configured byte limit";
                goto cleanup;
            }
		}
	}
	result = av_write_trailer(outputContext);
	if (result < 0)
	{
		errorMessage = "finish MP4 segment failed: " + ffmpegErrorText(result);
		goto cleanup;
	}
	resultOk = true;

cleanup:
	freeBufferedPackets(initialPackets);
	av_packet_free(&packet);
	av_dict_free(&muxOptions);
	if (outputOpened && outputContext != nullptr)
	{
		avio_closep(&outputContext->pb);
	}
	if (outputContext != nullptr) avformat_free_context(outputContext);
	if (inputContext != nullptr) avformat_close_input(&inputContext);
	return resultOk;
}

bool readPreparedSegment(const std::string& path, int32_t start, int64_t maxBytes, int32_t& actual, int32_t& duration)
{
    std::ifstream metadata((path + ".meta").c_str());
    int32_t cachedStart = 0, cachedDuration = 0;
    if (!(metadata >> cachedStart >> cachedDuration) || cachedStart < 0 || cachedStart > start || cachedDuration <= start)
        return false;
    uint64_t bytes = 0, stamp = 0;
    if (!CSystem::fileStampUtf8(CStringManager::AnsiToUtf8(path), &bytes, &stamp) || !bytes || bytes > static_cast<uint64_t>(maxBytes))
        return false;
    actual = cachedStart;
    duration = cachedDuration;
    return true;
}
}

static bool generateSegment(const std::string& sourcePath, const std::string& cacheDirectory,
    int64_t maxSegmentBytes, int32_t startMilliseconds, int32_t durationMilliseconds,
    const std::string& segmentPath, int32_t& actualStartMilliseconds, int32_t& mediaDurationMilliseconds,
    std::string& errorMessage, const std::atomic<bool>* cancelled)
{
    if (cancelled != nullptr && cancelled->load())
    {
        errorMessage = "video segment cancelled";
        return false;
    }
	if (CSystem::DirOrFileExist(segmentPath))
	{
        if (readPreparedSegment(segmentPath, startMilliseconds, maxSegmentBytes, actualStartMilliseconds, mediaDurationMilliseconds))
            return true;
		std::remove(segmentPath.c_str());
		std::remove((segmentPath + ".meta").c_str());
	}
	if (!CookHelper::ensureDirectoryTree(cacheDirectory))
	{
		errorMessage = "create video segment cache directory failed";
		return false;
	}
	int64_t sequence = 0;
	static std::atomic<int64_t> nextTemporaryId(0);
	sequence = ++nextTemporaryId;
	std::string temporaryPath = segmentPath + ".tmp_" + std::to_string(sequence);
	if (!extractSegment(sourcePath, temporaryPath, startMilliseconds, durationMilliseconds,
	                    actualStartMilliseconds, mediaDurationMilliseconds, errorMessage, maxSegmentBytes, cancelled))
	{
		std::remove(temporaryPath.c_str());
		return false;
	}
	std::ifstream output(temporaryPath.c_str(), std::ios::binary | std::ios::ate);
	if (!output.good() || output.tellg() <= 0)
	{
        output.close();
		std::remove(temporaryPath.c_str());
		errorMessage = "generated video segment is empty";
		return false;
	}
	if (static_cast<int64_t>(output.tellg()) > maxSegmentBytes)
	{
        output.close();
		std::remove(temporaryPath.c_str());
		errorMessage = "generated video segment exceeds configured size limit";
		return false;
	}
	output.close();
	std::remove(segmentPath.c_str());
	if (std::rename(temporaryPath.c_str(), segmentPath.c_str()) != 0)
	{
		std::remove(temporaryPath.c_str());
		errorMessage = "publish generated video segment failed";
		return false;
	}
    const std::string metadataTemporary = segmentPath + ".meta.part";
    std::ofstream metadata(metadataTemporary.c_str(), std::ios::out | std::ios::trunc);
    metadata << actualStartMilliseconds << ' ' << mediaDurationMilliseconds << '\n';
    metadata.flush();
    const bool saved = metadata.good();
    metadata.close();
    if (!saved || !metadata.good() ||
        !CSystem::publishFileUtf8(CStringManager::AnsiToUtf8(metadataTemporary).c_str(),
            CStringManager::AnsiToUtf8(segmentPath + ".meta").c_str(), true))
    {
        std::remove(metadataTemporary.c_str());
        std::remove(segmentPath.c_str());
        
        errorMessage = "publish video segment metadata failed";
        return false;
    }
	return true;
}

bool CookVideoSegmentService::createSegment(const std::string& sourcePath,
	                                       const std::string& cacheDirectory,
	                                       const std::string& videoId,
	                                       int32_t sourceVersionSeconds,
	                                       int64_t maxSegmentBytes,
	                                       int32_t startMilliseconds,
	                                       int32_t durationMilliseconds,
	                                       std::string& segmentPath,
	                                       int32_t& actualStartMilliseconds,
	                                       int32_t& mediaDurationMilliseconds,
                                           std::string& errorMessage, const std::atomic<bool>* cancelled)
{
	segmentPath.clear();
	errorMessage.clear();
    if (cancelled != nullptr && cancelled->load())
    {
        errorMessage = "video segment cancelled";
        return false;
    }
	actualStartMilliseconds = 0;
	mediaDurationMilliseconds = 0;
	if (sourcePath.empty() || cacheDirectory.empty() || videoId.empty() || maxSegmentBytes <= 0 || startMilliseconds < 0 || durationMilliseconds <= 0)
	{
		errorMessage = "invalid video segment arguments";
		return false;
	}
    uint64_t sourceBytes = 0, sourceWriteStamp = 0;
    if (!CSystem::fileStampUtf8(CStringManager::AnsiToUtf8(sourcePath), &sourceBytes, &sourceWriteStamp) || !sourceBytes)
    {
        errorMessage = "source video is empty or unavailable";
        return false;
    }
	std::ostringstream name;
	name << safePathPart(videoId) << "_edit3_" << sourceVersionSeconds << '_' << sourceBytes << '_' << sourceWriteStamp
	     << '_' << startMilliseconds << '_' << durationMilliseconds << ".mp4";
	segmentPath = CookHelper::appendPathSeparator(cacheDirectory) + name.str();
    if (readPreparedSegment(segmentPath, startMilliseconds, maxSegmentBytes, actualStartMilliseconds, mediaDurationMilliseconds))
        return true;
    SegmentResult result;
    const bool available = s_segments.get(segmentPath, [cancelled] { return cancelled && cancelled->load(); }, [&] {
        SegmentResult value;
        value.ok = generateSegment(sourcePath, cacheDirectory, maxSegmentBytes, startMilliseconds, durationMilliseconds,
            segmentPath, value.start, value.duration, value.message, cancelled);
        return value;
    }, result);
    if (!available || !result.ok)
    {
        segmentPath.clear();
        errorMessage = available ? result.message : "video segment cancelled or busy";
        return false;
    }
    actualStartMilliseconds = result.start;
    mediaDurationMilliseconds = result.duration;
    return true;
}
