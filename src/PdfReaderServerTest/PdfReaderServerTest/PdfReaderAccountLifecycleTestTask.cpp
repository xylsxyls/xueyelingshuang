#include "PdfReaderAccountLifecycleTestTask.h"
#define PDFREADERCORE_USE_C_API
#include "PdfReaderCore/PdfReaderCoreAPI.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CSystem/CSystemAPI.h"
#include <chrono>

PdfReaderAccountLifecycleTestTask::PdfReaderAccountLifecycleTestTask() : m_passed(false), m_exit(false)
{
}

void PdfReaderAccountLifecycleTestTask::stopTask()
{
    m_exit.store(true);
    m_start.trySignal();
}

void PdfReaderAccountLifecycleTestTask::doTask()
{
    m_ready.signal();
    if (!m_start.wait(10000)) { return; }
    PdfReaderCoreAccountConfig config;
    pdfReaderAccountDefaultConfig(&config);
    config.m_gatewayPid = INT32_MAX;
    config.m_device[0] = 1;
    for (int round = 0; round < 25 && !m_exit.load(); ++round)
    {
        const PdfReaderAccountHandle handle = pdfReaderAccountCreate();
        if (!handle) { return; }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        int32_t status;
        do
        {
            status = pdfReaderAccountStart(handle, &config);
            if (status != ACCOUNT_BUSY) { break; }
            CSystem::sleepPrecise(1);
        } while (!m_exit.load() && std::chrono::steady_clock::now() < deadline);
        PdfReaderCoreAccountSnapshot state = {};
        state.m_structSize = sizeof(state);
        const bool ok = status == ACCOUNT_OK && pdfReaderAccountSnapshot(handle, &state) == ACCOUNT_OK &&
            !state.m_authenticated && !state.m_vipLevel;
        pdfReaderAccountDestroy(handle);
        if (!ok) { return; }
    }
    m_passed.store(!m_exit.load());
}