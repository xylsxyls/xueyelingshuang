#include "BatchPrinterCoreCContext.h"
#include "BatchPrinterCoreConfig.h"
#include "BatchPrinterResult.h"
#include <memory>
#include <string.h>

int32_t BpcDefaultConfig(BpcConfig* config)
{
    if (config == nullptr)
    {
        return BatchPrinterInvalidArgument;
    }
    BatchPrinterCoreConfig defaults;
    memset(config, 0, sizeof(*config));
    config->size = sizeof(*config);
    config->maxFiles = defaults.m_maxFiles;
    config->maxScanEntries = defaults.m_maxScanEntries;
    config->maxPagePixels = defaults.m_maxPagePixels;
    return BatchPrinterSuccess;
}

int32_t BpcDefaultCommand(BpcCommand* command)
{
    if (command == nullptr)
    {
        return BatchPrinterInvalidArgument;
    }
    memset(command, 0, sizeof(*command));
    command->size = sizeof(*command);
    command->copies = 1;
    command->intervalMs = 3000;
    command->dpi = 96;
    return BatchPrinterSuccess;
}

int32_t BpcCreate(const BpcConfig* config, BpcEventCallback callback, void* userData, BpcHandle* handle)
{
    if (handle == nullptr)
    {
        return BatchPrinterInvalidArgument;
    }
    *handle = nullptr;
    if (config == nullptr || callback == nullptr)
    {
        return BatchPrinterInvalidArgument;
    }
    try
    {
        std::unique_ptr<BatchPrinterCoreCContext> context(new BatchPrinterCoreCContext());
        const int32_t result = context->core.init(*config, callback, userData);
        if (result == BatchPrinterSuccess)
        {
            *handle = context.release();
        }
        return result;
    }
    catch (...)
    {
        return BatchPrinterInternalError;
    }
}

int32_t BpcSubmit(BpcHandle handle, const BpcCommand* command, uint64_t* requestId)
{
    if (requestId != nullptr)
    {
        *requestId = 0;
    }
    if (handle == nullptr || command == nullptr || requestId == nullptr)
    {
        return BatchPrinterInvalidArgument;
    }
    try
    {
        return handle->core.submit(*command, requestId);
    }
    catch (...)
    {
        return BatchPrinterInternalError;
    }
}

int32_t BpcCancel(BpcHandle handle, uint64_t requestId)
{
    if (handle == nullptr)
    {
        return BatchPrinterInvalidArgument;
    }
    try
    {
        return handle->core.cancel(requestId);
    }
    catch (...)
    {
        return BatchPrinterInternalError;
    }
}

int32_t BpcRequestShutdown(BpcHandle handle)
{
    if (handle == nullptr)
    {
        return BatchPrinterInvalidArgument;
    }
    try
    {
        return handle->core.requestShutdown();
    }
    catch (...)
    {
        return BatchPrinterInternalError;
    }
}

void BpcDestroy(BpcHandle handle)
{
    try
    {
        delete handle;
    }
    catch (...)
    {
        // 销毁异常不能越过C边界，正常收尾必须在ShutdownCompleted后完成
    }
}

const char* BpcResultText(int32_t result)
{
    return GetBatchPrinterResultText(static_cast<BatchPrinterResult>(result));
}