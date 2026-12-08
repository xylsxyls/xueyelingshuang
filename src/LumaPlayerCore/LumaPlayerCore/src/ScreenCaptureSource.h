#pragma once
#include "LumaPlayerCaptureTypes.h"
#include <string>
#include <vector>

/** 单录制线程独占的原生屏幕/宿主授权适配器，不依赖Qt
*/
class ScreenCaptureSource
{
public:
    /** 初始化空采集会话
    */
    ScreenCaptureSource();

    /** 关闭宿主会话和平台资源
    */
    ~ScreenCaptureSource();

    /** 打开冻结区域；失败由析构回收已取得的资源
    @param [in] options 录制配置及可选授权源
    @param [out] error 失败说明
    @return 是否就绪
    */
    bool open(const LumaPlayerCoreCScreenOptions& options, const LumaPlayerCoreCScreenOptionsEx* multi, std::string& error);

    /** 获取完整帧，像素借用至下一次read或销毁
    @param [out] pixels 紧密BGRA指针
    @param [out] error 失败说明
    @return 1完整帧，0尚无首帧，-1失败
    */
    int read(const unsigned char*& pixels, std::string& error);

    /** 读取宿主提供的音频；没有宿主源时由ScreenAudio负责
    @param [out] output 双声道S16，至少frames乘2个样本
    @param [in] frames 最多4800采样帧
    @param [out] error 失败说明
    @return 是否成功
    */
    bool audio(int16_t* output, size_t frames, std::string& error);

private:
    // 冻结配置，字符串及回调借用至同步recordScreen返回
    LumaPlayerCoreCScreenOptions m_options;
    // 回环及三路麦克风的宿主读取开关
    bool m_channels[4];
    // 宿主open已经尝试，析构必须调用一次close
    bool m_hostOpened;
    // X11根窗口ID，由录制线程独占
    uint32_t m_root;
    // 桌面DC或独立XCB连接
    void* m_desktop;
    // Windows内存DC
    void* m_memory;
    // Windows位图
    void* m_bitmap;
    // Windows原有GDI对象
    void* m_previous;
    // Windows DIB像素借用
    void* m_pixels;
    // 平台复用的BGRA缓冲
    std::vector<unsigned char> m_buffer;
    // 宿主麦克风混音暂存
    int16_t m_voice[4800 * 2];
};