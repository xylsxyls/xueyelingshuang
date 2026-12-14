#include "LockFreeMapArrivalTest.h"
#include "LockFreeMapBenchmarkClock.h"
#include "LockFreeMapTest.h"
#include "LockFreeMapTestThread.h"
#include <algorithm>
#include <atomic>
#include <limits>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <Windows.h>
#endif

LockFreeMapArrivalWorker::LockFreeMapArrivalWorker() :
m_completed(0),
m_warmAttempts(0),
m_warmCommits(0),
m_warmStart(0),
m_warmEnd(0),
m_warmCommitted(false),
m_cpuNanoseconds((std::numeric_limits<uint64_t>::max)()),
m_maxCallNanoseconds(0),
m_firstCallNanoseconds((std::numeric_limits<uint64_t>::max)()),
m_lastReturnNanoseconds(0),
m_processorGroup((std::numeric_limits<unsigned>::max)()),
m_allowedProcessors((std::numeric_limits<uint64_t>::max)()),
m_finalProcessorGroup((std::numeric_limits<unsigned>::max)()),
m_finalAllowedProcessors((std::numeric_limits<uint64_t>::max)()),
m_errors(0)
{
    std::fill(m_attempts, m_attempts + 4, UINT64_C(0));
    std::fill(m_successes, m_successes + 4, UINT64_C(0));
    std::fill(m_firstStart, m_firstStart + 4, UINT64_MAX);
    std::fill(m_firstCpu, m_firstCpu + 4, UINT64_MAX);
    std::fill(m_lastEnd, m_lastEnd + 4, UINT64_C(0));
    std::fill(m_crossing, m_crossing + 4, UINT64_C(0));
    std::fill(m_firstProcessor, m_firstProcessor + 4, (std::numeric_limits<unsigned>::max)());
}

uint64_t LockFreeMapArrivalTest::affinity(unsigned& group)
{
    group = (std::numeric_limits<unsigned>::max)();
#ifdef _WIN32
    GROUP_AFFINITY allowed;
    if (GetThreadGroupAffinity(GetCurrentThread(), &allowed))
    {
        group = allowed.Group;
        return static_cast<uint64_t>(allowed.Mask);
    }
#endif
    return (std::numeric_limits<uint64_t>::max)();
}

bool LockFreeMapArrivalTest::attempt(LockFreeMap<int, uint64_t>& map,
    LockFreeMapArrivalWorker& result, unsigned mode, unsigned id, bool warmup)
{
    // 初始值为零，预热值为一至八，正式值带写者编号和该线程的成功序号。
    const uint64_t candidate = warmup ? id + 1 : ((result.m_completed + 1) << 4) | id;
    if (mode == 2)
    {
        // 每个消费者有独立的持续工作，避免把暂时空表误判成内部竞争饥饿
        if (map.erase(static_cast<int>(id)) && map.insert(static_cast<int>(id), candidate))
        {
            return true;
        }
    }
    else if (mode == 1)
    {
        if (map.set(0, candidate))
        {
            return true;
        }
    }
    else if (mode == 0)
    {
        if (map.lockFreeMapSet(0, candidate) == LOCK_FREE_MAP_COMMITTED)
        {
            return true;
        }
    }
    else
    {
        uint64_t value = UINT64_MAX;
        LockFreeMapToken token;
        if (map.lockFreeMapGet(0, value, token) == LOCK_FREE_MAP_OK && value != UINT64_MAX &&
            token.m_identity && token.m_version != 0)
        {
            const LockFreeMapStatus status = map.lockFreeMapUpdate(0, token, value + 1);
            if (status == LOCK_FREE_MAP_COMMITTED)
            {
                return true;
            }
            if (status == LOCK_FREE_MAP_CONFLICT)
            {
                return false;
            }
        }
    }
    ++result.m_errors;
    return false;
}

bool LockFreeMapArrivalTest::scenario(unsigned mode, unsigned incumbents)
{
    const unsigned workers = 8;
    LockFreeMap<int, uint64_t> map;
    for (unsigned id = 0; id < (mode == 2 ? workers : 1); ++id)
    {
        if (!map.set(static_cast<int>(id), 0))
        {
            return false;
        }
    }
    // 仅在独立环境诊断显式启用时固定工作线程；默认功能验证保持系统调度。
    std::vector<uintptr_t> processorMasks;
#ifdef _WIN32
    char fixedWorkers[2] = { 0, 0 };
    const DWORD requested = GetEnvironmentVariableA("LOCK_FREE_MAP_TEST_FIXED_ARRIVAL", fixedWorkers, 2);
    if (requested != 0)
    {
        if (requested != 1 || fixedWorkers[0] != '1')
        {
            return false;
        }
        DWORD_PTR processMask = 0, systemMask = 0;
        DWORD bytes = 0;
        if (!GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask) ||
            GetLogicalProcessorInformation(nullptr, &bytes) || GetLastError() != ERROR_INSUFFICIENT_BUFFER ||
            bytes == 0 || bytes % sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION) != 0)
        {
            return false;
        }
        std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> topology(bytes / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
        if (!GetLogicalProcessorInformation(topology.data(), &bytes))
        {
            return false;
        }
        for (size_t index = 0; index < bytes / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION); ++index)
        {
            if (topology[index].Relationship == RelationProcessorCore)
            {
                const DWORD_PTR available = topology[index].ProcessorMask & processMask;
                if (available != 0)
                {
                    processorMasks.push_back(static_cast<uintptr_t>(available & (~available + 1)));
                }
            }
        }
        if (processorMasks.size() < workers)
        {
            return false;
        }
    }
#endif
    LockFreeMapArrivalWorker results[workers];
    std::atomic<unsigned> ready(0);
    std::atomic<uint64_t> warmed(0);
    std::atomic<unsigned> warmedWorkers(0);
    std::atomic<bool> start(false), cancel(false);
    uint64_t begin = 0;
    std::vector<LockFreeMapTestThread> threads;
    threads.reserve(workers);
    LockFreeMapTestThreadGroup cleanup(threads, &cancel);
    for (unsigned id = 0; id < workers; ++id)
    {
        if (id == incumbents)
        {
            // 先确认热线程实际提交，再创建后来者；没有固定成功配额后退出的线程
            const uint64_t waiting = LockFreeMapBenchmarkClock::nanoseconds();
            if (waiting == 0)
            {
                return false;
            }
            while (warmedWorkers.load() != incumbents || warmed.load() < 4096)
            {
                const uint64_t now = LockFreeMapBenchmarkClock::nanoseconds();
                if (now < waiting || now - waiting >= UINT64_C(5000000000) || cancel.load())
                {
                    return false;
                }
                std::this_thread::yield();
            }
            const uint64_t warmedAt = LockFreeMapBenchmarkClock::nanoseconds();
            if (warmedAt < waiting || warmedAt - waiting >= UINT64_C(5000000000) || cancel.load())
            {
                return false;
            }
        }
        // 每个工作线程独占结果；start 的发布将共同开始时间传给全部参与者
        /** 共同起跑后记录本线程四个窗口的调用和提交，取消时退出并由外部join
        */
        threads.emplace_back([&map, &results, &ready, &warmed, &warmedWorkers, &start, &cancel, &begin, &processorMasks, mode, id, incumbents]()
        {
            LockFreeMapArrivalWorker& result = results[id];
#ifdef _WIN32
            if (!processorMasks.empty() && SetThreadAffinityMask(GetCurrentThread(),
                static_cast<DWORD_PTR>(processorMasks[id])) == 0)
            {
                ++result.m_errors;
                cancel.store(true);
                return;
            }
#endif
            ready.fetch_add(1);
            while (!start.load())
            {
                if (cancel.load() || result.m_errors != 0)
                {
                    return;
                }
                if (id < incumbents)
                {
                    ++result.m_warmAttempts;
                    result.m_warmStart = LockFreeMapBenchmarkClock::nanoseconds();
                    result.m_warmCommitted = attempt(map, result, mode, id, true);
                    result.m_warmEnd = LockFreeMapBenchmarkClock::nanoseconds();
                    if (result.m_warmStart == 0 || result.m_warmEnd < result.m_warmStart)
                    {
                        ++result.m_errors;
                        cancel.store(true);
                        return;
                    }
                    if (result.m_warmCommitted)
                    {
                        ++result.m_warmCommits;
                        warmed.fetch_add(1);
                        // 每名先到者均须实际提交，不能由一名快线程包办整个预热。
                        if (result.m_warmCommits == 1)
                        {
                            warmedWorkers.fetch_add(1);
                        }
                    }
                }
                else
                {
                    std::this_thread::yield();
                }
            }
            const uint64_t cpuBegin = LockFreeMapBenchmarkClock::cpuNanoseconds();
            result.m_allowedProcessors = affinity(result.m_processorGroup);
            while (!cancel.load() && result.m_errors == 0)
            {
                const uint64_t now = LockFreeMapBenchmarkClock::nanoseconds();
                if (now < begin)
                {
                    ++result.m_errors;
                    break;
                }
                const uint64_t elapsed = now - begin;
                if (elapsed >= static_cast<uint64_t>(kWindowNanoseconds) * 4)
                {
                    break;
                }
                const bool succeeded = attempt(map, result, mode, id, false);
                const uint64_t end = LockFreeMapBenchmarkClock::nanoseconds();
                if (end < now)
                {
                    ++result.m_errors;
                    break;
                }
                // 分窗依据为尝试前和返回后的两次墙钟读数，CPU 与处理器查询留在计时区外。
                const size_t part = static_cast<size_t>(elapsed / kWindowNanoseconds);
                if (result.m_firstCallNanoseconds == UINT64_MAX)
                {
                    result.m_firstCallNanoseconds = elapsed;
                }
                if (result.m_attempts[part] == 0)
                {
                    result.m_firstStart[part] = elapsed;
                    result.m_firstCpu[part] = LockFreeMapBenchmarkClock::cpuElapsed(cpuBegin);
#ifdef _WIN32
                    result.m_firstProcessor[part] = GetCurrentProcessorNumber();
#endif
                }
                ++result.m_attempts[part];
                const uint64_t finished = end - begin;
                result.m_lastEnd[part] = result.m_lastReturnNanoseconds = finished;
                result.m_maxCallNanoseconds = (std::max)(result.m_maxCallNanoseconds, end - now);
                if (finished / kWindowNanoseconds > part)
                {
                    result.m_crossing[part] = end - now;
                }
                if (succeeded)
                {
                    ++result.m_completed;
                    // 成功归属完成时刻，不能把跨窗口的长调用算成早已取得执行机会
                    if (finished < static_cast<uint64_t>(kWindowNanoseconds) * 4)
                    {
                        ++result.m_successes[static_cast<size_t>(finished / kWindowNanoseconds)];
                    }
                }
            }
            result.m_cpuNanoseconds = LockFreeMapBenchmarkClock::cpuElapsed(cpuBegin);
            result.m_finalAllowedProcessors = affinity(result.m_finalProcessorGroup);
        });
    }
    const uint64_t waiting = LockFreeMapBenchmarkClock::nanoseconds();
    if (waiting == 0)
    {
        return false;
    }
    while (ready.load() != workers)
    {
        const uint64_t now = LockFreeMapBenchmarkClock::nanoseconds();
        if (now < waiting || now - waiting >= UINT64_C(5000000000) || cancel.load())
        {
            return false;
        }
        std::this_thread::yield();
    }
    begin = LockFreeMapBenchmarkClock::nanoseconds();
    if (begin < waiting || begin - waiting >= UINT64_C(5000000000) || cancel.load())
    {
        return false;
    }
    start.store(true);
    bool passed = true;
    for (unsigned id = 0; id < workers; ++id)
    {
        passed = threads[id].join() && passed;
    }
    uint64_t total = warmed.load();
    uint64_t warmCommits = 0;
    for (unsigned id = 0; id < workers; ++id)
    {
        const LockFreeMapArrivalWorker& result = results[id];
        passed = result.m_errors == 0 && passed;
        total += result.m_completed;
        warmCommits += result.m_warmCommits;
        passed = (id < incumbents ? result.m_warmCommits != 0 : result.m_warmAttempts == 0) &&
            result.m_warmAttempts >= result.m_warmCommits && passed;
        // 先读到旧起跑标记的调用仍算作预热，独立保留尾轮时刻和结果，不能冒充正式提交。
        passed = std::fprintf(LockFreeMapTestReport::m_file,
            "late_warmup,%u,%u,%u,%llu,%llu,%llu,%llu,%llu,%u\n", mode, incumbents, id,
            static_cast<unsigned long long>(result.m_warmAttempts),
            static_cast<unsigned long long>(result.m_warmCommits),
            static_cast<unsigned long long>(result.m_warmStart), static_cast<unsigned long long>(result.m_warmEnd),
            static_cast<unsigned long long>(begin), result.m_warmCommitted ? 1U : 0U) > 0 && passed;
        passed = std::fprintf(LockFreeMapTestReport::m_file,
            "late_timing,%u,%u,%u,%llu,%llu,%llu,%llu,%u\n", mode, incumbents, id,
            static_cast<unsigned long long>(result.m_cpuNanoseconds),
            static_cast<unsigned long long>(result.m_maxCallNanoseconds),
            static_cast<unsigned long long>(result.m_firstCallNanoseconds),
            static_cast<unsigned long long>(result.m_lastReturnNanoseconds), result.m_errors) > 0 && passed;
        passed = std::fprintf(LockFreeMapTestReport::m_file,
            "late_cpu,%u,%u,%u,%u,%llu,%u,%llu,%u,%u,%u,%u\n", mode, incumbents, id,
            result.m_processorGroup, static_cast<unsigned long long>(result.m_allowedProcessors),
            result.m_finalProcessorGroup, static_cast<unsigned long long>(result.m_finalAllowedProcessors),
            result.m_firstProcessor[0], result.m_firstProcessor[1], result.m_firstProcessor[2], result.m_firstProcessor[3]) > 0 && passed;
        passed = std::fprintf(LockFreeMapTestReport::m_file,
            "late_completed,%u,%u,%u,%llu\n", mode, incumbents, id,
            static_cast<unsigned long long>(result.m_completed)) > 0 && passed;
        for (unsigned part = 0; part < 4; ++part)
        {
            passed = std::fprintf(LockFreeMapTestReport::m_file,
                "late_window,%u,%u,%u,%u,%llu,%llu,%llu,%llu\n", mode, incumbents, id, part,
                static_cast<unsigned long long>(result.m_firstStart[part]),
                static_cast<unsigned long long>(result.m_firstCpu[part]),
                static_cast<unsigned long long>(result.m_lastEnd[part]),
                static_cast<unsigned long long>(result.m_crossing[part])) > 0 && passed;
            if (result.m_attempts[part] == 0 || result.m_successes[part] == 0)
            {
                // 跨窗成功按返回时刻计入下一窗，本窗发起和完成须分别诊断。
                const char* observed = result.m_attempts[part] == 0 ? "NO_ATTEMPT" :
                    result.m_attempts[part] == 1 && result.m_crossing[part] != 0 ? "NO_LOCAL_RETURN" : "NO_SUCCESS";
                std::fprintf(LockFreeMapTestReport::m_file, "late_diagnosis,%u,%u,%u,%u,%s\n",
                    mode, incumbents, id, part, observed);
                passed = false;
            }
            passed = std::fprintf(LockFreeMapTestReport::m_file,
                "late_progress,%u,%u,%u,%u,%llu,%llu\n", mode, incumbents, id, part,
                static_cast<unsigned long long>(result.m_attempts[part]),
                static_cast<unsigned long long>(result.m_successes[part])) > 0 && passed;
        }
    }
    passed = warmCommits == warmed.load() && passed;
    for (unsigned id = 0; id < (mode == 2 ? workers : 1); ++id)
    {
        uint64_t value = UINT64_MAX;
        const bool found = map.get(static_cast<int>(id), value);
        const unsigned writer = static_cast<unsigned>(value & 15);
        const bool valid = mode == 2 ? value == ((results[id].m_completed << 4) | id) : mode == 3 ? value == total :
            writer < workers && (value >> 4) != 0 && (value >> 4) == results[writer].m_completed;
        passed = found && valid && passed;
    }
    passed = map.size() == (mode == 2 ? workers : 1) && passed;
    map.clearAndFreeMemory();
    return passed && map.retainedNodeCount() == 0 && map.retainedValueCount() == 0;
}

bool LockFreeMapArrivalTest::run()
{
    try
    {
        for (unsigned mode = 0; mode < 4; ++mode)
        {
            if (!scenario(mode, 1) || !scenario(mode, 4))
            {
                return false;
            }
        }
        return true;
    }
    catch (...)
    {
        return false;
    }
}