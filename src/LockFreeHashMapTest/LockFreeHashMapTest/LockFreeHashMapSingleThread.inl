#pragma once
#include <algorithm>
#include <atomic>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

template <typename V>
LockFreeHashMapSingleStd<V>::LockFreeHashMapSingleStd(size_t buckets) :
m_values(buckets)
{

}

template <typename V>
bool LockFreeHashMapSingleStd<V>::get(int32_t key, V& value) const
{
    typename std::unordered_map<int32_t, V>::const_iterator item = m_values.find(key);
    if (item == m_values.end())
    {
        return false;
    }
    value = item->second;
    return true;
}

template <typename V>
bool LockFreeHashMapSingleStd<V>::contains(int32_t key) const
{
    return m_values.find(key) != m_values.end();
}

template <typename V>
size_t LockFreeHashMapSingleStd<V>::count(int32_t key) const
{
    return m_values.count(key);
}

template <typename V>
V LockFreeHashMapSingleStd<V>::value(int32_t key) const
{
    typename std::unordered_map<int32_t, V>::const_iterator item = m_values.find(key);
    return item == m_values.end() ? V() : item->second;
}

template <typename V>
V& LockFreeHashMapSingleStd<V>::operator[](int32_t key)
{
    return m_values[key];
}

template <typename V>
bool LockFreeHashMapSingleStd<V>::set(int32_t key, const V& value)
{
    m_values[key] = value;
    return true;
}

template <typename V>
bool LockFreeHashMapSingleStd<V>::insert(int32_t key, const V& value)
{
    return m_values.emplace(key, value).second;
}

template <typename V>
bool LockFreeHashMapSingleStd<V>::erase(int32_t key)
{
    return m_values.erase(key) != 0;
}

template <typename V>
size_t LockFreeHashMapSingleStd<V>::size() const
{
    return m_values.size();
}

template <typename V>
bool LockFreeHashMapSingleStd<V>::empty() const
{
    return m_values.empty();
}

template <typename V>
size_t LockFreeHashMapSingleStd<V>::bucketCount() const
{
    return m_values.bucket_count();
}

template <typename V>
void LockFreeHashMapSingleStd<V>::clear()
{
    m_values.clear();
}

template <typename V>
template <typename F>
size_t LockFreeHashMapSingleStd<V>::forEach(const F& function) const
{
    size_t visited = 0;
    for (typename std::unordered_map<int32_t, V>::const_iterator item = m_values.begin(); item != m_values.end(); ++item)
    {
        function(item->first, item->second);
        ++visited;
    }
    return visited;
}

template <typename V>
std::vector<int32_t> LockFreeHashMapSingleStd<V>::keys() const
{
    std::vector<int32_t> output;
    output.reserve(m_values.size());
    for (typename std::unordered_map<int32_t, V>::const_iterator item = m_values.begin(); item != m_values.end(); ++item)
    {
        output.push_back(item->first);
    }
    return output;
}

template <typename V>
std::vector<V> LockFreeHashMapSingleStd<V>::values() const
{
    std::vector<V> output;
    output.reserve(m_values.size());
    for (typename std::unordered_map<int32_t, V>::const_iterator item = m_values.begin(); item != m_values.end(); ++item)
    {
        output.push_back(item->second);
    }
    return output;
}

template <typename V>
std::vector<std::pair<int32_t, V>> LockFreeHashMapSingleStd<V>::toVector() const
{
    std::vector<std::pair<int32_t, V>> output;
    output.reserve(m_values.size());
    for (typename std::unordered_map<int32_t, V>::const_iterator item = m_values.begin(); item != m_values.end(); ++item)
    {
        output.emplace_back(item->first, item->second);
    }
    return output;
}

template <typename V>
V LockFreeHashMapSingleData<V>::make(int32_t marker)
{
    return V(marker);
}

template <typename V>
uint64_t LockFreeHashMapSingleData<V>::marker(const V& value)
{
    return static_cast<uint64_t>(value);
}

template <typename V>
bool LockFreeHashMapSingleData<V>::released(const V& value)
{
    (void)value;
    return true;
}

inline void LockFreeHashMapSingleThread::compilerBarrier()
{
#if defined(_MSC_VER)
    _ReadWriteBarrier();
#else
    std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
}

template <typename V>
void LockFreeHashMapSingleThread::create(size_t count, std::unique_ptr<LockFreeHashMapSingleStd<V>>& map)
{
    map.reset(new LockFreeHashMapSingleStd<V>(count));
}

template <typename V>
void LockFreeHashMapSingleThread::create(size_t count, std::unique_ptr<LockFreeHashMap<int32_t, V>>& map)
{
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = count * 2 + 128;
    map.reset(new LockFreeHashMap<int32_t, V>(count, config));
    if (map->status() != LockFreeHashMapOk)
    {
        throw std::runtime_error("本库初始化失败");
    }
}

template <typename V>
void LockFreeHashMapSingleThread::reclaim(LockFreeHashMapSingleStd<V>& map)
{
    if (!map.empty())
    {
        throw std::runtime_error("标准表清空失败");
    }
}

template <typename V>
void LockFreeHashMapSingleThread::reclaim(LockFreeHashMap<int32_t, V>& map)
{
    for (size_t attempt = 0; attempt < 64; ++attempt)
    {
        if (map.maintain(map.bucketCount() + 8192).m_status != LockFreeHashMapOk)
        {
            throw std::runtime_error("本库维护失败");
        }
        LockFreeHashMapPoolStats stats;
        if (map.poolStats(stats).m_status != LockFreeHashMapOk)
        {
            throw std::runtime_error("本库资源查询失败");
        }
        if (stats.occupied == 0 && stats.retired == 0)
        {
            return;
        }
    }
    throw std::runtime_error("本库节点未完成回收");
}

template <typename Map, typename V, int32_t Operation>
LockFreeHashMapSingleSample LockFreeHashMapSingleThread::batch(const std::vector<int32_t>& order,
    const std::vector<V>& values, size_t loops)
{
    const size_t count = order.size();
    // 完整覆盖后交替两组候选，奇数轮保证整批写入失效也不能碰巧恢复初态。
    if ((Operation == SingleSet || Operation == SingleSubscriptWrite) && loops % 2 == 0)
    {
        ++loops;
    }
    const uint64_t valueSum = uint64_t(count) * (count + 1) / 2;
    const uint64_t keySum = uint64_t(count) * (count - 1) / 2;
    LockFreeHashMapSingleSample result;
    // 验证在计时之外进行，独立哨兵与两组合法值都不同。
    const V sentinel = LockFreeHashMapSingleData<V>::make(static_cast<int32_t>(count * 2 + 1));
    /** 逐键核对完整预填表，避免后续覆盖操作补建漏插的条目
    @param [in] target 已完成预填的表
    @return 数量、键和值均符合预期时为 true
    */
    auto filled = [&](Map& target) -> bool
    {
        if (target.size() != count || target.empty())
        {
            return false;
        }
        for (size_t i = 0; i < count; ++i)
        {
            V observed(sentinel);
            if (!target.get(order[i], observed) || !LockFreeHashMapSingleData<V>::matches(observed, values[order[i]]))
            {
                return false;
            }
        }
        return true;
    };
    const bool onePass = Operation == SingleInsertNew || Operation == SingleEraseHit;
    if (onePass || Operation == SingleClear || Operation == SingleClearReclaim)
    {
        // 短时清空采用更大满表批次；大表及包含实际回收的场景保留较小批次，控制内存峰值。
        // 每张表只做一轮新增或命中删除。小表预建多份，合并计时至少 256 次真实调用。
        const size_t mapCount = onePass ? (std::max)(size_t(1), size_t(256) / count) :
            (Operation == SingleClear && count <= 4096 ? LockFreeHashMapPerfModels::kClearTables : 64);
        std::vector<std::unique_ptr<Map>> maps(mapCount);
        for (size_t i = 0; i < maps.size(); ++i)
        {
            create(count, maps[i]);
            if (Operation == SingleInsertNew)
            {
                result.m_errors += !maps[i]->empty() || maps[i]->size() != 0;
                continue;
            }
            for (size_t j = 0; j < count; ++j)
            {
                if (!maps[i]->insert(order[j], values[order[j]]))
                {
                    throw std::runtime_error("批次夹具填充失败");
                }
            }
            if (!filled(*maps[i]))
            {
                throw std::runtime_error("计时前实际条目数或键值不符");
            }
        }
        result.m_bucketsBefore = maps[0]->bucketCount();
        double begin = timestamp();
        for (size_t i = 0; i < maps.size(); ++i)
        {
            if (onePass)
            {
                Map& target = *maps[i];
                for (size_t j = 0; j < count; ++j)
                {
                    compilerBarrier();
                    const int32_t key = order[j];
                    result.m_errors += !(Operation == SingleInsertNew ?
                        target.insert(key, values[key]) : target.erase(key));
                }
                continue;
            }
            maps[i]->clear();
            if (Operation == SingleClearReclaim)
            {
                reclaim(*maps[i]);
            }
        }
        result.m_seconds = timestamp() - begin;
        result.m_calls = onePass ? maps.size() * count : maps.size();
        result.m_bucketsAfter = maps[0]->bucketCount();
        for (size_t i = 0; i < maps.size(); ++i)
        {
            result.m_errors += maps[i]->size() != (Operation == SingleInsertNew ? count : 0);
            result.m_errors += maps[i]->empty() != (Operation != SingleInsertNew);
            for (size_t j = 0; j < count; ++j)
            {
                V observed(sentinel);
                const bool found = maps[i]->get(order[j], observed);
                result.m_errors += found != (Operation == SingleInsertNew);
                result.m_errors += !(observed == (Operation == SingleInsertNew ? values[order[j]] : sentinel));
            }
            if (Operation == SingleInsertNew)
            {
                maps[i]->clear();
            }
            reclaim(*maps[i]);
        }
        return result;
    }
    if (Operation == SingleLifecycle)
    {
        for (size_t loop = 0; loop < loops; ++loop)
        {
            double begin = timestamp();
            std::unique_ptr<Map> map;
            create(count, map);
            result.m_bucketsBefore = map->bucketCount();
            for (size_t i = 0; i < count; ++i)
            {
                result.m_errors += !map->insert(order[i], values[order[i]]);
            }
            result.m_seconds += timestamp() - begin;
            // 生命周期销毁前逐键核对，不能仅凭size正确接受缺值或键值错配；校验时间不计入吞吐。
            result.m_checksum += map->size();
            result.m_errors += !filled(*map);
            result.m_bucketsAfter = map->bucketCount();
            begin = timestamp();
            map.reset();
            result.m_seconds += timestamp() - begin;
        }
        result.m_calls = loops;
        result.m_errors += result.m_checksum != uint64_t(count) * loops;
        return result;
    }
    std::unique_ptr<Map> holder;
    create(count, holder);
    Map& map = *holder;
    for (size_t i = 0; i < count; ++i)
    {
        if (!map.insert(order[i], values[order[i]]))
        {
            throw std::runtime_error("夹具填充失败");
        }
    }
    if (!filled(map))
    {
        throw std::runtime_error("普通批次预填条目数或键值不符");
    }
    result.m_bucketsBefore = map.bucketCount();
    V output = sentinel;
    const bool whole = Operation >= SingleTraverse;
    const bool exports = Operation == SingleKeys || Operation == SingleValues || Operation == SinglePairs;
    std::vector<size_t> seen(whole ? count : 0, 0);
    std::vector<unsigned char> written(Operation == SingleMixed ? count : 0, 0);
    if (!whole && count != 0 && loops > (std::numeric_limits<size_t>::max)() / count)
    {
        throw std::runtime_error("单线程测量调用数溢出");
    }
    const size_t calls = whole ? loops : count * loops;
    double begin = timestamp();
    for (size_t i = 0; i < calls; ++i)
    {
        // 两角色共用编译器屏障；纯数量接口另外通过禁止跨单元优化的函数边界调用。
        compilerBarrier();
        // 九读一写与二次幂键数共享因子 2，奇数轮交换相邻位置，避免只更新一半键。
        const size_t swapBit = Operation == SingleMixed && (i & count) != 0 ? 1 : 0;
        int32_t key = order[(i & (count - 1)) ^ swapBit];
        if (Operation == SingleGetHit || Operation == SingleGetMiss)
        {
            bool found = map.get(Operation == SingleGetMiss ? key + static_cast<int32_t>(count) : key, output);
            result.m_errors += found != (Operation == SingleGetHit);
            if (Operation == SingleGetHit)
            {
                const uint64_t marker = LockFreeHashMapSingleData<V>::marker(output);
                result.m_checksum += marker;
                result.m_errors += marker != uint64_t(key + 1) || !LockFreeHashMapSingleData<V>::matches(output, values[key]);
            }
        }
        else if (Operation == SingleContainsHit || Operation == SingleContainsMiss)
        {
            result.m_checksum += map.contains(Operation == SingleContainsMiss ? key + static_cast<int32_t>(count) : key);
        }
        else if (Operation == SingleCountKey)
        {
            const size_t actual = map.count(key);
            result.m_checksum += actual;
            result.m_errors += actual != 1;
        }
        else if (Operation == SingleValue || Operation == SingleSubscriptRead)
        {
            output = Operation == SingleValue ? map.value(key) : V(map[key]);
            const uint64_t marker = LockFreeHashMapSingleData<V>::marker(output);
            result.m_checksum += marker;
            result.m_errors += marker != uint64_t(key + 1) || !LockFreeHashMapSingleData<V>::matches(output, values[key]);
        }
        else if (Operation == SingleSet)
        {
            result.m_errors += !map.set(key, values[(i & count) ? key : count + key]);
        }
        else if (Operation == SingleSubscriptWrite)
        {
            map[key] = values[(i & count) ? key : count + key];
        }
        else if (Operation == SingleInsertExists)
        {
            result.m_errors += map.insert(key, values[count + key]);
        }
        else if (Operation == SingleEraseMiss)
        {
            result.m_errors += map.erase(key + static_cast<int32_t>(count));
        }
        else if (Operation == SingleChurn)
        {
            result.m_errors += !map.erase(key);
            result.m_errors += !map.insert(key, values[key]);
        }
        else if (Operation == SingleMixed)
        {
            if (i % 10 == 9)
            {
                written[key] ^= 1;
                result.m_errors += !map.set(key, values[written[key] * count + key]);
            }
            else
            {
                // 两键模式跨扫描会连续读取同一键，不能让上一次输出代替本次赋值。
                if (count == 2)
                {
                    output = sentinel;
                }
                result.m_errors += !map.get(key, output);
                const uint64_t marker = LockFreeHashMapSingleData<V>::marker(output);
                result.m_checksum += marker;
                result.m_errors += marker != uint64_t(key + 1) + written[key] * count ||
                    !LockFreeHashMapSingleData<V>::matches(output, values[written[key] * count + key]);
            }
        }
        else if (Operation == SingleSize)
        {
            result.m_checksum += LockFreeHashMapSingleObservation::size(map);
        }
        else if (Operation == SingleEmpty)
        {
            result.m_checksum += LockFreeHashMapSingleObservation::empty(map);
        }
        else if (Operation == SingleTraverse)
        {
            // 借用当次键值并累加，两个容器承担相同的回调工作。
            size_t delivered = 0;
            size_t visited = map.forEach([&](const int32_t& entryKey, const V& entryValue)
            {
                ++delivered;
                const uint64_t marker = LockFreeHashMapSingleData<V>::marker(entryValue);
                result.m_checksum += static_cast<uint64_t>(entryKey) + marker;
                if (entryKey < 0 || static_cast<size_t>(entryKey) >= count ||
                    marker != static_cast<uint64_t>(entryKey) + 1 || !LockFreeHashMapSingleData<V>::matches(entryValue, values[entryKey]) || seen[entryKey] == i + 1)
                {
                    ++result.m_errors;
                    return;
                }
                seen[entryKey] = i + 1;
            });
            result.m_errors += visited != count || delivered != count;
        }
        else if (exports)
        {
            // 每次只计入实际导出结果的获取和释放，排除逐项检查与无关向量的析构。
            std::vector<int32_t> exportedKeys;
            std::vector<V> exportedValues;
            std::vector<std::pair<int32_t, V>> exportedPairs;
            const double started = timestamp();
            if (Operation == SingleKeys)
            {
                exportedKeys = map.keys();
            }
            else if (Operation == SingleValues)
            {
                exportedValues = map.values();
            }
            else
            {
                exportedPairs = map.toVector();
            }
            result.m_seconds += timestamp() - started;
            const size_t total = Operation == SingleKeys ? exportedKeys.size() :
                (Operation == SingleValues ? exportedValues.size() : exportedPairs.size());
            result.m_errors += total != count;
            for (size_t index = 0; index < total; ++index)
            {
                const uint64_t marker = Operation == SingleKeys ? static_cast<uint64_t>(exportedKeys[index]) + 1 :
                    LockFreeHashMapSingleData<V>::marker(Operation == SingleValues ? exportedValues[index] : exportedPairs[index].second);
                if (marker == 0 || marker > count || seen[marker - 1] == i + 1 ||
                    (Operation == SinglePairs && exportedPairs[index].first != static_cast<int32_t>(marker - 1)))
                {
                    ++result.m_errors;
                    continue;
                }
                // 共享值还要保持指向原对象，仅凭解引用后的整数相同无法验证这一点。
                if (Operation != SingleKeys)
                {
                    const V& item = Operation == SingleValues ? exportedValues[index] : exportedPairs[index].second;
                    result.m_errors += !LockFreeHashMapSingleData<V>::matches(item, values[static_cast<size_t>(marker - 1)]);
                }
                seen[marker - 1] = i + 1;
            }
            const double releasing = timestamp();
            if (Operation == SingleKeys)
            {
                std::vector<int32_t>().swap(exportedKeys);
            }
            else if (Operation == SingleValues)
            {
                std::vector<V>().swap(exportedValues);
            }
            else
            {
                std::vector<std::pair<int32_t, V>>().swap(exportedPairs);
            }
            result.m_seconds += timestamp() - releasing;
        }
    }
    if (!exports)
    {
        result.m_seconds = timestamp() - begin;
    }
    if (Operation == SingleGetMiss)
    {
        // 预填只有前半组，选择非默认且不在表内的输出哨兵。
        result.m_errors += !LockFreeHashMapSingleData<V>::matches(output, sentinel);
        for (size_t i = 0; i < count; ++i)
        {
            output = values[count + i];
            result.m_errors += map.get(static_cast<int32_t>(count + i), output) || !LockFreeHashMapSingleData<V>::matches(output, values[count + i]);
        }
    }
    result.m_calls = calls;
    result.m_bucketsAfter = map.bucketCount();
    uint64_t expected = 0;
    if (Operation == SingleGetHit || Operation == SingleValue || Operation == SingleSubscriptRead)
    {
        expected = valueSum * loops;
    }
    else if (Operation == SingleContainsHit || Operation == SingleCountKey)
    {
        expected = calls;
    }
    else if (Operation == SingleSize)
    {
        expected = uint64_t(count) * calls;
    }
    else if (Operation == SingleTraverse)
    {
        expected = (keySum + valueSum) * loops;
    }
    std::vector<unsigned char> states(count, 0);
    if (Operation == SingleMixed)
    {
        // 独立数组模型在计时外重放，不以另一容器的输出当作正确答案。
        for (size_t i = 0; i < calls; ++i)
        {
            const size_t offset = i % count;
            const size_t position = (i / count) % 2 == 0 ? offset : (offset % 2 == 0 ? offset + 1 : offset - 1);
            size_t key = order[position];
            if (i % 10 == 9)
            {
                states[key] ^= 1;
            }
            else
            {
                expected += key + 1 + states[key] * count;
            }
        }
    }
    result.m_errors += result.m_checksum != expected;
    result.m_errors += map.size() != count;
    for (size_t i = 0; i < count; ++i)
    {
        const bool updated = Operation == SingleSet || Operation == SingleSubscriptWrite ||
            (Operation == SingleMixed && states[i]);
        V observed(sentinel);
        result.m_errors += !map.get(static_cast<int32_t>(i), observed) ||
            !LockFreeHashMapSingleData<V>::matches(observed, values[updated ? count + i : i]);
    }
    if (Operation == SingleSet || Operation == SingleSubscriptWrite)
    {
        // 正式批次以第二组值结束。停表后反向覆盖，防止每键仅第一次更新生效也通过。
        for (size_t i = 0; i < count; ++i)
        {
            const int32_t key = order[i];
            if (Operation == SingleSet)
            {
                result.m_errors += !map.set(key, values[key]);
            }
            else
            {
                map[key] = values[key];
            }
        }
        for (size_t i = 0; i < count; ++i)
        {
            output = values[count + i];
            result.m_errors += !map.get(static_cast<int32_t>(i), output) || !LockFreeHashMapSingleData<V>::matches(output, values[i]);
        }
        result.m_errors += map.size() != count;
    }
    map.clear();
    reclaim(map);
    return result;
}

template <typename V, int32_t Operation>
bool LockFreeHashMapSingleThread::compare(const char* name, const std::vector<int32_t>& order,
    const std::vector<V>& values, size_t rounds, double milliseconds, std::ofstream& raw, std::ofstream& summary)
{
    typedef LockFreeHashMap<int32_t, V> Current;
    typedef LockFreeHashMapSingleStd<V> Standard;
    size_t loops[2] = { 1, 1 };
    // 计时结束后按批检查候选拥有关系。仅修改该批的错误数，不让泄漏批写入成功行。
    const auto checkOwners = [&](LockFreeHashMapSingleSample& sample)
    {
        for (size_t i = 0; i < values.size(); ++i)
        {
            if (!LockFreeHashMapSingleData<V>::released(values[i]))
            {
                ++sample.m_errors;
                break;
            }
        }
    };
    const bool fixed = Operation == SingleInsertNew || Operation == SingleEraseHit || Operation == SingleClear || Operation == SingleClearReclaim;
    // 每批单独捕获异常，预热失败记为第零轮。失败样本不生成有效耗时或进入中位数。
    const auto measure = [&](size_t role, size_t round, size_t slot, double& nanos) -> bool
    {
        LockFreeHashMapSingleSample sample;
        bool exception = false;
        try
        {
            sample = role == 0 ? batch<Current, V, Operation>(order, values, loops[role]) :
                batch<Standard, V, Operation>(order, values, loops[role]);
            checkOwners(sample);
        }
        catch (...)
        {
            exception = true;
            ++sample.m_errors;
        }
        // 可重复的预热可能落在同一时钟刻度，允许先倍增批长。
        const bool valid = !sample.m_errors && sample.m_calls &&
            (sample.m_seconds > 0 || (!round && !fixed && loops[role] < 1048576 && sample.m_seconds == 0));
        if (!round && valid)
        {
            nanos = sample.m_seconds * 1e9;
            return true;
        }
        raw << name << ',' << order.size() << ',' << Operation << ',' << operationName(Operation) << ','
            << round << ',' << slot << ',' << (role == 0 ? "current" : "std_unlocked") << ','
            << (Operation >= SingleTraverse ? sample.m_calls : sample.m_calls / order.size())
            << ',' << sample.m_calls << ',' << sample.m_seconds << ',';
        if (valid)
        {
            nanos = sample.m_seconds * 1e9 / double(sample.m_calls);
            raw << nanos;
        }
        raw << ',' << sample.m_checksum << ',' << sample.m_errors << ',' << sample.m_bucketsBefore << ','
            << sample.m_bucketsAfter << ',' << (valid ? "PASS" : (exception ? "EXCEPTION" : "FAILED")) << '\n';
        if (!valid)
        {
            raw.flush();
            std::cerr << "FAILED " << name << " " << order.size() << " " << operationName(Operation)
                << " role=" << role << " round=" << round << " errors=" << sample.m_errors << std::endl;
        }
        return valid && raw.good();
    };
    for (size_t role = 0; role < 2; ++role)
    {
        for (;;)
        {
            double duration = 0;
            if (!measure(role, 0, role + 1, duration))
            {
                return false;
            }
            if (fixed || duration >= milliseconds * 1e6 || loops[role] >= 1048576)
            {
                break;
            }
            loops[role] *= 2;
        }
    }
    std::vector<double> current;
    std::vector<double> standard;
    std::vector<double> paired;
    for (size_t round = 0; round < rounds; ++round)
    {
        double nanos[2] = {};
        for (size_t slot = 0; slot < 2; ++slot)
        {
            size_t role = (round + slot + static_cast<size_t>(Operation)) % 2;
            if (!measure(role, round + 1, slot + 1, nanos[role]))
            {
                return false;
            }
        }
        current.push_back(nanos[0]);
        standard.push_back(nanos[1]);
        paired.push_back((nanos[1] / nanos[0] - 1) * 100);
    }
    std::sort(current.begin(), current.end());
    std::sort(standard.begin(), standard.end());
    std::sort(paired.begin(), paired.end());
    double currentMedian = current[rounds / 2];
    double standardMedian = standard[rounds / 2];
    raw.flush();
    std::cout << name << " keys=" << order.size() << " " << operationName(Operation)
        << " current_ns=" << currentMedian << " std_ns=" << standardMedian << " throughput_change_pct="
        << (standardMedian / currentMedian - 1) * 100 << std::endl;
    if (!raw.good() || !std::cout.good())
    {
        return false;
    }
    summary << name << ',' << order.size() << ',' << Operation << ',' << operationName(Operation) << ',' << rounds << ','
        << currentMedian << ',' << standardMedian << ',' << (standardMedian / currentMedian - 1) * 100 << ','
        << 1e9 / currentMedian << ',' << 1e9 / standardMedian << ',' << current.front() << ',' << current.back() << ','
        << standard.front() << ',' << standard.back() << ',' << paired[rounds / 2] << ",PASS\n";
    summary.flush();
    return summary.good();
}

template <typename V>
bool LockFreeHashMapSingleThread::suite(const char* name, size_t count, size_t rounds, double milliseconds,
    int32_t first, int32_t last, std::ofstream& raw, std::ofstream& summary)
{
    std::vector<int32_t> order;
    order.reserve(count);
    for (size_t i = 0; i < count; ++i)
    {
        order.push_back(static_cast<int32_t>(i));
    }
    // 将候选所有权限制在一个项目内。其他项目持有的异常残留不能污染本次引用计数。
    const auto prepare = [count](std::vector<V>& values)
    {
        values.reserve(count * 2);
        for (size_t i = 0; i < count * 2; ++i)
        {
            values.push_back(LockFreeHashMapSingleData<V>::make(static_cast<int32_t>(i + 1)));
        }
    };
    uint32_t random = UINT32_C(0x1234abcd);
    for (size_t i = count - 1; i > 0; --i)
    {
        random = random * 1664525U + 1013904223U;
        std::swap(order[i], order[static_cast<size_t>(random) % (i + 1)]);
    }
    // 各项目独立预热和构造容器，失败只使当前项目的统计失效。
    bool passed = true;
#define LOCKFREEHASHMAP_SINGLE_CASE(id) \
    if (first <= id && last >= id) \
    { \
        bool valid = false; \
        try \
        { \
            std::vector<V> values; \
            prepare(values); \
            valid = compare<V, id>(name, order, values, rounds, milliseconds, raw, summary); \
        } \
        catch (...) \
        { \
            std::cerr << "EXCEPTION " << name << " " << count << " " << operationName(id) << std::endl; \
        } \
        if (!valid) \
        { \
            passed = false; \
            summary << name << ',' << count << ',' << id << ',' << operationName(id) << ",0,,,,,,,,,,,FAILED" << std::endl; \
        } \
    }
    LOCKFREEHASHMAP_SINGLE_CASE(SingleGetHit)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleGetMiss)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleContainsHit)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleContainsMiss)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleCountKey)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleValue)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleSubscriptRead)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleSet)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleSubscriptWrite)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleInsertNew)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleInsertExists)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleEraseHit)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleEraseMiss)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleChurn)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleMixed)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleSize)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleEmpty)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleTraverse)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleKeys)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleValues)
    LOCKFREEHASHMAP_SINGLE_CASE(SinglePairs)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleClear)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleClearReclaim)
    LOCKFREEHASHMAP_SINGLE_CASE(SingleLifecycle)
#undef LOCKFREEHASHMAP_SINGLE_CASE
    return passed;
}