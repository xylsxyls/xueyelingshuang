#include "BatchPrinterGatewayProducerTask.h"

BatchPrinterGatewayProducerTask::BatchPrinterGatewayProducerTask(const std::shared_ptr<BatchPrinterAccountEventQueue>& queue,
    uint32_t producer, const std::shared_ptr<std::atomic<bool>>& failed) :
m_queue(queue), m_producer(producer), m_failed(failed), m_exit(false)
{

}

void BatchPrinterGatewayProducerTask::doTask()
{
    try
    {
        for (uint32_t sequence = 0; sequence < 16 && !m_exit.load(); ++sequence)
        {
            BatchPrinterAccountEvent event;
            event.m_request = static_cast<uint64_t>(m_producer) * 16 + sequence + 1;
            event.m_body.assign(2, static_cast<uint8_t>(sequence));
            event.m_body[0] = static_cast<uint8_t>(m_producer);
            if (!m_queue->push(event))
            {
                m_failed->store(true);
                return;
            }
            event.m_body.assign(2, 255);
        }
    }
    catch (...)
    {
        m_failed->store(true);
    }
}

void BatchPrinterGatewayProducerTask::stopTask()
{
    m_exit.store(true);
}