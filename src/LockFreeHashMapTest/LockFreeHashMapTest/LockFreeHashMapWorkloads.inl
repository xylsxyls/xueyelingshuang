#pragma once

template <typename H>
bool LockFreeHashMapWorkloads::run(const char* name, size_t buckets, int threads, int iterations, int writeEvery, int hotHistory, bool cache)
{
    LockFreeHashMapConfig config;
    config.setBucketCount(buckets);
    config.setInlineScalarValues(cache);
    LockFreeHashMap<int, int, H> map(config);
    for (int key = 0; key < threads * 64; ++key)
    {
        if (!map.set(key, key))
        {
            return false;
        }
    }
    for (int i = 0; i < hotHistory; ++i)
    {
        // 保证每次准备都真正覆盖热键，计时工作集仍排除键零。
        const int next = (i & 1) == 0 ? -1 : 0;
        int observed = next == 0 ? -1 : 0;
        if (!map.set(0, next) || !map.get(0, observed) || observed != next)
        {
            return false;
        }
    }
    std::vector<std::vector<double>> samples(threads);
    std::vector<std::vector<int>> finalValues(threads, std::vector<int>(64));
    std::vector<int> errors(threads, 0);
    std::vector<double> finished(threads, 0);
    std::vector<LockFreeHashMapTestThread> workers;
    workers.reserve(threads);
    for (int t = 0; t < threads; ++t)
    {
        samples[t].reserve((iterations + 63) / 64);
    }
    std::atomic<bool> start(false);
    std::atomic<int> ready(0);
    try
    {
        for (int t = 0; t < threads; ++t)
        {
            // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
            workers.push_back(LockFreeHashMapTestThread([&, t]()
            {
                int expected[64];
                for (int i = 0; i < 64; ++i)
                {
                    expected[i] = t * 64 + i;
                }
                if (t == 0 && (hotHistory & 1) != 0)
                {
                    expected[0] = -1;
                }
                uint32_t random = UINT32_C(0x5eed1234) + t;
                ready.fetch_add(1);
                while (!start.load())
                {
                    std::this_thread::yield();
                }
                for (int i = 0; i < iterations; ++i)
                {
                    random = random * 1664525U + 1013904223U;
                    int index = hotHistory != 0 ? 1 + int((random >> 12) % 63) : int((random >> 12) % 64);
                    int key = t * 64 + index;
                    // 采样周期与写入周期 2 和 20 互质，避免只采到写操作
                    bool timed = i % 67 == 0;
                    double begin = timed ? timestamp() : 0;
                    if (writeEvery != 0 && i % writeEvery == 0)
                    {
                        int value = t * iterations + i + 1024;
                        if (map.set(key, value))
                        {
                            expected[index] = value;
                        }
                        else
                        {
                            ++errors[t];
                        }
                    }
                    else
                    {
                        int value = -1;
                        if (!map.get(key, value) || value != expected[index])
                        {
                            ++errors[t];
                        }
                    }
                    if (timed)
                    {
                        samples[t].push_back((timestamp() - begin) * 1000000);
                    }
                }
                // 停表后保存预期值，避免把引用计数和线程收尾计入吞吐。
                finished[t] = timestamp();
                std::copy(expected, expected + 64, finalValues[t].begin());
            }));
        }
    }
    catch (...)
    {
        start.store(true);
        for (size_t i = 0; i < workers.size(); ++i)
        {
            workers[i].join();
        }
        throw;
    }
    while (ready.load() != threads)
    {
        std::this_thread::yield();
    }
    double begin = timestamp();
    start.store(true);
    for (size_t i = 0; i < workers.size(); ++i)
    {
        workers[i].join();
    }
    const double elapsed = *std::max_element(finished.begin(), finished.end()) - begin;
    std::vector<double> combined;
    int failed = s_clockValid.load() ? 0 : 1;
    for (int t = 0; t < threads; ++t)
    {
        if (!(finished[t] > begin))
        {
            return false;
        }
        combined.insert(combined.end(), samples[t].begin(), samples[t].end());
        failed += errors[t];
        failed += samples[t].size() != static_cast<size_t>((iterations + 66) / 67);
        for (int index = 0; index < 64; ++index)
        {
            int actual = -1;
            failed += !map.get(t * 64 + index, actual) || actual != finalValues[t][index];
        }
    }
    if (combined.empty() || elapsed <= 0 || LockFreeHashMapTestThread::failures() != 0)
    {
        return false;
    }
    std::sort(combined.begin(), combined.end());
    LockFreeHashMapPoolStats stats = {};
    if (map.poolStats(stats).m_status != LockFreeHashMapOk || map.size() != static_cast<size_t>(threads * 64) ||
        stats.occupied < static_cast<size_t>(threads * 64) || stats.lookupCacheEntries != (cache ? config.lookupCacheCapacity : 0))
    {
        return false;
    }
    const size_t retained = stats.occupied;
    map.clear();
    const size_t afterClear = map.retainedNodeCount();
    if (!map.empty() || afterClear != retained)
    {
        return false;
    }
    std::cout << "WORKLOAD name=" << name << " threads=" << threads << " buckets=" << buckets
        << " cache_entries=" << stats.lookupCacheEntries
        << " iterations=" << iterations << " write_every=" << writeEvery << " hot_history=" << hotHistory
        << " ops_per_second=" << double(threads) * iterations / elapsed
        << " p50_us=" << combined[(combined.size() - 1) / 2] << " p95_us=" << combined[(combined.size() * 95 - 1) / 100]
        << " p99_us=" << combined[(combined.size() * 99 - 1) / 100] << " retained_units=" << retained
        << " after_clear_units=" << afterClear << " errors=" << failed << std::endl;
    return failed == 0 && LockFreeHashMapTestThread::failures() == 0;
}

template <typename H>
bool LockFreeHashMapWorkloads::runOwned(const char* name, size_t buckets, int threads, int iterations, int writeEvery, int hotHistory)
{
    std::vector<std::shared_ptr<const int>> candidates;
    for (int i = 0; i < threads * 64; ++i)
    {
        candidates.push_back(std::make_shared<int>(i));
    }
    LockFreeHashMap<int, std::shared_ptr<const int>, H> map(buckets);
    for (int key = 0; key < threads * 64; ++key)
    {
        if (!map.set(key, candidates[key]))
        {
            return false;
        }
    }
    for (int i = 0; i < hotHistory; ++i)
    {
        if (!map.set(0, candidates[0]))
        {
            return false;
        }
    }
    std::vector<std::vector<double>> samples(threads);
    std::vector<std::vector<std::shared_ptr<const int>>> finalValues(threads, std::vector<std::shared_ptr<const int>>(64));
    std::vector<int> errors(threads, 0);
    std::vector<double> finished(threads, 0);
    std::vector<LockFreeHashMapTestThread> workers;
    workers.reserve(threads);
    for (int t = 0; t < threads; ++t)
    {
        samples[t].reserve((iterations + 63) / 64);
    }
    std::atomic<bool> start(false);
    std::atomic<int> ready(0);
    try
    {
        for (int t = 0; t < threads; ++t)
        {
            // 无参数工作函数借用本用例夹具，结果在连接线程后读取，无返回值
            workers.push_back(LockFreeHashMapTestThread([&, t]()
            {
                std::shared_ptr<const int> expected[64];
                for (int i = 0; i < 64; ++i)
                {
                    expected[i] = candidates[t * 64 + i];
                }
                uint32_t random = UINT32_C(0x5eed1234) + t;
                ready.fetch_add(1);
                while (!start.load())
                {
                    std::this_thread::yield();
                }
                for (int i = 0; i < iterations; ++i)
                {
                    random = random * 1664525U + 1013904223U;
                    int index = hotHistory != 0 ? 1 + int((random >> 12) % 63) : int((random >> 12) % 64);
                    int key = t * 64 + index;
                    // 采样周期与写入周期 2 和 20 互质，避免只采到写操作
                    bool timed = i % 67 == 0;
                    double begin = timed ? timestamp() : 0;
                    if (writeEvery != 0 && i % writeEvery == 0)
                    {
                        std::shared_ptr<const int> value = candidates[(i + t) % candidates.size()];
                        if (map.set(key, value))
                        {
                            expected[index] = value;
                        }
                        else
                        {
                            ++errors[t];
                        }
                    }
                    else
                    {
                        std::shared_ptr<const int> value;
                        if (!map.get(key, value) || value != expected[index])
                        {
                            ++errors[t];
                        }
                    }
                    if (timed)
                    {
                        samples[t].push_back((timestamp() - begin) * 1000000);
                    }
                }
                // 停表后保存预期值，避免把引用计数和线程收尾计入吞吐。
                finished[t] = timestamp();
                std::copy(expected, expected + 64, finalValues[t].begin());
            }));
        }
    }
    catch (...)
    {
        start.store(true);
        for (size_t i = 0; i < workers.size(); ++i)
        {
            workers[i].join();
        }
        throw;
    }
    while (ready.load() != threads)
    {
        std::this_thread::yield();
    }
    double begin = timestamp();
    start.store(true);
    for (size_t i = 0; i < workers.size(); ++i)
    {
        workers[i].join();
    }
    const double elapsed = *std::max_element(finished.begin(), finished.end()) - begin;
    std::vector<double> combined;
    int failed = s_clockValid.load() ? 0 : 1;
    for (int t = 0; t < threads; ++t)
    {
        if (!(finished[t] > begin))
        {
            return false;
        }
        combined.insert(combined.end(), samples[t].begin(), samples[t].end());
        failed += errors[t];
        failed += samples[t].size() != static_cast<size_t>((iterations + 66) / 67);
        for (int index = 0; index < 64; ++index)
        {
            std::shared_ptr<const int> actual;
            failed += !map.get(t * 64 + index, actual) || actual != finalValues[t][index];
        }
    }
    if (combined.empty() || elapsed <= 0 || LockFreeHashMapTestThread::failures() != 0)
    {
        return false;
    }
    std::sort(combined.begin(), combined.end());
    LockFreeHashMapPoolStats stats = {};
    if (map.poolStats(stats).m_status != LockFreeHashMapOk || map.size() != static_cast<size_t>(threads * 64) ||
        stats.occupied < static_cast<size_t>(threads * 64) || stats.lookupCacheEntries != 0)
    {
        return false;
    }
    const size_t retained = stats.occupied;
    map.clear();
    const size_t afterClear = map.retainedNodeCount();
    if (!map.empty() || afterClear != retained)
    {
        return false;
    }
    std::cout << "WORKLOAD name=" << name << " threads=" << threads << " buckets=" << buckets
        << " cache_entries=" << stats.lookupCacheEntries
        << " iterations=" << iterations << " write_every=" << writeEvery << " hot_history=" << hotHistory
        << " ops_per_second=" << double(threads) * iterations / elapsed
        << " p50_us=" << combined[(combined.size() - 1) / 2] << " p95_us=" << combined[(combined.size() * 95 - 1) / 100]
        << " p99_us=" << combined[(combined.size() * 99 - 1) / 100] << " retained_units=" << retained
        << " after_clear_units=" << afterClear << " errors=" << failed << std::endl;
    return failed == 0 && LockFreeHashMapTestThread::failures() == 0;
}