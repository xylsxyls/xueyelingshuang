#pragma once
#include "ScreenAudioBuffer.h"
#include "LumaPlayerCaptureTypes.h"
#include "LumaPlayerCoreTypes.h"
#include "miniaudio/miniaudio.h"
#include <string>
#include <memory>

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
    @param [in] devices 回环及三路麦克风标识，空表示关闭
    @param [out] error 失败说明
    @return 是否打开并启动全部指定设备
    */
    bool open(const char* const (&devices)[4], std::string& error);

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
    // 已初始化的枚举上下文由析构释放
    bool m_contextReady;
    struct Track
    {
        // 设备回调独占写入的环形队列
        ScreenAudioBuffer m_buffer;
        // 录制期间使用的原生设备
        ma_device m_device;
        // 初始化成功后由 stop 回收，缓冲保留到尾音写完
        bool m_ready;
    };
    // 0 为系统回环，其余为麦克风；仅为选中设备分配内存
    std::unique_ptr<Track> m_tracks[4];
};
