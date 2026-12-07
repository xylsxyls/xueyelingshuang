#include "LumaPlayerFrameTask.h"

LumaPlayerFrameTask::LumaPlayerFrameTask() :
m_input(1),
m_output(false),
m_inputRevision(0),
m_outputPending(0),
m_target(0),
m_ready(false),
m_stop(false),
m_revision(0)
{
    LockFreeQueuePoolConfig pool;
    pool.initialCapacity = 8;
    pool.maximumCapacity = 8;
    pool.maximumProducers = 4;
    LockFreeHashMapPoolConfig latest;
    latest.initialCapacity = 16;
    latest.maximumCapacity = 16;
    latest.directoryCapacity = 1;
    latest.protectionRecordCount = 8;
    latest.lookupCacheCapacity = 0;
    m_ready = m_input.configurePool(latest).m_status == LockFreeHashMapOk &&
        m_output.configurePool(pool) == LockFreeQueueSuccess && m_output.tryInit() == LockFreeQueueSuccess;

}

bool LumaPlayerFrameTask::ready() const
{
    return m_ready;
}

void LumaPlayerFrameTask::stopTask()
{
    m_stop.store(true, std::memory_order_release);
    m_wake.tryEvent();
}

bool LumaPlayerFrameTask::offer(const QImage& image)
{
    if (!m_ready || image.isNull() || m_stop.load(std::memory_order_acquire))
    {
        return false;
    }
    if (!m_input.trySet(0, image, nullptr, true, false).m_committed)
    {
        return false;
    }
    m_inputRevision.fetch_add(1, std::memory_order_release);
    m_wake.tryEvent();
    return true;
}

QImage LumaPlayerFrameTask::display(const QSize& target, QImage& source)
{
    const uint64_t packed = target.isValid() ?
        (static_cast<uint64_t>(target.width()) << 32) | static_cast<uint32_t>(target.height()) : 0;
    if (m_target.exchange(packed, std::memory_order_acq_rel) != packed)
    {
        m_wake.tryEvent();
    }
    std::pair<QImage, QImage> frame;
    int count = 0;
    for (; count < 8 && m_output.pop(&frame); ++count)
    {
        m_outputPending.fetch_sub(1, std::memory_order_release);
        m_display = frame.first;
        m_displaySource = frame.second;
    }
    if (count > 0)
    {
        m_wake.tryEvent();
    }
    source = m_displaySource;
    return m_display;
}

uint64_t LumaPlayerFrameTask::revision() const
{
    return m_revision.load(std::memory_order_acquire);
}

void LumaPlayerFrameTask::doTask()
{
    QImage source;
    uint64_t lastTarget = 0;
    uint64_t lastInput = 0;
    uint64_t scaledInput = 0;
    std::pair<QImage, QImage> completed;
    bool unpublished = false;
    while (!m_stop.load(std::memory_order_acquire))
    {
        const uint64_t inputRevision = m_inputRevision.load(std::memory_order_acquire);
        const bool changed = inputRevision != lastInput;
        if (changed && m_input.get(0, source))
        {
            lastInput = inputRevision;
        }
        // 维护者固定为本缩放线程；预览和播放发布者不得并行维护池。
        m_input.maintain(1);
        const uint64_t target = m_target.load(std::memory_order_acquire);
        if (!source.isNull() && target != 0 && (lastInput != scaledInput || target != lastTarget) &&
            m_outputPending.load(std::memory_order_acquire) < 2)
        {
            const QSize size(static_cast<int>(target >> 32), static_cast<int>(target & 0xffffffff));
            // 只在工作线程缩小；每轮至多缩放一帧，不累积过期显示请求。
            QImage scaled = size.width() < source.width() || size.height() < source.height() ?
                source.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation) : source;
            if (!scaled.isNull())
            {
                completed = std::make_pair(scaled, source);
                unpublished = true;
                lastTarget = target;
                scaledInput = lastInput;
            }
        }
        if (unpublished && m_outputPending.load(std::memory_order_acquire) < 2)
        {
            // 唯一生产者先预留额度，消费者看到入队项之前已有对应计数。
            m_outputPending.fetch_add(1, std::memory_order_relaxed);
            if (m_output.tryPush(completed, false, false) == LockFreeQueueSuccess)
            {
                unpublished = false;
                m_revision.fetch_add(1, std::memory_order_release);
            }
            else
            {
                m_outputPending.fetch_sub(1, std::memory_order_release);
            }
        }
        // 暂停后的最后一帧须重试交付，GUI短暂忙碌不能造成永久丢帧。
        if (m_inputRevision.load(std::memory_order_acquire) == lastInput &&
            m_target.load(std::memory_order_acquire) == target)
        {
            m_wake.eventWaitResult(unpublished ? 5 : 10);
        }
    }
}