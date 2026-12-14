#include "LockFreeMapSingleBenchmark.h"
#include <exception>
#include <cstdio>
#include "PlatformTest/PlatformTestAPI.h"
#include <iostream>

bool LockFreeMapSingleBenchmark::insert(LockFreeMapSingleContainer& map, uint32_t key)
{
#ifdef LOCK_FREE_MAP_SINGLE_STD
    return map.insert(std::make_pair(key, uint64_t(key) + 17)).second;
#else
    return map.insert(key, uint64_t(key) + 17);
#endif
}

bool LockFreeMapSingleBenchmark::validate(const LockFreeMapSingleContainer& map,
    const std::vector<uint64_t>& expected)
{
    if (map.size() != expected.size() || map.empty() != expected.empty())
    {
        return false;
    }
    size_t index = 0;
    bool valid = true;
#ifdef LOCK_FREE_MAP_SINGLE_STD
    for (LockFreeMapSingleContainer::const_iterator item = map.begin(); item != map.end(); ++item)
    {
        valid = index < expected.size() && item->first == index * 2 && item->second == expected[index] && valid;
        ++index;
    }
#else
    // 核对每一个键值及顺序；失败只记录，不在回调中抛异常
    /** 逐项核对键值及顺序，更新index和valid，不计入负载时间
    @param [in] key 当前受保护条目的键，仅回调期间借用
    @param [in] value 本次输入值；引用仅在当前回调期间借用，不向外保存
    */
    const size_t visited = map.forEach([&index, &valid, &expected](const uint32_t& key, const uint64_t& value) -> void
    {
        valid = index < expected.size() && key == index * 2 && value == expected[index] && valid;
        ++index;
    });
    const std::vector<uint32_t> keys = map.keys();
    const std::vector<uint64_t> values = map.values();
    const std::vector<std::pair<uint32_t, uint64_t>> items = map.toVector();
    if (visited != expected.size() || keys.size() != expected.size() || values.size() != expected.size() || items.size() != expected.size())
    {
        return false;
    }
    for (size_t item = 0; item < expected.size(); ++item)
    {
        valid = keys[item] == item * 2 && values[item] == expected[item] &&
            items[item].first == item * 2 && items[item].second == expected[item] && valid;
    }
#endif
    return valid && index == expected.size();
}

bool LockFreeMapSingleBenchmark::sampleSparse(uint32_t keys)
{
    LockFreeMapSingleContainer map;
    std::vector<uint32_t> queries(keys);
    uint64_t expected = 0;
    for (uint32_t index = 0; index < keys; ++index)
    {
        // 奇数乘法在uint32_t中是一一映射，排序后间距不恒定；生成不计入时间。
        const uint32_t key = index * 2654435761U;
        queries[index] = key;
        expected += uint64_t(key) + 17;
        if (!insert(map, key))
        {
            return false;
        }
    }
    uint32_t random = 2463534242U;
    for (size_t index = queries.size() - 1; index > 0; --index)
    {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        std::swap(queries[index], queries[random % (index + 1)]);
    }
    const uint64_t iterations = 4194304;
    expected *= iterations / keys;
    uint64_t checksum = 0, elapsed = 0;
    uint64_t samples[9];
    for (unsigned round = 0; round <= 9; ++round)
    {
        const uint64_t start = LockFreeMapBenchmarkClock::nanoseconds();
        if (!exercise<4>(map, queries, iterations, checksum) || checksum != expected)
        {
            return false;
        }
        const uint64_t end = LockFreeMapBenchmarkClock::nanoseconds();
        if (start == 0 || end <= start)
        {
            return false;
        }
        if (round != 0)
        {
            samples[round - 1] = end - start;
        }
    }
    std::sort(samples, samples + 9);
    elapsed = samples[4];
    // 计时外逐键核对，不能以求和抵消两个错误值；第零轮为完整次数预热。
    for (size_t index = 0; index < queries.size(); ++index)
    {
        const uint32_t key = queries[index];
#ifdef LOCK_FREE_MAP_SINGLE_STD
        const LockFreeMapSingleContainer::const_iterator item = map.find(key);
        if (item == map.end() || item->second != uint64_t(key) + 17)
#else
        uint64_t value = 0;
        if (!map.get(key, value) || value != uint64_t(key) + 17)
#endif
        {
            return false;
        }
    }
    const bool valid = map.size() == keys;
    std::cout << "get_sparse," << keys << ',' << iterations << ',' << elapsed << ',' << checksum << ',' <<
        (valid ? (samples[0] < 1000000 ? "PASS_UNTIMED" : "PASS") : "FAIL") << ',' << samples[2] << ',' << samples[6] << std::endl;
    return valid;
}

#ifndef LOCK_FREE_MAP_SINGLE_STD
bool LockFreeMapSingleBenchmark::registerReaders(LockFreeMapSingleContainer& map, unsigned depth, unsigned records, bool changeRoot)
{
    unsigned calls = 0;
    bool valid = false;
    /** 逐层核对同一值并在最深处读取活动计数
    @param [in] value 回调期间借用的键零对应值
    */
    const LockFreeMapStatus status = map.lockFreeMapVisit(0, [&](const uint64_t& value)
    {
        ++calls;
        if (depth == records)
        {
            valid = value == 17 && map.lockFreeMapStats().activeOperations == records;
            return;
        }
        const uint32_t extra = 100000 + depth;
        valid = value == 17 && (!changeRoot || insert(map, extra)) &&
            registerReaders(map, depth + 1, records, changeRoot) && (!changeRoot || map.erase(extra)) && value == 17;
    });
    return status == LOCK_FREE_MAP_OK && valid && calls == 1;
}
#endif

// 标准容器没有维护接口，本专项仅测量当前 Map 的空表清空及空闲维护。
bool LockFreeMapSingleBenchmark::sampleIdle(bool maintenance, unsigned records)
{
#ifdef LOCK_FREE_MAP_SINGLE_STD
    (void)maintenance;
    (void)records;
    return false;
#else
    LockFreeMapSingleContainer map;
    for (uint32_t key = 0; key < 128; ++key)
    {
        if (!insert(map, key))
        {
            return false;
        }
    }
    if (records > 1 && (!registerReaders(map, 1, records, false) || map.lockFreeMapStats().activeOperations != 0))
    {
        return false;
    }
    map.clear();
    size_t released = 0;
    if (map.lockFreeMapMaintain(4096, released) != LOCK_FREE_MAP_OK || released != 0 ||
        map.retainedNodeCount() != 0 || map.retainedValueCount() != 0)
    {
        return false;
    }
    const uint64_t iterations = maintenance ? UINT64_C(4194304) : UINT64_C(67108864);
    uint64_t elapsed = 0;
    uint64_t samples[9];
    for (unsigned round = 0; round <= 9; ++round)
    {
        const uint64_t start = LockFreeMapBenchmarkClock::nanoseconds();
        for (uint64_t index = 0; index < iterations; ++index)
        {
            // 屏障与普通单线程基准一致；计时器仅在整段边界调用，不混入每次操作成本。
            barrier(&map);
            if (maintenance)
            {
                if (map.lockFreeMapMaintain(4096, released) != LOCK_FREE_MAP_OK || released != 0)
                {
                    return false;
                }
            }
            else
            {
                map.clear();
            }
        }
        const uint64_t end = LockFreeMapBenchmarkClock::nanoseconds();
        if (start == 0 || end <= start || !map.empty() ||
            map.retainedNodeCount() != 0 || map.retainedValueCount() != 0)
        {
            return false;
        }
        if (round != 0)
        {
            samples[round - 1] = end - start;
        }
    }
    std::sort(samples, samples + 9);
    elapsed = samples[4];
    if (records > 1)
    {
        std::cout << "maintain_after_" << records;
    }
    else
    {
        std::cout << (maintenance ? "maintain_idle" : "clear_empty");
    }
    std::cout << ",0," << iterations << ',' << elapsed << ",0," << (samples[0] < 1000000 ? "PASS_UNTIMED," : "PASS,") <<
        samples[2] << ',' << samples[6] << std::endl;
    return true;
#endif
}

int LockFreeMapSingleBenchmark::run(int argc, char** argv)
{
    if (argc == 2 && std::string(argv[1]) == "--platform")
    {
        LockFreeMapSingleContainer map;
        std::vector<uint32_t> queries(128);
        std::vector<uint64_t> expectedValues(128);
        for (uint32_t index = 0; index < 128; ++index)
        {
            queries[index] = index * 2;
            expectedValues[index] = uint64_t(queries[index]) + 17;
            if (!insert(map, queries[index]))
            {
                return 1;
            }
        }
        uint64_t checked = 0;
        if (!exercise<4, true>(map, queries, 128, checked) || checked != 128 * 144 || !validate(map, expectedValues))
        {
            return 1;
        }
        bool valid = true;
        /** 借用同一张表测量顺序命中，每批结束复核完整周期与尾部校验和
        @param [in] count 本批查询次数
        @return 实际命中值之和
        */
        LibraryBenchmark::run("get_hit_128", [&](uint32_t count) -> uint64_t
        {
            uint64_t sum = 0;
            const uint64_t tail = count % 128;
            const uint64_t expected = uint64_t(count / 128) * 128 * 144 + tail * (tail + 16);
            valid = exercise<4>(map, queries, count, sum) && sum == expected && valid;
            return sum;
        });
        if (std::fflush(stdout) != 0 || std::ferror(stdout))
        {
            return 3;
        }
        return valid && validate(map, expectedValues) ? 0 : 1;
    }
    if (argc == 2 && std::string(argv[1]) == "--selftest-output")
    {
        // 只破坏测试进程自己的输出流；真实执行一个最小场景，核对报告失败不会返回成功。
        std::string counts("1");
        for (size_t index = 1; index < 46; ++index)
        {
            counts += ",1";
        }
        char name[] = "LockFreeMapSingleBenchmark";
        char option[] = "--case";
        char number[] = "1";
        char* arguments[] = { name, const_cast<char*>(counts.c_str()), option, number };
        // 先确认相同的最小场景和正常输出可用，故障场景的内部校验错误另返回一。
        if (run(4, arguments) != 0)
        {
            return 1;
        }
        const std::ios::iostate saved = std::cout.rdstate();
        int result = 1;
        try
        {
            std::cout.setstate(std::ios::badbit);
            result = run(4, arguments);
        }
        catch (...)
        {
            std::cout.clear(saved);
            return 1;
        }
        std::cout.clear(saved);
        std::cout << "output_failure," << (result == 3 ? "PASS" : "FAIL") << std::endl;
        return result == 3 && std::cout.good() ? 0 : 1;
    }
    if (argc == 2 && (std::string(argv[1]) == "--idle" || std::string(argv[1]) == "--record-span"))
    {
        std::cout << "case,keys,iterations,nanoseconds,checksum,status,q1_ns,q3_ns" << std::endl;
        bool valid = false;
        if (std::string(argv[1]) == "--idle")
        {
            valid = sampleIdle(false, 1) && sampleIdle(true, 1);
        }
#ifndef LOCK_FREE_MAP_SINGLE_STD
        else
        {
            valid = sampleIdle(true, 8) && sampleIdle(true, 32) &&
                sample<15>("erase_insert_after_8", 128, 131072, 8) &&
                sample<15>("erase_insert_after_32", 128, 131072, 32);
        }
#endif
        return !valid ? 1 : std::cout.good() ? 0 : 3;
    }
    if (argc == 2 && std::string(argv[1]) == "--sparse")
    {
        std::cout << "case,keys,iterations,nanoseconds,checksum,status,q1_ns,q3_ns" << std::endl;
        const bool valid = sampleSparse(128) && sampleSparse(4096);
        return !valid ? 1 : std::cout.good() ? 0 : 3;
    }
    if (argc != 2 && argc != 4)
    {
        std::cerr << "usage: benchmark --platform | --selftest-output | --idle | --record-span | --sparse | --calibrate | counts_csv [--case 1..46]" << std::endl;
        return 2;
    }
    unsigned selected = 0;
    if (argc == 4)
    {
        const char* selection = argv[3];
        if (std::string(argv[2]) != "--case" || !PlatformTest::caseNumber(selection, 46, selected) || *selection != 0)
        {
            return 2;
        }
    }
    const bool calibrate = std::string(argv[1]) == "--calibrate";
    std::vector<uint64_t> counts;
    if (!calibrate)
    {
        const char* cursor = argv[1];
        for (size_t index = 0; index < 46; ++index)
        {
            unsigned count = 0;
            if (!PlatformTest::caseNumber(cursor, 268435456, count) || *cursor != (index < 45 ? ',' : '\0'))
            {
                return 2;
            }
            if (index < 45)
            {
                ++cursor;
            }
            counts.push_back(count);
        }
    }
    std::cout << "case,keys,iterations,nanoseconds,checksum,status,q1_ns,q3_ns" << std::endl;
    size_t position = 0;
    for (uint32_t keys = 128; keys <= 4096; keys *= 32)
    {
        // 场景只在循环外分派；两个实现实例化相同的负载模板
#define LOCK_FREE_MAP_SINGLE_SAMPLE(number, name) \
        if ((selected == 0 || selected == position + 1) && \
            !sample<number>(name, keys, calibrate ? 0 : counts[position])) { return 1; } \
        if (!std::cout.good()) { return 3; } \
        ++position
        LOCK_FREE_MAP_SINGLE_SAMPLE(0, "set_sequence");
        LOCK_FREE_MAP_SINGLE_SAMPLE(1, "set_random");
        LOCK_FREE_MAP_SINGLE_SAMPLE(2, "subscript_assign");
        LOCK_FREE_MAP_SINGLE_SAMPLE(3, "insert_existing");
        LOCK_FREE_MAP_SINGLE_SAMPLE(4, "get_hit");
        LOCK_FREE_MAP_SINGLE_SAMPLE(5, "get_miss");
        LOCK_FREE_MAP_SINGLE_SAMPLE(6, "value_hit");
        LOCK_FREE_MAP_SINGLE_SAMPLE(7, "contains_hit");
        LOCK_FREE_MAP_SINGLE_SAMPLE(8, "count_hit");
        LOCK_FREE_MAP_SINGLE_SAMPLE(9, "first");
        LOCK_FREE_MAP_SINGLE_SAMPLE(10, "last");
        LOCK_FREE_MAP_SINGLE_SAMPLE(11, "lower_bound");
        LOCK_FREE_MAP_SINGLE_SAMPLE(12, "upper_bound");
        LOCK_FREE_MAP_SINGLE_SAMPLE(13, "visit_hit");
        LOCK_FREE_MAP_SINGLE_SAMPLE(14, "erase_miss");
        LOCK_FREE_MAP_SINGLE_SAMPLE(15, "erase_insert");
        LOCK_FREE_MAP_SINGLE_SAMPLE(16, "extract_insert");
        LOCK_FREE_MAP_SINGLE_SAMPLE(17, "for_each");
        LOCK_FREE_MAP_SINGLE_SAMPLE(18, "keys");
        LOCK_FREE_MAP_SINGLE_SAMPLE(19, "values");
        LOCK_FREE_MAP_SINGLE_SAMPLE(20, "to_vector");
        LOCK_FREE_MAP_SINGLE_SAMPLE(21, "insert_clear");
        LOCK_FREE_MAP_SINGLE_SAMPLE(22, "insert_free");
#undef LOCK_FREE_MAP_SINGLE_SAMPLE
    }
    return 0;
}

/** 执行单线程基准并把逃逸异常转换为进程退出码
@param [in] argc 参数数量
@param [in] argv 单项选择、校准、诊断或46项次数列表
@return 正常返回run的状态；标准异常返回100，其他异常返回101
*/
int main(int argc, char** argv)
{
    try
    {
        return LockFreeMapSingleBenchmark::run(argc, argv);
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << std::endl;
        return 100;
    }
    catch (...)
    {
        return 101;
    }
}