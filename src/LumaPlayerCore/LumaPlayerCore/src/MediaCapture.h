#pragma once
#include "LumaPlayerCaptureTypes.h"
#include "LumaPlayerCoreTypes.h"
#include <string>

/** 独立文件任务；不借用播放器解码器、时钟或录音时间轴
*/
class MediaCapture
{
public:
    /** 从原文件解码指定矩形和时间段，工作线程同步执行
    @param [in] source UTF-8原文件路径
    @param [in] output 独占临时MP4路径，外层完成后提交到目标路径
    @param [in] options 原像素矩形及100纳秒时间范围
    @param [in] progress 进度/取消回调，可空
    @param [in] user 回调上下文
    @param [out] error 失败说明
    @return Core结果码
    */
    static int32_t crop(const char* source, const char* output, const LumaPlayerCoreCCropOptions& options,
        LumaPlayerCoreCaptureProgress progress, void* user, std::string& error);
};