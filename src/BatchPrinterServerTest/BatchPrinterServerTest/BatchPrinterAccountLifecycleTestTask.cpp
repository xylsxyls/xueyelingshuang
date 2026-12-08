#include "BatchPrinterAccountLifecycleTestTask.h"
#define BATCHPRINTERCORE_USE_C_API
#include "BatchPrinterCore/BatchPrinterCoreAPI.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CSystem/CSystemAPI.h"
#include <chrono>

BatchPrinterAccountLifecycleTestTask::BatchPrinterAccountLifecycleTestTask() : m_passed(false), m_exit(false)
{
}

void BatchPrinterAccountLifecycleTestTask::stopTask()
{
    m_exit.store(true);
    m_start.trySignal();
}

void BatchPrinterAccountLifecycleTestTask::doTask()
{
    m_ready.signal();
    if (!m_start.wait(10000)) { return; }
    BatchPrinterCoreAccountConfig config;
    batchPrinterAccountDefaultConfig(&config);
    config.m_gatewayPid = INT32_MAX;
    config.m_device[0] = 1;
    for (int round = 0; round < 25 && !m_exit.load(); ++round)
    {
        const BatchPrinterAccountHandle handle = batchPrinterAccountCreate();
        if (!handle) { return; }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        int32_t status;
        do
        {
            status = batchPrinterAccountStart(handle, &config);
            if (status != ACCOUNT_BUSY) { break; }
            CSystem::sleepPrecise(1);
        } while (!m_exit.load() && std::chrono::steady_clock::now() < deadline);
        BatchPrinterCoreAccountSnapshot state = {};
        state.m_structSize = sizeof(state);
        const bool ok = status == ACCOUNT_OK && batchPrinterAccountSnapshot(handle, &state) == ACCOUNT_OK &&
            !state.m_authenticated && !state.m_vipLevel;
        batchPrinterAccountDestroy(handle);
        if (!ok) { return; }
    }
    m_passed.store(!m_exit.load());
}