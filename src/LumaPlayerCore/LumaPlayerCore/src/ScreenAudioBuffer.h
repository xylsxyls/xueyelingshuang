#pragma once
#include <atomic>
#include <stdint.h>
#include <stddef.h>
#include <vector>

/** 单设备单生产者PCM环；音频回调不分配、不加锁，工作线程唯一消费
*/
class ScreenAudioBuffer
{
public:
    /** 预分配一秒双声道PCM，生命周期开始前调用
    */
    ScreenAudioBuffer();

    /** 接纳设备回调PCM，容量不足标记失败，不覆写未消费数据
    @param [in] input 48000Hz双声道S16，可空表示静音
    @param [in] frames 每声道采样数
    */
    void push(const int16_t* input, size_t frames);

    /** 取出PCM，短缺部分补零，不阻塞
    @param [out] output 至少frames乘2个样本
    @param [in] frames 本次需求帧数
    */
    void read(int16_t* output, size_t frames);

    /** 查询未消费数据是否溢出
    @return true表示录制应报错停止，不能静默丢音频
    */
    bool overflowed() const;

    /** 由唯一消费者舍弃录制时钟开始前的PCM；生产者可继续发布
    */
    void discardPending();

private:
    // 固定容量交错PCM
    std::vector<int16_t> m_data;
    // 生产者发布序号
    std::atomic<uint64_t> m_written;
    // 消费者发布序号
    std::atomic<uint64_t> m_read;
    // 不可恢复的溢出标志
    std::atomic<bool> m_overflow;
};