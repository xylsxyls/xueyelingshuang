#include "LockFreeMapHistorical.h"
#include "LockFreeMapTest.h"
#include "LockFreeMapTestThread.h"
#include "LockFreeMap/LockFreeMapAPI.h"
#include <atomic>
#include <functional>
#include <stdint.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

bool LockFreeMapHistoricalFaults::m_keyCopy = false;
bool LockFreeMapHistoricalFaults::m_valueCopy = false;
bool LockFreeMapHistoricalFaults::m_valueAssign = false;
bool LockFreeMapHistoricalFaults::m_less = false;

LockFreeMapHistoricalKey::LockFreeMapHistoricalKey(int32_t value) :
m_value(value)
{

}

LockFreeMapHistoricalKey::LockFreeMapHistoricalKey(const LockFreeMapHistoricalKey& other) :
m_value(other.m_value)
{
    if (LockFreeMapHistoricalFaults::m_keyCopy)
    {
        throw std::runtime_error("LockFreeMapHistoricalKey copy failed");
    }
}

LockFreeMapHistoricalKey& LockFreeMapHistoricalKey::operator=(const LockFreeMapHistoricalKey& other)
{
    if (this == &other)
    {
        return *this;
    }
    if (LockFreeMapHistoricalFaults::m_keyCopy)
    {
        throw std::runtime_error("LockFreeMapHistoricalKey assign failed");
    }
    m_value = other.m_value;
    return *this;
}

LockFreeMapHistoricalValue::LockFreeMapHistoricalValue(int32_t value) :
m_value(value)
{

}

LockFreeMapHistoricalValue::LockFreeMapHistoricalValue(const LockFreeMapHistoricalValue& other) :
m_value(other.m_value)
{
    if (LockFreeMapHistoricalFaults::m_valueCopy)
    {
        throw std::runtime_error("LockFreeMapHistoricalValue copy failed");
    }
}

LockFreeMapHistoricalValue& LockFreeMapHistoricalValue::operator=(const LockFreeMapHistoricalValue& other)
{
    if (this == &other)
    {
        return *this;
    }
    if (LockFreeMapHistoricalFaults::m_valueAssign)
    {
        throw std::runtime_error("LockFreeMapHistoricalValue assign failed");
    }
    m_value = other.m_value;
    return *this;
}

bool LockFreeMapHistoricalLess::operator()(const LockFreeMapHistoricalKey& left, const LockFreeMapHistoricalKey& right) const
{
    if (LockFreeMapHistoricalFaults::m_less)
    {
        throw std::runtime_error("LockFreeMapHistoricalLess failed");
    }
    return left.m_value < right.m_value;
}

LockFreeMapHistoricalFaults::~LockFreeMapHistoricalFaults()
{
    m_keyCopy = false;
    m_valueCopy = false;
    m_valueAssign = false;
    m_less = false;
}

int LockFreeMapHistorical()
{
    LockFreeMapHistoricalFaults restore;
    int32_t totalCount = 0;
    int32_t failCount = 0;
    /** 累计公开接口断言并把名称、结果写入当前报告
    @param [in] ok 本项独立判定结果
    @param [in] name 本项报告名称，仅本次调用期间借用
    */
    std::function<void(bool, const std::string&)> check = [&totalCount, &failCount](bool ok, const std::string& name) -> void
    {
        ++totalCount;
        std::fprintf(LockFreeMapTestReport::m_file, "detail,19,%s,%s\n", name.c_str(), ok ? "PASS" : "FAIL");
        if (!ok)
        {
            ++failCount;
        }
    };

    LockFreeMap<int32_t, int32_t> defaultMap;
    check(defaultMap.empty() && defaultMap.count() == 0 && defaultMap.size() == 0, "LockFreeMap empty default");
    check(defaultMap.maxLevel() == 16, "LockFreeMap default max level");
    size_t callbackEntries = 0;
    /** 独立记录回调进入次数，空表时不应执行
    @note 第1个未命名参数是同步借用输入，本回调不使用其内容
    @note 第2个未命名参数是同步借用输入，本回调不使用其内容
    */
    const size_t completed = defaultMap.forEach([&callbackEntries](const int32_t&, const int32_t&)
    {
        ++callbackEntries;
    });
    check(completed == 0 && callbackEntries == 0, "LockFreeMap empty forEach");
    check(defaultMap.keys().empty() && defaultMap.values().empty() && defaultMap.toVector().empty(), "LockFreeMap empty snapshots");
    defaultMap.clear();
    defaultMap.clearAndFreeMemory();
    check(defaultMap.empty() && defaultMap.retainedNodeCount() == 0 && defaultMap.retainedValueCount() == 0, "LockFreeMap clear empty");
    defaultMap[42] = 420;
    int32_t defaultIndexValue = 0;
    check(defaultMap.get(42, defaultIndexValue) && defaultIndexValue == 420, "LockFreeMap operator[] insert");
    defaultMap[42] = 421;
    check(static_cast<int32_t>(defaultMap[42]) == 421 && defaultMap.count(42) == 1, "LockFreeMap operator[] update and read");
    LockFreeMap<int32_t, int32_t> operatorCopyMap;
    operatorCopyMap[7] = defaultMap[42];
    check(operatorCopyMap.value(7, 0) == 421, "LockFreeMap operator[] proxy assign");

    LockFreeMap<int32_t, std::string> map;
    std::string missingText;
    check(!map.get(10, missingText), "LockFreeMap missing get false");
    check(map.value(10, "none") == "none" && !map.contains(10), "LockFreeMap missing value contains");
    check(!map.erase(10), "LockFreeMap erase missing");
    check(map.insert(3, "three") && map.insert(1, "one") && map.insert(2, "two"), "LockFreeMap unordered insert");
    check(!map.insert(2, "TWO"), "LockFreeMap duplicate insert");
    check(map.set(2, "TWO") && map.set(4, "four"), "LockFreeMap set existing and new");
    std::string text;
    check(map.get(2, text) && text == "TWO", "LockFreeMap get updated");
    std::vector<int32_t> keys = map.keys();
    check(keys.size() == 4 && keys[0] == 1 && keys[1] == 2 && keys[2] == 3 && keys[3] == 4, "LockFreeMap keys sorted");
    int32_t boundKey = 0;
    std::string boundValue;
    check(map.first(boundKey, boundValue) && boundKey == 1 && boundValue == "one", "LockFreeMap first");
    check(map.last(boundKey, boundValue) && boundKey == 4 && boundValue == "four", "LockFreeMap last");
    check(map.lowerBound(2, boundKey, boundValue) && boundKey == 2 && boundValue == "TWO", "LockFreeMap lowerBound equal");
    check(map.upperBound(2, boundKey, boundValue) && boundKey == 3, "LockFreeMap upperBound middle");
    check(!map.upperBound(4, boundKey, boundValue), "LockFreeMap upperBound after last");
    check(map.erase(2) && !map.erase(2), "LockFreeMap erase duplicate");
    check(!map.get(2, text) && map.count(2) == 0, "LockFreeMap erased key hidden");
    check(map.lowerBound(2, boundKey, boundValue) && boundKey == 3, "LockFreeMap lowerBound skips erased");
    check(map.insert(2, "again") && map.get(2, text) && text == "again", "LockFreeMap insert after erase");
    size_t retainedBeforeClear = map.retainedNodeCount();
    map.clear();
    check(map.empty() && !map.contains(1) && map.retainedNodeCount() >= retainedBeforeClear, "LockFreeMap logical clear");
    check(map.insert(1, "afterClear") && map.count() == 1, "LockFreeMap insert after clear");
    map.clearAndFreeMemory();
    check(map.empty() && map.retainedNodeCount() == 0 && map.retainedValueCount() == 0, "LockFreeMap clearAndFreeMemory");

    LockFreeMap<LockFreeMapHistoricalKey, LockFreeMapHistoricalValue, LockFreeMapHistoricalLess> throwMap;
    check(throwMap.set(LockFreeMapHistoricalKey(1), LockFreeMapHistoricalValue(10)), "LockFreeMap custom set");
    LockFreeMapHistoricalValue throwValue;
    size_t retainedNodeBeforeThrow = throwMap.retainedNodeCount();
    size_t retainedValueBeforeThrow = throwMap.retainedValueCount();
    LockFreeMapHistoricalFaults::m_less = true;
    check(!throwMap.set(LockFreeMapHistoricalKey(2), LockFreeMapHistoricalValue(20)), "LockFreeMap set less throw returns false");
    check(!throwMap.insert(LockFreeMapHistoricalKey(3), LockFreeMapHistoricalValue(30)), "LockFreeMap insert less throw returns false");
    check(!throwMap.erase(LockFreeMapHistoricalKey(1)), "LockFreeMap erase less throw returns false");
    check(!throwMap.contains(LockFreeMapHistoricalKey(1)) && !throwMap.get(LockFreeMapHistoricalKey(1), throwValue), "LockFreeMap read less throw returns false");
    LockFreeMapHistoricalFaults::m_less = false;
    LockFreeMapHistoricalFaults::m_keyCopy = true;
    check(!throwMap.set(LockFreeMapHistoricalKey(2), LockFreeMapHistoricalValue(20)), "LockFreeMap set key copy throw returns false");
    check(!throwMap.insert(LockFreeMapHistoricalKey(3), LockFreeMapHistoricalValue(30)), "LockFreeMap insert key copy throw returns false");
    LockFreeMapHistoricalFaults::m_keyCopy = false;
    LockFreeMapHistoricalFaults::m_valueCopy = true;
    check(!throwMap.set(LockFreeMapHistoricalKey(4), LockFreeMapHistoricalValue(40)), "LockFreeMap set value copy throw returns false");
    check(!throwMap.insert(LockFreeMapHistoricalKey(5), LockFreeMapHistoricalValue(50)), "LockFreeMap insert value copy throw returns false");
    LockFreeMapHistoricalFaults::m_valueCopy = false;
    LockFreeMapHistoricalFaults::m_valueAssign = true;
    check(!throwMap.get(LockFreeMapHistoricalKey(1), throwValue), "LockFreeMap get value assign throw returns false");
    LockFreeMapHistoricalFaults::m_valueAssign = false;
    check(throwMap.retainedNodeCount() == retainedNodeBeforeThrow && throwMap.retainedValueCount() == retainedValueBeforeThrow && throwMap.get(LockFreeMapHistoricalKey(1), throwValue) && throwValue.m_value == 10, "LockFreeMap throw branches keep old data");
    LockFreeMapHistoricalFaults::m_keyCopy = true;
    check(throwMap.keys().empty(), "LockFreeMap keys copy throw handled");
    LockFreeMapHistoricalFaults::m_keyCopy = false;
    LockFreeMapHistoricalFaults::m_valueCopy = true;
    check(throwMap.values().empty() && throwMap.toVector().empty(), "LockFreeMap values copy throw handled");
    LockFreeMapHistoricalFaults::m_valueCopy = false;
    callbackEntries = 0;
    /** 抛出受控遍历异常，检查已完成回调数不计入本次失败调用
    @note 第1个未命名参数是同步借用输入，本回调不使用其内容
    @note 第2个未命名参数是同步借用输入，本回调不使用其内容
    */
    size_t throwingCallbackCount = throwMap.forEach([&callbackEntries](const LockFreeMapHistoricalKey&, const LockFreeMapHistoricalValue&) -> void
    {
        ++callbackEntries;
        throw std::runtime_error("LockFreeMap callback failed");
    });
    check(throwingCallbackCount == 0 && callbackEntries == 1, "LockFreeMap callback throw handled");
    check(throwMap.erase(LockFreeMapHistoricalKey(1)) && throwMap.empty(), "LockFreeMap custom erase");
    throwMap.clearAndFreeMemory();

    const int32_t threadCount = 8;
    // 固定负载使用静态常量，兼容 VS2013 对局部常量捕获的实现
    static const int32_t loopCount = 1000;
    LockFreeMap<int32_t, int32_t> concurrentMap;
    std::atomic<int32_t> failures(0);
    std::vector<LockFreeMapTestThread> threads;
    for (int32_t i = 0; i < threadCount; ++i)
    {
        /** 并发写入并读取本线程独立键区间，错误累计到failures
        */
        threads.push_back(LockFreeMapTestThread([&concurrentMap, &failures, i]() -> void
        {
            int32_t base = i * loopCount;
            for (int32_t j = 0; j < loopCount; ++j)
            {
                int32_t key = base + j;
                if (!concurrentMap.set(key, key * 2))
                {
                    ++failures;
                    continue;
                }
                int32_t value = 0;
                if (!concurrentMap.get(key, value) || value != key * 2)
                {
                    ++failures;
                }
            }
        }));
    }
    for (size_t i = 0; i < threads.size(); ++i)
    {
        threads[i].join();
    }
    threads.clear();
    check(failures.load() == 0, "LockFreeMap concurrent set get failures");
    check(concurrentMap.count() == static_cast<size_t>(threadCount * loopCount), "LockFreeMap concurrent count");
    bool concurrentOrderOk = true;
    int32_t nextKey = 0;
    /** 汇合后按生成公式逐项验证，漏项和空遍历均不能通过
    @param [in] key 当前受保护的键
    @param [in] value 与键对应的载荷
    */
    const size_t traversed = concurrentMap.forEach([&](const int32_t& key, const int32_t& value)
    {
        if (key != nextKey || value != nextKey * 2)
        {
            concurrentOrderOk = false;
        }
        ++nextKey;
    });
    check(concurrentOrderOk && nextKey == threadCount * loopCount &&
        traversed == static_cast<size_t>(nextKey), "LockFreeMap concurrent order");
    for (int32_t i = 0; i < threadCount; ++i)
    {
        /** 删除本线程区间内的偶数位置条目，统计失败
        */
        threads.push_back(LockFreeMapTestThread([&concurrentMap, &failures, i]() -> void
        {
            int32_t base = i * loopCount;
            for (int32_t j = 0; j < loopCount; j += 2)
            {
                int32_t key = base + j;
                if (!concurrentMap.erase(key))
                {
                    ++failures;
                }
            }
        }));
    }
    for (size_t i = 0; i < threads.size(); ++i)
    {
        threads[i].join();
    }
    threads.clear();
    check(failures.load() == 0, "LockFreeMap concurrent erase failures");
    bool remainingValid = concurrentMap.count() == static_cast<size_t>(threadCount * loopCount / 2);
    for (int32_t key = 0; key < threadCount * loopCount; ++key)
    {
        int32_t value = -1;
        const bool found = concurrentMap.get(key, value);
        remainingValid = remainingValid && (key % 2 == 0 ? !found : found && value == key * 2);
    }
    check(remainingValid, "LockFreeMap count after concurrent erase");

    LockFreeMap<int32_t, int32_t> sameKeyInsertMap;
    std::atomic<int32_t> sameKeyInsertSuccess(0), winner(-1);
    std::atomic<int32_t> sameKeyEraseSuccess(0);
    // 两轮各自确认全部工作线程到达起跑点，避免顺序创建掩盖同键竞争。
    for (int round = 0; round < 2; ++round)
    {
        const int32_t contenders = threadCount * 4;
        std::atomic<int32_t> ready(0);
        std::atomic<bool> start(false);
        LockFreeMapTestThreadGroup sameKeyCleanup(threads, &start);
        for (int32_t i = 0; i < contenders; ++i)
        {
            /** 首轮竞争插入同一个键，次轮竞争删除；只累计成功操作
            */
            threads.emplace_back([&, i, round]()
            {
                ++ready;
                while (!start.load())
                {
                    std::this_thread::yield();
                }
                if (round == 0)
                {
                    if (sameKeyInsertMap.insert(1, i))
                    {
                        winner.store(i);
                        ++sameKeyInsertSuccess;
                    }
                }
                else if (sameKeyInsertMap.erase(1))
                {
                    ++sameKeyEraseSuccess;
                }
            });
        }
        const uint64_t gateStart = LockFreeMapClock::milliseconds();
        while (ready.load() != contenders && LockFreeMapTestWithin(gateStart, 10000))
        {
            std::this_thread::yield();
        }
        const bool arrived = ready.load() == contenders && LockFreeMapTestWithin(gateStart, 10000);
        start.store(true);
        bool joined = true;
        for (size_t i = 0; i < threads.size(); ++i)
        {
            joined = threads[i].join() && joined;
        }
        threads.clear();
        if (round == 0)
        {
            check(arrived && joined && sameKeyInsertSuccess.load() == 1 && sameKeyInsertMap.count() == 1 &&
                winner.load() >= 0 && sameKeyInsertMap.value(1, -1) == winner.load(), "LockFreeMap concurrent same key insert single success");
        }
        else
        {
            check(arrived && joined && sameKeyEraseSuccess.load() == 1 && sameKeyInsertMap.empty(), "LockFreeMap concurrent same key erase single success");
        }
    }

    LockFreeMap<int32_t, int32_t> highStressMap;
    std::atomic<int32_t> stressFailures(0);
    std::atomic<int32_t> readyThreadCount(0);
    std::atomic<bool> startStress(false);
    const int32_t stressThreadCount = 16;
    static const int32_t stressLoopCount = 3000;
    /** 根据生产者编号和写入轮次推导合法键，允许另一线程先行清空或替换
    @param [in] candidate 读到的键
    @param [in] payload 与该键同时读取的值
    @return 可以由本轮某次写操作产生时为真
    */
    const auto possible = [](int32_t candidate, int32_t payload) -> bool
    {
        if (payload < 0 || payload >= 16 * stressLoopCount)
        {
            return false;
        }
        if (candidate < 10000)
        {
            return candidate == ((payload / stressLoopCount) * 997 + payload % stressLoopCount) % 512;
        }
        if (payload >= stressLoopCount || payload % 3 != 0)
        {
            return false;
        }
        for (int32_t producer = 0; producer < 16; ++producer)
        {
            if (candidate == 10000 + (producer * 997 + payload) % 512)
            {
                return true;
            }
        }
        return false;
    };
    LockFreeMapTestThreadGroup stressCleanup(threads, &startStress);
    for (int32_t i = 0; i < stressThreadCount; ++i)
    {
        /** 在有截止时间的共同起跑后执行混合压力，记录启动超时和操作失败
        */
        threads.push_back(LockFreeMapTestThread([&highStressMap, &stressFailures, &readyThreadCount, &startStress, &possible, i]() -> void
        {
            ++readyThreadCount;
            const uint64_t waitStart = LockFreeMapClock::milliseconds();
            while (!startStress.load(std::memory_order_acquire) && LockFreeMapTestWithin(waitStart, 10000))
            {
                std::this_thread::yield();
            }
            if (!startStress.load(std::memory_order_acquire) || !LockFreeMapTestWithin(waitStart, 10000))
            {
                ++stressFailures;
                return;
            }
            for (int32_t j = 0; j < stressLoopCount; ++j)
            {
                int32_t key = (i * 997 + j) % 512;
                if (!highStressMap.set(key, i * stressLoopCount + j))
                {
                    ++stressFailures;
                }
                int32_t value = 0;
                if (highStressMap.get(key, value) && !possible(key, value))
                {
                    ++stressFailures;
                }
                if (j % 3 == 0)
                {
                    const LockFreeMapStatus status = highStressMap.tryInsert(key + 10000, j, true, false);
                    if (status != LOCK_FREE_MAP_COMMITTED && status != LOCK_FREE_MAP_EXISTS)
                    {
                        ++stressFailures;
                    }
                }
                if (j % 5 == 0)
                {
                    highStressMap.erase(key);
                }
                if (j % 127 == 0)
                {
                    int32_t previous = -1;
                    size_t visited = 0;
                    /** 核对同一保护视图内的键顺序与载荷来源
                    @param [in] current 当前键
                    @param [in] item 当前值
                    */
                    const size_t completed = highStressMap.forEach([&](const int32_t& current, const int32_t& item)
                    {
                        if (current <= previous || !possible(current, item))
                        {
                            ++stressFailures;
                        }
                        previous = current;
                        ++visited;
                    });
                    if (completed != visited || visited > 1024)
                    {
                        ++stressFailures;
                    }
                    if (highStressMap.first(key, value) && !possible(key, value))
                    {
                        ++stressFailures;
                    }
                    if (highStressMap.last(key, value) && !possible(key, value))
                    {
                        ++stressFailures;
                    }
                }
                if (i == 0 && j % 1000 == 0)
                {
                    highStressMap.clear();
                }
            }
        }));
    }
    const uint64_t waitStart = LockFreeMapClock::milliseconds();
    while (readyThreadCount.load() != stressThreadCount && LockFreeMapTestWithin(waitStart, 10000))
    {
        std::this_thread::yield();
    }
    stressFailures.fetch_add(readyThreadCount.load() == stressThreadCount && LockFreeMapTestWithin(waitStart, 10000) ? 0 : 1);
    startStress.store(true, std::memory_order_release);
    for (size_t i = 0; i < threads.size(); ++i)
    {
        if (!threads[i].join())
        {
            ++stressFailures;
        }
    }
    // 线程零最后一次清空后，所有成功插入或已存在的高键都不再被删除。
    for (int32_t j = 2001; j < stressLoopCount; j += 3)
    {
        const int32_t key = 10000 + j % 512;
        int32_t value = -1;
        if (!highStressMap.get(key, value) || !possible(key, value))
        {
            ++stressFailures;
        }
    }
    const auto snapshot = highStressMap.toVector();
    if (snapshot.size() < 333 || snapshot.size() > 1024 || snapshot.size() != highStressMap.size())
    {
        ++stressFailures;
    }
    for (size_t index = 0; index < snapshot.size(); ++index)
    {
        const int32_t key = snapshot[index].first;
        int32_t value = -1;
        if ((index != 0 && snapshot[index - 1].first >= key) || !highStressMap.get(key, value) ||
            value != snapshot[index].second || !possible(key, value))
        {
            ++stressFailures;
        }
    }
    check(stressFailures.load() == 0, "LockFreeMap high stress mixed operations");
    highStressMap.clear();
    bool rebuildAfterStressOk = true;
    for (int32_t i = 0; i < 1024; ++i)
    {
        rebuildAfterStressOk = rebuildAfterStressOk && highStressMap.set(i, i * 3);
    }
    for (int32_t i = 0; i < 1024; ++i)
    {
        rebuildAfterStressOk = highStressMap.value(i, -1) == i * 3 && rebuildAfterStressOk;
    }
    check(rebuildAfterStressOk && highStressMap.count() == 1024, "LockFreeMap rebuild after high stress");
    highStressMap.clearAndFreeMemory();

    return totalCount == 52 && failCount == 0 ? 0 : 1;
}