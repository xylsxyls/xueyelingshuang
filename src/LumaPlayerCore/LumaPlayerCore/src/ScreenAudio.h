#pragma once
#include "ScreenAudioBuffer.h"
#include "LumaPlayerCaptureTypes.h"
#include "LumaPlayerCoreTypes.h"
#include "miniaudio/miniaudio.h"
#include <string>

/** 工作线程拥有的录屏音频设备；输出回环与麦克风分别采集、在编码线程混音
*/
class ScreenAudio
{
public:
    /** 初始化未打开的设备
    */
    ScreenAudio();

    /** 停止回调后释放设备和枚举上下文
    */
    ~ScreenAudio();

    /** 枚举设备稳定标识和名称，回调中只借用字符串
    @param [in] callback 名称接收函数
    @param [in] user 回调上下文
    @return Core结果码
    */
    static int32_t enumerate(LumaPlayerCoreCCaptureDeviceCallback callback, void* user);

    /** 打开指定播放设备回环以及可选麦克风
    @param [in] outputToken 枚举返回的输出设备标识
    @param [in] inputToken 麦克风标识，为空不录麦克风
    @param [out] error 失败说明
    @return 是否打开并启动全部指定设备
    */
    bool open(const char* outputToken, const char* inputToken, std::string& error);

    /** 停止设备，已有缓冲仍可取出；重复调用安全
    */
    void stop();

    /** 混合并饱和到S16，短缺补零
    @param [out] output 至少frames乘2个样本
    @param [in] frames 最大4800个采样帧
    @return false表示设备异常或缓冲溢出
    */
    bool read(int16_t* output, size_t frames);

private:
    /** 实时回调只写入独立PCM环
    @param [in] device pUserData借用PCM环
    @param [out] output 回环和采集模式不使用
    @param [in] input 双声道S16输入
    @param [in] frames 采样帧数
    */
    static void capture(ma_device* device, void* output, const void* input, ma_uint32 frames);

    /** 编码不透明设备标识，避免热插拔后按旧索引误选
    @param [in] id 设备标识
    @return 十六进制标识副本
    */
    static std::string token(const ma_device_id& id);

    /** 从当次设备枚举中匹配稳定标识
    @param [in] devices 当前设备数组
    @param [in] count 元素数
    @param [in] selected 已选择的标识
    @return 借用的标识，不存在返回空
    */
    static const ma_device_id* find(ma_device_info* devices, ma_uint32 count, const char* selected);

private:
    // 设备枚举上下文
    ma_context m_context;
    // 播放设备回环采集
    ma_device m_loopback;
    // 可选麦克风采集
    ma_device m_microphone;
    // 枚举上下文已初始化
    bool m_contextReady;
    // 回环设备已初始化
    bool m_loopbackReady;
    // 麦克风设备已初始化
    bool m_microphoneReady;
    // 麦克风是否参与混音
    bool m_useMicrophone;
    // 回环PCM环
    ScreenAudioBuffer m_system;
    // 麦克风PCM环
    ScreenAudioBuffer m_voice;
    // 编码线程复用的麦克风混音块
    int16_t m_scratch[4800 * 2];
};