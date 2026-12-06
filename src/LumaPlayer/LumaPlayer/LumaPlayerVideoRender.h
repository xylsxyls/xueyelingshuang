#pragma once
#ifndef LUMAPLAYERCORE_USE_C_API
#define LUMAPLAYERCORE_USE_C_API
#endif
#include "LumaPlayerCore/LumaPlayerCoreAPI.h"

#include <QImage>
#include "LockFreeHashMap/LockFreeHashMapAPI.h"
#include <atomic>
#include <QSize>
#include <memory>
class LumaPlayerFrameTask;

/** 一次发布的原图及时间边界，发布后不可变
*/
struct LumaPlayerVideoFrameSnapshot
{
    // 拥有像素的图像，GUI只做隐式共享引用
    QImage m_image;
    // 帧起点，单位100纳秒
    int64_t m_start;
    // 帧终点，单位100纳秒
    int64_t m_end;
    // 帧发布序号
    uint64_t m_serial;
};

/** Qt桌面端视频渲染器，接收Core的BGRA帧并缓存给窗口绘制
*/
class LumaPlayerVideoRender
{
public:
    /** 构造一个空视频渲染器
    */
    LumaPlayerVideoRender();

    /** 正常由Core关闭设备后析构；兜底等待缩放任务停止
    */
    ~LumaPlayerVideoRender();

    /** 请求后台缩放尺寸并取得最近完成的显示帧
    @param [in] target 绘制区域尺寸，不修改原帧
    @return 显示帧，尚未完成时为空
    */
    QImage displayFrame(const QSize& target);

    /** 查询显示帧更新版本
    @return 后台完成版本，无工作者时为0
    */
    uint64_t displayRevision() const;

    /** 借用最近完成的显示帧对应的原像素
    @return 供截帧使用的不可变原图
    */
    QImage displayedSource() const;

    /** 记录Core通知的视频尺寸并清空旧帧
    @param [in] format 外部输出设备需要的格式
    @return true表示接受有效视频尺寸
    */
    bool openVideo(const LumaPlayerCoreCVideoFormat& format);

    /** 清空当前视频尺寸和图像
    */
    void closeVideo();

    /** 在Core回调返回前复制一帧BGRA图像
    @param [in] frame 回调期间借用的媒体帧
    @return true表示帧成功复制，false表示参数无效或复制失败
    */
    bool renderVideo(const LumaPlayerCoreCVideoFrame& frame);

    /** 拷贝最近一帧图像，供GUI线程绘制
    @param [out] image 输出图像
    @param [out] frameStart100ns 帧起始时间，可以为空
    @param [out] frameEnd100ns 帧结束边界，可以为空
    @param [out] frameSerial 帧更新序号，可以为空
    @return true表示当前存在有效图像
    */
    bool copyFrame(QImage* image, int64_t* frameStart100ns, int64_t* frameEnd100ns, uint64_t* frameSerial) const;

    /** 获取最近一次视频帧更新序号，界面层可据此避免重复复制大图
    @return 已更新的视频帧序号，用于避免重复复制
    */
    uint64_t frameSerial() const;

    /** 获取当前视频原始尺寸，无视频时返回空尺寸
    @return 原视频像素尺寸，未打开视频时为空
    */
    QSize videoSize() const;

private:
    // 单键发布缩放任务，生命周期线程写，GUI和渲染只借用强引用
    LockFreeHashMap<int, std::shared_ptr<LumaPlayerFrameTask>> m_scaleTasks;
    // 单键发布不可变帧，图像和时间一起更新
    LockFreeHashMap<int, std::shared_ptr<const LumaPlayerVideoFrameSnapshot>> m_frames;
    // 构造时冻结的池初始化结果，失败不启动渲染
    bool m_ready;
    // 生命周期线程保留强引用，关闭不依赖并发查表能否成功
    std::shared_ptr<LumaPlayerFrameTask> m_ownedScaleTask;
    // Core生命周期线程独占，open/render/close须由Core串行协调
    uint32_t m_scaleThread;
    // 最近一次GUI绘制使用的任务，后台不得修改
    std::shared_ptr<LumaPlayerFrameTask> m_presentedTask;
    // GUI独占的已显示原图，截图不读取未显示输入
    QImage m_presentedSource;
    // 原图宽高打包发布，关闭归零
    std::atomic<uint64_t> m_videoSize;
    // 新帧或关闭时递增的版本
    std::atomic<uint64_t> m_frameSerial;
};