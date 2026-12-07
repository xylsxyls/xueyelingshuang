#include "PdfReaderServerTestClient.h"
#include "CSystem/CSystemAPI.h"
#include <chrono>
#include <stdexcept>
#include <cstdio>

PdfReaderServerTestClient::PdfReaderServerTestClient(int32_t gatewayPid, uint32_t refreshMs) : m_handle(nullptr)
{
    PdfReaderCoreAccountConfig config;
    pdfReaderAccountDefaultConfig(&config);
    config.m_gatewayPid = gatewayPid;
    config.m_refreshMs = refreshMs;
    config.m_requestObserver = PdfReaderRequestMetrics::observe;
    config.m_requestObserverContext = &m_metrics;
    for (uint32_t i = 0; i < sizeof(config.m_device); ++i)
    {
        config.m_device[i] = static_cast<uint8_t>(i + 1);
    }
    m_handle = pdfReaderAccountCreate();
    if (!m_handle || pdfReaderAccountStart(m_handle, &config) != 0)
    {
        pdfReaderAccountDestroy(m_handle);
        m_handle = nullptr;
        throw std::runtime_error("account client startup failed");
    }
}

PdfReaderServerTestClient::~PdfReaderServerTestClient()
{
    try
    {
        close();
    }
    catch (...)
    {
        std::fputs("PDF_METRICS,FAILED,close_or_report_exception\n", stderr);
    }
}

void PdfReaderServerTestClient::close()
{
    if (!m_handle)
    {
        return;
    }
    pdfReaderAccountStop(m_handle);
    pdfReaderAccountDestroy(m_handle);
    m_handle = nullptr;
    const std::string report = m_metrics.report();
    if (std::fwrite(report.data(), 1, report.size(), stdout) != report.size() || !m_metrics.valid())
    {
        throw std::runtime_error("request latency report incomplete");
    }
    std::fflush(stdout);
}

PdfReaderRequestMetrics& PdfReaderServerTestClient::metrics()
{
    return m_metrics;
}

PdfReaderCoreAccountSnapshot PdfReaderServerTestClient::snapshot() const
{
    if (!m_metrics.valid())
    {
        throw std::runtime_error("request observer duplicate, overflow or invalid sample");
    }
    PdfReaderCoreAccountSnapshot value = {};
    value.m_structSize = sizeof(value);
    if (pdfReaderAccountSnapshot(m_handle, &value) != 0)
    {
        throw std::runtime_error("snapshot failed");
    }
    return value;
}

PdfReaderCoreAccountSnapshot PdfReaderServerTestClient::wait(
    const std::function<bool(const PdfReaderCoreAccountSnapshot&)>& predicate, uint32_t timeout)
{
    const auto started = std::chrono::steady_clock::now();
    do
    {
        const PdfReaderCoreAccountSnapshot value = snapshot();
        if (predicate(value))
        {
            return value;
        }
        CSystem::sleepPrecise(2);
    } while (std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count() <
             timeout);
    throw std::runtime_error("account observable completion timed out");
}

PdfReaderCoreAccountSnapshot PdfReaderServerTestClient::operation(uint32_t action, const std::string& login,
                                                                  const std::string& password,
                                                                  const std::string& answer)
{
    const uint64_t revision = snapshot().m_revision;
    if (pdfReaderAccountSubmit(m_handle, action, login.c_str(), password.c_str(), answer.c_str()) != 0)
    {
        throw std::runtime_error("account command was not admitted");
    }
    const PdfReaderCoreAccountSnapshot value = wait([revision](const PdfReaderCoreAccountSnapshot& state)
                                                    { return state.m_revision > revision && !state.m_busy; });
    if (value.m_result != 0)
    {
        throw std::runtime_error("account operation failed code=" + std::to_string(value.m_result));
    }
    return value;
}