#include "BatchPrinterAccount.h"
#include "BatchPrinterAccountTask.h"
#include "BatchPrinterAccountRuntime.h"
#include "BatchPrinterAccountNetworkHelper.h"
#include <cstring>

BatchPrinterAccount::BatchPrinterAccount()
{
}

BatchPrinterAccount::~BatchPrinterAccount()
{
    finish();
}

int32_t BatchPrinterAccount::configureNetworkHost(const NetHostFunctions* functions)
{
    return BatchPrinterAccountNetworkHelper::configureHost(functions);
}

int32_t BatchPrinterAccount::start(const BatchPrinterCoreAccountConfig& config)
{
    if (config.m_structSize != sizeof(config))
    {
        return ACCOUNT_INVALID;
    }
    uint8_t device = 0;
    for (uint32_t i = 0; i < sizeof(config.m_device); ++i)
    {
        device |= config.m_device[i];
    }
    if (config.m_gatewayPid < 0 || (config.m_platform != 1 && config.m_platform != 2) ||
        !std::memchr(config.m_address, 0, sizeof(config.m_address)) || config.m_port == 0 || config.m_port > 65535 ||
        device == 0 || config.m_requestTimeoutMs < 100 || config.m_requestTimeoutMs > 60000 ||
        config.m_refreshMs < 100 || config.m_refreshMs > 60000 || config.m_pollMs == 0 || config.m_pollMs > 100 ||
        config.m_reconnectMs < 100 || config.m_reconnectMs > 60000 ||
        config.m_callbackLimit == 0 || config.m_callbackLimit > 128 ||
        config.m_callbackBytes < 8192 || config.m_callbackBytes > 1048576 ||
        config.m_shutdownWarningMs < 100 || config.m_shutdownWarningMs > 60000)
    {
        return ACCOUNT_INVALID;
    }
    if (!BatchPrinterAccountNetworkHelper::desktop() && (config.m_gatewayPid != 0 || config.m_address[0] == 0))
    {
        return ACCOUNT_INVALID;
    }
    if (m_task)
    {
        return ACCOUNT_CONFLICT;
    }
    try
    {
        const auto runtime = BatchPrinterAccountRuntime::instance();
        if (!runtime) { return ACCOUNT_BUSY; }
        std::shared_ptr<BatchPrinterAccountTask> session(new BatchPrinterAccountTask(config, runtime->wakeSignal()));
        const int32_t attached = runtime->attach(session);
        if (attached != ACCOUNT_OK)
        {
            return attached;
        }
        m_task = session;
        return ACCOUNT_OK;
    }
    catch (...)
    {
        finish();
        return ACCOUNT_UNAVAILABLE;
    }
}

int32_t BatchPrinterAccount::submit(uint32_t action, const char* login, const char* password, const char* answer)
{
    return m_task ? m_task->submit(action, login, password, answer) : ACCOUNT_UNAVAILABLE;
}

int32_t BatchPrinterAccount::snapshot(BatchPrinterCoreAccountSnapshot& snapshot)
{
    if (snapshot.m_structSize != sizeof(snapshot))
    {
        return ACCOUNT_INVALID;
    }
    if (m_task)
    {
        m_task->snapshot(snapshot);
    }
    else
    {
        std::memset(&snapshot, 0, sizeof(snapshot));
        snapshot.m_structSize = sizeof(snapshot);
        snapshot.m_result = ACCOUNT_UNAVAILABLE;
    }
    return ACCOUNT_OK;
}

void BatchPrinterAccount::stop()
{
    if (m_task)
    {
        m_task->stopTask();
    }
}

void BatchPrinterAccount::finish()
{
    if (m_task)
    {
        stop();
        m_task->waitForClose();
        BatchPrinterAccountRuntime::instance()->detach();
        m_task.reset();
    }
}