#pragma once
#include "LumaPlayerCaptureTypes.h"
#include "LumaPlayerCoreTypes.h"
#include <string>

/** 后台原生屏幕采集与编码；平台采集和通用混音/编码分离，不依赖Qt
*/
class ScreenRecorder
{
public:
    /** 录制到独占临时MP4，回调返回零时正常收尾
    @param [in] output UTF-8临时输出路径
    @param [in] options 屏幕物理像素区域、帧率和设备标识
    @param [in] keepRecording 持续录制回调，必须提供；参数为已录制秒数
    @param [in] user 回调上下文
    @param [out] error 失败说明
    @return Core结果码；停止按钮正常结束返回成功
    */
    static int32_t record(const char* output, const LumaPlayerCoreCScreenOptions& options,
        LumaPlayerCoreCaptureProgress keepRecording, void* user, std::string& error,
        const LumaPlayerCoreCScreenOptionsEx* multi = nullptr);
};