#include "LockFreeMapTest.h"
#include "LockFreeMap/LockFreeMapAPI.h"
#include "LockFreeMapTestCopyKey.h"
#ifndef LOCK_FREE_MAP_TEST_SINGLE
#include "LockFreeMapTestThread.h"
#endif
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

/** 检查原始空函数指针不会被调用，失败后唯一保护记录仍然可用
@return 命中、未命中、遍历、后续读取及资源归还均符合约定时为真
*/
static bool CheckNullCallbacks()
{
    LockFreeMapConfig config;
    LockFreeMap<int, int> map(false);
    if (config.setOperationRecordLimit(1) != LOCK_FREE_MAP_OK ||
        map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.insert(1, 7))
    {
        return false;
    }
    void (*visit)(const int&) = nullptr;
    void (*each)(const int&, const int&) = nullptr;
    if (map.lockFreeMapVisit(1, visit) != LOCK_FREE_MAP_INVALID ||
        map.lockFreeMapVisit(2, visit) != LOCK_FREE_MAP_NOT_FOUND || map.forEach(each) != 0)
    {
        return false;
    }
    int value = 0;
    return map.get(1, value) && value == 7 && map.lockFreeMapStats().activeOperations == 0;
}

bool LockFreeMapImmutableItem::operator<(const LockFreeMapImmutableItem& other) const
{
    return m_id < other.m_id;
}

/** 不输出键值的操作不得要求业务类型提供赋值运算符
@return 覆盖后借用读到新值、键可导出且删除生效时为真
*/
static bool CheckImmutableItems()
{
    LockFreeMap<LockFreeMapImmutableItem, LockFreeMapImmutableItem> map;
    const LockFreeMapImmutableItem key = { 1 }, first = { 2 }, second = { 3 };
    if (!map.insert(key, first) || !map.set(key, second) || !map.contains(key))
    {
        return false;
    }
    const std::vector<LockFreeMapImmutableItem> keys = map.keys();
    int seen = 0;
    /** 在借用期内复制标识
    @param [in] value 当前不可变值
    */
    const auto read = [&seen](const LockFreeMapImmutableItem& value) { seen = value.m_id; };
    return keys.size() == 1 && keys[0].m_id == 1 && map.lockFreeMapVisit(key, read) == LOCK_FREE_MAP_OK &&
        seen == 3 && map.erase(key) && map.empty();
}

/** 遍历回调中生成覆盖视图，再清空并维护；两层旧视图仍须完整有序
@return 回调键值匹配独立固定序列，新根只含后插入项时true
*/
static bool CheckTraversalReentry()
{
    LockFreeMap<int, int> map;
    if (!map.set(0, 0) || !map.set(2, 20) || !map.set(4, 40))
    {
        return false;
    }
    const int outerKeys[] = { 0, 2, 4 };
    const int innerKeys[] = { 0, 1, 4 };
    size_t outerSeen = 0, innerSeen = 0, innerCompleted = 0;
    bool valid = true;
    // 参数为外层保护视图中的借用，回调重入后仍只核对旧视图的固定序列。
    /** 核对外层旧视图，并在首次回调中重入修改和遍历
    @param [in] key 当前受保护条目的键，仅回调期间借用
    @param [in] value 本次输入值；引用仅在当前回调期间借用，不向外保存
    */
    const size_t outerCompleted = map.forEach([&](const int& key, const int& value)
    {
        valid = outerSeen < 3 && key == outerKeys[outerSeen] && value == key * 10 && valid;
        if (++outerSeen == 1)
        {
            valid = map.erase(2) && map.set(1, 10) && valid;
            // 参数为内层覆盖视图中的借用；清空、重插和回收不能更改本次键集合。
            /** 核对内层固定键序列，并重入清空、重插和维护
            @param [in] innerKey 当前受保护条目的键，仅回调期间借用
            @param [in] innerValue 本次输入值；引用仅在当前回调期间借用，不向外保存
            */
            innerCompleted = map.forEach([&](const int& innerKey, const int& innerValue)
            {
                valid = innerSeen < 3 && innerKey == innerKeys[innerSeen] && innerValue == innerKey * 10 && valid;
                if (++innerSeen == 1)
                {
                    map.clear();
                    valid = map.set(9, 90) && valid;
                    size_t released = 0;
                    valid = map.lockFreeMapMaintain(4096, released) == LOCK_FREE_MAP_OK && valid;
                }
            });
        }
    });
    int value = 0;
    return valid && outerCompleted == 3 && outerSeen == 3 && innerCompleted == 3 && innerSeen == 3 &&
        map.size() == 1 && map.get(9, value) && value == 90;
}

/** 保持旧遍历时向数组尾部追加，再建立新视图并继续追加与清空
@return 两层遍历仍按各自固定键序列返回，后续新根和回收均正确时true
*/
static bool CheckTraversalAppend()
{
    LockFreeMap<int, int> map;
    for (int key = 0; key < 3; ++key)
    {
        if (!map.set(key, key + 10))
        {
            return false;
        }
    }
    size_t outerSeen = 0, innerSeen = 0, innerCompleted = 0;
    bool valid = true;
    // 旧视图不包含之后追加的键；持有它时内层新视图必须能读取新尾项。
    /** 检查外层视图不包含后来追加项，并记录outerSeen
    @param [in] key 当前受保护条目的键，仅回调期间借用
    @param [in] value 本次输入值；引用仅在当前回调期间借用，不向外保存
    */
    const size_t outerCompleted = map.forEach([&](const int& key, const int& value)
    {
        valid = key == static_cast<int>(outerSeen) && value == key + 10 && valid;
        if (++outerSeen == 1)
        {
            valid = map.set(3, 13) && valid;
            // 同时保留两层视图后继续追加，检查新索引不依赖旧视图及时释放。
            /** 检查内层视图包含新尾项，继续追加及清空后仍保持原键序列
            @param [in] innerKey 当前受保护条目的键，仅回调期间借用
            @param [in] innerValue 本次输入值；引用仅在当前回调期间借用，不向外保存
            */
            innerCompleted = map.forEach([&](const int& innerKey, const int& innerValue)
            {
                valid = innerKey == static_cast<int>(innerSeen) && innerValue == innerKey + 10 && valid;
                if (++innerSeen == 1)
                {
                    valid = map.set(4, 14) && valid;
                    map.clear();
                    valid = map.set(9, 19) && valid;
                    size_t released = 0;
                    valid = map.lockFreeMapMaintain(4096, released) == LOCK_FREE_MAP_OK && valid;
                }
            });
        }
    });
    int value = 0;
    return valid && outerCompleted == 3 && outerSeen == 3 && innerCompleted == 4 && innerSeen == 4 &&
        map.size() == 1 && map.get(9, value) && value == 19;
}

/** 整池释放必须销毁非平凡键和值，重复使用同一实例不遗留拥有引用
@return 取消外部拥有者后资源仍被容器保有，释放后弱引用全部过期时true
*/
static bool CheckWholeStoreOwnership()
{
    LockFreeMap<std::shared_ptr<int>, int> keys;
    LockFreeMap<int, std::shared_ptr<int>> values;
    LockFreeMap<std::shared_ptr<int>, std::shared_ptr<int>> both;
    for (int round = 0; round < 3; ++round)
    {
        std::shared_ptr<int> key(new int(71)), value(new int(93));
        const std::weak_ptr<int> weakKey(key), weakValue(value);
        if (!keys.set(key, 17) || !values.set(1, value) || !both.set(key, value))
        {
            return false;
        }
        key.reset();
        value.reset();
        if (weakKey.expired() || weakValue.expired())
        {
            return false;
        }
        keys.clearAndFreeMemory();
        values.clearAndFreeMemory();
        if (weakKey.expired() || weakValue.expired())
        {
            return false;
        }
        both.clearAndFreeMemory();
        if (!weakKey.expired() || !weakValue.expired() || !keys.empty() || !values.empty() || !both.empty())
        {
            return false;
        }
    }
    return true;
}

/** 通过真实有序表检查并发插入、凭据验证和静止期所有权释放
@return 各编号可按键准确读回、无效凭据不能改写且无载荷遗留时为 true
*/
static bool CheckConcurrentOwnership()
{
    const size_t kWorkers = 8;
    const size_t kPerWorker = 128;
    const size_t kCount = kWorkers * kPerWorker;
    LockFreeMap<size_t, std::shared_ptr<uint32_t>> map;
    std::vector<std::weak_ptr<uint32_t>> observed(kCount);
    std::atomic<size_t> errors(0);
    // 每个工作者只写自己的弱引用区间，插入后由表保留载荷。
    /** 在本工作者独占区间创建值节点并转交所有权，错误累计到errors
    @param [in] worker 从零开始的工作者编号，仅访问其分配区间
    */
    const auto append = [&](size_t worker)
    {
        for (size_t offset = 0; offset < kPerWorker; ++offset)
        {
            const size_t id = worker * kPerWorker + offset;
            const std::shared_ptr<uint32_t> value = std::make_shared<uint32_t>(static_cast<uint32_t>(id));
            observed[id] = value;
            if (!map.insert(id, value))
            {
                errors.fetch_add(1);
            }
        }
    };
#ifndef LOCK_FREE_MAP_TEST_SINGLE
    std::vector<LockFreeMapTestThread> workers;
    std::atomic<bool> started(false);
    LockFreeMapTestThreadGroup group(workers, &started);
    workers.reserve(kWorkers);
    for (size_t worker = 0; worker < kWorkers; ++worker)
    {
        // 等主线程统一放行；启动失败时线程组析构也会开放入口并回收已启动线程。
        /** 等待共同启动门后追加本线程区间，线程组负责异常放行及join
        */
        workers.emplace_back([&, worker]()
        {
            while (!started.load())
            {
                std::this_thread::yield();
            }
            append(worker);
        });
    }
    started.store(true);
    for (size_t worker = 0; worker < workers.size(); ++worker)
    {
        if (!workers[worker].join())
        {
            errors.fetch_add(1);
        }
    }
#else
    for (size_t worker = 0; worker < kWorkers; ++worker)
    {
        append(worker);
    }
#endif
    bool valid = errors.load() == 0 && map.size() == kCount;
    const LockFreeMapToken invalid;
    for (size_t id = 0; id < kCount; ++id)
    {
        LockFreeMapToken token;
        std::shared_ptr<uint32_t> copied;
        std::shared_ptr<uint32_t> after;
        LockFreeMapToken current;
        valid = map.lockFreeMapGet(id, copied, token) == LOCK_FREE_MAP_OK && token.m_identity && token.m_version != 0 &&
            copied && copied == observed[id].lock() && *copied == id &&
            map.lockFreeMapUpdate(id, invalid, after) == LOCK_FREE_MAP_CONFLICT &&
            map.lockFreeMapErase(id, invalid) == LOCK_FREE_MAP_CONFLICT &&
            map.lockFreeMapGet(id, after, current) == LOCK_FREE_MAP_OK && after == copied && *after == id &&
            current.m_identity == token.m_identity && current.m_version == token.m_version && valid;
    }
    valid = map.size() == kCount && valid;
    map.clearAndFreeMemory();
    valid = map.empty() && map.retainedNodeCount() == 0 && map.retainedValueCount() == 0 && valid;
    for (size_t id = 0; id < kCount; ++id)
    {
        valid = observed[id].expired() && valid;
    }
    return valid;
}

/** 按值创建代理和复制默认值失败时，异常须传回且原条目仍可用
@return 三个复制点都抛出受控异常且原凭据仍能提交时为真
*/
static bool CheckValueCopyFailure()
{
    typedef LockFreeMapTestCopyKey Probe;
    LockFreeMap<Probe, Probe> map;
    const Probe key(1), fallback(0);
    Probe value(-1);
    LockFreeMapToken original;
    if (!map.set(key, Probe(42)) || map.lockFreeMapGet(key, value, original) != LOCK_FREE_MAP_OK || value.m_value != 42)
    {
        return false;
    }
    const auto proxy = map[key];
    for (int mode = 0; mode < 3; ++mode)
    {
        bool caught = false;
        Probe::m_copies.store(0);
        Probe::m_failOnCopy = 1;
        try
        {
            if (mode == 0)
            {
                (void)map[key];
            }
            else if (mode == 1)
            {
                (void)map.value(key, fallback);
            }
            else
            {
                (void)proxy.value(fallback);
            }
        }
        catch (const std::runtime_error&)
        {
            caught = true;
        }
        Probe::m_failOnCopy = 0;
        LockFreeMapToken current;
        value.m_value = -1;
        if (!caught || Probe::m_copies.load() != 1 || map.lockFreeMapStats().activeOperations != 0 ||
            map.size() != 1 || map.lockFreeMapGet(key, value, current) != LOCK_FREE_MAP_OK || value.m_value != 42 ||
            current.m_identity != original.m_identity || current.m_version != original.m_version ||
            map.value(key, fallback).m_value != 42 || map[key].value(fallback).m_value != 42)
        {
            return false;
        }
    }
    return map.lockFreeMapUpdate(key, original, Probe(43)) == LOCK_FREE_MAP_COMMITTED &&
        proxy.value(fallback).m_value == 43;
}

/** 在导出中途抛出复制异常，核对后续复制次数、整批丢弃及再次导出
@return 三个入口均停在失败元素、归还读保护且随后能完整导出时为 true
*/
static bool CheckExportCopyFailure()
{
    typedef LockFreeMapTestCopyKey Probe;
    LockFreeMap<Probe, Probe> map;
    const int order[] = { 2, 0, 3, 1 };
    for (int position = 0; position != 4; ++position)
    {
        const int index = order[position];
        if (!map.insert(Probe(index), Probe(index + 10)))
        {
            return false;
        }
    }
    for (int mode = 0; mode != 3; ++mode)
    {
        // 单列在第二个元素失败；键值对在第二对的值失败，均已有一个完整结果。
        const int failure = mode == 2 ? 4 : 2;
        Probe::m_copies.store(0);
        Probe::m_failOnCopy = failure;
        // 在返回值析构前核对容量，单独 clear 也会返回空结果，但会保留整批预留的空间。
        bool empty = false;
        if (mode == 2)
        {
            const auto result = map.toVector();
            empty = result.empty() && result.capacity() == std::vector<std::pair<Probe, Probe>>().capacity();
        }
        else
        {
            const auto result = mode == 0 ? map.keys() : map.values();
            empty = result.empty() && result.capacity() == std::vector<Probe>().capacity();
        }
        Probe::m_failOnCopy = 0;
        if (!empty || Probe::m_copies.load() != failure || map.lockFreeMapStats().activeOperations != 0)
        {
            return false;
        }
    }
    const std::vector<std::pair<Probe, Probe>> recovered = map.toVector();
    const auto keys = map.keys();
    const auto values = map.values();
    if (recovered.size() != 4 || keys.size() != 4 || values.size() != 4)
    {
        return false;
    }
    for (size_t index = 0; index < recovered.size(); ++index)
    {
        if (keys[index].m_value != static_cast<int>(index) || values[index].m_value != static_cast<int>(index) + 10 ||
            recovered[index].first.m_value != static_cast<int>(index) ||
            recovered[index].second.m_value != static_cast<int>(index) + 10)
        {
            return false;
        }
    }
    return map.lockFreeMapStats().activeOperations == 0;
}

/** 以独立有序容器对照公开操作
@return 失败时返回非零
*/
int LockFreeMapBasic()
{
    int failed = 0;
    try
    {
        if (!CheckNullCallbacks())
        {
            std::fprintf(LockFreeMapTestReport::m_file, "basic_failure,stage=null_callbacks\n");
            return 1;
        }
        if (!CheckImmutableItems())
        {
            std::fprintf(LockFreeMapTestReport::m_file, "basic_failure,stage=immutable_items\n");
            return 1;
        }
        if (!CheckExportCopyFailure() || !CheckValueCopyFailure())
        {
            std::fprintf(LockFreeMapTestReport::m_file, "basic_failure,stage=export_copy_failure\n");
            return 1;
        }
        if (!CheckConcurrentOwnership())
        {
            std::fprintf(LockFreeMapTestReport::m_file, "basic_failure,stage=concurrent_ownership\n");
            return 1;
        }
        const bool traversal = CheckTraversalReentry();
        const bool ownership = CheckWholeStoreOwnership();
        const bool appended = CheckTraversalAppend();
        if (!traversal || !ownership || !appended)
        {
            std::fprintf(LockFreeMapTestReport::m_file, "basic_failure,stage=lifetime,traversal=%d,ownership=%d,append=%d\n", traversal, ownership, appended);
            return 1;
        }
        // 延迟构造在配置前不建立池；失败配置不能使实例进入半初始化状态。
        LockFreeMap<int, int> deferred(false);
        LockFreeMapToken unused;
        int unchanged = 97;
        failed += !deferred.empty() || deferred.retainedNodeCount() != 0 || deferred.retainedValueCount() != 0;
        failed += deferred.lockFreeMapGet(1, unchanged, unused) != LOCK_FREE_MAP_INVALID || unchanged != 97;
        failed += deferred.lockFreeMapSet(1, 2) != LOCK_FREE_MAP_INVALID;
        LockFreeMapConfig deferredConfig;
        deferredConfig.operationRecordLimit = 0;
        failed += deferred.lockFreeMapConfigure(deferredConfig) != LOCK_FREE_MAP_INVALID;
        deferredConfig.operationRecordLimit = 8;
        deferredConfig.nodes.initialCapacity = 2;
        deferredConfig.values.initialCapacity = 2;
        failed += deferred.lockFreeMapConfigure(deferredConfig) != LOCK_FREE_MAP_OK;
        failed += !deferred.set(1, 2) || !deferred.get(1, unchanged) || unchanged != 2;
        deferred.clearAndFreeMemory();
        failed += !deferred.set(3, 4) || !deferred.get(3, unchanged) || unchanged != 4;
        LockFreeMap<int, int> immediate(true);
        failed += !immediate.set(5, 6) || !immediate.get(5, unchanged) || unchanged != 6;
        if (failed != 0)
        {
            std::fprintf(LockFreeMapTestReport::m_file, "basic_failure,stage=deferred_construction,result=%d\n", failed);
        }
        LockFreeMap<int, int> actual;
        std::map<int, int> expected;
        const int beforeRandom = failed;
        uint32_t seed = 271828;
        for (size_t step = 0; step < 20000; ++step)
        {
            seed = seed * 1664525u + 1013904223u;
            const int key = static_cast<int>((seed >> 8) % 63);
            const int value = static_cast<int>(seed >> 1);
            const unsigned action = seed % 7;
            if (action < 2)
            {
                failed += !actual.set(key, value);
                expected[key] = value;
            }
            else if (action == 2)
            {
                failed += actual.insert(key, value) != expected.insert(std::make_pair(key, value)).second;
            }
            else if (action == 3)
            {
                failed += actual.erase(key) != (expected.erase(key) != 0);
            }
            else if (action == 4 && step % 131 == 0)
            {
                actual.clear();
                expected.clear();
            }
            else
            {
                int foundKey = -1;
                int foundValue = -1;
                std::map<int, int>::iterator bound = action == 5 ? expected.lower_bound(key) : expected.upper_bound(key);
                bool found = action == 5 ? actual.lowerBound(key, foundKey, foundValue) : actual.upperBound(key, foundKey, foundValue);
                failed += found != (bound != expected.end());
                if (found && bound != expected.end())
                {
                    failed += foundKey != bound->first || foundValue != bound->second;
                }
            }
            const int operationFailures = failed - beforeRandom;
            std::vector<std::pair<int, int>> snapshot = actual.toVector();
            failed += snapshot.size() != expected.size();
            size_t index = 0;
            for (std::map<int, int>::iterator entry = expected.begin(); entry != expected.end() && index < snapshot.size(); ++entry, ++index)
            {
                failed += snapshot[index].first != entry->first || snapshot[index].second != entry->second;
            }
            if (failed != beforeRandom)
            {
                // 保存首个偏差的输入和阶段，不能把随机对照失败只记成一个布尔值
                std::fprintf(LockFreeMapTestReport::m_file,
                    "basic_failure,stage=random,step=%llu,action=%u,key=%d,operation_failures=%d,total_failures=%d,actual=%llu,expected=%llu\n",
                    static_cast<unsigned long long>(step), action, key, operationFailures, failed - beforeRandom,
                    static_cast<unsigned long long>(snapshot.size()), static_cast<unsigned long long>(expected.size()));
                break;
            }
        }
        const int beforeTokens = failed;
        actual.clearAndFreeMemory();
        failed += !actual.empty() || actual.retainedNodeCount() != 0 || actual.retainedValueCount() != 0;
        failed += !actual.set(1, 10);
        int value = 0;
        LockFreeMapToken stale;
        failed += actual.lockFreeMapGet(1, value, stale) != LOCK_FREE_MAP_OK || value != 10 || !stale.m_identity || stale.m_version == 0;
        failed += actual.lockFreeMapUpdate(1, stale, 11) != LOCK_FREE_MAP_COMMITTED;
        failed += actual.lockFreeMapErase(1, stale) != LOCK_FREE_MAP_CONFLICT;
        LockFreeMapToken current;
        failed += actual.lockFreeMapGet(1, value, current) != LOCK_FREE_MAP_OK || value != 11 ||
            current.m_identity != stale.m_identity || current.m_version == 0 || current.m_version == stale.m_version;
        failed += actual.lockFreeMapErase(1, current) != LOCK_FREE_MAP_COMMITTED || !actual.empty();
        failed += !actual.set(1, 10);
        failed += actual.lockFreeMapErase(1, stale) != LOCK_FREE_MAP_CONFLICT || actual.value(1) != 10;
        actual.clear();
        failed += !actual.empty();
        failed += !actual.set(1, 10);
        failed += actual.lockFreeMapErase(1, current) != LOCK_FREE_MAP_CONFLICT;
        LockFreeMap<int, int> other;
        failed += !other.set(1, 11);
        failed += other.lockFreeMapErase(1, current) != LOCK_FREE_MAP_CONFLICT || other.value(1) != 11;
        value = -1;
        failed += actual.lockFreeMapExtract(1, value) != LOCK_FREE_MAP_COMMITTED || value != 10 || !actual.empty();
        failed += actual.lockFreeMapExtract(1, value) != LOCK_FREE_MAP_NOT_FOUND;
        if (failed != beforeTokens)
        {
            std::fprintf(LockFreeMapTestReport::m_file, "basic_failure,stage=tokens,failures=%d\n", failed - beforeTokens);
        }
    }
    catch (...)
    {
        std::fprintf(LockFreeMapTestReport::m_file, "basic_failure,stage=exception\n");
        ++failed;
    }

    return failed == 0 ? 0 : 1;
}