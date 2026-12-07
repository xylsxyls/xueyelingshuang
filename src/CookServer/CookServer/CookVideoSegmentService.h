#pragma once

#include <stdint.h>
#include <atomic>
#include <string>

/** Creates independently playable MP4 time windows from published media. */
class CookVideoSegmentService
{
public:
    /** 创建可独立解码的缓存片段，调用者负责资源可见性校验
    @param [in] sourcePath 源文件本地路径
    @param [in] cacheDirectory 缓存目录
    @param [in] videoId 稳定视频标识
    @param [in] sourceVersionSeconds 源记录版本
    @param [in] maxSegmentBytes 输出字节上限
    @param [in] startMilliseconds 整段视频内的目标起点
    @param [in] durationMilliseconds 目标区间时长
    @param [out] segmentPath 完整已发布文件路径
    @param [out] actualStartMilliseconds 实际关键帧呈现起点
    @param [out] mediaDurationMilliseconds 整段视频时长
    @param [out] errorMessage 失败说明
    @param [in] cancelled 可空；借用期间由调用者保持存活
    @return 片段和时间元数据均有效才返回true
    */
	static bool createSegment(const std::string& sourcePath,
	                          const std::string& cacheDirectory,
	                          const std::string& videoId,
	                          int32_t sourceVersionSeconds,
	                          int64_t maxSegmentBytes,
	                          int32_t startMilliseconds,
	                          int32_t durationMilliseconds,
	                          std::string& segmentPath,
	                          int32_t& actualStartMilliseconds,
	                          int32_t& mediaDurationMilliseconds,
	                          std::string& errorMessage, const std::atomic<bool>* cancelled = nullptr);
};