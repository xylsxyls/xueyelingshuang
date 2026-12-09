#include "BatchPrinterServerDispatcher.h"
#include "CSystem/CSystemAPI.h"
#include <cstdio>

BatchPrinterServerDispatcher::BatchPrinterServerDispatcher(const BatchPrinterServerConfig& config) :
m_config(config), m_state(new BatchPrinterServerState(config))
{

}

bool BatchPrinterServerDispatcher::init()
{
    if (!m_workers.empty() || m_state->m_failed.load())
    {
        return false;
    }
    m_workers.reserve(m_config.m_workerCount);
    m_executors.reserve(m_config.m_workerCount);
    CTaskThreadConfig worker;
    worker.m_taskBuckets = BatchPrinterServerConfig::taskBuckets;
    for (uint32_t i = 0; i < m_config.m_workerCount; ++i)
    {
        const uint32_t id = CTaskThreadManager::instance().init(worker);
        if (id == 0)
        {
            return false;
        }
        m_workers.push_back(id);
        const std::shared_ptr<CTaskThread> executor = CTaskThreadManager::instance().getThreadInterface(id);
        m_executors.push_back(executor);
        if (!executor)
        {
            return false;
        }
    }
    return true;
}

bool BatchPrinterServerDispatcher::post(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin,
                                     BatchPrinterServerDisposition disposition)
{
    try
    {
        if ((frame.m_payloadSize != 0 && !frame.m_payload) || m_state->m_stopping.load() || m_executors.size() != m_config.m_workerCount)
        {
            return false;
        }
        const bool oversized = frame.m_payloadSize > m_config.m_maxFrameBytes;
        const uint32_t bytes = oversized ? (frame.m_kind == NI_REQUEST ? 16U : 0U) : frame.m_payloadSize;
        if (!m_state->canReserve(oversized ? BatchPrinterServerReject : disposition, bytes)) { return false; }
        std::shared_ptr<BatchPrinterServerPacket> packet = std::make_shared<BatchPrinterServerPacket>();
        packet->m_frame = frame;
        packet->m_frame.m_payload = nullptr;
        packet->m_origin = origin;
        packet->m_disposition = disposition;
        packet->m_epoch = m_state->m_epoch.load();
        packet->m_receivedAt = BatchPrinterServerState::now();
        if (oversized) { packet->m_disposition = BatchPrinterServerReject; }
        if (bytes) { packet->m_bytes.assign(frame.m_payload, frame.m_payload + bytes); }
        if (!m_state->reserve(*packet))
        {
            return false;
        }
        std::shared_ptr<BatchPrinterServerWorkTask> task;
        try
        {
            task = std::make_shared<BatchPrinterServerWorkTask>(m_state, packet);
        }
        catch (...)
        {
            m_state->release(*packet);
            throw;
        }
        const std::shared_ptr<CTaskThread>& executor = m_executors[packet->m_worker];
        if (executor && executor->tryPostTaskResult(task, 1, false, false).m_committed) { return true; }
        // 未提交保证没有执行者持有任务，立即撤销索引与额度，允许原帧原地重试。
        task->withdraw();
        m_state->release(*packet);
        return false;
    }
    catch (...)
    {
        // 尚未接纳的资源不足是背压，不把一次分配失败升级成整服务断线。
        return false;
    }
}

void BatchPrinterServerDispatcher::finish()
{
    m_state->m_stopping.store(true);
    for (uint32_t& id : m_workers)
    {
        while (id != 0)
        {
            const CTaskThreadResult result = CTaskThreadManager::instance().waitForEnd(id);
            if (result.m_status == CTaskThreadOk || result.m_status == CTaskThreadNotFound)
            {
                id = 0;
                break;
            }
            if (result.m_status != CTaskThreadRetry && result.m_status != CTaskThreadBusy &&
                result.m_status != CTaskThreadNoMemory)
            {
                std::fprintf(stderr, "BATCHPRINTER_WORKER_STOP_FAILED id=%u status=%d\n", id, result.m_status);
                return;
            }
            CSystem::sleepPrecise(m_config.m_pollMs);
        }
    }
    m_executors.clear();
    m_workers.clear();
    while (std::shared_ptr<BatchPrinterServerPacket> packet = m_state->take())
    {
        m_state->release(*packet);
    }
}

std::shared_ptr<BatchPrinterServerState> BatchPrinterServerDispatcher::state() const
{
    return m_state;
}

uint32_t BatchPrinterServerDispatcher::workerId(uint32_t index) const
{
    return index < m_workers.size() ? m_workers[index] : 0;
}
