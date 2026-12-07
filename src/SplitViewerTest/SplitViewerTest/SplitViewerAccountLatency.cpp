#include "SplitViewerAccountLatency.h"
#include "SplitViewerAccountTestConfig.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "NetInterface/NetInterfaceTypes.h"
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <algorithm>
#include <iterator>
#include <map>
#include <set>

SplitViewerAccountLatency::SplitViewerAccountLatency() :
m_failed(false)
{
}

SplitViewerAccountLatency& SplitViewerAccountLatency::instance()
{
    static SplitViewerAccountLatency value;
    return value;
}

void SplitViewerAccountLatency::begin(SplitViewerCoreAccountConfig& config)
{
    const std::lock_guard<std::mutex> lock(m_mutex);
    m_records.clear();
    m_failed = false;
    config.m_observerContext = this;
    config.m_requestFinished = finished;
}

void SplitViewerAccountLatency::finished(void* context, uint64_t generation, uint64_t request,
    uint32_t operation, uint32_t transport, int32_t result, uint64_t elapsedMs)
{
    auto* recorder = static_cast<SplitViewerAccountLatency*>(context);
    const std::lock_guard<std::mutex> lock(recorder->m_mutex);
    try
    {
        if (recorder->m_records.size() >= g_accountTestConfig.m_maxLatencyRecords)
        {
            recorder->m_failed = true;
            return;
        }
        const Record record = {generation, request, operation, transport, result, elapsedMs};
        recorder->m_records.push_back(record);
    }
    catch (...)
    {
        recorder->m_failed = true;
    }
}

bool SplitViewerAccountLatency::write(const QString& directory, bool complete)
{
    std::vector<Record> records;
    bool failed = false;
    {
        const std::lock_guard<std::mutex> lock(m_mutex);
        records = m_records;
        failed = m_failed;
    }
    QFile detail(QDir(directory).filePath(QStringLiteral("account-latency.csv")));
    QFile summary(QDir(directory).filePath(QStringLiteral("account-latency-summary.csv")));
    if (!detail.open(QIODevice::WriteOnly | QIODevice::Text) || !summary.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        return false;
    }
    QTextStream rows(&detail);
    QTextStream totals(&summary);
    rows << "product,generation,request,operation,transport,account_result,elapsed_ms,complete\n";
    totals << "product,operation,status,count,effective_success,p50_ms,p95_ms,p99_ms,max_ms\n";
    std::map<uint32_t, std::vector<uint64_t>> samples;
    std::map<uint32_t, uint32_t> successes;
    std::set<std::pair<uint64_t, uint64_t>> identities;
    for (const Record& record : records)
    {
        rows << 102 << ',' << record.m_generation << ',' << record.m_request << ',' << record.m_operation << ','
             << record.m_transport << ',' << record.m_result << ',' << record.m_elapsedMs << ',' << complete << '\n';
        if (record.m_request != 0 && !identities.insert(std::make_pair(record.m_generation, record.m_request)).second)
        {
            failed = true;
        }
        samples[record.m_operation].push_back(record.m_elapsedMs);
        if (record.m_transport == NI_RPC_SUCCESS && record.m_result == ACCOUNT_OK)
        {
            ++successes[record.m_operation];
        }
    }
    const uint32_t required[] = {ACCOUNT_REGISTER_PASSWORD, ACCOUNT_LOGIN_PASSWORD, ACCOUNT_QUERY_STATE,
        ACCOUNT_LOGOUT, ACCOUNT_REFRESH_SESSION, ACCOUNT_CREATE_MATH_ORDER, ACCOUNT_REFRESH_QUESTION,
        ACCOUNT_ANSWER_QUESTION, ACCOUNT_QUERY_ORDER, ACCOUNT_CANCEL_ORDER, ACCOUNT_QUERY_CHANNELS};
    for (uint32_t operation = ACCOUNT_REGISTER_PASSWORD; operation <= ACCOUNT_RESET_PASSWORD; ++operation)
    {
        if (operation == ACCOUNT_EVENT_SESSION_REPLACED)
        {
            continue;
        }
        auto& times = samples[operation];
        if (times.empty())
        {
            totals << "102," << operation << ",NOT_RUN,0,0,,,,\n";
            if (std::find(std::begin(required), std::end(required), operation) != std::end(required))
            {
                failed = true;
            }
            continue;
        }
        std::sort(times.begin(), times.end());
        if (std::find(std::begin(required), std::end(required), operation) != std::end(required) &&
            (successes[operation] != times.size() || times.back() > 10000))
        {
            failed = true;
        }
        totals << "102," << operation << ",MEASURED," << times.size() << ',' << successes[operation] << ','
               << times[(times.size() * 50 + 99) / 100 - 1] << ',' << times[(times.size() * 95 + 99) / 100 - 1]
               << ',' << times[(times.size() * 99 + 99) / 100 - 1] << ',' << times.back() << '\n';
    }
    rows.flush();
    totals.flush();
    const bool written = detail.flush() && summary.flush() && detail.error() == QFile::NoError &&
        summary.error() == QFile::NoError && rows.status() == QTextStream::Ok && totals.status() == QTextStream::Ok;
    return written && complete && !failed;
}
