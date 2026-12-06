#include "AccountNetworkMetrics.h"
#include "AccountNetworkFixture.h"
#include "Config.h"
#include <algorithm>
#include <sstream>

AccountNetworkMetric::AccountNetworkMetric() :
m_issued(0), m_completed(0), m_success(0), m_windowSuccess(0), m_businessRejected(0), m_busy(0),
m_failed(0), m_timeout(0), m_cancelled(0), m_maximum(0), m_latency(10001, 0)
{
}

AccountNetworkMetrics::AccountNetworkMetrics() :
m_begin(0), m_end(0)
{
}

void AccountNetworkMetrics::window(uint64_t start, uint64_t finish)
{
    m_begin = start;
    m_end = finish;
}

void AccountNetworkMetrics::issued(uint32_t product, uint32_t operation)
{
    ++m_values[static_cast<uint64_t>(product) << 32 | operation].m_issued;
}

void AccountNetworkMetrics::completed(uint32_t product, const AccountNetworkRequest& request)
{
    AccountNetworkMetric& metric = m_values[static_cast<uint64_t>(product) << 32 | request.m_operation];
    ++metric.m_completed;
    const uint64_t elapsed = request.m_finished - request.m_started;
    metric.m_maximum = (std::max)(metric.m_maximum, elapsed);
    ++metric.m_latency[static_cast<size_t>((std::min<uint64_t>)(elapsed, 10000))];
    if (request.m_result == ACCOUNT_BUSY || request.m_transport == NI_RPC_BUSY || request.m_submission == NI_LIMIT_EXCEEDED)
    {
        ++metric.m_busy;
    }
    else if (request.m_transport == NI_RPC_TIMEOUT)
    {
        ++metric.m_timeout;
    }
    else if (request.m_transport == NI_RPC_CANCELLED)
    {
        ++metric.m_cancelled;
    }
    else if (request.m_transport != NI_RPC_SUCCESS)
    {
        ++metric.m_failed;
    }
    else if (request.m_result == ACCOUNT_OK)
    {
        ++metric.m_success;
        if (request.m_finished >= m_begin && request.m_finished <= m_end)
        {
            ++metric.m_windowSuccess;
        }
    }
    else
    {
        ++metric.m_businessRejected;
    }
}

uint64_t AccountNetworkMetrics::percentile(const AccountNetworkMetric& metric, uint32_t percent)
{
    if (metric.m_completed == 0 || percent == 0 || percent > 100)
    {
        return 0;
    }
    const uint64_t wanted = (metric.m_completed * percent + 99) / 100;
    uint64_t sum = 0;
    for (size_t index = 0; index < metric.m_latency.size(); ++index)
    {
        sum += metric.m_latency[index];
        if (sum >= wanted)
        {
            return index;
        }
    }
    return metric.m_maximum;
}

bool AccountNetworkMetrics::save(const std::string& path, uint64_t elapsedMs, uint64_t pendingPeak) const
{
    std::ostringstream output;
    output << "product,operation,issued,completed,success,business_rejected,busy,failed,timeout,cancelled,outstanding,window_ms,successful_rps,p50_ms,p95_ms,p99_ms,max_ms,client_inflight_peak,success_completed_in_window\n";
    for (const auto& entry : m_values)
    {
        const AccountNetworkMetric& value = entry.second;
        output << (entry.first >> 32) << ',' << static_cast<uint32_t>(entry.first) << ',' << value.m_issued << ',' <<
            value.m_completed << ',' << value.m_success << ',' << value.m_businessRejected << ',' << value.m_busy << ',' <<
            value.m_failed << ',' << value.m_timeout << ',' << value.m_cancelled << ',' << (value.m_issued - value.m_completed) << ',' <<
            elapsedMs << ',' << (elapsedMs ? value.m_windowSuccess * 1000.0 / elapsedMs : 0) << ',' << percentile(value, 50) << ',' <<
            percentile(value, 95) << ',' << percentile(value, 99) << ',' << value.m_maximum << ',' << pendingPeak << ',' << value.m_windowSuccess << '\n';
    }
    return AccountNetworkFixture::write(path, output.str());
}

bool AccountNetworkMetrics::validate(uint64_t elapsedMs, bool allowRejected, std::string& error, uint32_t clients) const
{
    uint64_t total = 0;
    uint64_t successful = 0;
    bool queriesOnly = true;
    if (elapsedMs == 0 || m_values.empty())
    {
        error = "empty performance window";
        return false;
    }
    for (const auto& entry : m_values)
    {
        const AccountNetworkMetric& value = entry.second;
        total += value.m_completed;
        successful += value.m_windowSuccess;
        queriesOnly = queriesOnly && static_cast<uint32_t>(entry.first) == ACCOUNT_QUERY_STATE;
        if (value.m_issued != value.m_completed || value.m_completed != value.m_success + value.m_businessRejected +
            value.m_busy + value.m_failed + value.m_timeout + value.m_cancelled || value.m_failed != 0 ||
            (!allowRejected && (value.m_businessRejected != 0 || value.m_busy != 0 || value.m_timeout != 0 || value.m_cancelled != 0)))
        {
            error = "request ledger mismatch or unexpected error/rejection";
            return false;
        }
        if (!allowRejected && ((g_config.m_maxP95Ms && percentile(value, 95) > g_config.m_maxP95Ms) ||
            (g_config.m_maxP99Ms && percentile(value, 99) > g_config.m_maxP99Ms)))
        {
            error = "predeclared response latency target missed";
            return false;
        }
    }
    if (total == 0 || (!allowRejected && queriesOnly && g_config.m_minQueryRps > 0 &&
        successful * 1000.0 / elapsedMs < g_config.m_minQueryRps * (std::min)(clients, 8u)))
    {
        error = "no completed workload or predeclared useful throughput target missed";
        return false;
    }
    return true;
}

const std::map<uint64_t, AccountNetworkMetric>& AccountNetworkMetrics::values() const
{
    return m_values;
}