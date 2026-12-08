#include "BatchPrinterRequestMetrics.h"
#include <algorithm>
#include <map>
#include <sstream>

BatchPrinterRequestMetrics::BatchPrinterRequestMetrics() : m_failed(false)
{
    m_samples.reserve(4096);
}

void BatchPrinterRequestMetrics::observe(void* context, const BatchPrinterCoreAccountRequestMetric* metric)
{
    BatchPrinterRequestMetrics* self = static_cast<BatchPrinterRequestMetrics*>(context);
    if (!self)
    {
        return;
    }
    try
    {
        std::lock_guard<std::mutex> lock(self->m_mutex);
        const std::thread::id current = std::this_thread::get_id();
        if (self->m_samples.empty())
        {
            self->m_observerThread = current;
        }
        if (self->m_observerThread != current || !metric || metric->m_structSize != sizeof(*metric) || metric->m_requestId == 0 ||
            self->m_samples.size() >= 4096 ||
            !self->m_seen.insert(std::make_pair(metric->m_generation, metric->m_requestId)).second)
        {
            self->m_failed.store(true);
            return;
        }
        self->m_samples.push_back(*metric);
    }
    catch (...)
    {
        self->m_failed.store(true);
    }
}

bool BatchPrinterRequestMetrics::succeeded(uint32_t operation)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const auto& sample : m_samples)
    {
        if (!m_failed.load() && sample.m_operation == operation && sample.m_result == 0 &&
            sample.m_transportStatus == 0)
        {
            return true;
        }
    }
    return false;
}

std::thread::id BatchPrinterRequestMetrics::observerThread()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_observerThread;
}

bool BatchPrinterRequestMetrics::valid() const
{
    return !m_failed.load();
}

std::string BatchPrinterRequestMetrics::report()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::ostringstream output;
    output << "BATCHPRINTER_METRICS," << (m_failed.load() ? "FAILED" : "OK") << "," << m_samples.size() << "\n";
    std::map<uint32_t, std::vector<uint64_t>> grouped;
    std::map<uint32_t, uint32_t> successes;
    output << "BATCHPRINTER_REQUEST,generation,id,operation,transport,result,elapsed_us\n";
    for (const auto& sample : m_samples)
    {
        output << "BATCHPRINTER_REQUEST," << sample.m_generation << "," << sample.m_requestId << ","
               << sample.m_operation << "," << sample.m_transportStatus << "," << sample.m_result << ","
               << sample.m_elapsedUs << "\n";
        grouped[sample.m_operation].push_back(sample.m_elapsedUs);
        if (sample.m_result == 0 && sample.m_transportStatus == 0)
        {
            ++successes[sample.m_operation];
        }
    }
    output << "BATCHPRINTER_LATENCY,operation,count,success,failed,p50_us,p95_us,p99_us,max_us\n";
    for (auto& item : grouped)
    {
        std::vector<uint64_t>& values = item.second;
        std::sort(values.begin(), values.end());
        const size_t count = values.size();
        output << "BATCHPRINTER_LATENCY," << item.first << "," << count << "," << successes[item.first] << ","
               << count - successes[item.first] << "," << values[(count * 50 + 99) / 100 - 1] << ","
               << values[(count * 95 + 99) / 100 - 1] << "," << values[(count * 99 + 99) / 100 - 1]
               << "," << values.back() << "\n";
    }
    return output.str();
}