#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "LumaPlayerVideoRender.h"
#include "LumaPlayerFrameTask.h"
#include "LumaPlayerHelper.h"
#include "CSystem/CSystemAPI.h"


#include <climits>
#include <limits>

LumaPlayerVideoRender::LumaPlayerVideoRender() :
m_scaleTasks(1),
m_frames(1),
m_ready(false),
m_scaleThread(0),
m_videoSize(0),
m_frameSerial(0)
{
    LockFreeHashMapPoolConfig pool;
    pool.initialCapacity = 16;
    pool.maximumCapacity = 16;
    pool.directoryCapacity = 1;
    pool.protectionRecordCount = 8;
    pool.lookupCacheCapacity = 0;
    m_ready = m_scaleTasks.configurePool(pool).m_status == LockFreeHashMapOk &&
        m_frames.configurePool(pool).m_status == LockFreeHashMapOk;
}

bool LumaPlayerVideoRender::openVideo(const LumaPlayerCoreCVideoFormat& format)
{
    closeVideo();
    if (!m_ready || format.m_width <= 0 || format.m_height <= 0)
    {
        return false;
    }
    std::shared_ptr<LumaPlayerFrameTask> task(new LumaPlayerFrameTask());
    if (!task->ready())
    {
        return false;
    }
    const uint32_t id = CTaskThreadManager::instance().init();
    const std::shared_ptr<CTaskThread> thread = CTaskThreadManager::instance().getThreadInterface(id);
    if (!thread || !thread->tryPostTaskResult(task).m_committed)
    {
        if (id != 0)
        {
            LumaPlayerHelper::retireTaskThread(id);
        }
        return false;
    }
    if (!m_scaleTasks.trySet(0, task).m_committed)
    {
        task->stopTask();
        LumaPlayerHelper::retireTaskThread(id);
        return false;
    }
    m_ownedScaleTask = task;
    m_scaleThread = id;
    m_videoSize.store((static_cast<uint64_t>(format.m_width) << 32) | static_cast<uint32_t>(format.m_height));
    m_frameSerial.fetch_add(1, std::memory_order_release);
    return true;
}

LumaPlayerVideoRender::~LumaPlayerVideoRender()
{
    closeVideo();
}

void LumaPlayerVideoRender::closeVideo()
{
    std::shared_ptr<LumaPlayerFrameTask> task;
    task.swap(m_ownedScaleTask);
    m_scaleTasks.tryClear();
    m_scaleTasks.maintain(1);
    const uint32_t id = m_scaleThread;
    m_scaleThread = 0;
    if (task)
    {
        task->stopTask();
    }
    if (id != 0)
    {
        // Core设备生命周期线程回收；GUI不等待缩放线程退出。
        LumaPlayerHelper::retireTaskThread(id);
    }
    m_frames.tryClear();
    m_videoSize.store(0, std::memory_order_release);
    m_frameSerial.fetch_add(1, std::memory_order_release);
}

bool LumaPlayerVideoRender::renderVideo(const LumaPlayerCoreCVideoFrame& frame)
{
    if (frame.m_bgraPixels == nullptr || frame.m_bgraSize == 0 || frame.m_width <= 0 ||
        frame.m_height <= 0 || frame.m_timestamp100ns < 0 || frame.m_duration100ns < 0 || frame.m_width > INT_MAX / 4 || frame.m_stride < frame.m_width * 4 ||
        static_cast<size_t>(frame.m_stride) > frame.m_bgraSize / static_cast<size_t>(frame.m_height))
    {
        return false;
    }
    void* retained = lumaPlayerCoreRetainVideoPixels(&frame);
    QImage ownedImage(frame.m_bgraPixels, frame.m_width, frame.m_height, frame.m_stride,
        QImage::Format_ARGB32, retained ? lumaPlayerCoreReleaseVideoPixels : nullptr, retained);
    if (ownedImage.isNull())
    {
        lumaPlayerCoreReleaseVideoPixels(retained);
        return false;
    }
    if (!retained)
    {
        ownedImage = ownedImage.copy();
        if (ownedImage.isNull())
        {
            return false;
        }
    }
    std::shared_ptr<LumaPlayerVideoFrameSnapshot> published(new LumaPlayerVideoFrameSnapshot());
    published->m_image = ownedImage;
    published->m_start = frame.m_timestamp100ns;
    const int64_t maximum = (std::numeric_limits<int64_t>::max)();
    published->m_end = frame.m_duration100ns > maximum - frame.m_timestamp100ns ? maximum : frame.m_timestamp100ns + frame.m_duration100ns;
    published->m_serial = m_frameSerial.fetch_add(1, std::memory_order_acq_rel) + 1;
    if (!m_frames.trySet(0, published, nullptr, true, false).m_committed)
    {
        // 有界发布失败必须告知Core，不能让暂停定位回报成功却永久保留旧帧。
        return false;
    }
    std::shared_ptr<LumaPlayerFrameTask> task;
    if (m_scaleTasks.get(0, task) && task)
    {
        if (!task->offer(ownedImage))
        {
            return false;
        }
    }
    m_videoSize.store((static_cast<uint64_t>(frame.m_width) << 32) | static_cast<uint32_t>(frame.m_height));
    return true;
}

bool LumaPlayerVideoRender::copyFrame(QImage* image, int64_t* frameStart100ns, int64_t* frameEnd100ns, uint64_t* frameSerial) const
{
    std::shared_ptr<const LumaPlayerVideoFrameSnapshot> frame;
    m_frames.get(0, frame);
    if (image)
    {
        *image = frame ? frame->m_image : QImage();
    }
    if (frameStart100ns)
    {
        *frameStart100ns = frame ? frame->m_start : 0;
    }
    if (frameEnd100ns)
    {
        *frameEnd100ns = frame ? frame->m_end : 0;
    }
    if (frameSerial)
    {
        *frameSerial = frame ? frame->m_serial : m_frameSerial.load(std::memory_order_acquire);
    }
    return frame && !frame->m_image.isNull();
}

uint64_t LumaPlayerVideoRender::frameSerial() const
{
    return m_frameSerial.load(std::memory_order_acquire);
}

QSize LumaPlayerVideoRender::videoSize() const
{
    const uint64_t size = m_videoSize.load(std::memory_order_acquire);
    return size ? QSize(static_cast<int>(size >> 32), static_cast<int>(size & 0xffffffff)) : QSize();
}

QImage LumaPlayerVideoRender::displayFrame(const QSize& target)
{
    // GUI是唯一维护者；Core的播放与预览入口可以并发发布。
    m_frames.maintain(1);
    std::shared_ptr<LumaPlayerFrameTask> task;
    m_scaleTasks.get(0, task);
    if (task != m_presentedTask)
    {
        m_presentedTask = task;
        m_presentedSource = QImage();
    }
    return task ? task->display(target, m_presentedSource) : QImage();
}

uint64_t LumaPlayerVideoRender::displayRevision() const
{
    std::shared_ptr<LumaPlayerFrameTask> task;
    return m_scaleTasks.get(0, task) && task ? task->revision() : 0;
}

QImage LumaPlayerVideoRender::displayedSource() const
{
    std::shared_ptr<LumaPlayerFrameTask> task;
    return m_scaleTasks.get(0, task) && task == m_presentedTask ? m_presentedSource : QImage();
}
