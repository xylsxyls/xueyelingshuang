#include "BatchPrinterCore.h"
#include "BatchPrinterRuntime.h"
#include <memory>

BatchPrinterCore::BatchPrinterCore() :
m_runtime(nullptr)
{

}

BatchPrinterCore::~BatchPrinterCore()
{
    uninit();
}

int32_t BatchPrinterCore::init(const BpcConfig& config, BpcEventCallback callback, void* userData)
{
    if (m_runtime != nullptr)
    {
        return BatchPrinterInvalidState;
    }
    std::unique_ptr<BatchPrinterRuntime> runtime(new BatchPrinterRuntime());
    const BatchPrinterResult result = runtime->init(config, callback, userData);
    if (result == BatchPrinterSuccess)
    {
        m_runtime = runtime.release();
    }
    return result;
}

int32_t BatchPrinterCore::submit(const BpcCommand& command, uint64_t* requestId)
{
    return m_runtime == nullptr ? BatchPrinterNotInitialized : m_runtime->submit(command, requestId);
}

int32_t BatchPrinterCore::cancel(uint64_t requestId)
{
    return m_runtime == nullptr ? BatchPrinterNotInitialized : m_runtime->cancel(requestId);
}

int32_t BatchPrinterCore::requestShutdown()
{
    return m_runtime == nullptr ? BatchPrinterNotInitialized : m_runtime->requestShutdown();
}

void BatchPrinterCore::uninit()
{
    if (m_runtime != nullptr)
    {
        m_runtime->uninit();
        delete m_runtime;
        m_runtime = nullptr;
    }
}