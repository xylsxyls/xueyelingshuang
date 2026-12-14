#pragma once

template <typename V>
void LockFreeHashMapPerformance::prepareOutput(V& output)
{
    (void)output;
}

template <typename V>
void LockFreeHashMapPerformance::invalidateOutput(V& output)
{
    output = V();
}

inline void LockFreeHashMapPerformance::invalidateOutput(std::string& output)
{
    // 字符串候选都以 k 开头。破坏内容而保留长度，覆盖重复使用等长缓冲区的路径。
    if (!output.empty())
    {
        output[0] = '\0';
    }
}

inline void LockFreeHashMapPerformance::invalidateOutput(LockFreeHashMapPerfLargeValue& output)
{
    output.m_words[0] = 0;
}

template <typename T>
T LockFreeHashMapPerfData<T>::make(size_t marker)
{
    return T(marker);
}

template <typename K>
size_t LockFreeHashMapPerfCollisionHash<K>::operator()(const K& key) const
{
    (void)key;
    return 0;
}

template <typename K, typename V>
bool LockFreeHashMapPerformance::select(const LockFreeHashMapPerfSpec& spec, int32_t repeats)
{
#if defined(LOCKFREEHASHMAP_PERF_MEMORY)
    (void)repeats;
    return memory<K, V>(spec);
#else
    return spec.m_collision ? measure<K, V, LockFreeHashMapPerfCollisionHash<K>>(spec, repeats) :
        measure<K, V, std::hash<K>>(spec, repeats);
#endif
}

template <typename K, typename V, typename H>
bool LockFreeHashMapPerformance::measure(const LockFreeHashMapPerfSpec& spec, int32_t repeats)
{
    std::vector<K> keys;
    std::vector<V> candidates;
    keys.reserve(spec.m_keys * 2);
    const bool independentInitial = (spec.m_sharedKeys && spec.m_threads > 1) ||
        (spec.m_operation == LockFreeHashMapPerfMixed && spec.m_readPercent == 0);
    candidates.reserve(spec.m_keys * (independentInitial ? 3 : 2));
    for (size_t i = 0; i < spec.m_keys * 2; ++i)
    {
        keys.push_back(LockFreeHashMapPerfData<K>::make(i));
        candidates.push_back(LockFreeHashMapPerfData<V>::make(i + 1));
    }
    if (independentInitial)
    {
        // 共享热点和纯写采用第三种初值，偶数次交替覆盖也不能回到预填值。
        for (size_t i = 0; i < spec.m_keys; ++i)
        {
            candidates.push_back(LockFreeHashMapPerfData<V>::make(spec.m_keys * 2 + i + 1));
        }
    }
    std::vector<double> samples;
    double ignored = 0;
    if (!batch<K, V, H>(spec, keys, candidates, false, samples, ignored))
    {
        return false;
    }
    double elapsed = 0;
    double minimum = 1e100;
    double maximum = 0;
    for (int32_t repeat = 0; repeat < repeats; ++repeat)
    {
        double seconds = 0;
        if (!batch<K, V, H>(spec, keys, candidates, false, samples, seconds) || seconds <= 0)
        {
            return false;
        }
        elapsed += seconds;
        minimum = (std::min)(minimum, seconds);
        maximum = (std::max)(maximum, seconds);
    }
    // 清空回填每批只有一次组合操作，重新建表独立采样，所有采样均不计入吞吐。
    const size_t latencyBatches = spec.m_operation == LockFreeHashMapPerfRefill ? 128 : 1;
    for (size_t i = 0; i < latencyBatches; ++i)
    {
        if (!batch<K, V, H>(spec, keys, candidates, true, samples, ignored))
        {
            return false;
        }
    }
    uint64_t calls = uint64_t(spec.m_iterations) * repeats * LockFreeHashMapPerfModels::callsPerIteration(spec);
#if !defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
    const int32_t conditionalInterfaces = 1;
#else
    const int32_t conditionalInterfaces = 0;
#endif
    std::cout << std::setprecision(12) << "PERF id=" << spec.m_id << " name=" << spec.m_name << " repeats=" << repeats
        << " calls=" << calls << " seconds=" << elapsed << " ops=" << double(calls) / elapsed
        << " p50_us=" << LockFreeHashMapPerfModels::percentile(samples, 50) * 1000000
        << " p95_us=" << LockFreeHashMapPerfModels::percentile(samples, 95) * 1000000
        << " p99_us=" << LockFreeHashMapPerfModels::percentile(samples, 99) * 1000000
        << " samples=" << samples.size() << " batch_min_s=" << minimum << " batch_max_s=" << maximum
        << " extra_calls=0 attempted_calls=" << calls
        << " iteration_multiplier=" << spec.m_iterationMultiplier << " output_string_capacity=512 state_tail_padding=64 collection_validation=2 conditional_interfaces="
        << conditionalInterfaces << " errors=0" << std::endl;
    return true;
}

template <typename K, typename V, typename H, bool ReadOnly>
bool LockFreeHashMapPerformance::batch(const LockFreeHashMapPerfSpec& spec, const std::vector<K>& keys,
    const std::vector<V>& candidates, bool sampled, std::vector<double>& samples, double& seconds)
{
    // 纯读批次在计时前选择独立实例，循环不携带其他操作的分派和写入分支。
    if (!ReadOnly && spec.m_operation == LockFreeHashMapPerfMixed && spec.m_readPercent == 100)
    {
        return batch<K, V, H, true>(spec, keys, candidates, sampled, samples, seconds);
    }
    if (spec.m_threads == 1)
    {
        LockFreeHashMapPerfModels::bindWorker(0);
    }
    if (spec.m_operation == LockFreeHashMapPerfClear)
    {
        return clearBatch<K, V, H>(spec, keys, candidates, sampled, samples, seconds);
    }
    if (spec.m_operation >= LockFreeHashMapPerfKeys && spec.m_operation <= LockFreeHashMapPerfPairs)
    {
        return collections<K, V, H>(spec, keys, candidates, sampled, samples, seconds);
    }
#if defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
    typedef LockFreeHashMapStdMutex<K, V, H> Map;
#else
    typedef LockFreeHashMap<K, V, H> Map;
#endif
    Map map(spec.m_buckets);
#if !defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
    if (spec.m_disableCache)
    {
        LockFreeHashMapPoolConfig config;
        config.setLookupCacheCapacity(0);
        LockFreeHashMapPoolStats stats = {};
        if (map.configurePool(config).m_status != LockFreeHashMapOk ||
            map.poolStats(stats).m_status != LockFreeHashMapOk || stats.lookupCacheEntries != 0)
        {
            return false;
        }
    }
#endif
    const bool shared = spec.m_sharedKeys && spec.m_threads > 1;
    const bool independentInitial = candidates.size() == spec.m_keys * 3;
    // 共享键的低两位表示相应候选已开始写，第三位表示已有写入完成。放行工作线程前分配并清零。
    std::unique_ptr<std::atomic<uint32_t>[]> publication;
    if (shared && !ReadOnly)
    {
        publication.reset(new (std::nothrow) std::atomic<uint32_t>[spec.m_keys]);
        if (!publication)
        {
            return false;
        }
#if !defined(__cpp_lib_atomic_value_initialization)
        for (size_t i = 0; i < spec.m_keys; ++i)
        {
            std::atomic_init(&publication[i], uint32_t(0));
        }
#endif
    }
    const bool refill = spec.m_operation == LockFreeHashMapPerfRefill;
#if !defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
    // 版本负载按线程独占键。每项保存应当相等的序号，条件替换后改为要求下一次观察到不同序号。
    typedef std::pair<uint64_t, bool> VersionCheck;
    std::vector<std::vector<VersionCheck>> versions;
    std::vector<uint64_t> sequences;
    std::vector<std::vector<uint64_t>> replaced;
    const bool mutatingVersions = spec.m_operation == LockFreeHashMapPerfCompare ||
        spec.m_operation == LockFreeHashMapPerfConditionalErase;
    const LockFreeHashMapIdentity* instance = nullptr;
    const bool versioned = spec.m_operation >= LockFreeHashMapPerfFind &&
        spec.m_operation <= LockFreeHashMapPerfConditionalErase;
    if (versioned)
    {
        if (spec.m_sharedKeys || spec.m_history != 0 || spec.m_threads < 1 ||
            spec.m_keys == 0 || spec.m_keys % spec.m_threads != 0)
        {
            return false;
        }
        const size_t slice = spec.m_keys / spec.m_threads;
        versions.resize(spec.m_threads, std::vector<VersionCheck>(slice + 8));
        if (mutatingVersions)
        {
            // 每轮恰好使一个旧版本失效。记录失效序号，末尾再加仍存活的版本，每次发布只计一次。
            if (spec.m_iterations > (std::numeric_limits<size_t>::max)() - spec.m_keys ||
                spec.m_iterations % spec.m_threads != 0)
            {
                return false;
            }
            replaced.resize(spec.m_threads, std::vector<uint64_t>(spec.m_iterations / spec.m_threads + 8, 0));
        }
        sequences.reserve(spec.m_keys + (mutatingVersions ? spec.m_iterations : 0));
        for (size_t i = 0; i < spec.m_keys; ++i)
        {
            // 用写入交付的版本建立独立参照，不能依赖被测 find 自己产生期望值。
            typename Map::Snapshot initial;
            const LockFreeHashMapResult written = map.trySet(keys[i], candidates[i * 2], &initial);
            if (!written.m_committed || written.m_status != LockFreeHashMapOk || !initial.m_value ||
                !(*initial.m_value == candidates[i * 2]) || !initial.m_version.m_instance || !initial.m_version.m_sequence)
            {
                return false;
            }
            if (i == 0)
            {
                instance = initial.m_version.m_instance.get();
            }
            if (initial.m_version.m_instance.get() != instance)
            {
                return false;
            }
            versions[i / slice][i % slice] = VersionCheck(initial.m_version.m_sequence, false);
            sequences.push_back(initial.m_version.m_sequence);
        }
        std::sort(sequences.begin(), sequences.end());
        if (std::adjacent_find(sequences.begin(), sequences.end()) != sequences.end())
        {
            return false;
        }
        sequences.clear();
    }
    else
#endif
    if (spec.m_operation != LockFreeHashMapPerfInsert)
    {
        for (size_t i = 0; i < spec.m_keys; ++i)
        {
            if (!map.set(keys[refill ? i + spec.m_keys : i], candidates[independentInitial ? spec.m_keys * 2 + i : i * 2]))
            {
                return false;
            }
        }
    }
    // 预填及写入标记从 1 到候选数。另取非默认哨兵，保证与任一合法载荷不同。
    const V sentinel = LockFreeHashMapPerfData<V>::make(candidates.size() + 1);
    // 计时前核对预填集合。清空回填场景使用后半段键作为旧表，防止错误地测到空表清空。
    const size_t initialCount = spec.m_operation == LockFreeHashMapPerfInsert ? 0 : spec.m_keys;
    if (map.size() != initialCount)
    {
        return false;
    }
    for (size_t i = 0; i < initialCount; ++i)
    {
        const size_t index = refill ? i + spec.m_keys : i;
        const size_t selected = independentInitial ? spec.m_keys * 2 + i : i * 2;
        const size_t probes = shared ? 3 : 1;
        for (size_t probe = 0; probe < probes; ++probe)
        {
            V observed(sentinel);
            if (!map.get(keys[index], observed) || !(observed == candidates[selected]))
            {
                return false;
            }
        }
    }
    // 先检查预填表再集中覆盖，避免在覆盖后重新预热其他键。
    for (size_t i = 0; i < spec.m_history; ++i)
    {
        const V& next = candidates[(i + 1) % 2];
        V observed = candidates[i % 2];
        if (!map.set(keys[0], next) || !map.get(keys[0], observed) || !(observed == next))
        {
            return false;
        }
    }
    if (spec.m_readHistoryKey)
    {
        for (size_t probe = 0; probe < 3; ++probe)
        {
            V observed(sentinel);
            if (!map.get(keys[0], observed) || !(observed == candidates[spec.m_history % 2]))
            {
                return false;
            }
        }
    }
    const size_t bucketsBefore = map.bucketCount();
    if (spec.m_operation == LockFreeHashMapPerfVisit)
    {
        std::vector<std::pair<K, V>> visited;
        visited.reserve(spec.m_keys);
        // 独立预检复制真实遍历内容；计时循环仍使用相同的计数回调。
        size_t count = map.forEach([&visited](const K& key, const V& value)
        {
            visited.push_back(std::make_pair(key, value));
        });
        if (count != spec.m_keys || !LockFreeHashMapPerfValidation::pairs(visited, keys, candidates, spec.m_keys))
        {
            return false;
        }
    }
    size_t owned = spec.m_sharedKeys ? spec.m_keys : spec.m_keys / spec.m_threads;
    size_t iterations = spec.m_iterations / spec.m_threads;
    // 短批插入、删除逐次记录延迟，避免少量样本把最大值误当作稳定的高分位数。
    const bool sampleAll = iterations < 2048 || ((spec.m_operation == LockFreeHashMapPerfInsert ||
        spec.m_operation == LockFreeHashMapPerfErase) && iterations <= 65536);
    if ((spec.m_operation == LockFreeHashMapPerfChurn && spec.m_sharedKeys) || owned == 0 || owned > (std::numeric_limits<size_t>::max)() - 64)
    {
        return false;
    }
    // 每个线程只访问前owned字节；尾部留出隔离空间，避免预期值记录本身产生64字节边界争用。
    // 两个后端使用相同布局，逻辑键区间、写入状态及校验次数不变，准备成本仍在计时外。
    std::vector<std::vector<unsigned char>> states(spec.m_threads, std::vector<unsigned char>(owned + 64, independentInitial ? 2 : 0));
    if (spec.m_history != 0)
    {
        states[0][0] = static_cast<unsigned char>(spec.m_history % 2);
    }
    for (int32_t thread = 0; thread < spec.m_threads; ++thread)
    {
        uintptr_t begin = reinterpret_cast<uintptr_t>(states[thread].data()) >> 6;
        uintptr_t end = (reinterpret_cast<uintptr_t>(states[thread].data()) + owned - 1) >> 6;
        for (int32_t previous = 0; previous < thread; ++previous)
        {
            uintptr_t otherBegin = reinterpret_cast<uintptr_t>(states[previous].data()) >> 6;
            uintptr_t otherEnd = (reinterpret_cast<uintptr_t>(states[previous].data()) + owned - 1) >> 6;
            if (begin <= otherEnd && otherBegin <= end)
            {
                std::cerr << "PERF_STATE_LAYOUT invalid isolation" << std::endl;
                return false;
            }
        }
    }
    std::vector<std::vector<double>> measured(spec.m_threads);
    std::vector<uint64_t> failures(spec.m_threads, 0);
    std::vector<double> finished(spec.m_threads, 0);
    std::vector<std::vector<uint64_t>> firstFailure(spec.m_threads, std::vector<uint64_t>(5, 0));
    std::vector<LockFreeHashMapTestThread> workers;
    workers.reserve(spec.m_threads);
    for (int32_t thread = 0; thread < spec.m_threads; ++thread)
    {
        measured[thread].reserve(sampleAll ? iterations : (iterations - 1) / 127 + 1);
    }
    std::atomic<int32_t> ready(0);
    std::atomic<bool> start(false);
    std::atomic<bool> cancelled(false);
    int previousFailures = LockFreeHashMapTestThread::failures();
    // 工作函数借用本批夹具；单线程直接运行，多线程共用相同循环，不计线程退出时间。
    // 参数 thread 为工作线程编号，output 借用该线程的局部值；函数无返回值，异常由所有者或工作线程捕获。
    auto work = [&](int32_t thread, V& output)
    {
        uint32_t random = UINT32_C(0x5eed1234) + uint32_t(thread);
        size_t base = spec.m_sharedKeys ? 0 : size_t(thread) * owned;
        uint64_t errors = 0;
        // 只在独立延迟批次规划采样。按实际读写次数分层，尾段不足一百次时也纳入比例。
        const bool mixed = sampled && spec.m_operation == LockFreeHashMapPerfMixed;
        const size_t quota = sampleAll ? iterations : (iterations - 1) / 127 + 1;
        size_t reads = 0, writes = 0, writeQuota = 0, writeSamples = 0;
        size_t readPhase = 0, writePhase = 0;
        // 非混合负载以各线程不同的相位均匀取足配额，避免各线程总在首个调用采样。
        size_t phaseOffset = sampled && !mixed && !sampleAll ?
            static_cast<size_t>(uint64_t(iterations) * (2 * thread + 1) / (2 * spec.m_threads)) : 0;
        if (mixed)
        {
            const size_t percent = static_cast<size_t>(spec.m_readPercent);
            reads = iterations / 100 * percent + (std::min)(iterations % 100, percent);
            writes = iterations - reads;
            // 累计配额相减，所有线程合计与目标写样本数之差不超过半个样本。
            const uint64_t product = uint64_t(quota) * writes;
            const uint64_t previous = product * thread + iterations / 2;
            writeQuota = static_cast<size_t>((previous + product) / iterations - previous / iterations);
            readPhase = static_cast<size_t>(uint64_t(reads) * (2 * thread + 1) / (2 * spec.m_threads));
            writePhase = static_cast<size_t>(uint64_t(writes) * (2 * thread + 1) / (2 * spec.m_threads));
        }
        ready.fetch_add(1);
        while (!start.load())
        {
            std::this_thread::yield();
        }
        if (cancelled.load())
        {
            return;
        }
        for (size_t iteration = 0; iteration < iterations; ++iteration)
        {
            random = random * 1664525U + 1013904223U;
            size_t local = size_t(random >> 8) % owned;
            if (spec.m_history != 0)
            {
                local = spec.m_readHistoryKey ? 0 : 1 + size_t(random >> 8) % (owned - 1);
            }
            if (spec.m_operation == LockFreeHashMapPerfInsert || spec.m_operation == LockFreeHashMapPerfErase)
            {
                local = iteration;
            }
            size_t index = base + local;
            bool timed = false;
            if (mixed)
            {
                const bool writing = iteration % 100 >= size_t(spec.m_readPercent);
                size_t& phase = writing ? writePhase : readPhase;
                const size_t population = writing ? writes : reads;
                phase += writing ? writeQuota : quota - writeQuota;
                if (phase >= population)
                {
                    phase -= population;
                    timed = true;
                    writeSamples += writing ? 1 : 0;
                }
            }
            else if (sampled)
            {
                phaseOffset += quota;
                timed = phaseOffset >= iterations;
                if (timed)
                {
                    phaseOffset -= iterations;
                }
            }
            // 连续命中相同键时也必须交付新输出。清理成本计入吞吐，位于单次延迟采样之外。
            if (ReadOnly || (spec.m_operation == LockFreeHashMapPerfMixed && iteration % 100 < size_t(spec.m_readPercent)))
            {
                invalidateOutput(output);
            }
            double begin = timed ? LockFreeHashMapPerfModels::timestamp() : 0;
            bool ok = true;
            uint64_t reason = 100 + spec.m_operation;
            switch (ReadOnly ? LockFreeHashMapPerfMixed : spec.m_operation)
            {
            case LockFreeHashMapPerfMixed:
            {
                if (ReadOnly || iteration % 100 < size_t(spec.m_readPercent))
                {
                    // 读开始前已完成过写入，就不能再交付预填值。交叠的写允许在读返回前公布候选。
                    const uint32_t before = shared && !ReadOnly ? publication[index].load() : 0;
                    const bool found = map.get(keys[index], output);
                    if (!shared)
                    {
                        ok = found && output == candidates[index * 2 + states[thread][local]];
                    }
                    else
                    {
                        const uint32_t bit = !found || ReadOnly ? 0U :
                            (output == candidates[index * 2] ? 1U : (output == candidates[index * 2 + 1] ? 2U : 0U));
                        ok = bit != 0 ? ((before & bit) != 0 || (publication[index].load() & bit) != 0) :
                            (found && (before & 4U) == 0 && output == candidates[spec.m_keys * 2 + index]);
                    }
                    reason = !found ? 1 : 2;
                }
                else
                {
                    unsigned char next = static_cast<unsigned char>((states[thread][local] ^ 1) & 1);
                    const uint32_t bit = 1U << next;
                    const uint32_t before = shared ? publication[index].load() : 0;
                    if (shared && (before & bit) == 0)
                    {
                        publication[index].fetch_or(bit);
                    }
#if defined(LOCKFREEHASHMAP_PERF_DIAGNOSTIC) && !defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
                    // 诊断编译才展开失败状态，正式比较仍使用两种后端共有的 bool 接口
                    LockFreeHashMapResult written = map.trySet(keys[index], candidates[index * 2 + next]);
                    ok = written.m_committed;
                    reason = 1000 + written.m_status;
#else
                    ok = map.set(keys[index], candidates[index * 2 + next]);
                    reason = 3;
#endif
                    if (ok)
                    {
                        if (shared && (before & 4U) == 0)
                        {
                            publication[index].fetch_or(4U);
                        }
                        states[thread][local] = next;
                    }
                }
                break;
            }
            case LockFreeHashMapPerfMiss:
            {
                ok = !map.get(keys[spec.m_keys + index], output) && output == sentinel;
                break;
            }
            case LockFreeHashMapPerfContains:
            {
                ok = map.contains(keys[index]);
                break;
            }
            case LockFreeHashMapPerfContainsMiss:
            {
                ok = !map.contains(keys[spec.m_keys + index]);
                break;
            }
            case LockFreeHashMapPerfInsert:
            {
                ok = map.insert(keys[index], candidates[index * 2]);
                break;
            }
            case LockFreeHashMapPerfInsertExists:
            {
                ok = !map.insert(keys[index], candidates[index * 2 + 1]);
                break;
            }
            case LockFreeHashMapPerfErase:
            {
                ok = map.erase(keys[index]);
                break;
            }
            case LockFreeHashMapPerfChurn:
            {
                const unsigned char next = states[thread][local] ^ 1;
                const V& replacement = candidates[index * 2 + next];
                ok = map.erase(keys[index]) && map.set(keys[index], replacement) &&
                    map.get(keys[index], output) && output == replacement;
                states[thread][local] = next;
                break;
            }
            case LockFreeHashMapPerfSize:
            {
                ok = map.size() == spec.m_keys;
                break;
            }
            case LockFreeHashMapPerfVisit:
            {
                size_t visited = 0;
                // 借用键值并计数，检查回调次数及接口返回值一致
                size_t count = map.forEach([&visited](const K& key, const V& value)
                {
                    (void)key;
                    (void)value;
                    ++visited;
                });
                ok = count == spec.m_keys && visited == count;
                break;
            }
            case LockFreeHashMapPerfClear:
            {
                map.clear();
                break;
            }
            case LockFreeHashMapPerfRefill:
            {
                map.clear();
                for (size_t i = 0; i < spec.m_keys; ++i)
                {
                    ok = map.set(keys[i], candidates[i * 2]) && ok;
                }
                break;
            }
#if !defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
            case LockFreeHashMapPerfFind:
            case LockFreeHashMapPerfConditionalExists:
            case LockFreeHashMapPerfCompare:
            case LockFreeHashMapPerfConditionalErase:
            {
                typename Map::Snapshot snapshot;
                if (spec.m_operation == LockFreeHashMapPerfConditionalExists)
                {
                    const LockFreeHashMapResult exists = map.insertIfAbsent(keys[index], candidates[index * 2 + 1], snapshot);
                    ok = exists.m_status == LockFreeHashMapExists && !exists.m_committed;
                }
                else
                {
                    const LockFreeHashMapResult found = map.find(keys[index], snapshot);
                    ok = found.m_status == LockFreeHashMapOk && !found.m_committed;
                }
                const size_t current = index * 2 + states[thread][local];
                VersionCheck& expected = versions[thread][local];
                const uint64_t sequence = snapshot.m_version.m_sequence;
                ok = ok && snapshot.m_value && *snapshot.m_value == candidates[current] &&
                    snapshot.m_version.m_instance.get() == instance && sequence != 0 &&
                    (expected.second ? sequence != expected.first : sequence == expected.first);
                // 条件操作独占各自的键，每次成功都必须改变内容，下一次读取和最终整表检查独立核实。
                if (ok && spec.m_operation == LockFreeHashMapPerfCompare)
                {
                    const LockFreeHashMapResult changed = map.compareExchange(keys[index], snapshot.m_version, candidates[current ^ 1]);
                    ok = changed.m_committed && changed.m_status == LockFreeHashMapOk;
                    if (ok)
                    {
                        replaced[thread][iteration] = sequence;
                        expected = VersionCheck(sequence, true);
                        states[thread][local] ^= 1;
                    }
                }
                if (ok && spec.m_operation == LockFreeHashMapPerfConditionalErase)
                {
                    const LockFreeHashMapResult erased = map.eraseIf(keys[index], snapshot.m_version);
                    ok = erased.m_committed && erased.m_status == LockFreeHashMapOk;
                    if (ok)
                    {
                        const LockFreeHashMapResult inserted = map.insertIfAbsent(keys[index], candidates[current ^ 1], snapshot);
                        ok = inserted.m_committed && inserted.m_status == LockFreeHashMapOk &&
                            snapshot.m_value && *snapshot.m_value == candidates[current ^ 1] &&
                            snapshot.m_version.m_instance.get() == instance && snapshot.m_version.m_sequence != 0 &&
                            snapshot.m_version.m_sequence != sequence;
                        if (ok)
                        {
                            replaced[thread][iteration] = sequence;
                            expected = VersionCheck(snapshot.m_version.m_sequence, false);
                            states[thread][local] ^= 1;
                        }
                    }
                }
                break;
            }
#endif
            default:
            {
                ok = false;
                break;
            }
            }
            if (!ok)
            {
                if (++errors == 1)
                {
                    firstFailure[thread][0] = reason;
                    firstFailure[thread][1] = iteration;
                    firstFailure[thread][2] = index;
                    firstFailure[thread][3] = states[thread][local];
                    firstFailure[thread][4] = output == candidates[index * 2] ? 0 : (output == candidates[index * 2 + 1] ? 1 : 2);
                }
            }
            if (timed)
            {
                measured[thread].push_back(LockFreeHashMapPerfModels::timestamp() - begin);
            }
        }
        finished[thread] = LockFreeHashMapPerfModels::timestamp();
        failures[thread] = errors + (mixed && (writeSamples != writeQuota || measured[thread].size() != quota) ? 1 : 0);
    };
    double begin = 0;
    try
    {
        if (spec.m_threads == 1)
        {
            // 输出在计时前构造，避免把测试变量的分配成本计为容器操作。
            V output(sentinel);
            prepareOutput(output);
            start.store(true);
            begin = LockFreeHashMapPerfModels::timestamp();
            work(0, output);
        }
        else
        {
            for (int32_t thread = 0; thread < spec.m_threads; ++thread)
            {
                // 捕获线程编号副本，夹具借用期由下方 join 覆盖。
                workers.push_back(LockFreeHashMapTestThread([&, thread]()
                {
                    bool entered = false;
                    try
                    {
                        LockFreeHashMapPerfModels::bindWorker(static_cast<size_t>(thread));
                        // 各线程使用自己的栈输出，避免相邻输出格的伪共享掩盖容器读取成本。
                        // 构造发生在ready之前，失败也必须完成入场计数，防止控制线程无限等待。
                        V output(sentinel);
                        prepareOutput(output);
                        // 全部读者准备好之前不放行写入，每个线程只允许看到预填的独立初值。
                        if (shared)
                        {
                            for (size_t key = 0; key < spec.m_keys; ++key)
                            {
                                V observed(sentinel);
                                if (!map.get(keys[key], observed) || !(observed == candidates[spec.m_keys * 2 + key]))
                                {
                                    cancelled.store(true);
                                }
                            }
                        }
                        entered = true;
                        work(thread, output);
                    }
                    catch (...)
                    {
                        cancelled.store(true);
                        if (!entered)
                        {
                            ready.fetch_add(1);
                        }
                        throw;
                    }
                }));
            }
        }
    }
    catch (...)
    {
        cancelled.store(true);
        start.store(true);
        for (size_t i = 0; i < workers.size(); ++i)
        {
            workers[i].join();
        }
        throw;
    }
    while (ready.load() != spec.m_threads)
    {
        std::this_thread::yield();
    }
    try
    {
        if (spec.m_threads != 1)
        {
            begin = LockFreeHashMapPerfModels::timestamp();
        }
    }
    catch (...)
    {
        cancelled.store(true);
        start.store(true);
        for (size_t i = 0; i < workers.size(); ++i)
        {
            workers[i].join();
        }
        throw;
    }
    start.store(true);
    for (size_t i = 0; i < workers.size(); ++i)
    {
        workers[i].join();
    }
    seconds = *std::max_element(finished.begin(), finished.end()) - begin;
    if (cancelled.load() || *std::min_element(finished.begin(), finished.end()) <= begin)
    {
        return false;
    }
#if !defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
    // 本库矩阵请求的桶数均为二次幂，必须按指定桶数完成。标准表允许自动扩桶。
    if (bucketsBefore != spec.m_buckets || map.bucketCount() != spec.m_buckets)
    {
        return false;
    }
#endif
    if (sampled && samples.empty())
    {
        // 两种后端均在计时结束后记录实际桶数；std 保留正常自动扩桶，不伪称始终只有请求的桶数
        std::cout << "BUCKETS requested=" << spec.m_buckets << " before=" << bucketsBefore
            << " after=" << map.bucketCount() << std::endl;
    }
    uint64_t errors = 0;
    for (int32_t thread = 0; thread < spec.m_threads; ++thread)
    {
        errors += failures[thread];
        samples.insert(samples.end(), measured[thread].begin(), measured[thread].end());
    }
    bool empty = spec.m_operation == LockFreeHashMapPerfErase || spec.m_operation == LockFreeHashMapPerfClear;
    for (size_t i = 0; i < spec.m_keys; ++i)
    {
        // 停表后逐键重置，首键和相邻键均不能沿用旧输出通过检查。
        V output(sentinel);
        bool found = map.get(keys[i], output);
        // 独占键必须等于该线程最后一次成功写入，不能让丢失末次更新通过终态检查。
        bool valid = empty ? !found && output == sentinel : found;
        if (found && shared)
        {
            // 全局最后一次写入必为某个线程的末次成功写入。状态 2 表示该线程没有写过。
            bool changed = false;
            bool matches = false;
            for (int32_t worker = 0; worker < spec.m_threads; ++worker)
            {
                const size_t state = states[worker][i];
                if (state < 2)
                {
                    changed = true;
                    matches = matches || output == candidates[i * 2 + state];
                }
            }
            valid = changed ? matches : output == candidates[spec.m_keys * 2 + i];
        }
        else if (found && !empty)
        {
            const size_t state = states[i / owned][i % owned];
            // 独占纯写的键在首次成功写入前仍指向第三组初值。
            valid = output == candidates[state == 2 ? spec.m_keys * 2 + i : i * 2 + state];
        }
#if !defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
        if (versioned)
        {
            // 最后一次更新可能没有后续读取，停表后补查每个键，不把额外调用算入计时。
            const VersionCheck& expected = versions[i / owned][i % owned];
            typename Map::Snapshot finalEntry;
            const LockFreeHashMapResult result = map.find(keys[i], finalEntry);
            const uint64_t sequence = finalEntry.m_version.m_sequence;
            sequences.push_back(sequence);
            valid = valid && result.m_status == LockFreeHashMapOk && !result.m_committed && finalEntry.m_value &&
                *finalEntry.m_value == output && finalEntry.m_version.m_instance.get() == instance && sequence != 0 &&
                (expected.second ? sequence != expected.first : sequence == expected.first);
        }
#endif
        if (refill)
        {
            V previous(sentinel);
            if (map.contains(keys[i + spec.m_keys]) || map.get(keys[i + spec.m_keys], previous) || !(previous == sentinel))
            {
                valid = false;
            }
        }
        if (!valid)
        {
            ++errors;
        }
    }
#if !defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
    if (versioned)
    {
        // 在全部线程退出后合并，既能查出同键非相邻复用，也能查出跨键复用。
        for (size_t thread = 0; thread < replaced.size(); ++thread)
        {
            sequences.insert(sequences.end(), replaced[thread].begin(), replaced[thread].begin() + iterations);
        }
        std::sort(sequences.begin(), sequences.end());
        if (sequences.size() != spec.m_keys + (mutatingVersions ? spec.m_iterations : 0) ||
            sequences.front() == 0 || std::adjacent_find(sequences.begin(), sequences.end()) != sequences.end())
        {
            ++errors;
        }
    }
#endif
    if (map.size() != (empty ? 0 : spec.m_keys))
    {
        ++errors;
    }
    if (spec.m_operation == LockFreeHashMapPerfMiss)
    {
        // 预填只使用偶数下标，逐键使用非默认的奇数下标哨兵，抓取只改写一次的错误。
        for (size_t i = 0; i < spec.m_keys; ++i)
        {
            V output(candidates[i * 2 + 1]);
            if (map.get(keys[spec.m_keys + i], output) || !(output == candidates[i * 2 + 1]))
            {
                ++errors;
            }
        }
    }
    if (spec.m_operation == LockFreeHashMapPerfChurn)
    {
        // 覆盖写会掩盖假删除。独立延迟批结束后按相同种子重放，在每次回填前观察缺失。
        // 不把见证读计入吞吐或延迟，也不把重放视为对已经结束的每次删除的直接观察。
        if (sampled)
        {
            for (int32_t worker = 0; worker < spec.m_threads; ++worker)
            {
                uint32_t random = UINT32_C(0x5eed1234) + uint32_t(worker);
                for (size_t iteration = 0; iteration < iterations; ++iteration)
                {
                    random = random * 1664525U + 1013904223U;
                    const size_t local = size_t(random >> 8) % owned;
                    const size_t index = size_t(worker) * owned + local;
                    const unsigned char next = states[worker][local] ^ 1;
                    const V& replacement = candidates[index * 2 + next];
                    V output(sentinel);
                    if (!map.erase(keys[index]) || map.contains(keys[index]) || map.get(keys[index], output) ||
                        !(output == sentinel) || !map.set(keys[index], replacement) ||
                        !map.get(keys[index], output) || !(output == replacement))
                    {
                        ++errors;
                        break;
                    }
                    states[worker][local] = next;
                }
            }
        }
        // 仍要检查所有键，不能仅依赖随机序列覆盖。
        for (size_t i = 0; i < spec.m_keys; ++i)
        {
            V output(sentinel);
            if (!map.erase(keys[i]) || map.contains(keys[i]) || map.get(keys[i], output) || !(output == sentinel))
            {
                ++errors;
            }
        }
        if (map.size() != 0)
        {
            ++errors;
        }
    }
    if (errors != 0 || LockFreeHashMapTestThread::failures() != previousFailures)
    {
        std::cerr << "INVALID id=" << spec.m_id << " errors=" << errors << std::endl;
        for (int32_t thread = 0; thread < spec.m_threads; ++thread)
        {
            if (failures[thread])
            {
                std::cerr << "FIRST_FAILURE thread=" << thread << " reason=" << firstFailure[thread][0]
                    << " iteration=" << firstFailure[thread][1] << " key_index=" << firstFailure[thread][2]
                    << " expected_bit=" << firstFailure[thread][3] << " observed_bit=" << firstFailure[thread][4] << std::endl;
            }
        }
        return false;
    }
    return true;
}

template <typename K, typename V, typename H>
bool LockFreeHashMapPerformance::collections(const LockFreeHashMapPerfSpec& spec, const std::vector<K>& keys,
    const std::vector<V>& candidates, bool sampled, std::vector<double>& samples, double& seconds)
{
    if (spec.m_threads != 1 || keys.size() < spec.m_keys || candidates.size() / 2 < spec.m_keys)
    {
        return false;
    }
    // 在建表及任何计时前准备独立全集；每轮只排序借用指针，避免校验临时对象干扰析构计时。
    std::vector<K> expectedKeys;
    std::vector<V> expectedValues;
    std::vector<std::pair<K, V>> expectedPairs;
    std::vector<const K*> keyScratch;
    std::vector<const V*> valueScratch;
    std::vector<const std::pair<K, V>*> pairScratch;
    if (spec.m_operation == LockFreeHashMapPerfKeys)
    {
        expectedKeys.assign(keys.begin(), keys.begin() + spec.m_keys);
        if (!LockFreeHashMapPerfValidation::prepare(expectedKeys, keyScratch))
        {
            return false;
        }
        for (size_t i = 1; i < expectedKeys.size(); ++i)
        {
            if (expectedKeys[i - 1] == expectedKeys[i])
            {
                return false;
            }
        }
    }
    else if (spec.m_operation == LockFreeHashMapPerfValues)
    {
        expectedValues.reserve(spec.m_keys);
        for (size_t i = 0; i < spec.m_keys; ++i)
        {
            expectedValues.push_back(candidates[i * 2]);
        }
        if (!LockFreeHashMapPerfValidation::prepare(expectedValues, valueScratch))
        {
            return false;
        }
    }
    else if (spec.m_operation == LockFreeHashMapPerfPairs)
    {
        expectedPairs.reserve(spec.m_keys);
        for (size_t i = 0; i < spec.m_keys; ++i)
        {
            expectedPairs.emplace_back(keys[i], candidates[i * 2]);
        }
        if (!LockFreeHashMapPerfValidation::prepare(expectedPairs, pairScratch))
        {
            return false;
        }
        for (size_t i = 1; i < expectedPairs.size(); ++i)
        {
            if (expectedPairs[i - 1].first == expectedPairs[i].first)
            {
                return false;
            }
        }
    }
    else
    {
        return false;
    }
#if defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
    typedef LockFreeHashMapStdMutex<K, V, H> Map;
#else
    typedef LockFreeHashMap<K, V, H> Map;
#endif
    Map map(spec.m_buckets);
    for (size_t i = 0; i < spec.m_keys; ++i)
    {
        if (!map.set(keys[i], candidates[i * 2]))
        {
            return false;
        }
    }
    if (map.size() != spec.m_keys)
    {
        return false;
    }
    for (size_t i = 0; i < spec.m_keys; ++i)
    {
        V observed(candidates[i * 2 + 1]);
        if (!map.get(keys[i], observed) || !(observed == candidates[i * 2]))
        {
            return false;
        }
    }
    const size_t bucketsBefore = map.bucketCount();
    seconds = 0;
    for (size_t i = 0; i < spec.m_iterations; ++i)
    {
        bool valid = false;
        double elapsed = 0, cleanup = 0;
        if (spec.m_operation == LockFreeHashMapPerfKeys)
        {
            double begin = LockFreeHashMapPerfModels::timestamp();
            {
                std::vector<K> actual = map.keys();
                elapsed = LockFreeHashMapPerfModels::timestamp() - begin;
                valid = LockFreeHashMapPerfValidation::prepared(actual, expectedKeys, keyScratch);
                cleanup = LockFreeHashMapPerfModels::timestamp();
            }
            elapsed += LockFreeHashMapPerfModels::timestamp() - cleanup;
        }
        else if (spec.m_operation == LockFreeHashMapPerfValues)
        {
            double begin = LockFreeHashMapPerfModels::timestamp();
            {
                std::vector<V> actual = map.values();
                elapsed = LockFreeHashMapPerfModels::timestamp() - begin;
                valid = LockFreeHashMapPerfValidation::prepared(actual, expectedValues, valueScratch);
                cleanup = LockFreeHashMapPerfModels::timestamp();
            }
            elapsed += LockFreeHashMapPerfModels::timestamp() - cleanup;
        }
        else if (spec.m_operation == LockFreeHashMapPerfPairs)
        {
            double begin = LockFreeHashMapPerfModels::timestamp();
            {
                std::vector<std::pair<K, V>> actual = map.toVector();
                elapsed = LockFreeHashMapPerfModels::timestamp() - begin;
                valid = LockFreeHashMapPerfValidation::prepared(actual, expectedPairs, pairScratch);
                cleanup = LockFreeHashMapPerfModels::timestamp();
            }
            elapsed += LockFreeHashMapPerfModels::timestamp() - cleanup;
        }
        if (!valid || elapsed <= 0)
        {
            return false;
        }
        seconds += elapsed;
        if (sampled)
        {
            samples.push_back(elapsed);
        }
    }
    // 计时后既检查总数，也用不同的初值逐键验证输出，避免漏掉多余键或未交付的值。
    if (map.size() != spec.m_keys)
    {
        return false;
    }
    for (size_t i = 0; i < spec.m_keys; ++i)
    {
        V output(candidates[i * 2 + 1]);
        if (!map.get(keys[i], output) || !(output == candidates[i * 2]))
        {
            return false;
        }
    }
#if !defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
    // 本库矩阵请求的桶数均为二次幂，必须按指定桶数完成。标准表允许自动扩桶。
    if (bucketsBefore != spec.m_buckets || map.bucketCount() != spec.m_buckets)
    {
        return false;
    }
#endif
    if (sampled)
    {
        std::cout << "BUCKETS requested=" << spec.m_buckets << " before=" << bucketsBefore
            << " after=" << map.bucketCount() << std::endl;
    }
    return true;
}

template <typename K, typename V, typename H>
bool LockFreeHashMapPerformance::clearBatch(const LockFreeHashMapPerfSpec& spec, const std::vector<K>& keys,
    const std::vector<V>& candidates, bool sampled, std::vector<double>& samples, double& seconds)
{
#if defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
    typedef LockFreeHashMapStdMutex<K, V, H> Map;
#else
    typedef LockFreeHashMap<K, V, H> Map;
#endif
    if (spec.m_threads != 1 || spec.m_iterations == 0 || spec.m_iterations > LockFreeHashMapPerfModels::kClearTables)
    {
        return false;
    }
    std::vector<std::unique_ptr<Map>> maps;
    maps.reserve(spec.m_iterations);
    for (size_t i = 0; i < spec.m_iterations; ++i)
    {
        std::unique_ptr<Map> map(new Map(spec.m_buckets));
        for (size_t key = 0; key < spec.m_keys; ++key)
        {
            if (!map->set(keys[key], candidates[key * 2]))
            {
                return false;
            }
        }
#if !defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
        if (map->bucketCount() != spec.m_buckets)
        {
            return false;
        }
#endif
        if (map->size() != spec.m_keys)
        {
            return false;
        }
        for (size_t key = 0; key < spec.m_keys; ++key)
        {
            V observed(candidates[key * 2 + 1]);
            if (!map->get(keys[key], observed) || !(observed == candidates[key * 2]))
            {
                return false;
            }
        }
        maps.push_back(std::move(map));
    }
    // 建表和最后析构均在计时外；每次 clear 面对完整活跃表，不反复测已空表。
    double begin = LockFreeHashMapPerfModels::timestamp();
    for (size_t i = 0; i < maps.size(); ++i)
    {
        double before = sampled ? LockFreeHashMapPerfModels::timestamp() : 0;
        maps[i]->clear();
        if (sampled)
        {
            samples.push_back(LockFreeHashMapPerfModels::timestamp() - before);
        }
    }
    seconds = LockFreeHashMapPerfModels::timestamp() - begin;
    for (size_t i = 0; i < maps.size(); ++i)
    {
#if !defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
        if (maps[i]->bucketCount() != spec.m_buckets)
        {
            return false;
        }
#endif
        if (maps[i]->size() != 0)
        {
            return false;
        }
        for (size_t key = 0; key < spec.m_keys; ++key)
        {
            V output(candidates[key * 2 + 1]);
            if (maps[i]->get(keys[key], output) || !(output == candidates[key * 2 + 1]))
            {
                return false;
            }
        }
    }
    return seconds > 0;
}

#if defined(LOCKFREEHASHMAP_PERF_MEMORY)
template <typename K, typename V>
bool LockFreeHashMapPerformance::memory(const LockFreeHashMapPerfSpec& spec)
{
    size_t baseline = 0;
#if defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
    // v120 首次加锁可能初始化进程级运行库；先用纯 mutex 对照，不创建任何 Map
    LockFreeHashMapPerfMemory::s_tracking = true;
    for (size_t round = 0; round < 3; ++round)
    {
        {
            std::mutex control;
            std::lock_guard<std::mutex> guard(control);
        }
        size_t observed = LockFreeHashMapPerfMemory::s_bytes;
        if (round != 0 && observed != baseline)
        {
            LockFreeHashMapPerfMemory::s_tracking = false;
            std::cerr << "MEMORY_RUNTIME unstable baseline=" << baseline << " observed=" << observed << std::endl;
            return false;
        }
        baseline = observed;
    }
    LockFreeHashMapPerfMemory::s_tracking = false;
#endif
    // 保留累计字节计数和申请标记，不清零或忽略后来发生的真实释放
    std::cout << "MEMORY_RUNTIME retained=" << baseline << " control_net=0" << std::endl;
    std::vector<K> keys;
    std::vector<V> values;
    for (size_t i = 0; i < spec.m_keys; ++i)
    {
        keys.push_back(LockFreeHashMapPerfData<K>::make(i));
        values.push_back(LockFreeHashMapPerfData<V>::make(i + 1));
        values.push_back(LockFreeHashMapPerfData<V>::make(i + 1 + spec.m_keys));
    }
    // 两组交替写入的值均可能遗留，所有阶段的检查都要使用候选集合之外的哨兵。
    const V sentinel = LockFreeHashMapPerfData<V>::make(values.size() + 1);
    size_t retained = 0, afterClear = 0, afterFree = 0;
    uint64_t beforeWork = 0, workAllocations = 0;
    uint64_t beforeMap = LockFreeHashMapPerfMemory::s_allocations;
    bool correct = true;
    LockFreeHashMapPerfMemory::s_peak = baseline;
    {
        // 输出初值在计量前准备；若某个标准库赋值重新分配，须在核对净差前销毁输出。
        V output = sentinel;
        LockFreeHashMapPerfMemory::s_tracking = true;
        {
#if defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
            LockFreeHashMapStdMutex<K, V> map(spec.m_buckets);
#else
            LockFreeHashMap<K, V> map(spec.m_buckets);
            correct = map.bucketCount() == spec.m_buckets;
#endif
            for (size_t i = 0; i < spec.m_keys; ++i)
            {
                correct = map.set(keys[i], values[i * 2]) && correct;
            }
            /** 在更新覆盖预填数据之前、工作完成后及清空后逐键核对，隔离验证输出的申请。
            @param [in] empty 是否应当为空
            @param [in] iterations 已完成的更新次数
            @return 条目数、读回值或未命中保留输出均符合预期时返回 true
            */
            auto verifyTable = [&](bool empty, size_t iterations) -> bool
            {
                LockFreeHashMapPerfMemory::s_tracking = false;
                bool valid = map.size() == (empty ? 0 : spec.m_keys);
                for (size_t i = 0; i < spec.m_keys; ++i)
                {
                    const size_t writes = iterations / spec.m_keys + (i < iterations % spec.m_keys ? 1 : 0);
                    const size_t selected = i * 2 + writes % 2;
                    V observed(sentinel);
                    const bool found = map.get(keys[i], observed);
                    valid = (empty ? !found && observed == sentinel :
                        found && observed == values[selected]) && valid;
                }
                LockFreeHashMapPerfMemory::s_tracking = true;
                return valid;
            };
            correct = verifyTable(false, 0) && correct;
            beforeWork = LockFreeHashMapPerfMemory::s_allocations;
            for (size_t i = 0; i < spec.m_iterations; ++i)
            {
                size_t index = i % spec.m_keys;
                if (spec.m_operation == LockFreeHashMapPerfChurn)
                {
                    correct = map.erase(keys[index]) && correct;
                    LockFreeHashMapPerfMemory::s_tracking = false;
                    {
                        V removed(sentinel);
                        correct = !map.contains(keys[index]) && !map.get(keys[index], removed) &&
                            removed == sentinel && map.size() == spec.m_keys - 1 && correct;
                    }
                    LockFreeHashMapPerfMemory::s_tracking = true;
                }
                const V& candidate = values[index * 2 + ((i / spec.m_keys + 1) % 2)];
                correct = map.set(keys[index], candidate) && map.get(keys[index], output) && output == candidate && correct;
            }
            workAllocations = LockFreeHashMapPerfMemory::s_allocations - beforeWork;
            correct = LockFreeHashMapPerfMemory::s_bytes >= baseline && correct;
            retained = LockFreeHashMapPerfMemory::s_bytes >= baseline ? LockFreeHashMapPerfMemory::s_bytes - baseline : 0;
            correct = verifyTable(false, spec.m_iterations) && retained > 0 && correct;
            map.clear();
            correct = verifyTable(true, 0) && LockFreeHashMapPerfMemory::s_bytes >= baseline && correct;
            afterClear = LockFreeHashMapPerfMemory::s_bytes >= baseline ? LockFreeHashMapPerfMemory::s_bytes - baseline : 0;
            map.clearAndFreeMemory();
            correct = verifyTable(true, 0) && correct;
#if !defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
            LockFreeHashMapPoolStats stats = {};
            correct = map.bucketCount() == spec.m_buckets && map.poolStats(stats).m_status == LockFreeHashMapOk && stats.capacity == 0 &&
                stats.occupied == 0 && stats.retired == 0 && correct;
#endif
            correct = LockFreeHashMapPerfMemory::s_bytes >= baseline && correct;
            afterFree = LockFreeHashMapPerfMemory::s_bytes >= baseline ? LockFreeHashMapPerfMemory::s_bytes - baseline : 0;
#if !defined(LOCKFREEHASHMAP_PERF_STD_MUTEX)
            // 所有内存夹具都写入过非空表。固定元数据保留，池块释放必须能在堆计量中观察到。
            correct = afterFree < retained && correct;
#endif
        }
    }
    LockFreeHashMapPerfMemory::s_tracking = false;
    correct = correct && LockFreeHashMapPerfMemory::s_bytes == baseline;
    size_t difference = LockFreeHashMapPerfMemory::s_bytes >= baseline ? LockFreeHashMapPerfMemory::s_bytes - baseline : baseline - LockFreeHashMapPerfMemory::s_bytes;
    std::cout << "MEM id=" << spec.m_id << " name=" << spec.m_name << " retained=" << retained
        << " peak=" << LockFreeHashMapPerfMemory::s_peak - baseline << " allocations=" << LockFreeHashMapPerfMemory::s_allocations - beforeMap
        << " work_allocations=" << workAllocations << " after_clear=" << afterClear << " after_free=" << afterFree
        << " net=" << difference << " errors=" << (correct ? 0 : 1) << std::endl;
    return correct;
}
#endif