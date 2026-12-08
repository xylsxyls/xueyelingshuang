#include "BatchPrinterServerTestClient.h"
#include "CSystem/CSystemAPI.h"
#include <chrono>
#include <stdexcept>
#include <cstdio>

BatchPrinterServerTestClient::BatchPrinterServerTestClient(int32_t gatewayPid, uint32_t refreshMs) : m_handle(nullptr)
{
    BatchPrinterCoreAccountConfig config;
    batchPrinterAccountDefaultConfig(&config);
    config.m_gatewayPid = gatewayPid;
    config.m_refreshMs = refreshMs;
    config.m_requestObserver = BatchPrinterRequestMetrics::observe;
    config.m_requestObserverContext = &m_metrics;
    for (uint32_t i = 0; i < sizeof(config.m_device); ++i)
    {
        config.m_device[i] = static_cast<uint8_t>(i + 1);
    }
    m_handle = batchPrinterAccountCreate();
    if (!m_handle || batchPrinterAccountStart(m_handle, &config) != 0)
    {
        batchPrinterAccountDestroy(m_handle);
        m_handle = nullptr;
        throw std::runtime_error("account client startup failed");
    }
}

BatchPrinterServerTestClient::~BatchPrinterServerTestClient()
{
    try
    {
        close();
    }
    catch (...)
    {
        std::fputs("BATCHPRINTER_METRICS,FAILED,close_or_report_exception\n", stderr);
    }
}

void BatchPrinterServerTestClient::close()
{
    if (!m_handle)
    {
        return;
    }
    batchPrinterAccountStop(m_handle);
    batchPrinterAccountDestroy(m_handle);
    m_handle = nullptr;
    const std::string report = m_metrics.report();
    if (std::fwrite(report.data(), 1, report.size(), stdout) != report.size() || !m_metrics.valid())
    {
        throw std::runtime_error("request latency report incomplete");
    }
    std::fflush(stdout);
}

BatchPrinterRequestMetrics& BatchPrinterServerTestClient::metrics()
{
    return m_metrics;
}

BatchPrinterCoreAccountSnapshot BatchPrinterServerTestClient::snapshot() const
{
    if (!m_metrics.valid())
    {
        throw std::runtime_error("request observer duplicate, overflow or invalid sample");
    }
    BatchPrinterCoreAccountSnapshot value = {};
    value.m_structSize = sizeof(value);
    if (batchPrinterAccountSnapshot(m_handle, &value) != 0)
    {
        throw std::runtime_error("snapshot failed");
    }
    return value;
}

BatchPrinterCoreAccountSnapshot BatchPrinterServerTestClient::wait(
    const std::function<bool(const BatchPrinterCoreAccountSnapshot&)>& predicate, uint32_t timeout)
{
    const auto started = std::chrono::steady_clock::now();
    do
    {
        const BatchPrinterCoreAccountSnapshot value = snapshot();
        if (predicate(value))
        {
            return value;
        }
        CSystem::sleepPrecise(2);
    } while (std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count() <
             timeout);
    throw std::runtime_error("account observable completion timed out");
}

BatchPrinterCoreAccountSnapshot BatchPrinterServerTestClient::operation(uint32_t action, const std::string& login,
                                                                  const std::string& password,
                                                                  const std::string& answer)
{
    const uint64_t revision = snapshot().m_revision;
    if (batchPrinterAccountSubmit(m_handle, action, login.c_str(), password.c_str(), answer.c_str()) != 0)
    {
        throw std::runtime_error("account command was not admitted");
    }
    const BatchPrinterCoreAccountSnapshot value = wait([revision](const BatchPrinterCoreAccountSnapshot& state)
                                                    { return state.m_revision > revision && !state.m_busy; });
    if (value.m_result != 0)
    {
        throw std::runtime_error("account operation failed code=" + std::to_string(value.m_result));
    }
    return value;
}