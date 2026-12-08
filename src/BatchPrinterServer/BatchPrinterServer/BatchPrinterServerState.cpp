#include "BatchPrinterServerState.h"
#include <chrono>

BatchPrinterServerState::BatchPrinterServerState(const BatchPrinterServerConfig& config) :
m_epoch(1), m_stopping(false), m_failed(false), m_config(config), m_pending(0), m_bytes(0), m_completed(false),
m_fallbackCount(0), m_fallbackCursor(0)
{
    if (config.m_workerCount == 0 || config.m_workerCount > 16 || config.m_maxPending == 0 ||
        config.m_maxPending > 4096 || config.m_maxFrameBytes < 16 || config.m_maxFrameBytes > 1048576 ||
        config.m_maxPendingBytes < config.m_maxFrameBytes || config.m_maxPendingBytes > 16 * 1024 * 1024 ||
        config.m_pollMs == 0 || config.m_pollMs > 100 || config.m_gatewayRetryMs == 0 ||
        config.m_gatewayRetryMs > 60000 || config.m_requestLimit == 0 || config.m_requestLimit > 128 ||
        config.m_channels == 0 || config.m_channels > 512 || config.m_gatewayPid < 0 || config.m_maxCancelled == 0 ||
        config.m_maxCancelled > 4096 || config.m_maxCancelled < config.m_maxPending || config.m_cancelRetentionMs < 60000)
    {
        m_failed.store(true);
        return;
    }
    m_loads.assign(config.m_workerCount, 0);
    const uint32_t slots = config.m_maxPending + 2;
    m_completionFallback.reset(new BatchPrinterServerCompletionSlot[slots]);
    m_reserved.assign(slots, nullptr);
    m_freeSlots.reserve(slots);
    for (uint32_t index = 0; index < slots; ++index)
    {
        m_freeSlots.push_back(index);
    }
    LockFreeQueuePoolConfig pool;
    // 覆盖生命周期消息、哨兵，以及工作者和投递拒绝方各32个临时缓存节点；物理预算不当逻辑容量。
    pool.initialCapacity = 2 * (config.m_maxPending + 2) + 32 * (config.m_workerCount + 1) + 1;
    pool.maximumCapacity = static_cast<int64_t>(pool.initialCapacity);
    pool.maximumProducers = config.m_workerCount + 1;
    if (m_completed.configurePool(pool) != LockFreeQueueSuccess || m_completed.tryInit() != LockFreeQueueSuccess)
    {
        m_failed.store(true);
    }
}

uint64_t BatchPrinterServerState::now()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

bool BatchPrinterServerState::canReserve(BatchPrinterServerDisposition disposition, size_t bytes) const
{
    const bool notification = disposition == BatchPrinterServerReady || disposition == BatchPrinterServerClosed;
    return !m_stopping.load() && !m_failed.load() && m_pending < m_config.m_maxPending + (notification ? 2 : 0) &&
        !m_freeSlots.empty() && !m_loads.empty() && bytes <= m_config.m_maxPendingBytes - m_bytes;
}

bool BatchPrinterServerState::reserve(BatchPrinterServerPacket& packet)
{
    // 生命周期通知另留两个轻量位置，不能被满载业务阻止新代注册/正常关闭。
    if (!canReserve(packet.m_disposition, packet.m_bytes.size()) ||
        (packet.m_completionSlot < m_reserved.size() && m_reserved[packet.m_completionSlot] == &packet))
    {
        return false;
    }
    uint32_t selected = 0;
    for (uint32_t i = 1; i < m_loads.size(); ++i)
    {
        if (m_loads[i] < m_loads[selected])
        {
            selected = i;
        }
    }
    if (packet.m_frame.m_kind == NI_REQUEST &&
        !m_pendingRoots.insert(std::make_pair(packet.m_epoch, packet.m_frame.m_requestId)).second)
    {
        return false;
    }
    packet.m_completionSlot = m_freeSlots.back();
    m_freeSlots.pop_back();
    m_reserved[packet.m_completionSlot] = &packet;
    packet.m_worker = selected;
    ++m_loads[selected];
    ++m_pending;
    m_bytes += static_cast<uint32_t>(packet.m_bytes.size());
    return true;
}

bool BatchPrinterServerState::publish(const std::shared_ptr<BatchPrinterServerPacket>& packet)
{
    if (!packet || packet->m_completionSlot >= m_config.m_maxPending + 2)
    {
        return false;
    }
    if (m_completed.tryPush(packet) == LockFreeQueueSuccess)
    {
        return true;
    }
    // 本请求仍占预算，所以槽不能被复用；发布后不再访问槽，接收者可立即归还并复用它。
    BatchPrinterServerCompletionSlot& slot = m_completionFallback[packet->m_completionSlot];
    slot.m_packet = packet;
    m_fallbackCount.fetch_add(1);
    slot.m_ready.store(true, std::memory_order_release);
    return true;
}

std::shared_ptr<BatchPrinterServerPacket> BatchPrinterServerState::take()
{
    std::shared_ptr<BatchPrinterServerPacket> packet;
    // 兜底先消费，不能被持续的正常完成流饿死；无兜底时不扫描槽。
    if (m_fallbackCount.load() != 0)
    {
        const size_t slots = m_reserved.size();
        for (size_t checked = 0; checked < slots; ++checked)
        {
            const size_t index = m_fallbackCursor;
            m_fallbackCursor = (m_fallbackCursor + 1) % slots;
            BatchPrinterServerCompletionSlot& slot = m_completionFallback[index];
            if (slot.m_ready.load(std::memory_order_acquire))
            {
                packet.swap(slot.m_packet);
                slot.m_ready.store(false, std::memory_order_release);
                m_fallbackCount.fetch_sub(1);
                return packet;
            }
        }
    }
    m_completed.pop(&packet);
    return packet;
}

void BatchPrinterServerState::release(const BatchPrinterServerPacket& packet)
{
    if (packet.m_completionSlot >= m_reserved.size() || m_reserved[packet.m_completionSlot] != &packet ||
        packet.m_worker >= m_loads.size() || m_loads[packet.m_worker] == 0 || m_pending == 0 ||
        packet.m_bytes.size() > m_bytes)
    {
        m_failed.store(true);
        return;
    }
    if (packet.m_frame.m_kind == NI_REQUEST)
    {
        m_pendingRoots.erase(std::make_pair(packet.m_epoch, packet.m_frame.m_requestId));
    }
    m_reserved[packet.m_completionSlot] = nullptr;
    m_freeSlots.push_back(packet.m_completionSlot);
    --m_loads[packet.m_worker];
    --m_pending;
    m_bytes -= static_cast<uint32_t>(packet.m_bytes.size());
}

bool BatchPrinterServerState::hasPendingRoot(uint64_t requestId)
{
    return m_pendingRoots.count(std::make_pair(m_epoch.load(), requestId)) != 0;
}