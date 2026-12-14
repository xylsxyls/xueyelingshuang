#include "LockFreeMapProgressTest.h"
#include "LockFreeMapBenchmarkClock.h"
#include "LockFreeMapTestThread.h"
#ifdef LOCK_FREE_MAP_BENCHMARK_PROGRESS
#include "LockFreeMapBenchmark.h"
#endif
#include <algorithm>
#include <chrono>
#include <atomic>
#include <thread>

LockFreeMapProgressKey::LockFreeMapProgressKey(int value, std::function<void()>* compare) :
m_value(value),
m_compare(compare)
{

}

bool LockFreeMapProgressKey::operator<(const LockFreeMapProgressKey& other) const
{
    std::function<void()>* function = m_compare != nullptr ? m_compare : other.m_compare;
    if (function != nullptr)
    {
        (*function)();
    }
    return m_value < other.m_value;
}

unsigned LockFreeMapProgressTest::queryChurn(std::ostream& report)
{
    LockFreeMap<LockFreeMapProgressKey, int> map;
    if (!map.set(LockFreeMapProgressKey(5), 7))
    {
        return 0;
    }
    unsigned changes = 0, errors = 0, maximum = 0;
    // 比较器排序仍只由整数决定；每次比较通过另一个独立调用改变无关键
    /** 至多32次修改无关键，统计精确查询中的结构变化和错误
    */
    std::function<void()> change = [&map, &changes, &errors]()
    {
        if (changes < 32)
        {
            ++changes;
            errors += map.set(LockFreeMapProgressKey(100), 9) && map.erase(LockFreeMapProgressKey(100)) ? 0 : 1;
        }
    };
    const LockFreeMapProgressKey query(5, &change);
    int value = 0;
    LockFreeMapToken token;
    LockFreeMapToken prior;
    if (map.lockFreeMapGet(LockFreeMapProgressKey(5), value, prior) != LOCK_FREE_MAP_OK ||
        value != 7 || !prior.m_identity || prior.m_version == 0)
    {
        return 0;
    }
    value = -1;
    if (map.lockFreeMapGet(query, value, token) != LOCK_FREE_MAP_OK || value != 7 || changes == 0 ||
        token.m_identity != prior.m_identity || token.m_version != prior.m_version)
    {
        return 0;
    }
    maximum = changes;
    report << "query_churn,get," << changes << '\n';
    changes = 0;
    unsigned calls = 0;
    value = -1;
    // 回调只读取本次借用值，不执行额外结构修改
    /** 复制当前借用值到局部输出并统计调用次数
    @param [in] borrowed 本次输入值；引用仅在当前回调期间借用，不向外保存
    */
    const LockFreeMapStatus status = map.lockFreeMapVisit(query, [&value, &calls](const int& borrowed)
    {
        value = borrowed;
        ++calls;
    });
    report << "query_churn,visit," << changes << '\n';
    return errors == 0 && status == LOCK_FREE_MAP_OK && value == 7 && calls == 1 && changes != 0 ?
        (std::max)(maximum, changes) : 0;
}

LockFreeMapProgressWorker::LockFreeMapProgressWorker() :
m_attempts(0),
m_successes(0),
m_windowCalls(0),
m_windowSuccesses(0),
m_transient(0),
m_errors(0),
m_maxGap(0),
m_firstCall(UINT64_MAX),
m_cpuStart(UINT64_MAX),
m_cpuEnd(UINT64_MAX),
m_cpuTime(UINT64_MAX),
m_lastDuration(0),
m_lastSuccess(0),
m_finish(0),
m_lastRead(0)
{
    std::fill(m_seen, m_seen + 4, UINT64_C(0));
    std::fill(m_erased, m_erased + 128, UINT64_C(0));
    std::fill(m_statuses, m_statuses + LOCK_FREE_MAP_SYSTEM_ERROR + 1, UINT64_C(0));
}

bool LockFreeMapProgressWorker::observe(uint64_t value)
{
    const unsigned writer = static_cast<unsigned>(value & 15);
    const uint64_t sequence = value >> 4;
    if (writer >= 4 || sequence == 0 || sequence < m_seen[writer] ||
        (sequence == m_seen[writer] && value != m_lastRead))
    {
        return false;
    }
    m_seen[writer] = sequence;
    m_lastRead = value;
    return true;
}

void LockFreeMapProgressWorker::recordStatus(LockFreeMapStatus status)
{
    if (status >= LOCK_FREE_MAP_OK && status <= LOCK_FREE_MAP_SYSTEM_ERROR)
    {
        ++m_statuses[status];
    }
    else
    {
        ++m_errors;
    }
}

bool LockFreeMapProgressTest::attempt(LockFreeMap<int, uint64_t>& map, LockFreeMapProgressWorker& worker, unsigned mode, unsigned id)
{
    const bool erasePipeline = mode == 7 || mode == 11;
    const bool pipeline = mode == 4 || mode == 5 || erasePipeline;
    const bool producer = mode < 2 || (mode != 9 && id < 4);
    const int key = pipeline ? static_cast<int>((worker.m_attempts * 17 + id * 31) % 128) : 0;
    ++worker.m_attempts;
    LockFreeMapStatus status = LOCK_FREE_MAP_OK;
    // 读者场景的合法值包含零，成功但未写输出也必须被检测到。
    uint64_t value = UINT64_MAX;
    LockFreeMapToken token;
    bool conditional = false;
    if (mode == 10)
    {
        status = map.lockFreeMapGet(0, value, token);
        if (status == LOCK_FREE_MAP_OK)
        {
            if (!token.m_identity || token.m_version == 0 || value == UINT64_MAX)
            {
                ++worker.m_errors;
                return false;
            }
            conditional = true;
            status = map.lockFreeMapUpdate(0, token, value + 1);
        }
        worker.recordStatus(status);
        if (conditional && status == LOCK_FREE_MAP_COMMITTED)
        {
            return true;
        }
        if (conditional && status == LOCK_FREE_MAP_CONFLICT)
        {
            ++worker.m_transient;
        }
        else
        {
            ++worker.m_errors;
        }
        return false;
    }
    if (mode == 8)
    {
        // 每个线程反复删除并恢复自己的键，只竞争公共索引；同类线程都须取得进展
        if (!map.erase(static_cast<int>(id)))
        {
            ++worker.m_errors;
            return false;
        }
        const uint64_t next = ((worker.m_successes + 1) << 4) | id;
        if (!map.insert(static_cast<int>(id), next))
        {
            ++worker.m_errors;
            return false;
        }
        return true;
    }
    if (pipeline)
    {
        int actualKey = key;
        if (producer)
        {
            // 每次尝试分配不同编号；被拒绝候选不能在以后重试时成为合法提交。
            if (worker.m_attempts >= (UINT64_C(1) << 40))
            {
                ++worker.m_errors;
                return false;
            }
            const uint64_t candidate = (static_cast<uint64_t>(id + 1) << 48) |
                (static_cast<uint64_t>(key) << 40) | worker.m_attempts;
            status = map.lockFreeMapGetOrInsert(key, candidate, value, token);
            worker.recordStatus(status);
            if (status == LOCK_FREE_MAP_COMMITTED || status == LOCK_FREE_MAP_EXISTS)
            {
                const uint64_t writer = value >> 48;
                if (!token.m_identity || token.m_version == 0 || writer == 0 || writer > 4 ||
                    static_cast<int>((value >> 40) & 255) != key || (value & ((UINT64_C(1) << 40) - 1)) == 0)
                {
                    ++worker.m_errors;
                }
            }
            if (status == LOCK_FREE_MAP_COMMITTED)
            {
                if (value != candidate)
                {
                    ++worker.m_errors;
                }
                worker.m_items.push_back(candidate);
                return true;
            }
            if (status == LOCK_FREE_MAP_EXISTS)
            {
                if ((value >> 48) == id + 1 && (value & ((UINT64_C(1) << 40) - 1)) >= worker.m_attempts)
                {
                    ++worker.m_errors;
                }
                worker.m_observed.push_back(value);
            }
        }
        else
        {
            if (erasePipeline)
            {
                // 同样的键序列分别观察便捷接口和状态接口，后者仅允许成功或缺失。
                bool erased = false;
                if (mode == 7)
                {
                    erased = map.erase(key);
                }
                else
                {
                    status = map.tryErase(key, true, false);
                    worker.recordStatus(status);
                    erased = status == LOCK_FREE_MAP_COMMITTED;
                    if (!erased && status != LOCK_FREE_MAP_NOT_FOUND)
                    {
                        ++worker.m_errors;
                        return false;
                    }
                }
                if (erased)
                {
                    ++worker.m_erased[key];
                    return true;
                }
                ++worker.m_transient;
                return false;
            }
            if (mode == 4)
            {
                status = map.lockFreeMapExtract(key, value);
            }
            else
            {
                int highest = -1;
                uint64_t previous = 0;
                status = map.lockFreeMapLast(highest, previous, token);
                if (status == LOCK_FREE_MAP_OK)
                {
                    // 即使随后条件提取冲突，成功查询给出的键、值和凭据仍必须有效。
                    if (!token.m_identity || token.m_version == 0 || highest < 0 || highest >= 128 ||
                        (previous >> 48) < 1 || (previous >> 48) > 4 || static_cast<int>((previous >> 40) & 255) != highest ||
                        (previous & UINT64_C(0xffffffffff)) == 0) { ++worker.m_errors; }
                    worker.m_observed.push_back(previous);
                    conditional = true;
                    actualKey = -1;
                    status = map.lockFreeMapExtractLast(token, actualKey, value);
                    if (status == LOCK_FREE_MAP_COMMITTED && (highest != actualKey || previous != value))
                    {
                        ++worker.m_errors;
                    }
                }
            }
            worker.recordStatus(status);
            if (status == LOCK_FREE_MAP_COMMITTED)
            {
                if ((mode == 5 && !conditional) || (value >> 48) < 1 || (value >> 48) > 4 ||
                    static_cast<int>((value >> 40) & 255) != actualKey || (value & UINT64_C(0xffffffffff)) == 0)
                {
                    ++worker.m_errors;
                }
                worker.m_items.push_back(value);
                return true;
            }
        }
    }
    else if (producer)
    {
        // 高位为该线程提交序号，低四位为写者编号，提交值不会与初值混淆。
        const uint64_t candidate = ((worker.m_successes + 1) << 4) | id;
        if (mode == 1)
        {
            if (map.set(0, candidate))
            {
                return true;
            }
            // 该场景已为所有写者预留容量，布尔覆盖失败也必须报告
            ++worker.m_errors;
            return false;
        }
        status = map.lockFreeMapSet(0, candidate);
        worker.recordStatus(status);
        if (status == LOCK_FREE_MAP_COMMITTED)
        {
            return true;
        }
    }
    else
    {
        if (mode == 3)
        {
            unsigned callbacks = 0;
            // 参数只在借用期间有效；输出到线程私有变量并核对每次调用至多回调一次
            /** 复制借用值并累计当前操作的回调次数，供独立判定
            @param [in] borrowed 本次输入值；引用仅在当前回调期间借用，不向外保存
            */
            status = map.lockFreeMapVisit(0, [&value, &callbacks](const uint64_t& borrowed)
            {
                value = borrowed;
                ++callbacks;
            });
            if (callbacks != (status == LOCK_FREE_MAP_OK ? 1U : 0U))
            {
                ++worker.m_errors;
            }
        }
        else
        {
            status = map.lockFreeMapGet(0, value, token);
        }
        worker.recordStatus(status);
        if (status == LOCK_FREE_MAP_OK)
        {
            if (mode != 3 && (!token.m_identity || token.m_version == 0))
            {
                ++worker.m_errors;
            }
            if (value == 0 || value == 15)
            {
                // 纯读取的初值为零，混合读的初值为标记15，接纳过其他写入后不能再读到初值。
                if (value != (mode == 9 ? 0U : 15U) ||
                    worker.m_lastRead != 0)
                {
                    ++worker.m_errors;
                }
            }
            else if (mode == 9 || !worker.observe(value))
            {
                ++worker.m_errors;
            }
            return true;
        }
    }
    // 只有双记录场景刻意制造记录耗尽，其他场景的资源错误不能冒充正常推进
    if ((mode == 6 && status == LOCK_FREE_MAP_RECORD_LIMIT) ||
        (conditional && status == LOCK_FREE_MAP_CONFLICT) ||
        (pipeline && producer && status == LOCK_FREE_MAP_EXISTS) ||
        (pipeline && !producer && !conditional && status == LOCK_FREE_MAP_NOT_FOUND))
    {
        ++worker.m_transient;
    }
    else
    {
        ++worker.m_errors;
    }
    return false;
}

int LockFreeMapProgressTest::scenario(std::ostream& report, unsigned mode, unsigned milliseconds)
{
    static const char* const kNames[] = { "same_key_set", "same_key_legacy_set", "mixed_get", "mixed_visit", "pipeline_128", "priority_128", "record_limit_2", "pipeline_erase", "erase_restore", "readers_only", "conditional_update", "pipeline_erase_status" };
    const unsigned workers = 8;
    LockFreeMap<int, uint64_t> map(false);
    LockFreeMapConfig config;
    config.nodes.initialCapacity = 256;
    config.values.initialCapacity = 512;
    config.nodes.maximumCapacity = 4096;
    config.values.maximumCapacity = 4096;
    if (mode == 6)
    {
        config.operationRecordLimit = 2;
    }
    const LockFreeMapStatus configured = map.lockFreeMapConfigure(config);
    if (configured != LOCK_FREE_MAP_OK)
    {
        report << "progress_startup," << kNames[mode] << ",configure," << configured << ",FAIL\n";
        return 1;
    }
    const bool erasePipeline = mode == 7 || mode == 11;
    const bool pipeline = mode == 4 || mode == 5 || erasePipeline;
    if (!pipeline && !map.set(0, 0))
    {
        report << "progress_startup," << kNames[mode] << ",initial_set,0,FAIL\n";
        return 1;
    }
    // 启动读者前覆盖初始零值。标记的低四位不会与任一写者编号相同。
    if ((mode == 2 || mode == 3 || mode == 6) && !map.set(0, 15))
    {
        report << "progress_startup," << kNames[mode] << ",marker_set,15,FAIL\n";
        return 1;
    }
    if (mode == 8)
    {
        for (unsigned id = 1; id < workers; ++id)
        {
            if (!map.set(static_cast<int>(id), static_cast<uint64_t>(id)))
            {
                report << "progress_startup," << kNames[mode] << ",initial_set," << id << ",FAIL\n";
                return 1;
            }
        }
    }
    LockFreeMapProgressWorker results[workers];
    const size_t reserve = milliseconds <= 200 ? 65536 : 1000000;
    if (pipeline)
    {
        for (unsigned id = 0; id < workers; ++id)
        {
            // 预留空间只用于减少窗口内分配，长窗口超过预留量后仍按需记录，不能把容量当作操作上限。
            if (!erasePipeline || id < 4)
            {
                results[id].m_items.reserve(reserve);
            }
            if (id < 4 || mode == 5)
            {
                results[id].m_observed.reserve(reserve);
            }
        }
    }
    std::atomic<unsigned> arrived(0), ready(0), readersDone(0), finalTurn(0);
    uint64_t finalRead[workers] = {};
    std::atomic<bool> published(false);
    std::atomic<bool> start(false);
    uint64_t begin = 0, deadline = 0;
    std::vector<LockFreeMapTestThread> threads;
    threads.reserve(workers);
    LockFreeMapTestThreadGroup cleanup(threads, &start);
    for (unsigned id = 0; id < workers; ++id)
    {
        // 共同起跑；不以固定成功次数结束，防止快线程退出后掩盖慢线程长期失败
        /** 共同起跑后持续执行本线程负载，记录进展与内容直到截止时间
        */
        threads.emplace_back([&map, &results, &arrived, &ready, &start, &begin, &deadline, mode, id, workers,
            &readersDone, &finalTurn, &finalRead, &published]()
        {
#ifdef LOCK_FREE_MAP_BENCHMARK_PROGRESS
            // 只在独立性能入口显式选择时固定位置，失败仍打开起跑门并作为测试错误报告。
            if (!LockFreeMapBenchmark::placeWorker(id))
            {
                ++results[id].m_errors;
            }
#endif
            arrived.fetch_add(1);
            // 起跑前先让已到达线程短暂休眠，避免它们持续占用处理器而妨碍新线程进入。
            // 全部到达后再进入就绪门；计时从全部线程就绪之后开始，成功条件和时窗不变。
            while (arrived.load() != workers && !start.load())
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            ready.fetch_add(1);
            while (!start.load())
            {
                std::this_thread::yield();
            }
            if (deadline == 0)
            {
                return;
            }
            LockFreeMapProgressWorker& result = results[id];
            result.m_lastSuccess = begin;
            const uint64_t sampleStart = LockFreeMapBenchmarkClock::nanoseconds();
            if (sampleStart < begin)
            {
                ++result.m_errors;
                return;
            }
            result.m_cpuStart = sampleStart - begin;
            const uint64_t cpuBegin = LockFreeMapBenchmarkClock::cpuNanoseconds();
            uint64_t now = sampleStart;
            const bool mixed = mode == 2 || mode == 3 || mode == 6;
            bool requirePublished = false;
            while (now < deadline && result.m_errors == 0)
            {
                if (mixed && id >= 4 && !requirePublished)
                {
                    // 只要求在已观察到写者成功之后发起的读取看见真实提交。
                    requirePublished = published.load(std::memory_order_acquire);
                }
                const uint64_t first = LockFreeMapBenchmarkClock::nanoseconds();
                if (first < now)
                {
                    ++result.m_errors;
                    return;
                }
                if (first >= deadline)
                {
                    break;
                }
                const bool success = attempt(map, result, mode, id);
                now = LockFreeMapBenchmarkClock::nanoseconds();
                if (now < first)
                {
                    ++result.m_errors;
                    return;
                }
                if (result.m_firstCall == UINT64_MAX)
                {
                    result.m_firstCall = first - begin;
                }
                result.m_lastDuration = now - first;
                if (mixed && success)
                {
                    if (id < 4 && result.m_successes == 0)
                    {
                        published.store(true, std::memory_order_release);
                    }
                    else if (requirePublished && result.m_lastRead == 0)
                    {
                        ++result.m_errors;
                    }
                }
                // 截止点之后返回的调用仍参与最终内容核对，不补入观察窗口。
                if (now < deadline)
                {
                    ++result.m_windowCalls;
                    if (success)
                    {
                        ++result.m_windowSuccesses;
                    }
                }
                if (success)
                {
                    ++result.m_successes;
                    result.m_maxGap = (std::max)(result.m_maxGap, now - result.m_lastSuccess);
                    result.m_lastSuccess = now;
                }
            }
            result.m_finish = result.m_attempts ? now : begin;
            result.m_cpuTime = LockFreeMapBenchmarkClock::cpuElapsed(cpuBegin);
            const uint64_t sampleEnd = LockFreeMapBenchmarkClock::nanoseconds();
            if (sampleEnd < now)
            {
                ++result.m_errors;
                return;
            }
            result.m_cpuEnd = sampleEnd - begin;
            // 线程在两轮之间被切走时，末次返回可早于截止点，间隔仍计至截止。
            result.m_maxGap = (std::max)(result.m_maxGap, (std::max)(deadline, result.m_finish) - result.m_lastSuccess);
            if ((mode == 2 || mode == 3 || mode == 6) && id >= 4)
            {
                // 全部读者退出计时区并且主线程汇合四名写者后逐个复读，避免双记录场景互相争用。
                readersDone.fetch_add(1);
                while (readersDone.load() != workers - 4 || finalTurn.load() != id)
                {
                    const uint64_t current = LockFreeMapBenchmarkClock::nanoseconds();
                    if (current < sampleEnd || current - sampleEnd >= UINT64_C(10000000000))
                    {
                        ++result.m_errors;
                        return;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                LockFreeMapProgressWorker check;
                if (!attempt(map, check, mode, id) || check.m_errors != 0 || !result.observe(check.m_lastRead))
                {
                    ++result.m_errors;
                }
                finalRead[id] = check.m_lastRead;
            }
        });
    }
    const uint64_t startup = LockFreeMapBenchmarkClock::nanoseconds();
    if (startup == 0)
    {
        report << "progress_startup," << kNames[mode] << ",startup_clock,0,FAIL\n";
        return 1;
    }
    while (ready.load() != workers)
    {
        const uint64_t now = LockFreeMapBenchmarkClock::nanoseconds();
        if (now < startup || now - startup >= UINT64_C(5000000000))
        {
            // 起跑前失败也保留具体原因；清理守卫打开起跑门，工作线程看到零截止时间后退出。
            report << "progress_startup," << kNames[mode] << ",ready_timeout," << ready.load() << ',' << workers << ",arrived=" << arrived.load() << ",FAIL\n";
            return 1;
        }
        std::this_thread::yield();
    }
    begin = LockFreeMapBenchmarkClock::nanoseconds();
    if (begin < startup || begin - startup >= UINT64_C(5000000000))
    {
        report << "progress_startup," << kNames[mode] << ",start_window," << begin << ',' << startup << ",FAIL\n";
        return 1;
    }
    deadline = begin + static_cast<uint64_t>(milliseconds) * 1000000;
    start.store(true);
    int errors = 0;
    for (unsigned id = 0; id < workers; ++id)
    {
        if (id >= 4 && (mode == 2 || mode == 3 || mode == 6))
        {
            finalTurn.store(id);
        }
        const bool joined = threads[id].join();
        if (!joined)
        {
            ++errors;
            report << "progress_check," << kNames[mode] << ",join," << id << ",FAIL\n";
        }
    }
    uint64_t finish = deadline;
    for (unsigned id = 0; id < workers; ++id)
    {
        finish = (std::max)(finish, results[id].m_finish);
    }
    std::vector<uint64_t> produced, consumed;
    uint64_t windowProduced = 0, windowConsumed = 0, completedConsumption = 0;
    for (unsigned id = 0; id < workers; ++id)
    {
        LockFreeMapProgressWorker& result = results[id];
        const bool producer = mode < 2 || (mode != 9 && id < 4);
        // 独立键删除重插、覆盖及稳定读一直有可执行工作，要求逐线程成功
        // 混合流水线可能在整个调度窗口中只遇到空键或已存在，不能把正常返回误判成内部饥饿
        errors += result.m_errors != 0 || result.m_windowCalls == 0 || (!pipeline && result.m_windowSuccesses == 0) ? 1 : 0;
        if (pipeline)
        {
            (producer ? windowProduced : windowConsumed) += result.m_windowSuccesses;
            if (!producer)
            {
                completedConsumption += result.m_successes;
            }
        }
        report << "progress_timing," << kNames[mode] << ',' << id << ',' << result.m_firstCall << ','
            << (result.m_finish >= begin && result.m_attempts ? result.m_finish - begin : UINT64_MAX) << ','
            << result.m_lastDuration << ',' << result.m_cpuTime << '\n';
        report << "progress_cpu_bounds," << kNames[mode] << ',' << id << ',' << result.m_cpuStart << ',' << result.m_cpuEnd << '\n';
        report << "progress_window," << kNames[mode] << ',' << id << ',' << result.m_windowCalls << ',' << result.m_windowSuccesses << '\n';
        const char* const role = mode == 10 ? "conditional_update" : mode == 8 ? "erase_restore" : producer ? "producer" : pipeline ? "consumer" : "reader";
        report << "progress," << kNames[mode] << ',' << id << ',' << role << ','
            << result.m_attempts << ',' << result.m_successes << ',' << result.m_transient << ',' << result.m_errors << ','
            << result.m_maxGap << ',' << (finish - begin) << '\n';
        if (result.m_windowSuccesses == 0)
        {
            // 只归类实际观测，不能仅凭零成功判断线程调度或算法原因。
            const char* observed = result.m_attempts == 0 ? "NO_ATTEMPT" :
                result.m_windowCalls == 0 ? "NO_RETURN" : "NO_SUCCESS";
            report << "progress_diagnosis," << kNames[mode] << ',' << id << ',' << observed << '\n';
            report << "progress_zero_success," << kNames[mode] << ',' << id << ',' << result.m_attempts << '\n';
        }
        if (!producer && (mode == 2 || mode == 3 || mode == 6))
        {
            for (unsigned writer = 0; writer < 4; ++writer)
            {
                errors += result.m_seen[writer] <= results[writer].m_successes ? 0 : 1;
            }
        }
        if (mode == 1 || mode == 8 || (mode == 7 && !producer))
        {
            report << "progress_bool," << kNames[mode] << ',' << id << ',' << result.m_successes << ',' <<
                (result.m_attempts - result.m_successes) << '\n';
        }
        else
        {
            uint64_t counted = 0;
            for (unsigned status = 0; status <= LOCK_FREE_MAP_SYSTEM_ERROR; ++status)
            {
                counted += result.m_statuses[status];
                if (result.m_statuses[status] != 0)
                {
                    report << "progress_status," << kNames[mode] << ',' << id << ',' << status << ',' << result.m_statuses[status] << '\n';
                }
            }
            if (counted != result.m_attempts)
            {
                ++errors;
                report << "progress_check," << kNames[mode] << ",status_total," << id << ',' << counted << ',' << result.m_attempts << ",FAIL\n";
            }
        }
        if (pipeline)
        {
            std::vector<uint64_t>& target = producer ? produced : consumed;
            // 先记录窗口结束时的实际容量，再逐个转移并释放私有缓冲，避免校验时复制所有预留空间。
            report << "progress_buffers," << kNames[mode] << ',' << id << ',' << reserve << ','
                << result.m_items.size() << ',' << result.m_items.capacity() << ','
                << result.m_observed.size() << ',' << result.m_observed.capacity() << '\n';
            if (target.empty())
            {
                target.swap(result.m_items);
            }
            else
            {
                target.insert(target.end(), result.m_items.begin(), result.m_items.end());
            }
            std::vector<uint64_t>().swap(result.m_items);
        }
    }
    if (pipeline)
    {
        // 流水线整体必须完成真实接纳与消费，空转不能冒充吞吐
        errors += windowProduced != 0 && windowConsumed != 0 ? 0 : 1;
        const std::vector<std::pair<int, uint64_t>> remaining = map.toVector();
        errors += remaining.size() == map.size() && remaining.size() <= 128 ? 0 : 1;
        for (size_t index = 0; index < remaining.size(); ++index)
        {
            uint64_t actual = 0;
            const int key = remaining[index].first;
            errors += key >= 0 && key < 128 && (index == 0 || remaining[index - 1].first < key) &&
                map.get(key, actual) && actual == remaining[index].second ? 0 : 1;
            errors += static_cast<int>((remaining[index].second >> 40) & 255) == remaining[index].first ? 0 : 1;
            consumed.push_back(remaining[index].second);
        }
        std::sort(produced.begin(), produced.end());
        std::sort(consumed.begin(), consumed.end());
        // 每个生产者串行提交。相同生产者和键的更大序号已被接纳时，旧序号不可能仍是最终条目。
        for (size_t index = 0; index < remaining.size(); ++index)
        {
            const uint64_t value = remaining[index].second;
            const auto next = std::upper_bound(produced.begin(), produced.end(), value);
            if (next == produced.begin() || *(next - 1) != value ||
                (next != produced.end() && (*next >> 40) == (value >> 40)))
            {
                ++errors;
            }
        }
        // 已存在的结果允许反复观察，但每个编号都必须能追溯至真正接纳的候选。
        for (unsigned id = 0; id < (mode == 5 ? workers : 4U); ++id)
        {
            const std::vector<uint64_t>& observed = results[id].m_observed;
            if (id < 4 && observed.size() != results[id].m_statuses[LOCK_FREE_MAP_EXISTS])
            {
                ++errors;
            }
            for (size_t index = 0; index < observed.size(); ++index)
            {
                errors += std::binary_search(produced.begin(), produced.end(), observed[index]) ? 0 : 1;
            }
        }
        // 以下核对均在所有工作线程退出后进行，诊断输出不进入吞吐计时区。
        report << "progress_final_items," << kNames[mode] << ',' << produced.size() << ',' <<
            completedConsumption << ',' << remaining.size() << '\n';
        errors += produced.size() == completedConsumption + remaining.size() ? 0 : 1;
        if (erasePipeline)
        {
            uint64_t accepted[128] = {}, accounted[128] = {};
            for (size_t index = 0; index < produced.size(); ++index)
            {
                ++accepted[(produced[index] >> 40) & 127];
            }
            for (size_t index = 0; index < remaining.size(); ++index)
            {
                const int key = remaining[index].first;
                if (key < 0 || key >= 128)
                {
                    ++errors;
                    continue;
                }
                ++accounted[key];
            }
            uint64_t erased = 0;
            for (unsigned id = 4; id < workers; ++id)
            {
                erased += results[id].m_successes;
                for (unsigned key = 0; key < 128; ++key)
                {
                    accounted[key] += results[id].m_erased[key];
                }
            }
            errors += std::adjacent_find(consumed.begin(), consumed.end()) == consumed.end() ? 0 : 1;
            // erase 不输出条目编号，独立核对成功接纳数等于成功删除数加最终条目数
            const bool balanced = produced.size() == erased + remaining.size() &&
                std::equal(accepted, accepted + 128, accounted);
            errors += balanced ? 0 : 1;
            report << "progress_balance," << kNames[mode] << ',' << produced.size() << ',' << erased << ',' << remaining.size() << ',' << balanced << '\n';
            errors += std::adjacent_find(produced.begin(), produced.end()) == produced.end() ? 0 : 1;
        }
        else
        {
            const bool balanced = produced == consumed;
            const bool unique = std::adjacent_find(produced.begin(), produced.end()) == produced.end();
            errors += balanced && unique ? 0 : 1;
            report << "progress_balance," << kNames[mode] << ',' << balanced << ',' << unique << '\n';
        }
    }
    else if (mode == 10)
    {
        uint64_t expected = 0, value = 0;
        for (unsigned id = 0; id < workers; ++id)
        {
            expected += results[id].m_successes;
        }
        const size_t finalCount = map.size();
        const bool found = finalCount == 1 && map.get(0, value);
        errors += found && value == expected ? 0 : 1;
        report << "progress_final_value," << kNames[mode] << ',' << finalCount << ',' << found << ',' << value << ',' << expected << '\n';
    }
    else if (mode == 8)
    {
        errors += map.size() == workers ? 0 : 1;
        for (unsigned id = 0; id < workers; ++id)
        {
            uint64_t value = UINT64_MAX;
            const uint64_t expected = (results[id].m_successes << 4) | id;
            errors += map.get(static_cast<int>(id), value) && value == expected ? 0 : 1;
        }
    }
    else
    {
        uint64_t value = 99;
        const size_t finalCount = map.size();
        const bool found = finalCount == 1 && map.get(0, value);
        const unsigned writer = static_cast<unsigned>(value & 15);
        const bool valid = mode == 9 ? value == 0 : writer < (mode < 2 ? workers : 4U) &&
            (value >> 4) != 0 && (value >> 4) == results[writer].m_successes;
        errors += found && valid ? 0 : 1;
        // 所有生产者汇合后，再由独立线程执行同一读取路径，必须能看到真实的最终提交。
        if (valid && found && (mode == 2 || mode == 3 || mode == 6))
        {
            for (unsigned id = 4; id < workers; ++id)
            {
                errors += finalRead[id] == value ? 0 : 1;
            }
            LockFreeMapProgressWorker check;
            bool observed = false;
            /** 复用窗口内读取和载荷检查，记录读者是否看到指定写者的最后一次提交
            */
            LockFreeMapTestThread reader([&]()
            {
                observed = attempt(map, check, mode, 4) && check.m_errors == 0 &&
                    check.m_seen[writer] == results[writer].m_successes;
            });
            errors += reader.join() && observed ? 0 : 1;
        }
        report << "progress_final_value," << kNames[mode] << ',' << finalCount << ',' << found << ',' << value << '\n';
    }
    map.clearAndFreeMemory();
    const LockFreeMapStats stats = map.lockFreeMapStats();
    errors += stats.nodes.retained == 0 && stats.values.retained == 0 && stats.nodes.capacity == 0 && stats.values.capacity == 0 ? 0 : 1;
    report << "progress_final_resources," << kNames[mode] << ',' << stats.nodes.retained << ',' << stats.values.retained << ',' << stats.nodes.capacity << ',' << stats.values.capacity << '\n';
    return errors;
}

int LockFreeMapProgressTest::run(std::ostream& report, unsigned milliseconds)
{
    if (milliseconds == 0 || milliseconds > 60000)
    {
        return 1;
    }
    int errors = 0;
    // 连读 A1 合法，观察到 B1 后不能再次看到 A1，A2 仍然合法。
    LockFreeMapProgressWorker reader;
    if (!reader.observe(16) || !reader.observe(16) || !reader.observe(17) || reader.observe(16) ||
        !reader.observe(32) || reader.observe(16) || reader.observe(20) || reader.observe(0))
    {
        report << "progress_read_check,FAIL\n";
        return 1;
    }
    const size_t threadErrors = LockFreeMapTestThread::m_errors.load();
    report << "progress_container,lock_free_map\n";
    report << "kind,scenario,thread,role,attempts,successes,transient,errors,max_gap_ns,elapsed_ns\n";
#ifdef LOCK_FREE_MAP_BENCHMARK_PROGRESS
    if (LockFreeMapBenchmark::m_pinWorkers)
    {
        // 把实际采用的八个掩码一并保存，禁止仅根据命令行声称两版使用同一放置方案。
        if (LockFreeMapBenchmark::m_workerMasks.empty())
        {
            return 1;
        }
        const size_t cores = LockFreeMapBenchmark::m_workerMasks.size();
        report << "progress_placement," << (cores >= 8 ? "physical_cores" : "physical_cores_shared") << '\n';
        report << "progress_cores," << cores << ',' << (cores >= 8 ? 8 : cores) << '\n';
        for (unsigned id = 0; id < 8; ++id)
        {
            report << "progress_worker_cpu," << id << ',' <<
                LockFreeMapBenchmark::m_workerMasks[id % cores] << '\n';
        }
    }
    else
    {
        report << "progress_placement,runtime\n";
    }
#endif
    try
    {
        for (unsigned mode = 0; mode < 12; ++mode)
        {
            const int scenarioErrors = scenario(report, mode, milliseconds);
            report << "progress_scenario_errors," << mode << ',' << scenarioErrors << '\n';
            errors += scenarioErrors;
        }
    }
    catch (...)
    {
        ++errors;
        report << "progress_run_exception,1\n";
    }
    const size_t finalThreadErrors = LockFreeMapTestThread::m_errors.load();
    errors += finalThreadErrors == threadErrors ? 0 : 1;
    report << "progress_thread_errors," << threadErrors << ',' << finalThreadErrors << '\n';
    report << "progress_errors," << errors << '\n';
    return report.good() ? errors : errors + 1;
}