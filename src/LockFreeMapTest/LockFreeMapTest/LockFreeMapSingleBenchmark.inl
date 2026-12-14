#pragma once
#include <algorithm>
#include <iostream>
#include <iterator>
#ifdef _MSC_VER
#include <intrin.h>
#endif

inline void LockFreeMapSingleBenchmark::barrier(const void* container)
{
#ifdef _MSC_VER
    (void)container;
    _ReadWriteBarrier();
#else
    __asm__ __volatile__("" : : "g"(container) : "memory");
#endif
}

template <size_t Operation, bool Verify>
bool LockFreeMapSingleBenchmark::exercise(LockFreeMapSingleContainer& map,
    const std::vector<uint32_t>& queries, uint64_t iterations, uint64_t& checksum)
{
    const size_t keys = queries.size();
    checksum = 0;
    for (uint64_t index = 0; index < iterations; ++index)
    {
        barrier(&map);
        const uint32_t key = Operation == 0 ? static_cast<uint32_t>(index & (keys - 1)) * 2 :
            queries[static_cast<size_t>(index) & (keys - 1)];
        uint64_t value = 0;
        uint32_t foundKey = Operation == 9 ? UINT32_MAX : 0;
        bool success = true;
        // 逐次预检用不同于初始值的高位载荷，防止未发生的写入恰好等于原值。
        const uint64_t payload = Verify ? UINT64_MAX - index : index + 1;
#ifdef LOCK_FREE_MAP_SINGLE_STD
        if (Operation <= 2)
        {
            map[key] = payload;
            value = payload;
        }
        else if (Operation == 3)
        {
            success = !map.insert(std::make_pair(key, UINT64_MAX)).second;
        }
        else if (Operation == 4 || Operation == 5 || Operation == 6 || Operation == 13)
        {
            const uint32_t lookup = key + (Operation == 5 ? 1 : 0);
            const LockFreeMapSingleContainer::const_iterator item = map.find(lookup);
            success = (item != map.end()) == (Operation != 5);
            value = item == map.end() ? 0 : item->second;
        }
        else if (Operation == 7)
        {
            value = map.find(key) != map.end() ? 1 : 0;
        }
        else if (Operation == 8)
        {
            value = map.count(key);
        }
        else if (Operation == 9 || Operation == 10)
        {
            LockFreeMapSingleContainer::const_iterator item = Operation == 9 ? map.begin() : std::prev(map.end());
            foundKey = item->first;
            value = item->second;
        }
        else if (Operation == 11 || Operation == 12)
        {
            const LockFreeMapSingleContainer::const_iterator item = Operation == 11 ?
                map.lower_bound(key + 1) : map.upper_bound(key);
            success = (item != map.end()) == (key != (keys - 1) * 2);
            if (item != map.end())
            {
                foundKey = item->first;
                value = item->second;
            }
        }
        else if (Operation == 14)
        {
            success = map.erase(key + 1) == 0;
        }
        else if (Operation == 15 || Operation == 16)
        {
            if (Operation == 15)
            {
                success = map.erase(key) == 1;
            }
            else
            {
                const LockFreeMapSingleContainer::iterator item = map.find(key);
                success = item != map.end();
                if (success)
                {
                    value = item->second;
                    map.erase(item);
                }
            }
            success = insert(map, key) && success;
        }
        else if (Operation == 17)
        {
            size_t position = 0;
            for (LockFreeMapSingleContainer::const_iterator item = map.begin(); item != map.end(); ++item)
            {
                if (Verify)
                {
                    success = success && item->first == position * 2 && item->second == item->first + 17;
                    ++position;
                }
                value += item->first + item->second;
            }
            success = success && (!Verify || position == keys);
        }
#else
        if (Operation <= 2)
        {
            if (Operation == 2)
            {
                map[key] = payload;
            }
            else
            {
                success = map.set(key, payload);
            }
            value = payload;
        }
        else if (Operation == 3)
        {
            if (Verify)
            {
                // 所有重复候选均不同于现值。即便值相同，也不能默默替换原凭据。
                uint64_t stored = 0;
                LockFreeMapToken before, after;
                success = map.lockFreeMapGet(key, stored, before) == LOCK_FREE_MAP_OK &&
                    stored == uint64_t(key) + 17 && before.m_identity && before.m_version != 0 &&
                    !map.insert(key, UINT64_MAX) && map.tryInsert(key, UINT64_MAX) == LOCK_FREE_MAP_EXISTS &&
                    map.lockFreeMapGet(key, stored, after) == LOCK_FREE_MAP_OK && stored == uint64_t(key) + 17 &&
                    before.m_identity == after.m_identity && before.m_version == after.m_version;
            }
            else
            {
                success = !map.insert(key, UINT64_MAX);
            }
        }
        else if (Operation == 4 || Operation == 5)
        {
            success = map.get(key + (Operation == 5 ? 1 : 0), value) == (Operation != 5);
            if (Verify && Operation == 5)
            {
                uint64_t missing = 0;
                LockFreeMapToken token;
                success = success && map.lockFreeMapGet(key + 1, missing, token) == LOCK_FREE_MAP_NOT_FOUND;
            }
        }
        else if (Operation == 6)
        {
            value = map.value(key, 0);
        }
        else if (Operation == 7)
        {
            value = map.contains(key) ? 1 : 0;
        }
        else if (Operation == 8)
        {
            value = map.count(key);
        }
        else if (Operation == 9 || Operation == 10)
        {
            success = Operation == 9 ? map.first(foundKey, value) : map.last(foundKey, value);
        }
        else if (Operation == 11 || Operation == 12)
        {
            success = (Operation == 11 ? map.lowerBound(key + 1, foundKey, value) :
                map.upperBound(key, foundKey, value)) == (key != (keys - 1) * 2);
        }
        else if (Operation == 13)
        {
            unsigned calls = 0;
            /** 将本次借用值写入局部value供校验，仅在计时外核对调用次数，不保留借用引用
            @param [in] borrowed 本次输入值；引用仅在当前回调期间借用，不向外保存
            */
            success = map.lockFreeMapVisit(key, [&](const uint64_t& borrowed) -> void
            {
                if (Verify)
                {
                    ++calls;
                }
                value = borrowed;
            }) == LOCK_FREE_MAP_OK && (!Verify || calls == 1);
        }
        else if (Operation == 14)
        {
            success = !map.erase(key + 1);
            if (Verify)
            {
                success = success && map.tryErase(key + 1) == LOCK_FREE_MAP_NOT_FOUND;
            }
        }
        else if (Operation == 15 || Operation == 16)
        {
            success = Operation == 15 ? map.erase(key) :
                map.lockFreeMapExtract(key, value) == LOCK_FREE_MAP_COMMITTED;
            success = insert(map, key) && success;
        }
        else if (Operation == 17)
        {
            size_t position = 0;
            // 累加整张表中的每个键值；遍历结果参与最终校验
            /** 累加整张表的键和值到本次校验和
            @param [in] itemKey 当前受保护条目的键，仅回调期间借用
            @param [in] itemValue 本次输入值；引用仅在当前回调期间借用，不向外保存
            */
            const size_t completed = map.forEach([&](const uint32_t& itemKey, const uint64_t& itemValue) -> void
            {
                if (Verify)
                {
                    success = success && itemKey == position * 2 && itemValue == itemKey + 17;
                    ++position;
                }
                value += itemKey + itemValue;
            });
            success = success && completed == keys && (!Verify || position == keys);
        }
#endif
        if (Operation == 18)
        {
#ifdef LOCK_FREE_MAP_SINGLE_STD
            std::vector<uint32_t> items;
            items.reserve(map.size());
            for (LockFreeMapSingleContainer::const_iterator item = map.begin(); item != map.end(); ++item)
            {
                items.push_back(item->first);
            }
#else
            const std::vector<uint32_t> items = map.keys();
#endif
            barrier(items.data());
            success = items.size() == keys;
            if (Verify && success)
            {
                for (size_t item = 0; item < keys; ++item)
                {
                    if (items[item] != item * 2)
                    {
                        return false;
                    }
                }
            }
            value = success ? items.front() + items[keys / 2] + items.back() : 0;
        }
        else if (Operation == 19)
        {
#ifdef LOCK_FREE_MAP_SINGLE_STD
            std::vector<uint64_t> items;
            items.reserve(map.size());
            for (LockFreeMapSingleContainer::const_iterator item = map.begin(); item != map.end(); ++item)
            {
                items.push_back(item->second);
            }
#else
            const std::vector<uint64_t> items = map.values();
#endif
            barrier(items.data());
            success = items.size() == keys;
            if (Verify && success)
            {
                for (size_t item = 0; item < keys; ++item)
                {
                    if (items[item] != item * 2 + 17)
                    {
                        return false;
                    }
                }
            }
            value = success ? items.front() + items[keys / 2] + items.back() : 0;
        }
        else if (Operation == 20)
        {
#ifdef LOCK_FREE_MAP_SINGLE_STD
            std::vector<std::pair<uint32_t, uint64_t>> items;
            items.reserve(map.size());
            for (LockFreeMapSingleContainer::const_iterator item = map.begin(); item != map.end(); ++item)
            {
                items.emplace_back(item->first, item->second);
            }
#else
            const std::vector<std::pair<uint32_t, uint64_t>> items = map.toVector();
#endif
            barrier(items.data());
            success = items.size() == keys;
            if (Verify && success)
            {
                for (size_t item = 0; item < keys; ++item)
                {
                    if (items[item].first != item * 2 || items[item].second != item * 2 + 17)
                    {
                        return false;
                    }
                }
            }
            value = success ? items.front().first + items.front().second + items[keys / 2].first +
                items[keys / 2].second + items.back().first + items.back().second : 0;
        }
        else if (Operation == 21 || Operation == 22)
        {
            // 每轮包含从空表插入全部键及清空，后续回收工作也进入稳定态计时
            for (size_t item = 0; item < keys; ++item)
            {
                success = insert(map, static_cast<uint32_t>(item * 2)) && success;
            }
            value = map.size();
            success = value == keys && success;
            if (Verify)
            {
                std::vector<uint64_t> inserted(keys);
                for (size_t item = 0; item < keys; ++item)
                {
                    inserted[item] = item * 2 + 17;
                }
                if (!validate(map, inserted))
                {
                    return false;
                }
            }
#ifdef LOCK_FREE_MAP_SINGLE_STD
            map.clear();
#else
            if (Operation == 21)
            {
                map.clear();
            }
            else
            {
                map.clearAndFreeMemory();
            }
#endif
            success = map.empty() && success;
        }
        if (Verify)
        {
            // 单次校验和不能识别两个键的结果相互交换，计时外逐个核对操作自身的结果。
            if (Operation <= 2)
            {
#ifdef LOCK_FREE_MAP_SINGLE_STD
                const auto written = map.find(key);
                if (written == map.end() || written->second != payload)
#else
                uint64_t written = 0;
                if (!map.get(key, written) || written != payload)
#endif
                {
                    return false;
                }
            }
            else if (Operation == 4 || Operation == 6 || Operation == 13 || Operation == 16)
            {
                if (value != uint64_t(key) + 17)
                {
                    return false;
                }
            }
            else if (Operation == 7 || Operation == 8)
            {
                if (value != 1)
                {
                    return false;
                }
            }
            else if (Operation == 9 || Operation == 10)
            {
                const size_t endpoint = Operation == 9 ? 0 : (keys - 1) * 2;
                if (foundKey != endpoint || value != endpoint + 17)
                {
                    return false;
                }
            }
            else if ((Operation == 11 || Operation == 12) && key != (keys - 1) * 2)
            {
                if (foundKey != key + 2 || value != key + 19)
                {
                    return false;
                }
            }
        }
        if (!success)
        {
            return false;
        }
        // 未命中时只校验返回值，输出位置可以保留旧内容。
        if (Operation != 5 && !((Operation == 11 || Operation == 12) && key == (keys - 1) * 2))
        {
            checksum += value + foundKey;
        }
    }
    return true;
}

template <size_t Operation>
bool LockFreeMapSingleBenchmark::sample(const char* name, uint32_t keys, uint64_t iterations, unsigned records)
{
    LockFreeMapSingleContainer map;
    std::vector<uint32_t> queries(keys);
    std::vector<uint64_t> expected(Operation >= 21 ? 0 : keys);
    for (uint32_t index = 0; index < keys; ++index)
    {
        queries[index] = index * 2;
        if (Operation < 21)
        {
            expected[index] = index * 2 + 17;
            if (!insert(map, index * 2))
            {
                return false;
            }
        }
    }
#ifdef LOCK_FREE_MAP_SINGLE_STD
    (void)records;
#else
    if (records > 1)
    {
        size_t released = 0;
        if (!registerReaders(map, 1, records, true) || map.lockFreeMapStats().activeOperations != 0 ||
            map.lockFreeMapMaintain(65536, released) != LOCK_FREE_MAP_OK || !validate(map, expected))
        {
            return false;
        }
    }
#endif
    // 固定种子的 Fisher-Yates 排列；生成和求模均在计时区外
    uint32_t random = 2463534242U;
    for (size_t index = keys - 1; index > 0; --index)
    {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        std::swap(queries[index], queries[random % (index + 1)]);
    }
    uint64_t count = 1;
    uint64_t checksum = 0;
    uint64_t elapsed = 0;
    // 完整走一遍每个查询或一轮批量操作，逐键验证不进入校准及正式计时。
    if (Operation <= 2)
    {
        if (!exercise<Operation, true>(map, queries, keys + 1, checksum) || map.size() != keys)
        {
            return false;
        }
    }
    else if (!exercise<Operation, true>(map, queries, Operation >= 17 ? 1 : keys, checksum) ||
        !validate(map, expected))
    {
        return false;
    }
#ifndef LOCK_FREE_MAP_SINGLE_STD
    // 独立运行单项也必须排除恒真和恒假实现。选取同一张表中的偶数键和相邻缺失键。
    if (Operation == 4 || Operation == 5 || Operation == 7 || Operation == 8 || Operation == 14)
    {
        uint64_t hit = 0;
        if (!map.get(0, hit) || hit != 17 || map.get(1, hit) ||
            !map.contains(0) || map.contains(1) || map.count(0) != 1 || map.count(1) != 0)
        {
            return false;
        }
        if (Operation == 14 && (!map.erase(0) || map.get(0, hit) || !insert(map, 0) || !validate(map, expected)))
        {
            return false;
        }
    }
    // 布尔接口无法反映记录耗尽，预检后还须确认没有泄漏保护记录。
    if (map.lockFreeMapStats().activeOperations != 0)
    {
        return false;
    }
#endif
    // 校准结果也必须可观察，否则编译器能删除只读预热，仅保留计时和空循环
    static volatile uint64_t s_warmupChecksum = 0;
    unsigned confirmed = 0;
    do
    {
        const uint64_t start = LockFreeMapBenchmarkClock::nanoseconds();
        if (!exercise<Operation>(map, queries, count, checksum))
        {
            return false;
        }
        const uint64_t end = LockFreeMapBenchmarkClock::nanoseconds();
        s_warmupChecksum = checksum;
        if (start == 0 || end < start)
        {
            return false;
        }
        elapsed = end - start;
        if (elapsed >= 20000000)
        {
            ++confirmed;
        }
        else if (count < 67108864)
        {
            confirmed = 0;
            count *= 2;
        }
        else
        {
            break;
        }
    } while (confirmed < 2);
    if (iterations != 0)
    {
        count = iterations;
        // 使用完整正式次数再预热一次，并保留结果，避免 Wasm 分层编译尚未稳定
        if (!exercise<Operation>(map, queries, count, checksum))
        {
            return false;
        }
        s_warmupChecksum = checksum;
    }
    (void)s_warmupChecksum;
    uint64_t expectedSum = 0;
    for (uint64_t index = 0; index < count; ++index)
    {
        const uint32_t key = Operation == 0 ? static_cast<uint32_t>(index & (keys - 1)) * 2 :
            queries[static_cast<size_t>(index) & (keys - 1)];
        if (Operation <= 2)
        {
            expected[key / 2] = index + 1;
            expectedSum += index + 1;
        }
        else if (Operation == 4 || Operation == 6 || Operation == 13 || Operation == 16)
        {
            expectedSum += key + 17;
        }
        else if (Operation == 7 || Operation == 8)
        {
            expectedSum += 1;
        }
        else if (Operation == 9 || Operation == 10)
        {
            expectedSum += Operation == 9 ? 17 : (keys - 1) * 4 + 17;
        }
        else if (Operation == 11 || Operation == 12)
        {
            expectedSum += key == (keys - 1) * 2 ? 0 : (key + 2) * 2 + 17;
        }
        else if (Operation == 17)
        {
            expectedSum += uint64_t(keys) * (2 * (keys - 1) + 17);
        }
        else if (Operation >= 18 && Operation <= 20)
        {
            const uint64_t keySum = keys + (keys - 1) * 2;
            expectedSum += Operation == 18 ? keySum : (Operation == 19 ? keySum + 51 : keySum * 2 + 51);
        }
        else if (Operation >= 21)
        {
            expectedSum += keys;
        }
    }
    uint64_t samples[9];
    for (size_t round = 0; round < 9; ++round)
    {
        // 写入预热已经改变值；正式测量前恢复独立初始状态，短次数也必须能正确校验。
        // 仅覆盖已有键，保留预热后的池、索引及运行时编译状态，不计入正式时间。
        if (Operation <= 2)
        {
            for (uint32_t index = 0; index < keys; ++index)
            {
#ifdef LOCK_FREE_MAP_SINGLE_STD
                map[index * 2] = uint64_t(index) * 2 + 17;
#else
                if (!map.set(index * 2, uint64_t(index) * 2 + 17))
                {
                    return false;
                }
#endif
            }
        }
        const uint64_t start = LockFreeMapBenchmarkClock::nanoseconds();
        if (!exercise<Operation>(map, queries, count, checksum))
        {
            return false;
        }
        const uint64_t end = LockFreeMapBenchmarkClock::nanoseconds();
        if (start == 0 || end < start)
        {
            return false;
        }
        samples[round] = end - start;
#ifndef LOCK_FREE_MAP_SINGLE_STD
        // 计时结束后区分逻辑清空与整池释放，避免用清空耗时冒充释放耗时。
        if (Operation == 22)
        {
            const LockFreeMapStats freed = map.lockFreeMapStats();
            if (freed.nodes.capacity || freed.values.capacity || freed.nodes.reserved || freed.values.reserved ||
                freed.nodes.retained || freed.values.retained || freed.nodes.bytes || freed.values.bytes ||
                freed.indexBytes || freed.activeOperations || freed.totalBytes != freed.metadataBytes)
            {
                return false;
            }
        }
#endif
        if (checksum != expectedSum || !validate(map, expected))
        {
            return false;
        }
    }
    std::sort(samples, samples + 9);
    // 极短样本只报告正确性，不能用来推导吞吐。
    std::cout << name << ',' << keys << ',' << count << ',' << samples[4] << ',' << checksum << ',' <<
        (samples[0] < 1000000 ? "PASS_UNTIMED" : "PASS") << ',' << samples[2] << ',' << samples[6] << std::endl;
    // 调用方单独判定输出流，避免把负载失败当成输出自检成功。
    return true;
}