#include "BatchPrinterAccountEventQueue.h"
#include <algorithm>
#include <new>

BatchPrinterAccountEventQueue::BatchPrinterAccountEventQueue(uint32_t limit, uint32_t byteLimit) :
m_events(false), m_limit(limit), m_byteLimit(byteLimit), m_reserved(0)
{
    LockFreeQueuePoolConfig pool;
    pool.maximumProducers = (std::max)(size_t(1), static_cast<size_t>(limit));
    pool.initialCapacity = 2 * static_cast<size_t>(limit) + 1;
    if (m_events.configurePool(pool) != LockFreeQueueSuccess || m_events.tryInit() != LockFreeQueueSuccess)
    {
        throw std::bad_alloc();
    }
}

bool BatchPrinterAccountEventQueue::push(BatchPrinterAccountEvent& event)
{
    if (event.m_body.size() > m_byteLimit) { return false; }
    const uint64_t charge = (uint64_t(1) << 32) + event.m_body.size();
    uint64_t used = m_reserved.load();
    do
    {
        if ((used >> 32) >= m_limit || static_cast<uint32_t>(used) > m_byteLimit - event.m_body.size())
        {
            return false;
        }
    } while (!m_reserved.compare_exchange_weak(used, used + charge));

    try
    {
        const auto owned = std::make_shared<BatchPrinterAccountEvent>();
        owned->swap(event);
        if (m_events.tryPush(owned, true, false) == LockFreeQueueSuccess) { return true; }
        owned->swap(event);
    }
    catch (const std::bad_alloc&)
    {
        // 正文仍归调用方，撤销尚未发布的额度。
    }
    m_reserved.fetch_sub(charge);
    return false;
}

bool BatchPrinterAccountEventQueue::pop(BatchPrinterAccountEvent& event)
{
    std::shared_ptr<BatchPrinterAccountEvent> owned;
    if (!m_events.pop(&owned)) { return false; }
    m_reserved.fetch_sub((uint64_t(1) << 32) + owned->m_body.size());
    event.swap(*owned);
    return true;
}

void BatchPrinterAccountEventQueue::clear()
{
    BatchPrinterAccountEvent event;
    while (pop(event)) {}
}