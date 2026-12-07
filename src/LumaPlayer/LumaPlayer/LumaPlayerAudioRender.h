#pragma once
#ifndef LUMAPLAYERCORE_USE_C_API
#define LUMAPLAYERCORE_USE_C_API
#endif
#include "LumaPlayerCore/LumaPlayerCoreAPI.h"

#include <stdint.h>
#include <memory>
#include <atomic>

#include <QByteArray>
#include "LockFreeHashMap/LockFreeHashMapAPI.h"

class LumaPlayerAudioTask;
class QAudioOutput;
class QIODevice;

/** Qt桌面端音频渲染器，Core线程只入队PCM，音频服务线程定时写入QAudioOutput
*/
class LumaPlayerAudioRender
{
public:
    /** 构造一个未打开音频设备的渲染器
    */
    LumaPlayerAudioRender();

    /** 析构时释放Qt音频设备，调用方应先停止Core线程
    */
    ~LumaPlayerAudioRender();

    /** 启动独立设备任务，必须在Core启动前调用
    @param [in] intervalMs 服务间隔，单位毫秒，必须大于0
    @return 成功返回0，失败返回Core结果枚举对应数值
    */
    int32_t init(int32_t intervalMs);

    /** 停止设备任务并等待设备释放，调用前必须停止Core回调
    */
    void uninit();

    /** 接收Core的PCM格式并请求音频服务线程重新打开音频设备
    @param [in] format 外部输出设备需要的格式
    @return true表示接受格式并发布打开请求，不代表设备已打开
    */
    bool openAudio(const LumaPlayerCoreCAudioFormat& format);

    /** 清空PCM并请求音频服务线程关闭音频设备
    */
    void closeAudio();

    /** 丢弃时间轴跳转前的PCM并请求音频服务线程重置设备
    */
    void flushAudio();

    /** 请求音频服务线程暂停音频设备并保留缓存
    */
    void pauseAudio();

    /** 请求音频服务线程恢复音频设备
    */
    void resumeAudio();

    /** 在Core回调返回前复制一块PCM到Qt队列
    @param [in] frame 回调期间借用的媒体帧
    @return true表示PCM成功复制入队，不代表已经播放
    */
    bool renderAudio(const LumaPlayerCoreCAudioFrame& frame);

    /** 获取尚未写入音频设备的PCM时长，单位100纳秒
    @return 缓冲时长，100纳秒单位
    */
    int64_t bufferedDuration100ns() const;

    /** 音频服务线程定时调用，把Core线程积累的PCM写入Qt音频输出
    */
    void processAudioQueue();

    /** 音频服务线程调用，立即关闭Qt音频输出
    */
    void shutdownInAudioThread();

    /** 设置本实例输出增益，不访问Qt设备，不修改系统音量
    @param [in] percent 百分比，范围0至配置的最大视频缩放百分比
    @return 是否接受合法目标
    */
    bool setVolumePercent(int32_t percent);

    /** 对完整16位小端PCM样本执行饱和增益，不改变数据长度
    @param [in,out] data 独占待输出副本，长度必须为偶数
    @param [in] percent 已校验的非负音量百分比
    */
    static void applyVolume(QByteArray& data, int32_t percent);

private:
    struct Stream;

    /** Publish a fresh bounded PCM ring. The playback worker owns the producer side. */
    bool resetStream(const LumaPlayerCoreCAudioFormat& format, uint64_t device);

    // One Core playback producer and one Qt device consumer.
    std::shared_ptr<Stream> m_producer;
    // Published generation. References keep old buffers alive through an in-flight device write.
    LockFreeHashMap<int, std::shared_ptr<Stream>> m_streams;
    // Last stream adopted by the Qt audio thread.
    std::shared_ptr<Stream> m_consumer;
    // Monotonic device identity, owned by the playback worker.
    uint64_t m_nextDevice;
    // 当前开放设备的代次，关闭后置零。
    std::atomic<uint64_t> m_activeDevice;
    // Requested playback state and last state applied by the device thread.
    std::atomic<bool> m_paused;
    bool m_devicePaused;
    // Audio thread and task.
    uint32_t m_threadId;
    std::shared_ptr<LumaPlayerAudioTask> m_task;
    // Qt devices belong exclusively to the audio thread.
    QAudioOutput* m_audioOutput;
    QIODevice* m_audioDevice;
    // Output gain and device-thread staging for short writes.
    std::atomic<int32_t> m_volumePercent;
    QByteArray m_outputData;
    int32_t m_outputOffset;
};
