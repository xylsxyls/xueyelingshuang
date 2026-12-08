#include "BatchPrinterTask.h"

BatchPrinterTask::BatchPrinterTask(BatchPrinterRuntime* runtime,
    const std::shared_ptr<BatchPrinterWork>& work, BatchPrinterTaskStage stage) :
m_runtime(runtime),
m_work(work),
m_stage(stage),
m_exit(false)
{

}

void BatchPrinterTask::doTask()
{
    if (m_exit.load() && m_work)
    {
        m_work->m_exit.store(true);
    }
    if (m_runtime != nullptr)
    {
        m_runtime->run(m_work, m_stage);
    }
}

void BatchPrinterTask::stopTask()
{
    m_exit.store(true);
    if (m_work)
    {
        m_work->m_exit.store(true);
    }
}