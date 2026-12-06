#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <QImage>
#include <QSize>
#include <atomic>
#include <utility>
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include "LockFreeHashMap/LockFreeHashMapAPI.h"

/** 独立执行缩放；输入只保留最新帧，消费速度不足时不累积视频帧
*/
class LumaPlayerFrameTask : public CTask
{
public:
    /** 初始化空帧槽，不启动线程
    */
    LumaPlayerFrameTask();

    /** 等待最新图像或尺寸变更，在后台执行高质量缩放
    */
    virtual void doTask();

    /** 合作停止并唤醒，不等待线程
    */
    virtual void stopTask();

    /** 发布不可变原图，Qt隐式共享保持图像生命周期
    @param [in] image 拥有像素的原始帧
    @return 是否交付；失败不等待容量，调用方报告渲染错误
    */
    bool offer(const QImage& image);

    /** 查询输入快照池和输出队列是否初始化成功
    @return 两个通道均可用时返回true
    */
    bool ready() const;

    /** 设置绘制尺寸并借用最近完成的不可变显示帧
    @param [in] target 视频在窗口中的实际像素尺寸
    @param [out] source 与返回显示帧配对的原像素
    @return 最近完成图像；尚无结果时为空
    */
    QImage display(const QSize& target, QImage& source);

    /** 查询后台显示帧版本，供GUI定时器请求重绘
    @return 每次完成缩放递增的版本
    */
    uint64_t revision() const;

private:
    // 单键保留最新原图，暂停前最后一帧不能因输入队列已满而丢失
    LockFreeHashMap<int, QImage> m_input;
    // 缩放线程生产，GUI唯一消费，显示图和原图配对发布
    LockFreeQueue<std::pair<QImage, QImage>> m_output;
    // 每次成功替换最新输入后发布，缩放者只处理更新版本
    std::atomic<uint64_t> m_inputRevision;
    // 最多两份待显示结果，限制4K原图的常驻占用
    std::atomic<unsigned> m_outputPending;
    // 目标宽高打包为原子值，防止读取混合尺寸
    std::atomic<uint64_t> m_target;
    // 初始化结果，启动后冻结
    bool m_ready;
    // GUI独占的显示图缓存
    QImage m_display;
    // GUI独占，与显示图配对的原图
    QImage m_displaySource;
    // 合作停止标记
    std::atomic<bool> m_stop;
    // 成功交付版本，GUI据此请求重绘
    std::atomic<uint64_t> m_revision;
    // 唯一消费者唤醒事件，有限等待兜底检查
    Semaphore m_wake;
};