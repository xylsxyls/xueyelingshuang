#include "LockFreeMapTests.h"
#include "LockFreeMapTestCopyKey.h"
#include "LockFreeMapRetryTests.h"
#include "LockFreeMapStatusTest.h"
#include <array>
#include <cstdlib>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <vector>
#include <string>
#ifdef _WIN32
#include <TlHelp32.h>
#endif

// 仅单线程故障扫描阶段开启分配失败注入
std::atomic<int64_t> LockFreeMapTestFaults::m_failAfter(-1);
std::atomic<int> LockFreeMapTestFaults::m_enabled(0);
std::atomic<int> LockFreeMapTestFaults::m_pauseAllocation(-1);
std::atomic<uint64_t> LockFreeMapTestFaults::m_allocations(0);
std::atomic<int64_t> LockFreeMapTestFaults::m_outstanding(0);

/** 申请测试内存并按开关注入暂停或失败
@param [in] size 申请字节数，零按一字节申请
@return 成功地址；失败或受控等待超时抛bad_alloc
*/
void* operator new(size_t size)
{
    if (LockFreeMapTestFaults::m_enabled.load() != 0 && LockFreeMapTestFaults::m_pauseAllocation.load() >= 0 &&
        LockFreeMapTestFaults::m_pauseAllocation.fetch_sub(1) == 0)
    {
        LockFreeMapTestValue::m_entered.store(1);
        if (!LockFreeMapTests::wait(LockFreeMapTestValue::m_release))
        {
            throw std::bad_alloc();
        }
    }
    const int64_t fail = LockFreeMapTestFaults::m_failAfter.load();
    if (LockFreeMapTestFaults::m_enabled.load() != 0 && fail >= 0 && LockFreeMapTestFaults::m_failAfter.fetch_sub(1) == 0)
    {
        throw std::bad_alloc();
    }
    void* memory = std::malloc(size == 0 ? 1 : size);
    if (memory == nullptr)
    {
        throw std::bad_alloc();
    }
    LockFreeMapTestFaults::m_allocations.fetch_add(1);
    LockFreeMapTestFaults::m_outstanding.fetch_add(1);
    return memory;
}

/** 归还测试申请并减少存量计数
@param [in] memory 本分配器返回的地址，允许nullptr
*/
void operator delete(void* memory) throw()
{
    if (memory != nullptr)
    {
        LockFreeMapTestFaults::m_outstanding.fetch_sub(1);
        std::free(memory);
    }
}

/** 数组申请复用同一故障注入和计数入口
@param [in] size 编译器提供的数组申请字节数
@return 成功地址，失败抛bad_alloc
*/
void* operator new[](size_t size)
{
    return ::operator new(size);
}

/** 数组释放复用同一存量计数入口
@param [in] memory 原数组申请地址，允许nullptr
*/
void operator delete[](void* memory) throw()
{
    ::operator delete(memory);
}

/** 显式接管非抛出申请，避免动态运行库绕过本测试的故障注入和计数
@param [in] size 申请字节数
@note 第二个未命名参数为标准非抛出标记
@return 成功地址；申请失败时返回nullptr
*/
void* operator new(size_t size, const std::nothrow_t&) throw()
{
    try
    {
        return ::operator new(size);
    }
    catch (...)
    {
        return nullptr;
    }
}

/** 数组非抛出申请复用故障注入入口
@param [in] size 数组申请字节数
@param [in] tag 标准非抛出标记
@return 成功地址，任何申请异常转换为nullptr
*/
void* operator new[](size_t size, const std::nothrow_t& tag) throw()
{
    return ::operator new(size, tag);
}

/** 非抛出申请后构造失败的配对释放
@param [in] memory 原申请地址，允许nullptr
@note 第二个参数仅用于匹配标准非抛出分配签名
*/
void operator delete(void* memory, const std::nothrow_t&) throw()
{
    ::operator delete(memory);
}

/** 非抛出数组申请后构造失败的配对释放
@param [in] memory 原数组申请地址，允许nullptr
@note 第二个参数仅用于匹配标准非抛出分配签名
*/
void operator delete[](void* memory, const std::nothrow_t&) throw()
{
    ::operator delete(memory);
}

std::atomic<int> LockFreeMapTestValue::m_live(0);
std::atomic<int> LockFreeMapTestValue::m_throwCopy(0);
std::atomic<int> LockFreeMapTestValue::m_throwAssignment(0);
std::atomic<int> LockFreeMapTestValue::m_pauseCopyValue(-1);
std::atomic<int> LockFreeMapTestValue::m_pauseDestructorValue(-1);
std::atomic<int> LockFreeMapTestValue::m_entered(0);
std::atomic<int> LockFreeMapTestValue::m_release(0);
std::atomic<size_t> LockFreeMapTestValue::m_timeouts(0);
std::atomic<int> LockFreeMapTestLess::m_throw(0);
std::atomic<int> LockFreeMapTestLess::m_throwConstructor(0);

LockFreeMapTestLess::LockFreeMapTestLess()
{
    if (m_throwConstructor.load() != 0)
    {
        throw std::runtime_error("comparator construction");
    }
}

LockFreeMapTestValue::LockFreeMapTestValue(int value) :
m_value(value),
m_pauseAssignment(false),
m_destructions(nullptr)
{
    m_live.fetch_add(1);
}

LockFreeMapTestValue::LockFreeMapTestValue(const LockFreeMapTestValue& other) :
m_value(other.m_value),
m_pauseAssignment(false),
m_destructions(other.m_destructions)
{
    if (m_throwCopy.load() != 0)
    {
        throw std::runtime_error("injected payload copy");
    }
    const int pauseValue = m_pauseCopyValue.load();
    if (pauseValue != -1 && pauseValue == other.m_value)
    {
        pause();
    }
    m_live.fetch_add(1);
}

LockFreeMapTestValue::~LockFreeMapTestValue()
{
    if (m_destructions != nullptr)
    {
        ++(*m_destructions);
    }
    const int pauseValue = m_pauseDestructorValue.load();
    if (pauseValue != -1 && pauseValue == m_value)
    {
        m_entered.store(1);
        LockFreeMapTests::wait(m_release);
    }
    m_live.fetch_sub(1);
}

LockFreeMapTestValue& LockFreeMapTestValue::operator=(const LockFreeMapTestValue& other)
{
    if (m_throwAssignment.load() != 0)
    {
        throw std::runtime_error("injected payload assignment");
    }
    if (m_pauseAssignment)
    {
        pause();
    }
    m_value = other.m_value;
    return *this;
}

void LockFreeMapTestValue::pause()
{
    m_entered.store(1);
    if (!LockFreeMapTests::wait(m_release))
    {
        throw std::runtime_error("controlled pause timed out");
    }
}

bool LockFreeMapTestLess::operator()(const LockFreeMapTestValue& left, const LockFreeMapTestValue& right) const
{
    if (m_throw.load() != 0)
    {
        throw std::runtime_error("injected comparator");
    }
    return left.m_value / 10 < right.m_value / 10;
}

bool LockFreeMapTests::wait(std::atomic<int>& flag)
{
    const uint64_t waitStart = LockFreeMapClock::milliseconds();
    while (flag.load() == 0 && LockFreeMapTestWithin(waitStart, 10000))
    {
        try
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        catch (...)
        {
            LockFreeMapTestValue::m_timeouts.fetch_add(1);
            return false;
        }
    }
    const bool released = flag.load() != 0 && LockFreeMapTestWithin(waitStart, 10000);
    if (!released)
    {
        LockFreeMapTestValue::m_timeouts.fetch_add(1);
    }
    return released;
}

bool LockFreeMapTests::tokens()
{
    typedef LockFreeMap<LockFreeMapTestValue, int, LockFreeMapTestLess> Map;
    Map map(false), other;
    LockFreeMapConfig config;
    LockFreeMapTestValue key(11);
    if (config.nodes.setCapacity(1, 1) != LOCK_FREE_MAP_OK || map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK ||
        !map.set(key, 1) || map.insert(LockFreeMapTestValue(19), 2))
    {
        return false;
    }
    int value = 0;
    LockFreeMapToken old, foreign;
    if (map.lockFreeMapGet(LockFreeMapTestValue(15), value, old) != LOCK_FREE_MAP_OK || value != 1 ||
        !old.m_identity || old.m_version == 0 || !other.set(key, 9) ||
        other.lockFreeMapGet(key, value, foreign) != LOCK_FREE_MAP_OK || value != 9 || !foreign.m_identity ||
        foreign.m_version != old.m_version || foreign.m_identity == old.m_identity ||
        other.lockFreeMapErase(key, old) != LOCK_FREE_MAP_CONFLICT || other.value(key) != 9 ||
        map.lockFreeMapUpdate(key, foreign, 3) != LOCK_FREE_MAP_CONFLICT || map.value(key) != 1 ||
        map.lockFreeMapUpdate(key, old, 2) != LOCK_FREE_MAP_COMMITTED || map.value(key) != 2)
    {
        return false;
    }
    uintptr_t address = 0;
    /** 只记录键的地址数值，借用结束后不访问原对象
    @param [in] stored 保护范围内的代表键
    @param [in] data 本轮对应值，本回调只检查键地址
    */
    const auto observe = [&address](const LockFreeMapTestValue& stored, const int& data)
    {
        (void)data;
        address = reinterpret_cast<uintptr_t>(&stored);
    };
    if (map.forEach(observe) != 1 || address == 0)
    {
        return false;
    }
    const uintptr_t original = address;
    LockFreeMapToken previous;
    if (map.lockFreeMapGet(key, value, previous) != LOCK_FREE_MAP_OK || value != 2 ||
        previous.m_identity != old.m_identity || previous.m_version == 0 || previous.m_version == old.m_version)
    {
        return false;
    }
    for (int iteration = 0; iteration < 2000; ++iteration)
    {
        address = 0;
        value = -1;
        LockFreeMapToken current;
        if (!map.erase(key) || !map.empty() || !map.set(key, iteration) ||
            map.forEach(observe) != 1 || address != original ||
            map.lockFreeMapErase(key, old) != LOCK_FREE_MAP_CONFLICT ||
            map.lockFreeMapErase(key, previous) != LOCK_FREE_MAP_CONFLICT ||
            map.lockFreeMapGet(key, value, current) != LOCK_FREE_MAP_OK || value != iteration ||
            current.m_identity != old.m_identity || current.m_version == 0 || current.m_version == previous.m_version)
        {
            return false;
        }
        previous = current;
    }
    map.clearAndFreeMemory();
    if (!map.set(key, 1) || map.lockFreeMapUpdate(key, old, 2) != LOCK_FREE_MAP_CONFLICT ||
        map.lockFreeMapErase(key, previous) != LOCK_FREE_MAP_CONFLICT || map.value(key) != 1)
    {
        return false;
    }
    LockFreeMap<int, int, std::greater<int>> reverse;
    if (!reverse.set(1, 10) || !reverse.set(9, 90) || reverse.size() != 2)
    {
        return false;
    }
    int maximum = 0;
    LockFreeMapToken token;
    return reverse.lockFreeMapLast(maximum, value, token) == LOCK_FREE_MAP_OK && maximum == 1 && value == 10 &&
        token.m_identity && token.m_version != 0;
}

bool LockFreeMapTests::exceptions()
{
    if (!LockFreeMapPartialAssignmentTest())
    {
        return false;
    }
    // 关闭暂停时，负一仍是合法载荷，复制和析构都不应触发等待。
    LockFreeMapTestValue::m_entered.store(0);
    {
        LockFreeMapTestValue value(-1);
        LockFreeMapTestValue copy(value);
        if (copy.m_value != -1)
        {
            return false;
        }
    }
    if (LockFreeMapTestValue::m_entered.load() != 0)
    {
        return false;
    }
    LockFreeMapTestLess::m_throwConstructor.store(1);
    LockFreeMap<LockFreeMapTestValue, int, LockFreeMapTestLess> failedConstruction;
    LockFreeMapTestLess::m_throwConstructor.store(0);
    if (failedConstruction.lockFreeMapSet(LockFreeMapTestValue(1), 1) != LOCK_FREE_MAP_USER_EXCEPTION ||
        failedConstruction.lockFreeMapConfigure(LockFreeMapConfig()) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    // 键复制失败时整数值已经构造
    // 两个池都必须回收此次未发布申请，并允许后续插入成功
    LockFreeMapTestValue::m_throwCopy.store(1);
    const LockFreeMapStatus keyCopy = failedConstruction.lockFreeMapSet(LockFreeMapTestValue(30), 9);
    LockFreeMapTestValue::m_throwCopy.store(0);
    const LockFreeMapStats refunded = failedConstruction.lockFreeMapStats();
    if (keyCopy != LOCK_FREE_MAP_USER_EXCEPTION || !failedConstruction.empty() ||
        refunded.nodes.retained != 0 || refunded.values.retained != 0 ||
        refunded.nodes.reusable != refunded.nodes.capacity || refunded.values.reusable != refunded.values.capacity ||
        !failedConstruction.set(LockFreeMapTestValue(30), 9))
    {
        return false;
    }
    LockFreeMap<LockFreeMapTestValue, LockFreeMapTestValue, LockFreeMapTestLess> map;
    LockFreeMapTestValue key(10), value(7), output;
    if (!map.set(key, value))
    {
        return false;
    }
    LockFreeMapToken token;
    if (map.lockFreeMapGet(key, output, token) != LOCK_FREE_MAP_OK || output.m_value != 7)
    {
        return false;
    }
    LockFreeMapTestValue::m_throwCopy.store(1);
    const LockFreeMapStatus copy = map.lockFreeMapSet(LockFreeMapTestValue(30), value);
    LockFreeMapTestValue::m_throwCopy.store(0);
    LockFreeMapTestLess::m_throw.store(1);
    const LockFreeMapStatus compare = map.lockFreeMapErase(key, token);
    LockFreeMapTestLess::m_throw.store(0);
    LockFreeMapTestValue::m_throwAssignment.store(1);
    const LockFreeMapStatus extract = map.lockFreeMapExtract(key, output);
    LockFreeMapTestValue::m_throwAssignment.store(0);
    size_t attempts = 0;
    /** 抛出受控遍历异常，验证不提交和已完成回调数
    @note 第1个未命名参数是同步借用输入，本回调不使用其内容
    @note 第2个未命名参数是同步借用输入，本回调不使用其内容
    */
    const size_t completed = map.forEach([&attempts](const LockFreeMapTestValue&, const LockFreeMapTestValue&) -> void
    {
        ++attempts;
        throw std::runtime_error("injected traversal callback");
    });
    size_t released = 0;
    if (map.lockFreeMapMaintain(4096, released) != LOCK_FREE_MAP_OK || attempts != 1)
    {
        return false;
    }
    /** 关闭异常后必须能再次访问原条目
    @param [in] current 受保护的原键
    @param [in] item 受保护的原值
    */
    const size_t recovered = map.forEach([&attempts](const LockFreeMapTestValue& current, const LockFreeMapTestValue& item)
    {
        if (current.m_value == 10 && item.m_value == 7)
        {
            ++attempts;
        }
    });
    return recovered == 1 && attempts == 2 && copy == LOCK_FREE_MAP_USER_EXCEPTION && compare == LOCK_FREE_MAP_USER_EXCEPTION &&
    extract == LOCK_FREE_MAP_USER_EXCEPTION && completed == 0 && map.size() == 1 &&
    map.get(key, output) && output.m_value == 7 && map.lockFreeMapStats().activeOperations == 0 &&
    map.retainedNodeCount() == 1 && map.retainedValueCount() == 1;
}

bool LockFreeMapTests::sameKey()
{
    const int workers = 16;
    LockFreeMap<int, int> map;
    std::atomic<int> ready(0), start(0);
    LockFreeMapStatus results[workers] = {};
    LockFreeMapToken tokens[workers];
    int values[workers] = {};
    std::vector<LockFreeMapTestThread> threads;
    threads.reserve(workers);
    try
    {
        for (int id = 0; id < workers; ++id)
        {
            /** 各自提交线程编号作为候选，并保存本次调用的输出供汇合后比较
            */
            threads.emplace_back([&, id]()
            {
                if (ready.fetch_add(1) + 1 == workers)
                {
                    start.store(1);
                }
                if (wait(start))
                {
                    values[id] = -1;
                    results[id] = map.lockFreeMapGetOrInsert(7, id, values[id], tokens[id]);
                }
            });
        }
    }
    catch (...)
    {
        start.store(1);
        // 线程数组先析构并汇合，再销毁其借用的各项结果。
        return false;
    }
    for (size_t index = 0; index < threads.size(); ++index)
    {
        if (!threads[index].join())
        {
            return false;
        }
    }
    int winner = -1;
    for (int id = 0; id < workers; ++id)
    {
        if (results[id] == LOCK_FREE_MAP_COMMITTED && winner < 0)
        {
            winner = id;
        }
        else if (results[id] != LOCK_FREE_MAP_EXISTS)
        {
            return false;
        }
    }
    int actual = -1;
    LockFreeMapToken current;
    if (winner < 0 || map.size() != 1 || map.lockFreeMapGet(7, actual, current) != LOCK_FREE_MAP_OK ||
        actual != winner || !current.m_identity || current.m_version == 0)
    {
        return false;
    }
    for (int id = 0; id < workers; ++id)
    {
        if (values[id] != winner || tokens[id].m_identity != current.m_identity || tokens[id].m_version != current.m_version)
        {
            return false;
        }
    }
    // 任一未胜出线程拿到的凭据也应能实际提交条件更新。
    return map.lockFreeMapUpdate(7, tokens[(winner + 1) % workers], 17) == LOCK_FREE_MAP_COMMITTED && map.value(7) == 17;
}

bool LockFreeMapTests::pausedReader()
{
    LockFreeMap<int, LockFreeMapTestValue> map;
    LockFreeMapConfig config;
    config.nodes.initialCapacity = 2;
    config.nodes.maximumCapacity = 4;
    config.values.initialCapacity = 4;
    config.values.maximumCapacity = 4;
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.set(1, LockFreeMapTestValue(11)))
    {
        return false;
    }
    LockFreeMapTestValue output;
    output.m_pauseAssignment = true;
    LockFreeMapTestValue::m_entered.store(0);
    LockFreeMapTestValue::m_release.store(0);
    bool read = false;
    /** 在输出赋值处暂停读者，返回后记录read并由外部join
    */
    LockFreeMapTestThread reader([&map, &output, &read]() -> void
    {
        read = map.get(1, output);
    });
    bool ok = wait(LockFreeMapTestValue::m_entered);
    LockFreeMapTestValue current;
    for (int iteration = 0; iteration < 10000 && ok; ++iteration)
    {
        ok = map.set(1, LockFreeMapTestValue(iteration));
        ok = ok && map.get(1, current) && current.m_value == iteration && map.retainedValueCount() <= 4;
    }
    LockFreeMapTestValue::m_release.store(1);
    const bool joined = reader.join();
    size_t released = 0;
    ok = ok && joined && map.lockFreeMapMaintain(4096, released) == LOCK_FREE_MAP_OK && read &&
        output.m_value == 11 && map.get(1, current) && current.m_value == 9999 && map.retainedValueCount() == 1;
    LockFreeMap<int, LockFreeMapTestValue> limited;
    config.values.initialCapacity = 2;
    config.values.maximumCapacity = 2;
    if (!ok || limited.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !limited.set(1, LockFreeMapTestValue(21)))
    {
        return false;
    }
    LockFreeMapTestValue::m_entered.store(0);
    LockFreeMapTestValue::m_release.store(0);
    read = false;
    output.m_value = -1;
    /** 在有限值池中暂停读取，制造暂不可回收的旧值
    */
    LockFreeMapTestThread held([&]()
    {
        read = limited.get(1, output);
    });
    ok = wait(LockFreeMapTestValue::m_entered) && limited.set(1, LockFreeMapTestValue(12)) &&
        limited.lockFreeMapSet(1, LockFreeMapTestValue(13)) == LOCK_FREE_MAP_CAPACITY &&
        limited.get(1, current) && current.m_value == 12 && limited.erase(1);
    LockFreeMapTestValue::m_release.store(1);
    const bool heldJoined = held.join();
    output.m_pauseAssignment = false;
    return heldJoined && ok && read && output.m_value == 21 && limited.empty() &&
        limited.set(1, LockFreeMapTestValue(14)) && limited.get(1, output) && output.m_value == 14;
}

/** 让最高键始终保持不变，按精确查询的独立凭据验证末项选择及条件提取
@return 低键变更没有改变最高项身份，提取成功且所有剩余内容准确时为真
*/
static bool CheckStableMaximum()
{
    LockFreeMap<int, LockFreeMapTestValue> map;
    LockFreeMapToken exact, selected;
    LockFreeMapTestValue value;
    if (!map.set(7, LockFreeMapTestValue(70)) || !map.set(1, LockFreeMapTestValue(10)) ||
        map.lockFreeMapGet(7, value, exact) != LOCK_FREE_MAP_OK || value.m_value != 70 || !exact.m_identity || exact.m_version == 0)
    {
        return false;
    }
    for (unsigned step = 0; step < 2; ++step)
    {
        int key = -1;
        value.m_value = -1;
        value.m_pauseAssignment = true;
        LockFreeMapTestValue::m_entered.store(0);
        LockFreeMapTestValue::m_release.store(0);
        LockFreeMapStatus result = LOCK_FREE_MAP_INVALID;
        /** 分别在查询与提取的赋值处暂停，让另一线程只改变较低的键
        */
        LockFreeMapTestThread worker([&]()
        {
            result = step == 0 ? map.lockFreeMapLast(key, value, selected) :
                map.lockFreeMapExtractLast(selected, key, value);
        });
        const bool changed = LockFreeMapTests::wait(LockFreeMapTestValue::m_entered) &&
            map.insert(2, LockFreeMapTestValue(20)) && map.erase(2) &&
            (step == 0 ? map.insert(4, LockFreeMapTestValue(40)) : map.erase(4));
        LockFreeMapTestValue::m_release.store(1);
        const bool joined = worker.join();
        value.m_pauseAssignment = false;
        if (!joined || !changed || key != 7 || value.m_value != 70 ||
            result != (step == 0 ? LOCK_FREE_MAP_OK : LOCK_FREE_MAP_COMMITTED) ||
            selected.m_identity != exact.m_identity || selected.m_version != exact.m_version ||
            map.size() != (step == 0 ? 3U : 1U) || map.contains(2) ||
            !map.get(1, value) || value.m_value != 10)
        {
            return false;
        }
        if (step == 0 && (!map.get(4, value) || value.m_value != 40 ||
            !map.get(7, value) || value.m_value != 70))
        {
            return false;
        }
    }
    return !map.contains(4) && !map.contains(7) && map.lockFreeMapStats().activeOperations == 0;
}

bool LockFreeMapTests::maximumRace()
{
    LockFreeMap<int, LockFreeMapTestValue> map;
    int key = 0;
    LockFreeMapTestValue value;
    LockFreeMapToken selected;
    if (!map.set(1, LockFreeMapTestValue(11)) || map.lockFreeMapLast(key, value, selected) != LOCK_FREE_MAP_OK ||
        key != 1 || value.m_value != 11)
    {
        return false;
    }
    value.m_pauseAssignment = true;
    LockFreeMapTestValue::m_entered.store(0);
    LockFreeMapTestValue::m_release.store(0);
    LockFreeMapStatus result = LOCK_FREE_MAP_INVALID;
    /** 提取已选末项并在输出处暂停，返回后记录实际状态
    */
    LockFreeMapTestThread extractor([&]() -> void
    {
        result = map.lockFreeMapExtractLast(selected, key, value);
    });
    const bool inserted = wait(LockFreeMapTestValue::m_entered) && map.set(2, LockFreeMapTestValue(29));
    LockFreeMapTestValue::m_release.store(1);
    const bool joined = extractor.join();
    value.m_pauseAssignment = false;
    if (!joined || !inserted || result != LOCK_FREE_MAP_CONFLICT || map.size() != 2 ||
        !map.get(1, value) || value.m_value != 11 || map.lockFreeMapLast(key, value, selected) != LOCK_FREE_MAP_OK ||
        key != 2 || value.m_value != 29)
    {
        return false;
    }
    // 分别重置两个输出，防止查询结果掩盖提取漏写的键或值。
    key = -1;
    value.m_value = -1;
    return map.lockFreeMapExtractLast(selected, key, value) == LOCK_FREE_MAP_COMMITTED && key == 2 &&
        value.m_value == 29 && map.size() == 1 && !map.contains(2) && map.get(1, value) && value.m_value == 11 &&
        CheckStableMaximum();
}

bool LockFreeMapTests::clearRace()
{
    // 通过凭据校验后暂停候选构造。同根上另一个写者已成功，原 CAS 恰好失败一次。
    for (int retry = 0; retry <= 1; ++retry)
    {
        LockFreeMap<int, LockFreeMapTestValue> map;
        LockFreeMapTestValue value;
        LockFreeMapToken old, won, current;
        if (!map.set(1, LockFreeMapTestValue(11)) ||
            map.lockFreeMapGet(1, value, old) != LOCK_FREE_MAP_OK || value.m_value != 11)
        {
            return false;
        }
        const uint64_t previous = map.lockFreeMapStats().casRetries;
        LockFreeMapTestValue::m_entered.store(0);
        LockFreeMapTestValue::m_release.store(0);
        LockFreeMapTestValue::m_pauseCopyValue.store(99);
        LockFreeMapStatus status = LOCK_FREE_MAP_INVALID;
        /** 暂停在旧值已保护、尚未发布新版本的窗口
        */
        LockFreeMapTestThread writer([&]()
        {
            status = map.tryUpdate(1, old, LockFreeMapTestValue(99), retry != 0);
        });
        const bool replaced = wait(LockFreeMapTestValue::m_entered) && map.set(1, LockFreeMapTestValue(22)) &&
            map.lockFreeMapGet(1, value, won) == LOCK_FREE_MAP_OK && value.m_value == 22 && won.m_version != old.m_version;
        LockFreeMapTestValue::m_release.store(1);
        const bool joined = writer.join();
        LockFreeMapTestValue::m_pauseCopyValue.store(-1);
        value.m_value = -1;
        if (!replaced || !joined || status != (retry ? LOCK_FREE_MAP_CONFLICT : LOCK_FREE_MAP_BUSY) ||
            map.lockFreeMapStats().casRetries != previous + 1 || map.lockFreeMapStats().activeOperations != 0 ||
            map.size() != 1 || map.lockFreeMapGet(1, value, current) != LOCK_FREE_MAP_OK || value.m_value != 22 ||
            current.m_identity != won.m_identity || current.m_version != won.m_version)
        {
            return false;
        }
    }
    // 空根快捷清空与非空根交换清空均允许随后提交，但都不能覆盖清空后的其他写入
    for (size_t initial = 0; initial <= 2; initial += 2)
    {
        LockFreeMap<int, LockFreeMapTestValue> map;
        // 键3只属于旧根，后续覆盖键1不能掩盖遗漏的清空。
        if (initial != 0 && (!map.set(1, LockFreeMapTestValue(1)) || !map.set(3, LockFreeMapTestValue(3))))
        {
            return false;
        }
        LockFreeMapTestValue::m_entered.store(0);
        LockFreeMapTestValue::m_release.store(0);
        LockFreeMapTestValue::m_pauseCopyValue.store(99);
        LockFreeMapStatus result = LOCK_FREE_MAP_INVALID;
        /** 在候选复制处暂停普通写入，检查clear后重试发布
        */
        LockFreeMapTestThread writer([&]() -> void
        {
            result = map.lockFreeMapSet(1, LockFreeMapTestValue(99));
        });
        bool ok = wait(LockFreeMapTestValue::m_entered);
        const LockFreeMapStats constructing = map.lockFreeMapStats();
        ok = ok && constructing.values.retained == initial &&
            constructing.values.reusable + initial + 1 == constructing.values.capacity;
        map.clear();
        LockFreeMapTestValue during;
        ok = ok && map.empty() && !map.contains(1) && !map.contains(3) && map.set(2, LockFreeMapTestValue(2)) &&
            map.size() == 1 && map.get(2, during) && during.m_value == 2 && !map.contains(3);
        LockFreeMapTestValue::m_release.store(1);
        writer.join();
        LockFreeMapTestValue::m_pauseCopyValue.store(-1);
        LockFreeMapTestValue actual;
        if (!ok || result != LOCK_FREE_MAP_COMMITTED || !map.get(1, actual) || actual.m_value != 99 ||
            map.size() != 2 || map.contains(3) || !map.get(2, actual) || actual.m_value != 2)
        {
            return false;
        }
    }
    return true;
}

bool LockFreeMapTests::fullPools()
{
    LockFreeMap<int, LockFreeMapTestValue> map;
    LockFreeMapConfig config;
    config.nodes.initialCapacity = 2;
    config.nodes.maximumCapacity = 2;
    config.values.initialCapacity = 2;
    config.values.maximumCapacity = 2;
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.set(1, LockFreeMapTestValue(10)) ||
        !map.set(2, LockFreeMapTestValue(20)))
    {
        return false;
    }
    if (map.lockFreeMapSet(1, LockFreeMapTestValue(30)) != LOCK_FREE_MAP_CAPACITY)
    {
        return false;
    }
    bool proxyFailed = false;
    try
    {
        map[1] = LockFreeMapTestValue(30);
    }
    catch (const LockFreeMapError& error)
    {
        proxyFailed = error.m_status == LOCK_FREE_MAP_CAPACITY;
    }
    if (!proxyFailed)
    {
        return false;
    }
    LockFreeMapTestValue output;
    if (map.lockFreeMapExtract(1, output) != LOCK_FREE_MAP_COMMITTED || output.m_value != 10 ||
        !map.set(3, LockFreeMapTestValue(30)) || map.size() != 2 || map.contains(1) ||
        !map.get(2, output) || output.m_value != 20 || !map.get(3, output) || output.m_value != 30)
    {
        return false;
    }
    map.clear();
    if (!map.empty() || !map.set(4, LockFreeMapTestValue(40)) || map.size() != 1 ||
        !map.get(4, output) || output.m_value != 40)
    {
        return false;
    }
    map.clearAndFreeMemory();
    config.nodes.maximumCapacity = 1;
    config.nodes.initialCapacity = 1;
    config.values.maximumCapacity = 3;
    config.values.initialCapacity = 3;
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.set(1, LockFreeMapTestValue(1)) ||
        map.lockFreeMapSet(2, LockFreeMapTestValue(2)) != LOCK_FREE_MAP_CAPACITY)
    {
        return false;
    }
    size_t released = 0;
    return map.lockFreeMapMaintain(4096, released) == LOCK_FREE_MAP_OK && map.lockFreeMapStats().values.retained == 1 &&
        map.size() == 1 && !map.contains(2) && map.get(1, output) && output.m_value == 1 &&
        map.set(1, LockFreeMapTestValue(3)) && map.get(1, output) && output.m_value == 3;
}

bool LockFreeMapTests::shrinking()
{
    LockFreeMapConfig config;
    std::atomic<int> enabled(0), contextErrors(0);
    LockFreeMapShrinkContext observedNodes = {}, observedValues = {};
    bool failValues = false;
    LockFreeMap<int, int> map;
    config.nodes.initialCapacity = config.values.initialCapacity = 2;
    config.nodes.maximumCapacity = config.values.maximumCapacity = 10;
    config.nodes.blockRecordLimit = config.values.blockRecordLimit = 16;
    /** 固定步长增长双池以检查扩缩容上下文
    @note 第1个未命名参数是同步借用输入，本回调不使用其内容
    @return 返回期望新增2槽
    */
    config.nodes.grow = config.values.grow = [](const LockFreeMapGrowContext&)
    {
        return size_t(2);
    };
    /** 核对缩容上下文并由开关控制是否收缩
    @param [in] c 借用的扩缩容观察上下文，不代表容量预留
    @return 返回测试开关决定的释放量及连续空闲时间
    */
    const auto decide = [&](const LockFreeMapShrinkContext& c)
    {
        if (c.initialCapacity != 2 || c.hasSuccessfulGrow != (c.successfulGrowCount != 0))
        {
            contextErrors.fetch_add(1);
        }
        const int limit = enabled.load();
        return LockFreeMapShrinkDecision(limit == 0 ? 100 : static_cast<size_t>(limit), limit == 0 ? 0 : 2);
    };
    /** 本用例单线程运行，记录本轮节点池观察
    @param [in] context 节点池缩容上下文
    @return 当前测试策略决定的释放量和空闲要求
    */
    config.nodes.shrink = [&](const LockFreeMapShrinkContext& context)
    {
        observedNodes = context;
        return decide(context);
    };
    /** 保存值池实际传入的上下文，与节点池分开验证
    @param [in] context 值池缩容上下文
    @return 当前测试策略决定的释放量和空闲要求
    */
    config.values.shrink = [&](const LockFreeMapShrinkContext& context)
    {
        observedValues = context;
        if (failValues)
        {
            throw std::runtime_error("value shrink");
        }
        return decide(context);
    };
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    /** 在没有并发写者时，用两个池的容量差核验本次维护报告的物理释放槽数
    @return 维护成功、两池容量均未增加且释放槽数准确时返回true
    */
    const auto maintain = [&map]() -> bool
    {
        const LockFreeMapStats before = map.lockFreeMapStats();
        size_t released = (std::numeric_limits<size_t>::max)();
        if (map.lockFreeMapMaintain(4096, released) != LOCK_FREE_MAP_OK)
        {
            return false;
        }
        const LockFreeMapStats after = map.lockFreeMapStats();
        return after.nodes.capacity <= before.nodes.capacity && after.values.capacity <= before.values.capacity &&
            released == (before.nodes.capacity - after.nodes.capacity) + (before.values.capacity - after.values.capacity);
    };
    if (!maintain() || observedNodes.hasSuccessfulGrow || observedValues.hasSuccessfulGrow ||
        observedNodes.successfulGrowCount || observedValues.successfulGrowCount ||
        observedNodes.millisecondsSinceLastGrow || observedValues.millisecondsSinceLastGrow ||
        observedNodes.currentCapacity != 2 || observedValues.currentCapacity != 2 ||
        observedNodes.reusableCapacity != 2 || observedValues.reusableCapacity != 2)
    {
        return false;
    }
    const LockFreeMapShrinkContext empty = {};
    for (int key = 0; key < 8; ++key)
    {
        const uint64_t start = LockFreeMapClock::milliseconds();
        if (!map.set(key, key))
        {
            return false;
        }
        if (key == 0 || key % 2 != 0)
        {
            continue;
        }
        const uint64_t end = LockFreeMapClock::milliseconds();
        // 增长发生在插入期间，观察发生在维护期间。用两段区间约束实际时间差，避免依赖线程调度。
        for (int pass = 0; pass < 2; ++pass)
        {
            if (pass)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
            }
            observedNodes = observedValues = empty;
            const uint64_t before = LockFreeMapClock::milliseconds();
            if (!maintain())
            {
                return false;
            }
            const uint64_t after = LockFreeMapClock::milliseconds();
            const bool timed = start && start <= end && end <= before && before <= after;
            const uint64_t lower = timed ? before - end : 0;
            const uint64_t upper = timed ? after - start : 0;
            const size_t count = static_cast<size_t>(key / 2);
            if (!observedNodes.hasSuccessfulGrow || !observedValues.hasSuccessfulGrow ||
                observedNodes.successfulGrowCount != count || observedValues.successfulGrowCount != count ||
                observedNodes.currentCapacity != 2 * count + 2 || observedValues.currentCapacity != 2 * count + 2 ||
                observedNodes.reusableCapacity != 1 || observedValues.reusableCapacity != 1 ||
                observedNodes.millisecondsSinceLastGrow < lower || observedNodes.millisecondsSinceLastGrow > upper ||
                observedValues.millisecondsSinceLastGrow < lower || observedValues.millisecondsSinceLastGrow > upper)
            {
                return false;
            }
        }
    }
    observedNodes = observedValues = empty;
    if (!maintain() || map.lockFreeMapStats().nodes.capacity != 8 || map.lockFreeMapStats().values.capacity != 8 ||
        map.lockFreeMapStats().nodes.retained != 8 || map.lockFreeMapStats().values.retained != 8 ||
        !observedNodes.hasSuccessfulGrow || observedNodes.successfulGrowCount != 3 ||
        observedNodes.currentCapacity != 8 || observedNodes.reusableCapacity != 0 ||
        !observedValues.hasSuccessfulGrow || observedValues.successfulGrowCount != 3 ||
        observedValues.currentCapacity != 8 || observedValues.reusableCapacity != 0)
    {
        return false;
    }
    map.clear();
    if (!maintain())
    {
        return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (!maintain() || map.lockFreeMapStats().nodes.capacity != 8 || map.lockFreeMapStats().values.capacity != 8)
    {
        return false;
    }
    // 空闲时间已满足，额度只有一槽，不能关闭任何两槽块。
    enabled.store(1);
    for (int pass = 0; pass < 3; ++pass)
    {
        if (!maintain() || map.lockFreeMapStats().nodes.capacity != 8 || map.lockFreeMapStats().values.capacity != 8 ||
            observedNodes.reusableCapacity != 8 || observedValues.reusableCapacity != 8)
        {
            return false;
        }
    }
    enabled.store(2);
    // 节点池先回收，第二个池策略抛出时不得丢失已经释放的槽数。
    failValues = true;
    size_t totalReleased = 0;
    for (int round = 0; round < 12 && totalReleased == 0; ++round)
    {
        const LockFreeMapStats before = map.lockFreeMapStats();
        size_t released = (std::numeric_limits<size_t>::max)();
        if (map.lockFreeMapMaintain(4096, released) != LOCK_FREE_MAP_POLICY_EXCEPTION)
        {
            return false;
        }
        const LockFreeMapStats after = map.lockFreeMapStats();
        if (after.nodes.capacity > before.nodes.capacity || after.values.capacity != 8 ||
            released != before.nodes.capacity - after.nodes.capacity || !map.empty() || after.activeOperations)
        {
            return false;
        }
        totalReleased += released;
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
    failValues = false;
    // 此阶段没有已退役块和并发保护者，第一次释放只对应上一轮新关闭的一个块。
    if (totalReleased != 2)
    {
        return false;
    }
    for (int pass = 0; pass < 12; ++pass)
    {
        if (!maintain())
        {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
    if (map.lockFreeMapStats().nodes.capacity != 2 || map.lockFreeMapStats().values.capacity != 2)
    {
        return false;
    }
    for (int key = 0; key < 6; ++key)
    {
        if (!map.set(key, key))
        {
            return false;
        }
    }
    const LockFreeMapStats grown = map.lockFreeMapStats();
    if (map.size() != 6 || grown.nodes.capacity < 6 || grown.nodes.capacity > 10 ||
        grown.values.capacity < 6 || grown.values.capacity > 10)
    {
        return false;
    }
    for (int key = 0; key < 6; ++key)
    {
        if (map.value(key, -1) != key)
        {
            return false;
        }
    }
    map.clearAndFreeMemory();
    const LockFreeMapStats freed = map.lockFreeMapStats();
    return contextErrors.load() == 0 && freed.nodes.capacity == 0 && freed.values.capacity == 0 &&
        freed.nodes.bytes == 0 && freed.values.bytes == 0 && map.set(1, 1) && map.value(1, -1) == 1;
}

/** 等待指定数量的线程到达某一阶段，计数达到目标后不再改变
@param [in] count 本阶段已到达的工作线程数
@param [in] expected 本阶段预期总数
@return 十秒内全员到达时返回真
*/
static bool WaitForWorkers(const std::atomic<int>& count, int expected)
{
    const uint64_t start = LockFreeMapClock::milliseconds();
    while (count.load() < expected && LockFreeMapTestWithin(start, 10000))
    {
        std::this_thread::yield();
    }
    return count.load() == expected && LockFreeMapTestWithin(start, 10000);
}

/** 在遍历第一个键时由另一线程覆盖该键并提取临时键，保留第二个稳定键
@return 旧借用有效、稳定键只出现一次且同一读者下一次查询看到新值时为真
*/
static bool CheckStableTraversal()
{
    LockFreeMap<int, int> map;
    if (!map.set(1, 11) || !map.set(2, 22))
    {
        return false;
    }
    std::atomic<int> entered(0), finished(0);
    bool changed = false;
    /** 在读者进入回调后执行，任何返回路径均解除等待 */
    LockFreeMapTestThread writer([&]()
    {
        int extracted = -1;
        changed = LockFreeMapTests::wait(entered) && entered.load() == 1 && map.set(1, 12) &&
            map.insert(3, 33) && map.lockFreeMapExtract(3, extracted) == LOCK_FREE_MAP_COMMITTED && extracted == 33;
        finished.store(1);
    });
    int entries = 0;
    bool valid = true;
    /** 只读遍历时的旧借用，并将稳定键与独立预期逐项比较
    @param [in] key 本次访问的键
    @param [in] value 仅在本回调期间使用的值
    */
    const size_t count = map.forEach([&](const int& key, const int& value)
    {
        if (++entries == 1)
        {
            entered.store(1);
            valid = LockFreeMapTests::wait(finished) && key == 1 && value == 11;
        }
        else
        {
            valid = valid && entries == 2 && key == 2 && value == 22;
        }
    });
    entered.store(-1);
    return writer.join() && changed && valid && count == 2 && entries == 2 &&
        map.size() == 2 && map.value(1) == 12 && map.value(2) == 22 && !map.contains(3);
}

bool LockFreeMapTests::stress()
{
    LockFreeMap<int, int> map;
    LockFreeMapConfig config;
    config.nodes.initialCapacity = config.values.initialCapacity = 128;
    config.nodes.maximumCapacity = config.values.maximumCapacity = 1024;
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    std::atomic<int> errors(0), start(0), ready(0);
    // 工作线程独占一行，回收全部线程后再写诊断，报告不参与竞争。
    uint64_t statuses[8][LOCK_FREE_MAP_SYSTEM_ERROR + 1] = {};
    uint64_t details[8][5] = {};
    // 各线程只写自己的操作区间和观察行，汇合后才读取其他线程的记录。
    const int attempts = 8 * 20000;
    std::vector<int> submitted(attempts, -1), extracted(attempts, -1);
    std::vector<unsigned char> seen(8 * attempts, 0);
    std::vector<LockFreeMapTestThread> threads;
    threads.reserve(8);
    try
    {
        for (int id = 0; id < 8; ++id)
        {
            /** 共同起跑后执行混合并发负载，写入本线程统计及共享错误计数
            */
            threads.push_back(LockFreeMapTestThread([&, id]()
            {
                ++ready;
                if (!wait(start) || start.load() < 0)
                {
                    errors.fetch_add(1);
                    ++details[id][0];
                    return;
                }
                uint32_t random = 314159 + id;
                for (int iteration = 0; iteration < 20000; ++iteration)
                {
                    random = random * 1664525u + 1013904223u;
                    const int key = (random >> 8) % 32;
                    const int operation = random % 6;
                    LockFreeMapStatus status = LOCK_FREE_MAP_OK;
                    const int serial = id * 20000 + iteration;
                    if (operation < 2)
                    {
                        const int payload = serial * 32 + key;
                        status = map.lockFreeMapSet(key, payload);
                        if (status == LOCK_FREE_MAP_COMMITTED)
                        {
                            submitted[serial] = payload;
                        }
                    }
                    else if (operation == 2)
                    {
                        int value = -1;
                        status = map.lockFreeMapExtract(key, value);
                        if (status == LOCK_FREE_MAP_COMMITTED)
                        {
                            if (value < 0 || value >= attempts * 32 || value % 32 != key)
                            {
                                ++details[id][1];
                                errors.fetch_add(1);
                            }
                            else
                            {
                                extracted[serial] = value;
                            }
                        }
                    }
                    else if (operation == 3)
                    {
                        map.clear();
                        ++details[id][3];
                        continue;
                    }
                    else if (operation == 4)
                    {
                        int previous = -1;
                        size_t callbacks = 0;
                        /** 核对本次遍历键递增及值关系，错误计入本线程明细
                        @param [in] k 当前受保护条目的键，仅回调期间借用
                        @param [in] v 本次输入值；引用仅在当前回调期间借用，不向外保存
                        */
                        const size_t completed = map.forEach([&](const int& k, const int& v)
                        {
                            ++callbacks;
                            if (k < 0 || k <= previous || k >= 32 || v < 0 || v >= attempts * 32 || v % 32 != k)
                            {
                                ++details[id][2];
                                errors.fetch_add(1);
                            }
                            else
                            {
                                unsigned char& observed = seen[id * attempts + v / 32];
                                if (observed != 0 && observed != k + 1)
                                {
                                    errors.fetch_add(1);
                                }
                                observed = static_cast<unsigned char>(k + 1);
                            }
                            previous = k;
                        });
                        ++details[id][4];
                        if (completed != callbacks || completed > 32)
                        {
                            ++details[id][2];
                            errors.fetch_add(1);
                        }
                        continue;
                    }
                    else
                    {
                        size_t released = 0;
                        status = map.lockFreeMapMaintain(64, released);
                    }
                    if (status >= LOCK_FREE_MAP_OK && status <= LOCK_FREE_MAP_SYSTEM_ERROR)
                    {
                        ++statuses[id][status];
                    }
                    // 写入必须提交；只有提取允许未找到，维护则必须返回 OK。
                    const LockFreeMapStatus expected = operation <= 2 ? LOCK_FREE_MAP_COMMITTED : LOCK_FREE_MAP_OK;
                    if (status != expected && !(operation == 2 && status == LOCK_FREE_MAP_NOT_FOUND))
                    {
                        errors.fetch_add(1);
                    }
                }
            }));
        }
    }
    catch (...)
    {
        errors.fetch_add(1);
    }
    const bool arrived = threads.size() == 8 && WaitForWorkers(ready, 8);
    if (!arrived)
    {
        ++errors;
    }
    start.store(arrived ? 1 : -1);
    for (size_t index = 0; index < threads.size(); ++index)
    {
        if (!threads[index].join())
        {
            ++errors;
        }
    }
    // 提取可先于生产者从提交函数返回。统一在汇合后核对来源和唯一性，允许覆盖或清空。
    std::vector<unsigned char> consumed(attempts, 0);
    for (int serial = 0; serial < attempts; ++serial)
    {
        const int value = extracted[serial];
        if (value >= 0)
        {
            const int source = value / 32;
            if (submitted[source] != value || consumed[source] != 0)
            {
                errors.fetch_add(1);
            }
            consumed[source] = 1;
        }
        for (int id = 0; id < 8; ++id)
        {
            const int key = seen[id * attempts + serial] - 1;
            if (key >= 0 && submitted[serial] != serial * 32 + key)
            {
                errors.fetch_add(1);
            }
        }
    }
    // 所有写者均已退出，逐键读取必须与有序导出和可见数量完全一致。
    const auto finalItems = map.toVector();
    size_t visible = 0;
    for (int key = 0; key < 32; ++key)
    {
        int value = -1;
        LockFreeMapToken token;
        const LockFreeMapStatus status = map.lockFreeMapGet(key, value, token);
        if (status == LOCK_FREE_MAP_NOT_FOUND)
        {
            continue;
        }
        if (status != LOCK_FREE_MAP_OK || value < 0 || value >= attempts * 32 || value % 32 != key ||
            submitted[value / 32] != value || consumed[value / 32] != 0 || visible >= finalItems.size() ||
            finalItems[visible].first != key || finalItems[visible].second != value)
        {
            errors.fetch_add(1);
        }
        ++visible;
    }
    if (visible != finalItems.size() || visible != map.size())
    {
        errors.fetch_add(1);
    }
    map.clear();
    if (!map.empty())
    {
        errors.fetch_add(1);
    }
    size_t released = 0;
    for (int pass = 0; pass < 20; ++pass)
    {
        if (map.lockFreeMapMaintain(65536, released) != LOCK_FREE_MAP_OK)
        {
            errors.fetch_add(1);
        }
    }
    LockFreeMapStats stats = map.lockFreeMapStats();

    for (size_t id = 0; id < threads.size(); ++id)
    {
        std::fprintf(LockFreeMapTestReport::m_file, "stress_details,%u,start=%llu,extract=%llu,traversal=%llu,clear_calls=%llu,foreach_calls=%llu\n",
            static_cast<unsigned>(id), static_cast<unsigned long long>(details[id][0]),
            static_cast<unsigned long long>(details[id][1]), static_cast<unsigned long long>(details[id][2]),
            static_cast<unsigned long long>(details[id][3]), static_cast<unsigned long long>(details[id][4]));
        for (int status = LOCK_FREE_MAP_OK; status <= LOCK_FREE_MAP_SYSTEM_ERROR; ++status)
        {
            if (statuses[id][status] != 0)
            {
                std::fprintf(LockFreeMapTestReport::m_file, "stress_status,%u,%d,%llu\n",
                    static_cast<unsigned>(id), status, static_cast<unsigned long long>(statuses[id][status]));
            }
        }
    }
    std::fprintf(LockFreeMapTestReport::m_file, "stress_cleanup,errors=%d,nodes=%llu,values=%llu,index=%llu,active=%llu\n",
        errors.load(), static_cast<unsigned long long>(stats.nodes.retained), static_cast<unsigned long long>(stats.values.retained),
        static_cast<unsigned long long>(stats.indexBytes), static_cast<unsigned long long>(stats.activeOperations));

    return errors.load() == 0 && stats.nodes.retained == 0 && stats.values.retained == 0 &&
        stats.indexBytes == 0 && stats.activeOperations == 0 && CheckStableTraversal();
}

/** 整池释放后复用实例，核对非平凡键值的生命期与容量归还
@return 每轮释放后载荷计数恢复、全部动态容量归零时true
*/
template <typename Key, typename Value, typename Compare = std::less<Key>>
static bool CheckWholeStoreRelease()
{
    const int alive = LockFreeMapTestValue::m_live.load();
    LockFreeMap<Key, Value, Compare> map;
    for (int round = 0; round < 3; ++round)
    {
        for (int version = 0; version < 4; ++version)
        {
            for (int index = 0; index < 17; ++index)
            {
                if (!map.set(Key(index * 10), Value(version * 100 + index)))
                {
                    return false;
                }
            }
        }
        for (int index = 1; index < 17; index += 2)
        {
            if (!map.erase(Key(index * 10)))
            {
                return false;
            }
        }
        map.clearAndFreeMemory();
        const LockFreeMapStats stats = map.lockFreeMapStats();
        if (!map.empty() || LockFreeMapTestValue::m_live.load() != alive ||
            stats.nodes.retained != 0 || stats.values.retained != 0 ||
            stats.nodes.capacity != 0 || stats.values.capacity != 0 || stats.indexBytes != 0)
        {
            return false;
        }
    }
    return true;
}

bool LockFreeMapTests::ownership()
{
    // 进程缓存：淘汰仅移除容器自身的拥有引用
    LockFreeMap<int, std::shared_ptr<int>> cache;
    std::shared_ptr<int> original(new int(42)), borrowed;
    std::weak_ptr<int> weak(original);
    LockFreeMapToken old;
    if (!cache.set(77, original) || cache.lockFreeMapGet(77, borrowed, old) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    original.reset();
    if (cache.lockFreeMapErase(77, old) != LOCK_FREE_MAP_COMMITTED || weak.expired())
    {
        return false;
    }
    size_t released = 0;
    if (cache.lockFreeMapMaintain(4096, released) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    if (!borrowed || weak.expired() || *borrowed != 42)
    {
        return false;
    }
    borrowed.reset();
    if (!weak.expired())
    {
        return false;
    }
    // 最小调度适配器：每个桶的重做槽优先于普通先进先出队列
    LockFreeMap<int, std::shared_ptr<std::vector<char>>> priorities;
    std::shared_ptr<std::vector<char>> low(new std::vector<char>), high(new std::vector<char>);
    low->push_back('A'); high->push_back('B'); high->push_back('C');
    low->push_back('D');
    if (!priorities.set(1, low) || !priorities.set(2, high))
    {
        return false;
    }
    std::string order;
    for (int expected = 2; expected >= 1; --expected)
    {
        int priority = 0, extracted = 0;
        std::shared_ptr<std::vector<char>> bucket, selected;
        LockFreeMapToken token;
        if (priorities.lockFreeMapLast(priority, bucket, token) != LOCK_FREE_MAP_OK ||
            priority != expected || !token.m_identity || token.m_version == 0 ||
            priorities.lockFreeMapExtractLast(token, extracted, selected) != LOCK_FREE_MAP_COMMITTED || extracted != expected ||
            !selected || selected != bucket || selected != (priority == 2 ? high : low))
        {
            return false;
        }
        for (size_t index = 0; index < selected->size(); ++index)
        {
            order += (*selected)[index];
        }
    }
    // A 是预先准备的重做任务副本，容器自身不执行任务中断
    return priorities.empty() && order == "BCAD" &&
        CheckWholeStoreRelease<int, int>() && CheckWholeStoreRelease<int, LockFreeMapTestValue>() &&
        CheckWholeStoreRelease<LockFreeMapTestValue, int, LockFreeMapTestLess>() &&
        CheckWholeStoreRelease<LockFreeMapTestValue, LockFreeMapTestValue, LockFreeMapTestLess>();
}

/** 用复制不分配内存的大数组分离键、候选及提取输入暂存的分配失败
@return 各次拒绝均未提交且撤销故障后原表可继续使用时为真
*/
static bool CheckLargeInputFailure()
{
    typedef std::array<int, 64> Payload;
    LockFreeMap<Payload, Payload> map;
    Payload key = {}, candidate = {}, output = {};
    key[0] = 7;
    candidate[0] = 53;
    LockFreeMapToken token;
    const int64_t before = LockFreeMapTestFaults::m_outstanding.load();
    for (int fail = 0; fail < 2; ++fail)
    {
        LockFreeMapTestFaults::m_failAfter.store(fail);
        const LockFreeMapStatus result = map.lockFreeMapGetOrInsert(key, candidate, output, token);
        if (LockFreeMapTestFaults::m_failAfter.exchange(-1) != -1 || result != LOCK_FREE_MAP_ALLOCATION_FAILURE ||
            !map.empty() || token.m_identity || output[0] != 0 || map.lockFreeMapStats().activeOperations != 0 ||
            LockFreeMapTestFaults::m_outstanding.load() != before)
        {
            return false;
        }
    }
    if (map.lockFreeMapGetOrInsert(key, candidate, output, token) != LOCK_FREE_MAP_COMMITTED ||
        output != candidate || !token.m_identity || token.m_version == 0)
    {
        return false;
    }
    output[0] = -1;
    const int64_t held = LockFreeMapTestFaults::m_outstanding.load();
    LockFreeMapTestFaults::m_failAfter.store(0);
    const LockFreeMapStatus result = map.lockFreeMapExtract(key, output);
    if (LockFreeMapTestFaults::m_failAfter.exchange(-1) != -1 || result != LOCK_FREE_MAP_ALLOCATION_FAILURE ||
        map.size() != 1 || output[0] != -1 || LockFreeMapTestFaults::m_outstanding.load() != held ||
        map.lockFreeMapStats().activeOperations != 0)
    {
        return false;
    }
    LockFreeMapToken current;
    if (map.lockFreeMapGet(key, output, current) != LOCK_FREE_MAP_OK || output != candidate ||
        current.m_identity != token.m_identity || current.m_version != token.m_version)
    {
        return false;
    }
    output[0] = -1;
    return map.lockFreeMapExtract(key, output) == LOCK_FREE_MAP_COMMITTED && output == candidate && map.empty();
}

/** 校验合法与非法配置的预检无副作用，并逐次打断替换配置
@param [in] valueSlots 旧值池设为一槽验证值池硬限，二槽验证键池硬限
@return 预检无申请和回调，替换失败保留两池及其硬上限，解除故障后可初始化时为真
*/
static bool CheckConfigureFailure(size_t valueSlots)
{
    typedef LockFreeMap<int, int> Map;
    size_t calls = 0;
    LockFreeMapConfig previous, replacement;
    previous.nodes.initialCapacity = 1;
    previous.nodes.maximumCapacity = 1;
    if (previous.values.setCapacity(valueSlots, static_cast<int64_t>(valueSlots)) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    /** 预检不得执行增长策略
    @note 未命名参数是增长上下文
    @return 允许增加一个槽
    */
    replacement.nodes.grow = replacement.values.grow = [&](const LockFreeMapGrowContext&) -> size_t
    {
        ++calls;
        return 1;
    };
    /** 预检不得执行缩容策略
    @note 未命名参数是缩容上下文
    @return 关闭缩容
    */
    replacement.nodes.shrink = replacement.values.shrink = [&](const LockFreeMapShrinkContext&)
    {
        ++calls;
        return LockFreeMapShrinkDecision();
    };
    for (int valid = 0; valid <= 1; ++valid)
    {
        replacement.maintenanceInterval = valid ? 64 : 0;
        LockFreeMapTestFaults::m_failAfter.store(0);
        const bool accepted = Map::lockFreeMapValidConfig(replacement);
        const int64_t remaining = LockFreeMapTestFaults::m_failAfter.exchange(-1);
        if (remaining != 0 || calls || accepted != (valid != 0))
        {
            return false;
        }
    }
    uint64_t points = 0;
    {
        Map map(false);
        if (map.lockFreeMapConfigure(previous) != LOCK_FREE_MAP_OK)
        {
            return false;
        }
        const uint64_t before = LockFreeMapTestFaults::m_allocations.load();
        if (map.lockFreeMapConfigure(replacement) != LOCK_FREE_MAP_OK)
        {
            return false;
        }
        points = LockFreeMapTestFaults::m_allocations.load() - before;
    }
    if (!points || points > 1024)
    {
        return false;
    }
    for (int64_t point = 0; point < static_cast<int64_t>(points); ++point)
    {
        Map map(false);
        if (map.lockFreeMapConfigure(previous) != LOCK_FREE_MAP_OK)
        {
            return false;
        }
        const int64_t outstanding = LockFreeMapTestFaults::m_outstanding.load();
        LockFreeMapTestFaults::m_failAfter.store(point);
        const LockFreeMapStatus status = map.lockFreeMapConfigure(replacement);
        const bool injected = LockFreeMapTestFaults::m_failAfter.exchange(-1) == -1;
        if (!injected || status != LOCK_FREE_MAP_ALLOCATION_FAILURE ||
            LockFreeMapTestFaults::m_outstanding.load() != outstanding || !map.empty() ||
            map.lockFreeMapStats().nodes.capacity != 1 || map.lockFreeMapStats().values.capacity != valueSlots ||
            !map.set(1, 10) || map.tryInsert(2, 20) != LOCK_FREE_MAP_CAPACITY || map.contains(2) ||
            map.value(1) != 10 || map.size() != 1 ||
            map.trySet(1, 11) != (valueSlots == 1 ? LOCK_FREE_MAP_CAPACITY : LOCK_FREE_MAP_COMMITTED) ||
            map.value(1) != (valueSlots == 1 ? 10 : 11) || map.size() != 1)
        {
            return false;
        }
        map.clearAndFreeMemory();
        if (map.lockFreeMapConfigure(replacement) != LOCK_FREE_MAP_OK || !map.set(1, 12) || !map.set(2, 21) ||
            map.value(1) != 12 || map.value(2) != 21 || map.size() != 2)
        {
            return false;
        }
    }
    return true;
}

bool LockFreeMapTests::allocations()
{
    const int64_t baseline = LockFreeMapTestFaults::m_outstanding.load();
    if (!CheckLargeInputFailure() || !CheckConfigureFailure(1) || !CheckConfigureFailure(2) ||
        LockFreeMapTestFaults::m_outstanding.load() != baseline)
    {
        return false;
    }
    // 首条空闲缓冲不够大时，必须找到后面的合适缓存，不应再次申请。
    {
        LockFreeMapConfig config;
        LockFreeMapIndexStore<int, int, std::less<int>> store(config);
        LockFreeMapStatus status = LOCK_FREE_MAP_OK;
        auto* smallBuffer = store.buffer(1, status);
        auto* largeBuffer = store.buffer(16, status);
        if (smallBuffer == nullptr || largeBuffer == nullptr || smallBuffer == largeBuffer)
        {
            return false;
        }
        smallBuffer->m_references.store(0);
        largeBuffer->m_references.store(0);
        LockFreeMapTestFaults::m_failAfter.store(0);
        auto* reused = store.buffer(8, status);
        const bool untouched = LockFreeMapTestFaults::m_failAfter.exchange(-1) == 0;
        if (reused != largeBuffer || status != LOCK_FREE_MAP_OK || !untouched ||
            smallBuffer->m_references.load() != 0 || largeBuffer->m_references.load() != 1) { return false; }
        reused->m_references.store(0);
    }
    // 先证明非抛出分配确实进入跟踪器；不能仅凭容器场景间接推断
    for (int array = 0; array < 2; ++array)
    {
        LockFreeMapTestFaults::m_failAfter.store(0);
        void* failed = array == 0 ? ::operator new(31, std::nothrow) : ::operator new[](31, std::nothrow);
        LockFreeMapTestFaults::m_failAfter.store(-1);
        const bool rejected = failed == nullptr;
        if (array == 0)
        {
            ::operator delete(failed);
        }
        else
        {
            ::operator delete[](failed);
        }
        const uint64_t before = LockFreeMapTestFaults::m_allocations.load();
        void* memory = array == 0 ? ::operator new(31, std::nothrow) : ::operator new[](31, std::nothrow);
        const bool tracked = memory != nullptr && LockFreeMapTestFaults::m_allocations.load() == before + 1 &&
            LockFreeMapTestFaults::m_outstanding.load() == baseline + 1;
        if (array == 0)
        {
            ::operator delete(memory, std::nothrow);
        }
        else
        {
            ::operator delete[](memory, std::nothrow);
        }
        if (!rejected || !tracked || LockFreeMapTestFaults::m_outstanding.load() != baseline)
        {
            return false;
        }
    }
    // 只让块头申请成功，槽数组失败必须回滚预算并保留真实的申请次数。
    {
        LockFreeMapReclamation domain(2);
        LockFreeMapPoolConfig config;
        config.initialCapacity = 2;
        LockFreeMapPool<int> pool(config, domain);
        LockFreeMapTestFaults::m_failAfter.store(1);
        const LockFreeMapStatus status = pool.initialize();
        const bool injected = LockFreeMapTestFaults::m_failAfter.exchange(-1) == -1;
        const LockFreeMapPoolStats stats = pool.stats();
        if (!injected || status != LOCK_FREE_MAP_ALLOCATION_FAILURE || stats.systemAllocations != 1 ||
            stats.capacity != 0 || stats.reserved != 0 || stats.bytes != 0 ||
            pool.initialize() != LOCK_FREE_MAP_OK || pool.stats().systemAllocations != 3 || pool.stats().capacity != 2)
        {
            return false;
        }
    }
    // 在相同初始状态下测量申请数；扫描全部实际位置及一个不注入的尾项。
    uint64_t constructorPoints = 0, growPoints = 0;
    {
        const uint64_t before = LockFreeMapTestFaults::m_allocations.load();
        LockFreeMap<int, int> probe;
        constructorPoints = LockFreeMapTestFaults::m_allocations.load() - before;
        int value = 0;
        LockFreeMapToken token;
        if (probe.lockFreeMapGet(0, value, token) != LOCK_FREE_MAP_NOT_FOUND)
        {
            return false;
        }
        LockFreeMapConfig config;
        config.nodes.initialCapacity = config.values.initialCapacity = 0;
        if (probe.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK)
        {
            return false;
        }
        const uint64_t beforeGrow = LockFreeMapTestFaults::m_allocations.load();
        if (probe.lockFreeMapSet(1, 2) != LOCK_FREE_MAP_COMMITTED)
        {
            return false;
        }
        growPoints = LockFreeMapTestFaults::m_allocations.load() - beforeGrow;
    }
    // 异常庞大的计数视为测试环境或测量错误，明确失败，不能截断后声称覆盖完整。
    if (constructorPoints == 0 || growPoints == 0 || constructorPoints > 1024 || growPoints > 1024 ||
        LockFreeMapTestFaults::m_outstanding.load() != baseline)
    {
        return false;
    }
    int constructorFaults = 0, growFaults = 0, allocationFreeUpdates = 0, indexFaults = 0;
    for (int64_t fail = 0; fail <= static_cast<int64_t>(constructorPoints); ++fail)
    {
        LockFreeMapTestFaults::m_failAfter.store(fail);
        try
        {
            LockFreeMap<int, int> map;
            const bool injected = LockFreeMapTestFaults::m_failAfter.load() == -1;
            LockFreeMapTestFaults::m_failAfter.store(-1);
            if (injected != (fail < static_cast<int64_t>(constructorPoints)))
            {
                return false;
            }
            int value = 0;
            LockFreeMapToken token;
            const LockFreeMapStatus status = map.lockFreeMapGet(0, value, token);
            if (status == LOCK_FREE_MAP_ALLOCATION_FAILURE)
            {
                if (!injected || map.lockFreeMapConfigure(LockFreeMapConfig()) != LOCK_FREE_MAP_OK ||
                    !map.set(0, 17) || !map.get(0, value) || value != 17)
                {
                    return false;
                }
                ++constructorFaults;
            }
            else if (injected || status != LOCK_FREE_MAP_NOT_FOUND)
            {
                return false;
            }
        }
        catch (const std::bad_alloc&)
        {
            // 无参构造没有调用方参数申请；库应保存申请失败状态，不能把异常逃逸当作通过。
            LockFreeMapTestFaults::m_failAfter.store(-1);
            return false;
        }
        LockFreeMapTestFaults::m_failAfter.store(-1);
        if (LockFreeMapTestFaults::m_outstanding.load() != baseline)
        {
            return false;
        }
    }
    for (int64_t fail = 0; fail <= static_cast<int64_t>(growPoints); ++fail)
    {
        LockFreeMap<int, int> map;
        LockFreeMapConfig config;
        config.nodes.initialCapacity = config.values.initialCapacity = 0;
        if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK)
        {
            return false;
        }
        LockFreeMapTestFaults::m_failAfter.store(fail);
        LockFreeMapStatus status = map.lockFreeMapSet(1, 2);
        const bool injected = LockFreeMapTestFaults::m_failAfter.load() == -1;
        LockFreeMapTestFaults::m_failAfter.store(-1);
        if (injected != (fail < static_cast<int64_t>(growPoints)))
        {
            return false;
        }
        if (status == LOCK_FREE_MAP_ALLOCATION_FAILURE)
        {
            if (!injected)
            {
                return false;
            }
            ++growFaults;
        }
        else if (status != LOCK_FREE_MAP_COMMITTED)
        {
            return false;
        }
        // 失败时先验证无提交再重试，尾部对照必须直接读到第一次写入。
        if ((injected && (status != LOCK_FREE_MAP_ALLOCATION_FAILURE || !map.empty() || map.contains(1) ||
            !map.set(1, 2))) || map.size() != 1 || map.value(1) != 2)
        {
            return false;
        }
        LockFreeMapTestFaults::m_failAfter.store(0);
        status = map.lockFreeMapSet(1, 3);
        // 即使被测路径吞掉首次分配失败并使用后备槽，也不能视为从未申请。
        if (LockFreeMapTestFaults::m_failAfter.exchange(-1) != 0 || status != LOCK_FREE_MAP_COMMITTED || map.value(1) != 3)
        {
            return false;
        }
        ++allocationFreeUpdates;
        LockFreeMapTestFaults::m_failAfter.store(0);
        status = map.lockFreeMapSet(2, 4);
        if (LockFreeMapTestFaults::m_failAfter.exchange(-1) != -1 ||
            status != LOCK_FREE_MAP_ALLOCATION_FAILURE || map.size() != 1 || map.contains(2) || map.value(1) != 3 ||
            !map.set(2, 4) || map.size() != 2 || map.value(1) != 3 || map.value(2) != 4)
        {
            return false;
        }
        ++indexFaults;
    }
    const int64_t remaining = LockFreeMapTestFaults::m_outstanding.load();
    std::fprintf(LockFreeMapTestReport::m_file,
        "allocation_sweep,constructor=%d,grow=%d,allocation_free_updates=%d,index_failures=%d,before=%lld,after=%lld,constructor_points=%llu,grow_points=%llu\n",
        constructorFaults, growFaults, allocationFreeUpdates, indexFaults,
        static_cast<long long>(baseline), static_cast<long long>(remaining),
        static_cast<unsigned long long>(constructorPoints), static_cast<unsigned long long>(growPoints));

    return constructorFaults == static_cast<int>(constructorPoints) && growFaults == static_cast<int>(growPoints) &&
        allocationFreeUpdates == static_cast<int>(growPoints + 1) &&
        indexFaults == static_cast<int>(growPoints + 1) && remaining == baseline;
}

/** 交错领取最后两段版本，后段耗尽后仍可用完前段，静止释放不能重置版本
@return 两条记录恰好各用完自己的编号且重新领取后均拒绝发号时为真
*/
static bool CheckLastVersionRanges()
{
    const uint64_t last = (std::numeric_limits<uint64_t>::max)();
    LockFreeMapConfig config;
    config.operationRecordLimit = 2;
    LockFreeMapIndexStore<int, int, std::less<int>> store(config);
    store.m_version.store(last - 258);
    uint64_t version = 0;
    {
        LockFreeMapGuard first(store.m_domain), second(store.m_domain);
        if (!first.m_record || !second.m_record || first.m_record == second.m_record ||
            !store.nextVersion(version, first) || version != last - 257 ||
            !store.nextVersion(version, second) || version != last - 1 ||
            !store.nextVersion(version, first) || version != last - 256 ||
            !store.nextVersion(version, second) || version != last || store.nextVersion(version, second))
        {
            return false;
        }
    }
    // 第二条记录已无新版本，第一条记录仍有未用完的编号。整表释放后两者均不得重发。
    store.freeMemory();
    if (store.m_domain.multipleRecords())
    {
        return false;
    }
    {
        LockFreeMapGuard first(store.m_domain), second(store.m_domain);
        if (!first.m_record || !second.m_record || first.m_record == second.m_record ||
            !store.m_domain.multipleRecords() || store.nextVersion(version, second))
        {
            return false;
        }
        for (unsigned distance = 255; distance >= 2; --distance)
        {
            if (!store.nextVersion(version, first) || version != last - distance)
            {
                return false;
            }
        }
        if (store.nextVersion(version, first) || store.m_version.load() != last)
        {
            return false;
        }
    }
    store.freeMemory();
    LockFreeMapGuard first(store.m_domain), second(store.m_domain);
    return first.m_record && second.m_record && first.m_record != second.m_record &&
        !store.nextVersion(version, first) && !store.nextVersion(version, second) && store.m_version.load() == last;
}

bool LockFreeMapTests::limits()
{
    if (!CheckLastVersionRanges())
    {
        return false;
    }
    std::atomic<uint64_t> saturated((std::numeric_limits<uint64_t>::max)() - 1);
    LockFreeMapPool<int>::increment(saturated);
    LockFreeMapPool<int>::increment(saturated);
    if (saturated.load() != (std::numeric_limits<uint64_t>::max)())
    {
        return false;
    }
    LockFreeMap<int, int> map;
    LockFreeMapConfig config;
    config.nodes.maximumCapacity = -2;
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_INVALID)
    {
        return false;
    }
    config.nodes.maximumCapacity = -1;
    config.operationRecordLimit = 1;
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.set(1, 1))
    {
        return false;
    }
    bool limit = false;
    /** 在唯一记录被外层遍历占用时嵌套查询，记录资源限制
    @note 第1个未命名参数是同步借用输入，本回调不使用其内容
    @note 第2个未命名参数是同步借用输入，本回调不使用其内容
    */
    map.forEach([&](const int&, const int&)
    {
        int value = 0; LockFreeMapToken token;
        limit = map.lockFreeMapGet(1, value, token) == LOCK_FREE_MAP_RECORD_LIMIT &&
            !map.contains(1) && map.count(1) == 0 && map.size() == 1;
    });
    if (!limit || !map.contains(1) || map.count(1) != 1)
    {
        return false;
    }
    LockFreeMapIndexStore<int, int, std::less<int>> store(config);
    LockFreeMapGuard versionGuard(store.m_domain);
    store.m_version.store((std::numeric_limits<uint64_t>::max)() - 1);
    uint64_t version = 0;
    if (versionGuard.m_record == nullptr || !store.nextVersion(version, versionGuard) || version != (std::numeric_limits<uint64_t>::max)() || store.nextVersion(version, versionGuard))
    {
        return false;
    }
    LockFreeMapIndexStore<int, int, std::less<int>> ranged(config);
    LockFreeMapGuard rangeGuard(ranged.m_domain);
    ranged.m_version.store((std::numeric_limits<uint64_t>::max)() - 2);
    if (rangeGuard.m_record == nullptr || !ranged.nextVersion(version, rangeGuard) || version != (std::numeric_limits<uint64_t>::max)() - 1 ||
        !ranged.nextVersion(version, rangeGuard) || version != (std::numeric_limits<uint64_t>::max)() ||
        ranged.nextVersion(version, rangeGuard))
    {
        return false;
    }
    map.clearAndFreeMemory();
    config.nodes.initialCapacity = config.values.initialCapacity = 0;
    /** 明确拒绝节点增长，验证资源策略状态
    @note 第1个未命名参数是同步借用输入，本回调不使用其内容
    @return 始终返回零
    */
    config.nodes.grow = [](const LockFreeMapGrowContext&)
    {
        return size_t(0);
    };
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || map.lockFreeMapSet(1, 1) != LOCK_FREE_MAP_GROW_DENIED)
    {
        return false;
    }
    /** 抛出受控增长策略异常
    @note 第1个未命名参数是同步借用输入，本回调不使用其内容
    @return 不正常返回，由容器转为策略异常状态
    */
    config.nodes.grow = [](const LockFreeMapGrowContext&) -> size_t
    {
        throw std::runtime_error("policy");
    };
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || map.lockFreeMapSet(1, 1) != LOCK_FREE_MAP_POLICY_EXCEPTION)
    {
        return false;
    }
    /** 请求最大可表示增量，验证容量裁剪及溢出保护
    @note 第1个未命名参数是同步借用输入，本回调不使用其内容
    @return 返回size_t最大值
    */
    config.nodes.grow = [](const LockFreeMapGrowContext&)
    {
        return (std::numeric_limits<size_t>::max)();
    };
    config.nodes.maximumCapacity = 3;
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.set(1, 1) || map.lockFreeMapStats().nodes.capacity != 3)
    {
        return false;
    }
    map.clearAndFreeMemory();
    config.nodes.initialCapacity = 2;
    config.nodes.maximumCapacity = 4;
    config.nodes.growFreeThreshold = 1;
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.set(1, 1) || map.lockFreeMapStats().nodes.capacity != 4)
    {
        return false;
    }
    map.clearAndFreeMemory();
    /** 抛出受控缩容策略异常
    @note 第1个未命名参数是同步借用输入，本回调不使用其内容
    @return 不正常返回，由容器转为策略异常状态
    */
    config.nodes.shrink = [](const LockFreeMapShrinkContext&) -> LockFreeMapShrinkDecision
    {
        throw std::runtime_error("shrink");
    };
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    size_t released = 0;
    return map.lockFreeMapMaintain(64, released) == LOCK_FREE_MAP_POLICY_EXCEPTION && map.set(1, 1);
}

bool LockFreeMapTests::poolConcurrency()
{
    LockFreeMapReclamation domain(16);
    LockFreeMapPoolConfig config;
    config.initialCapacity = 0;
    config.maximumCapacity = 7;
    /** 提出超过有限上限的增长量，检查并发预留不超额
    @note 第1个未命名参数是同步借用输入，本回调不使用其内容
    @return 返回期望新增1000槽
    */
    config.grow = [](const LockFreeMapGrowContext&)
    {
        return size_t(1000);
    };
    LockFreeMapPool<int> pool(config, domain);
    std::atomic<int> errors(0), start(0), successes(0), ready(0), held(0), refused(0), released(0);
    // 本场景只允许增长一个七槽块，无缩容。独立记录每个槽的持有者。
    std::atomic<int> owners[7];
    for (size_t i = 0; i < 7; ++i)
    {
        std::atomic_init(&owners[i], -1);
    }
    std::vector<LockFreeMapTestThread> threads;
    threads.reserve(12);
    try
    {
        for (int id = 0; id < 12; ++id)
        {
            /** 共同起跑后从同一有限池申请槽，核对容量及记录状态
            */
            threads.push_back(LockFreeMapTestThread([&, id]()
            {
                LockFreeMapGuard guard(domain);
                ++ready;
                if (!wait(start) || start.load() < 0 || guard.m_record == nullptr)
                {
                    errors.fetch_add(1);
                    return;
                }
                // 前七个线程各持有一槽不归还，其余五个线程必须实际遇到满池。
                LockFreeMapStatus first = LOCK_FREE_MAP_INVALID;
                if (id < 7)
                {
                    const uint64_t begin = LockFreeMapClock::milliseconds();
                    LockFreeMapPoolSlot<int>* slot = nullptr;
                    while (LockFreeMapTestWithin(begin, 10000))
                    {
                        slot = pool.emplace(0, guard, first, LockFreeMapTestNoIndex, id);
                        if (slot != nullptr || (first != LOCK_FREE_MAP_RESERVED && first != LOCK_FREE_MAP_CONFLICT &&
                            first != LOCK_FREE_MAP_CAPACITY)) { break; }
                        std::this_thread::yield();
                    }
                    if (!slot)
                    {
                        ++errors;
                        return;
                    }
                    const size_t index = static_cast<size_t>(slot - slot->m_block->m_slots);
                    int vacant = -1;
                    if (index >= 7 || !owners[index].compare_exchange_strong(vacant, id))
                    {
                        ++errors;
                        return;
                    }
                    ++held;
                    if (!WaitForWorkers(refused, 5) || first != LOCK_FREE_MAP_OK ||
                        owners[index].load() != id || slot->value() != id) { ++errors; }
                    owners[index].store(-1);
                    pool.release(slot);
                    ++released;
                }
                else
                {
                    if (!WaitForWorkers(held, 7))
                    {
                        ++errors;
                        return;
                    }
                    LockFreeMapPoolSlot<int>* extra = pool.emplace(0, guard, first, LockFreeMapTestNoIndex, id);
                    const LockFreeMapPoolStats full = pool.stats();
                    if (extra || first != LOCK_FREE_MAP_CAPACITY || full.capacity != 7 ||
                        full.reserved != 0 || full.retained != 7 || full.reusable != 0) { ++errors; }
                    ++refused;
                }
                if (!WaitForWorkers(released, 7))
                {
                    ++errors;
                    return;
                }
                for (int step = 0; step < 10000; ++step)
                {
                    LockFreeMapStatus status;
                    LockFreeMapPoolSlot<int>* slot = pool.emplace(0, guard, status, LockFreeMapTestNoIndex, id);
                    if (slot != nullptr)
                    {
                        const size_t index = static_cast<size_t>(slot - slot->m_block->m_slots);
                        int freeOwner = -1;
                        if (index >= 7 || !owners[index].compare_exchange_strong(freeOwner, id))
                        {
                            errors.fetch_add(1);
                            return;
                        }
                        if (status != LOCK_FREE_MAP_OK || slot->value() != id)
                        {
                            errors.fetch_add(1);
                        }
                        successes.fetch_add(1);
                        owners[index].store(-1);
                        pool.release(slot);
                    }
                    else if (status != LOCK_FREE_MAP_CAPACITY && status != LOCK_FREE_MAP_RESERVED && status != LOCK_FREE_MAP_CONFLICT)
                    {
                        errors.fetch_add(1);
                    }
                    LockFreeMapPoolStats stats = pool.stats();
                    if (stats.capacity + stats.reserved > 7)
                    {
                        errors.fetch_add(1);
                    }
                }
            }));
        }
    }
    catch (...)
    {
        errors.fetch_add(1);
    }
    const bool arrived = threads.size() == 12 && WaitForWorkers(ready, 12);
    if (!arrived)
    {
        ++errors;
    }
    // 在所有线程已创建且记录已取得后，只暂停首次扩容分配，亲自验证在途额度。
    LockFreeMapGuard observer(domain);
    LockFreeMapTestValue::m_entered.store(0);
    LockFreeMapTestValue::m_release.store(0);
    LockFreeMapTestFaults::m_pauseAllocation.store(arrived ? 0 : -1);
    start.store(arrived ? 1 : -1);
    if (arrived)
    {
        LockFreeMapStatus observed = LOCK_FREE_MAP_INVALID;
        const bool paused = wait(LockFreeMapTestValue::m_entered);
        const LockFreeMapPoolStats pending = pool.stats();
        if (!paused || pending.capacity != 0 || pending.reserved != 7 || observer.m_record == nullptr ||
            pool.emplace(0, observer, observed, LockFreeMapTestNoIndex, 99) != nullptr || observed != LOCK_FREE_MAP_RESERVED)
        {
            ++errors;
        }
    }
    LockFreeMapTestFaults::m_pauseAllocation.store(-1);
    LockFreeMapTestValue::m_release.store(1);
    for (size_t index = 0; index < threads.size(); ++index)
    {
        if (!threads[index].join())
        {
            ++errors;
        }
    }
    if (errors.load() != 0 || observer.m_record == nullptr || held.load() != 7 || refused.load() != 5 ||
        released.load() != 7 || successes.load() == 0)
    {
        return false;
    }
    // 压力结束后保留所有成功领取的槽，验证整个块仍然可用。
    LockFreeMapPoolSlot<int>* slots[7] = {};
    LockFreeMapStatus status = LOCK_FREE_MAP_INVALID;
    for (int index = 0; index < 7; ++index)
    {
        slots[index] = pool.emplace(0, observer, status, LockFreeMapTestNoIndex, 100 + index);
        if (!slots[index] || status != LOCK_FREE_MAP_OK)
        {
            return false;
        }
        for (int earlier = 0; earlier < index; ++earlier)
        {
            if (slots[earlier] == slots[index])
            {
                return false;
            }
        }
    }
    const LockFreeMapPoolStats full = pool.stats();
    if (full.retained != 7 || full.reusable != 0 || full.capacity != 7 ||
        pool.emplace(0, observer, status, LockFreeMapTestNoIndex, 107) || status != LOCK_FREE_MAP_CAPACITY)
    {
        return false;
    }
    for (int index = 0; index < 7; ++index)
    {
        if (slots[index]->value() != 100 + index)
        {
            return false;
        }
        pool.release(slots[index]);
    }
    const LockFreeMapPoolStats finalStats = pool.stats();
    return finalStats.capacity == 7 && finalStats.reserved == 0 && finalStats.retained == 0 && finalStats.reusable == 7;
}

bool LockFreeMapTests::pausedReclaimer()
{
    std::atomic<int> destructions(0);
    LockFreeMap<int, LockFreeMapTestValue> map;
    LockFreeMapTestValue source(199);
    source.m_destructions = &destructions;
    const bool stored = map.set(1, source);
    source.m_destructions = nullptr;
    if (!stored || destructions.load() != 0)
    {
        return false;
    }
    bool tracked = false;
    /** 确认计数器绑定到池内实例，借用期间不修改容器的值
    @param [in] current 只在回调中检查的旧值
    */
    if (map.lockFreeMapVisit(1, [&](const LockFreeMapTestValue& current)
    {
        tracked = current.m_destructions == &destructions && current.m_value == 199;
    }) != LOCK_FREE_MAP_OK || !tracked)
    {
        return false;
    }
    LockFreeMapTestValue copied;
    copied.m_pauseAssignment = true;
    LockFreeMapTestValue::m_entered.store(0);
    LockFreeMapTestValue::m_release.store(0);
    bool read = false;
    /** 读取旧值并在输出处暂停，供主线程制造待回收版本
    */
    LockFreeMapTestThread reader([&]() { read = map.get(1, copied); });
    bool prepared = wait(LockFreeMapTestValue::m_entered);
    prepared = map.set(1, LockFreeMapTestValue(1)) && prepared;
    LockFreeMapTestValue::m_release.store(1);
    if (!reader.join() || !read || copied.m_value != 199 || !prepared)
    {
        return false;
    }
    LockFreeMapTestValue::m_entered.store(0);
    LockFreeMapTestValue::m_release.store(0);
    LockFreeMapTestValue::m_pauseDestructorValue.store(199);
    bool maintained = false;
    /** 执行维护并在载荷析构处暂停，供主线程检查无关操作进展
    */
    LockFreeMapTestThread reclaimer([&]()
    {
        size_t released = 0;
        maintained = map.lockFreeMapMaintain(4096, released) == LOCK_FREE_MAP_OK;
    });
    bool ok = wait(LockFreeMapTestValue::m_entered);
    for (int iteration = 0; iteration < 2000 && ok; ++iteration)
    {
        LockFreeMapTestValue current;
        ok = map.set(2, LockFreeMapTestValue(1000 + iteration)) && map.get(2, current) &&
            current.m_value == 1000 + iteration;
    }
    LockFreeMapTestValue::m_release.store(1);
    ok = reclaimer.join() && maintained && ok;
    LockFreeMapTestValue::m_pauseDestructorValue.store(-1);
    size_t released = 0;
    ok = ok && map.lockFreeMapMaintain(4096, released) == LOCK_FREE_MAP_OK &&
        map.size() == 2 && map.retainedValueCount() == 2 && destructions.load() == 1;
    map.clearAndFreeMemory();
    return ok && destructions.load() == 1;
}

bool LockFreeMapTests::detachedDestruction()
{
    const int before = LockFreeMapTestValue::m_live.load();
    const size_t timeouts = LockFreeMapTestValue::m_timeouts.load();
    bool ok = false;
    {
        LockFreeMap<int, LockFreeMapTestValue> map;
        LockFreeMapConfig config;
        LockFreeMapTestValue output;
        LockFreeMapToken oldToken;
        std::atomic<bool> erased(false);
        LockFreeMapTestThread remover;
        try
        {
            config.nodes.initialCapacity = config.values.initialCapacity = 3;
            // 保持无上限删除语义，但策略拒绝增长，独立检验正在析构的槽不可复用
            /** 拒绝额外增长，检查析构中的独占槽不能被提前复用
            @param [in] context 借用的扩缩容观察上下文，不代表容量预留
            @return 始终返回零
            */
            config.nodes.grow = [](const LockFreeMapGrowContext& context) -> size_t
            {
                (void)context;
                return 0;
            };
            config.values.grow = config.nodes.grow;
            ok = map.lockFreeMapConfigure(config) == LOCK_FREE_MAP_OK &&
                map.set(1, LockFreeMapTestValue(199)) && map.set(2, LockFreeMapTestValue(200)) &&
                map.lockFreeMapGet(1, output, oldToken) == LOCK_FREE_MAP_OK && output.m_value == 199 &&
                oldToken.m_identity && oldToken.m_version != 0;
            if (ok)
            {
                LockFreeMapTestValue::m_entered.store(0);
                LockFreeMapTestValue::m_release.store(0);
                LockFreeMapTestValue::m_pauseDestructorValue.store(199);
                /** 删除持有受控载荷的键，记录提交结果并在析构处暂停
                */
                remover = LockFreeMapTestThread([&]()
                {
                    erased.store(map.erase(1));
                });
                ok = wait(LockFreeMapTestValue::m_entered);
                ok = map.size() == 1 && !map.contains(1) && ok;
                // 一个槽暂停析构，另两个值槽仍须支持重复覆盖，不能等待删除线程
                for (int iteration = 0; iteration < 1000 && ok; ++iteration)
                {
                    ok = map.set(2, LockFreeMapTestValue(1000 + iteration)) &&
                        map.get(2, output) && output.m_value == 1000 + iteration;
                }
                ok = map.set(3, LockFreeMapTestValue(333)) && map.get(3, output) && output.m_value == 333 && ok;
                const LockFreeMapStatus rejected = map.lockFreeMapSet(4, LockFreeMapTestValue(444));
                ok = rejected == LOCK_FREE_MAP_GROW_DENIED && !map.contains(4) && ok;
                const LockFreeMapStats stats = map.lockFreeMapStats();
                ok = stats.nodes.capacity == 3 && stats.values.capacity == 3 &&
                    stats.nodes.reserved == 0 && stats.values.reserved == 0 && ok;
            }
        }
        catch (...)
        {
            ok = false;
        }
        // 任何失败都先解除暂停再回收线程，避免异常收尾等待仍关闭的测试门
        LockFreeMapTestValue::m_release.store(1);
        const bool joined = remover.join();
        LockFreeMapTestValue::m_pauseDestructorValue.store(-1);
        ok = joined && erased.load() && ok;
        try
        {
            ok = map.set(1, LockFreeMapTestValue(777)) && ok;
            LockFreeMapToken current;
            ok = map.lockFreeMapGet(1, output, current) == LOCK_FREE_MAP_OK && output.m_value == 777 &&
                current.m_identity == oldToken.m_identity && current.m_version != 0 &&
                current.m_version != oldToken.m_version && map.lockFreeMapErase(1, oldToken) == LOCK_FREE_MAP_CONFLICT && ok;
            ok = map.get(1, output) && output.m_value == 777 && map.size() == 3 &&
                map.get(2, output) && output.m_value == 1999 && map.get(3, output) && output.m_value == 333 && ok;
            map.clearAndFreeMemory();
            ok = map.retainedNodeCount() == 0 && map.retainedValueCount() == 0 && ok;
        }
        catch (...)
        {
            ok = false;
        }
    }
    return ok && LockFreeMapTestValue::m_live.load() == before &&
        LockFreeMapTestValue::m_timeouts.load() == timeouts;
}

bool LockFreeMapTests::historyBound()
{
    LockFreeMap<int, int> map;
    LockFreeMapConfig config;
    config.nodes.initialCapacity = config.values.initialCapacity = 4;
    config.nodes.maximumCapacity = config.values.maximumCapacity = 4;
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    const size_t metadata = map.lockFreeMapStats().metadataBytes;
    // 始终至多一个键，每份缓冲区至多需要一个索引项。
    const size_t limit = (config.operationRecordLimit * 4 + 4) * sizeof(LockFreeMapIndexEntry<int, int>);
    for (int key = 0; key < 100000; ++key)
    {
        if (!map.set(key, key))
        {
            return false;
        }
        const size_t bytes = map.lockFreeMapStats().indexBytes;
        if (bytes == 0 || bytes > limit || !map.erase(key) || !map.empty())
        {
            return false;
        }
        const LockFreeMapStats stats = map.lockFreeMapStats();
        if (map.retainedNodeCount() > 2 || map.retainedValueCount() > 2 ||
            stats.metadataBytes != metadata || stats.indexBytes > limit)
        {
            return false;
        }
    }
    size_t released = 0;
    if (map.lockFreeMapMaintain(4096, released) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    return map.retainedNodeCount() == 0 && map.retainedValueCount() == 0 && map.lockFreeMapStats().indexBytes == 0;
}

bool LockFreeMapTests::smallBudget()
{
    LockFreeMap<int, LockFreeMapTestValue> map;
    LockFreeMapConfig config;
    config.operationRecordLimit = 2;
    config.maintenanceBudget = 1;
    config.nodes.initialCapacity = 16;
    config.nodes.maximumCapacity = 16;
    config.values.initialCapacity = 32;
    config.values.maximumCapacity = 32;
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    for (int key = 0; key < 8; ++key)
    {
        if (!map.set(key, LockFreeMapTestValue(key)))
        {
            return false;
        }
    }
    LockFreeMapTestValue output(999);
    output.m_pauseAssignment = true;
    LockFreeMapTestValue::m_entered.store(0);
    LockFreeMapTestValue::m_release.store(0);
    bool read = false;
    // 读者在复制旧值时持有旧根；清空和维护不能释放它正在借用的对象
    /** 持有旧根读取并在赋值处暂停，输出仅在join后检查
    */
    LockFreeMapTestThread reader([&]()
    {
        read = map.get(0, output);
    });
    bool passed = wait(LockFreeMapTestValue::m_entered);
    map.clear();
    passed = map.set(100, LockFreeMapTestValue(100)) && passed;
    size_t released = 0;
    for (size_t step = 0; step < 32; ++step)
    {
        passed = map.lockFreeMapMaintain(1, released) == LOCK_FREE_MAP_OK && passed;
    }
    /** 读者保护旧代期间以及解除保护后，只有新代键可见
    @return 键一百映射正确且所有旧键不可见时为真
    */
    const auto currentOnly = [&map]() -> bool
    {
        LockFreeMapTestValue current(-1);
        for (int key = 0; key < 8; ++key)
        {
            if (map.contains(key))
            {
                return false;
            }
        }
        return map.size() == 1 && map.get(100, current) && current.m_value == 100;
    };
    passed = passed && currentOnly() && map.retainedNodeCount() >= 9 && map.retainedValueCount() >= 9;
    LockFreeMapTestValue::m_release.store(1);
    reader.join();
    passed = passed && read && output.m_value == 0;
    for (size_t step = 0; step < 128; ++step)
    {
        passed = map.lockFreeMapMaintain(1, released) == LOCK_FREE_MAP_OK && passed;
    }
    passed = passed && currentOnly() && map.retainedNodeCount() == 1 && map.retainedValueCount() == 1;
    map.clear();
    for (size_t step = 0; step < 128; ++step)
    {
        passed = map.lockFreeMapMaintain(1, released) == LOCK_FREE_MAP_OK && passed;
    }
    return passed && map.retainedNodeCount() == 0 && map.retainedValueCount() == 0 &&
        map.lockFreeMapStats().indexBytes == 0;
}

/** 节点池额度被暂停申请者预留，等待者必须在预留撤销后重新申请
@param [in] delayed 是否将等待者控制在采样窗口之外以复查超时收尾
@return 非等待入口返回预留、重试观察符合场景且等待者最终独立提交时为真
*/
static bool CheckReservedWait(bool delayed)
{
    LockFreeMap<int, LockFreeMapRetryValue> map(false);
    LockFreeMapConfig config;
    if (config.nodes.setCapacity(0, 1) != LOCK_FREE_MAP_OK ||
        config.values.setCapacity(8, 8) != LOCK_FREE_MAP_OK || map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    std::atomic<int> start(0), resume(delayed ? 0 : 1);
    std::atomic<unsigned> copies(0);
    std::atomic<bool> finished(false);
    LockFreeMapStatus original = LOCK_FREE_MAP_INVALID, retried = LOCK_FREE_MAP_INVALID;
    LockFreeMapTestValue::m_entered.store(0);
    LockFreeMapTestValue::m_release.store(0);
    /** 两个线程均在启用分配暂停前构造，候选复制次数反映实际尝试次数 */
    LockFreeMapTestThread waiter([&]()
    {
        if (LockFreeMapTests::wait(start) && start.load() > 0 && LockFreeMapTests::wait(resume))
        {
            retried = map.trySet(2, LockFreeMapRetryValue(20, &copies), true, true);
        }
        finished.store(true);
    });
    LockFreeMapTestThread allocator;
    try
    {
        /** 暂停唯一键槽的首个块头申请 */
        allocator = LockFreeMapTestThread([&]()
        {
            LockFreeMapTestFaults::m_pauseAllocation.store(0);
            original = map.lockFreeMapSet(1, LockFreeMapRetryValue(10));
        });
    }
    catch (...)
    {
        start.store(-1);
        return false;
    }
    const bool pending = LockFreeMapTests::wait(LockFreeMapTestValue::m_entered) &&
        map.lockFreeMapStats().nodes.reserved == 1 &&
        map.trySet(2, LockFreeMapRetryValue(20), true, false) == LOCK_FREE_MAP_RESERVED;
    start.store(pending ? 1 : -1);
    const uint64_t begin = LockFreeMapClock::milliseconds();
    while (!delayed && pending && copies.load() < 2 && !finished.load() && LockFreeMapTestWithin(begin, 5000))
    {
        std::this_thread::yield();
    }
    const bool waited = pending && copies.load() >= 2 && !finished.load() && LockFreeMapTestWithin(begin, 5000);
    // 值槽已预分配，节点预留未撤销时等待者不申请内存，只让暂停的块头申请失败。
    // 即使采样超时也必须撤销原预留，不能让键一占据唯一槽而永久阻塞键二。
    LockFreeMapTestFaults::m_failAfter.store(pending ? 0 : -1);
    LockFreeMapTestValue::m_release.store(1);
    const bool released = allocator.join();
    const bool injected = LockFreeMapTestFaults::m_failAfter.exchange(-1) == -1;
    LockFreeMapTestFaults::m_pauseAllocation.store(-1);
    if (original == LOCK_FREE_MAP_COMMITTED && !map.erase(1))
    {
        map.clear();
    }
    resume.store(1);
    const bool joined = waiter.join();
    const LockFreeMapStats stats = map.lockFreeMapStats();
    LockFreeMapRetryValue value;
    return pending && (delayed ? !waited : waited) && released && injected && joined && original == LOCK_FREE_MAP_ALLOCATION_FAILURE &&
        retried == LOCK_FREE_MAP_COMMITTED && stats.nodes.capacity == 1 && stats.nodes.reserved == 0 &&
        stats.activeOperations == 0 && map.size() == 1 && !map.contains(1) && map.get(2, value) && value.m_value == 20;
}

bool LockFreeMapTests::pausedGrowth()
{
    LockFreeMap<int, int> map;
    LockFreeMapConfig config;
    config.nodes.initialCapacity = 1;
    config.nodes.maximumCapacity = 1;
    config.values.initialCapacity = 0;
    config.values.maximumCapacity = 1;
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    LockFreeMapTestValue::m_entered.store(0);
    LockFreeMapTestValue::m_release.store(0);
    LockFreeMapStatus status = LOCK_FREE_MAP_INVALID;
    /** 开启一次分配暂停并写入，检查发布前的额度观察
    */
    LockFreeMapTestThread allocator([&]()
    {
        LockFreeMapTestFaults::m_pauseAllocation.store(0);
        status = map.lockFreeMapSet(1, 1);
    });
    bool ok = wait(LockFreeMapTestValue::m_entered);
    const LockFreeMapStats pending = map.lockFreeMapStats();
    ok = ok && pending.values.capacity == 0 && pending.values.reserved == 1 &&
        map.lockFreeMapSet(2, 2) == LOCK_FREE_MAP_RESERVED && !map.contains(1);
    map.clear();
    LockFreeMapTestValue::m_release.store(1);
    allocator.join();
    LockFreeMapTestFaults::m_pauseAllocation.store(-1);
    return ok && status == LOCK_FREE_MAP_COMMITTED && map.value(1, -1) == 1 &&
        map.lockFreeMapStats().values.capacity == 1 && map.lockFreeMapStats().values.reserved == 0 &&
        CheckReservedWait(false) && CheckReservedWait(true);
}

bool LockFreeMapTests::resources(size_t& threads, size_t& handles)
{
    threads = 0;
    handles = 0;
#ifdef _WIN32
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    THREADENTRY32 entry = {};
    entry.dwSize = sizeof(entry);
    BOOL found = Thread32First(snapshot, &entry);
    const DWORD process = GetCurrentProcessId();
    while (found)
    {
        if (entry.th32OwnerProcessID == process)
        {
            ++threads;
        }
        found = Thread32Next(snapshot, &entry);
    }
    const DWORD error = GetLastError();
    const BOOL closed = CloseHandle(snapshot);
    DWORD count = 0;
    if (error != ERROR_NO_MORE_FILES || !closed || !GetProcessHandleCount(GetCurrentProcess(), &count))
    {
        return false;
    }
    handles = count;
#endif
    return true;
}

bool LockFreeMapTests::retiredVersionRace()
{
    std::atomic<int> destroyed(0);
    LockFreeMap<int, LockFreeMapTestValue> map;
    LockFreeMapTestValue original(1), replacement(2), output;
    original.m_destructions = &destroyed;
    if (!map.set(1, original))
    {
        return false;
    }
    LockFreeMapToken token;
    int key = 0;
    if (map.lockFreeMapLast(key, output, token) != LOCK_FREE_MAP_OK || key != 1 || output.m_value != 1 ||
        !token.m_identity || token.m_version == 0)
    {
        return false;
    }
    // 只统计存入池中的原值，取消调用方副本的计数关联。
    original.m_destructions = nullptr;
    const int baseline = destroyed.load();
    output.m_pauseAssignment = true;
    LockFreeMapTestValue::m_entered.store(0);
    LockFreeMapTestValue::m_release.store(0);
    LockFreeMapStatus extracted = LOCK_FREE_MAP_INVALID;
    /** 执行带凭据的末项提取，在输出赋值处等待受控交错
    */
    LockFreeMapTestThread reader([&]() { extracted = map.lockFreeMapExtractLast(token, key, output); });
    bool ok = wait(LockFreeMapTestValue::m_entered);
    ok = map.set(1, replacement) && ok;
    size_t released = 0;
    ok = map.lockFreeMapMaintain(4096, released) == LOCK_FREE_MAP_OK &&
        map.retainedValueCount() == 2 && destroyed.load() == baseline && ok;
    LockFreeMapTestValue::m_release.store(1);
    ok = reader.join() && ok;
    output.m_pauseAssignment = false;
    if (map.lockFreeMapMaintain(4096, released) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    output.m_value = -1;
    key = -1;
    LockFreeMapToken current;
    return ok && destroyed.load() == baseline + 1 && extracted == LOCK_FREE_MAP_CONFLICT &&
        map.lockFreeMapLast(key, output, current) == LOCK_FREE_MAP_OK &&
        key == 1 && output.m_value == 2 && current.m_identity == token.m_identity &&
        current.m_version != 0 && current.m_version != token.m_version && map.size() == 1 && map.retainedValueCount() == 1 &&
        map.lockFreeMapErase(1, current) == LOCK_FREE_MAP_COMMITTED && map.empty();
}

/** 已发布的删除尚未获得任何帮助时先清空，同键重建后再完成旧计划
@param [in,out] store 持有待定根的独立索引
@param [in,out] producer 持有旧源和值保护的发布者
@param [in] initial 最初的单键索引
@param [in,out] pending 尚未封存的删除计划
@return 新版本不受旧计划影响且清空后不复活时为真
*/
static bool CheckClearBeforeHelp(LockFreeMapIndexStore<int, int, std::less<int>>& store,
    LockFreeMapGuard& producer, LockFreeMapIndex<int, int>* initial, LockFreeMapIndex<int, int>* pending)
{
    if (store.m_root.exchange(nullptr) != pending || pending->m_decision.load() != 1)
    {
        return false;
    }
    LockFreeMapGuard writer(store.m_domain);
    if (!writer.m_record || store.protect(writer) != nullptr)
    {
        return false;
    }
    LockFreeMapStatus status = LOCK_FREE_MAP_INVALID;
    auto* value = store.m_values.emplace(2, writer, status, LockFreeMapTestNoIndex, 22);
    if (!value)
    {
        return false;
    }
    auto* key = store.m_nodes.emplace(0, writer, status, LockFreeMapTestNoIndex, 1, store.m_values, value);
    if (!key)
    {
        store.m_values.release(value);
        return false;
    }
    auto* replacement = store.build(nullptr, 0, false, key, nullptr, writer, status);
    if (!replacement)
    {
        store.m_nodes.release(key);
        return false;
    }
    store.m_root.store(replacement);
    store.complete(replacement, nullptr, writer);
    const bool removed = store.help(pending) == 2;
    store.complete(pending, initial, producer);
    if (!removed || pending->m_target || pending->m_expected || !pending->m_omittedReleased ||
        store.protect(writer) != replacement || replacement->count() != 1 ||
        replacement->entry(0).m_key != key || key->value().m_key != 1 ||
        store.protectValue(key, writer) != value || value->m_version != 2 || value->value() != 22)
    {
        return false;
    }
    return store.m_root.exchange(nullptr) == replacement && store.help(pending) == 2 && !store.m_root.load();
}

bool LockFreeMapTests::descriptorHelping()
{
    for (int changed = 0; changed != 3; ++changed)
    {
        LockFreeMapConfig config;
        if (changed == 0 && config.values.setCapacity(1, 1) != LOCK_FREE_MAP_OK)
        {
            return false;
        }
        LockFreeMapIndexStore<int, int, std::less<int>> store(config);
        if (store.m_nodes.initialize() != LOCK_FREE_MAP_OK || store.m_values.initialize() != LOCK_FREE_MAP_OK)
        {
            return false;
        }
        LockFreeMapGuard producer(store.m_domain);
        if (producer.m_record == nullptr)
        {
            return false;
        }
        LockFreeMapStatus status = LOCK_FREE_MAP_INVALID;
        LockFreeMapPoolSlot<int>* first = store.m_values.emplace(1, producer, status, LockFreeMapTestNoIndex, 11);
        if (first == nullptr)
        {
            return false;
        }
        LockFreeMapPoolSlot<LockFreeMapKey<int, int>>* node = store.m_nodes.emplace(
            0, producer, status, LockFreeMapTestNoIndex, 1, store.m_values, first);
        if (node == nullptr)
        {
            store.m_values.release(first);
            return false;
        }
        LockFreeMapIndex<int, int>* initial = store.build(nullptr, 0, false, node, nullptr, producer, status);
        if (initial == nullptr)
        {
            store.m_nodes.release(node);
            return false;
        }
        store.m_root.store(initial);
        store.complete(initial, nullptr, producer);
        store.protect(producer);
        store.protectValue(node, producer);
        LockFreeMapIndex<int, int>* pending = store.build(initial, 0, true, nullptr, first, producer, status);
        if (pending == nullptr)
        {
            return false;
        }
        if (changed == 2)
        {
            store.m_root.store(pending);
            if (!CheckClearBeforeHelp(store, producer, initial, pending))
            {
                return false;
            }
        }
        else
        {
            if (changed != 0)
            {
                // 模拟写者在待定删除发布前通过根校验，随后赢得值 CAS
                // 验证旧删除计划不能误删该替换版本
                LockFreeMapPoolSlot<int>* second = store.m_values.emplace(2, producer, status, LockFreeMapTestNoIndex, 22);
                if (second == nullptr)
                {
                    store.discard(pending);
                    return false;
                }
                node->mutableValue().m_value.store(second);
                store.m_values.release(first);
            }
            store.m_root.store(pending);
            std::atomic<int> observed(0), resume(0);
            bool helped = false;
            /** 保持同一观察者的根保护，直到发布者完成引用转交和迟到帮助
            */
            LockFreeMapTestThread helper([&]()
            {
                LockFreeMapGuard observer(store.m_domain);
                if (observer.m_record == nullptr)
                {
                    observed.store(-1);
                    return;
                }
                LockFreeMapIndex<int, int>* view = store.protect(observer);
                bool valid = view == pending && pending->m_state.load() == 1 &&
                    view->count() == static_cast<size_t>(changed);
                if (valid && changed != 0)
                {
                    auto* key = view->entry(0).m_key;
                    LockFreeMapPoolSlot<int>* value = key == nullptr ? nullptr : store.protectValue(key, observer);
                    valid = value != nullptr && value->value() == 22 && value->m_version == 2;
                }
                observed.store(valid ? 1 : -1);
                helped = valid && wait(resume);
            });
            // 删除唯一键后根已摘除，只有原观察者仍持有描述符，新读者只能看到空根。
            bool validPlan = wait(observed) && observed.load() == 1 &&
                store.m_root.load() == (changed == 0 ? nullptr : pending);
            if (validPlan)
            {
                store.complete(pending, initial, producer);
                validPlan = pending->m_expected == first && pending->m_target == node &&
                    pending->m_omittedReleased == (changed == 0);
                store.m_root.store(nullptr);
                // 原观察者退出之前模拟迟到的帮助者，不能访问已经归还的计划。
                validPlan = validPlan && store.help(pending) == static_cast<uint32_t>(changed == 0 ? 2 : 3) &&
                    store.m_root.load() == nullptr;
            }
            resume.store(1);
            if (!helper.join() || !helped || !validPlan)
            {
                return false;
            }
            if (changed == 0)
            {
                /** 值池已满，只归还计划时也必须通知池重新取槽
                @return 归还了引用时为真
                */
                const auto reclaim = [&store, &producer]() -> bool
                {
                    return store.collectForWrite(0, producer.m_record);
                };
                auto* reused = store.m_values.emplace(3, producer, status, reclaim, 33);
                if (reused == nullptr)
                {
                    return false;
                }
                const bool valid = reused == first && reused->value() == 33 && pending->m_expected == nullptr &&
                    pending->m_target == nullptr && store.m_nodes.stats().retained == 0;
                store.m_values.release(reused);
                if (!valid)
                {
                    return false;
                }
            }
        }
        // 在销毁存储之前走正常回收，成功和冲突两条路径都不得遗留计划引用。
        producer.finishWrite();
        for (int pass = 0; pass < 8; ++pass)
        {
            size_t released = 0;
            store.collect(4096, nullptr, true);
            if (store.m_nodes.maintain(4096, released) != LOCK_FREE_MAP_OK ||
                store.m_values.maintain(4096, released) != LOCK_FREE_MAP_OK)
            {
                return false;
            }
        }
        if (pending->m_target || pending->m_expected || store.m_domain.active() != 0 ||
            store.m_nodes.stats().retained || store.m_values.stats().retained || store.m_indexBytes.load() != 0)
        {
            return false;
        }
    }
    return true;
}

bool LockFreeMapTests::fastUpdates()
{
    LockFreeMap<int, int> map;
    LockFreeMapConfig config;
    config.nodes.initialCapacity = 1;
    config.nodes.maximumCapacity = 1;
    config.values.initialCapacity = 16;
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.set(1, 0))
    {
        return false;
    }
    LockFreeMapToken original;
    int value = -1;
    if (map.lockFreeMapGet(1, value, original) != LOCK_FREE_MAP_OK || value != 0 ||
        !original.m_identity || original.m_version == 0)
    {
        return false;
    }
    bool ok = true;
    LockFreeMapTestFaults::m_failAfter.store(0);
    for (int iteration = 1; iteration <= 10000; ++iteration)
    {
        if (!map.set(1, iteration) || !map.get(1, value) || value != iteration)
        {
            ok = false;
            break;
        }
    }
    const bool allocationAttempted = LockFreeMapTestFaults::m_failAfter.load() != 0;
    LockFreeMapTestFaults::m_failAfter.store(-1);
    if (!ok || allocationAttempted || map.lockFreeMapUpdate(1, original, -1) != LOCK_FREE_MAP_CONFLICT || !map.set(1, 0))
    {
        return false;
    }
    LockFreeMapToken shared;
    if (map.lockFreeMapGet(1, value, shared) != LOCK_FREE_MAP_OK || value != 0 ||
        shared.m_identity != original.m_identity || shared.m_version == 0 || shared.m_version == original.m_version)
    {
        return false;
    }
    std::atomic<int> start(0), errors(0), ready(0), firstWins(0), firstConflicts(0);
    std::vector<LockFreeMapTestThread> threads;
    threads.reserve(4);
    try
    {
        for (int worker = 0; worker < 4; ++worker)
        {
            /** 共同起跑后进行条件累加，核对真实提交及错误状态
            */
            threads.push_back(LockFreeMapTestThread([&]()
            {
                int initial = -1;
                LockFreeMapToken initialToken;
                const bool valid = map.lockFreeMapGet(1, initial, initialToken) == LOCK_FREE_MAP_OK && initial == 0 &&
                    initialToken.m_identity == shared.m_identity && initialToken.m_version == shared.m_version;
                ++ready;
                if (!wait(start) || start.load() < 0 || !valid)
                {
                    ++errors;
                    return;
                }
                // 首轮四人均读取同一版，只有一次能提交。另三人重读后继续补齐各自配额。
                const LockFreeMapStatus first = map.lockFreeMapUpdate(1, initialToken, 1);
                if (first == LOCK_FREE_MAP_COMMITTED)
                {
                    ++firstWins;
                }
                else if (first == LOCK_FREE_MAP_CONFLICT)
                {
                    ++firstConflicts;
                }
                else
                {
                    ++errors;
                    return;
                }
                for (int iteration = first == LOCK_FREE_MAP_COMMITTED ? 1 : 0; iteration < 2000; ++iteration)
                {
                    for (;;)
                    {
                        int previous = -1;
                        LockFreeMapToken token;
                        if (map.lockFreeMapGet(1, previous, token) != LOCK_FREE_MAP_OK)
                        {
                            errors.fetch_add(1);
                            break;
                        }
                        const LockFreeMapStatus status = map.lockFreeMapUpdate(1, token, previous + 1);
                        if (status == LOCK_FREE_MAP_COMMITTED)
                        {
                            break;
                        }
                        if (status != LOCK_FREE_MAP_CONFLICT)
                        {
                            errors.fetch_add(1);
                            break;
                        }
                    }
                }
            }));
        }
    }
    catch (...)
    {
        errors.fetch_add(1);
    }
    const bool arrived = threads.size() == 4 && WaitForWorkers(ready, 4);
    if (!arrived)
    {
        ++errors;
    }
    start.store(arrived ? 1 : -1);
    for (size_t index = 0; index < threads.size(); ++index)
    {
        if (!threads[index].join())
        {
            ++errors;
        }
    }
    size_t released = 0;
    if (map.lockFreeMapMaintain(4096, released) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    const bool found = map.get(1, value);

    return firstWins.load() == 1 && firstConflicts.load() == 3 && errors.load() == 0 &&
        found && value == 8000 && map.retainedValueCount() == 1;
}

bool LockFreeMapTests::directKeyConstruction()
{
    LockFreeMap<LockFreeMapTestCopyKey, int> map;
    LockFreeMapTestCopyKey first(1), second(2);
    LockFreeMapTestCopyKey::m_copies.store(0);
    if (!map.set(first, 7) || LockFreeMapTestCopyKey::m_copies.load() != 1 || !map.set(first, 8) ||
        LockFreeMapTestCopyKey::m_copies.load() != 1)
    {
        return false;
    }
    LockFreeMapTestCopyKey::m_failOnCopy = LockFreeMapTestCopyKey::m_copies.load() + 1;
    const LockFreeMapStatus failed = map.lockFreeMapSet(second, 9);
    LockFreeMapTestCopyKey::m_failOnCopy = 0;
    int value = 0;
    const LockFreeMapStats stats = map.lockFreeMapStats();
    if (failed != LOCK_FREE_MAP_USER_EXCEPTION || map.contains(second) || !map.get(first, value) || value != 8 ||
        stats.nodes.retained != 1 || stats.values.retained != 1 || !map.set(second, 9) ||
        map.size() != 2 || map.value(first, -1) != 8 || map.value(second, -1) != 9)
    {
        return false;
    }
    map.clearAndFreeMemory();
    if (!map.set(first, 7))
    {
        return false;
    }
    LockFreeMapTestCopyKey::m_copies.store(0);
    const std::vector<std::pair<LockFreeMapTestCopyKey, int>> snapshot = map.toVector();
    if (snapshot.size() != 1 || snapshot[0].first.m_value != 1 || snapshot[0].second != 7 ||
        LockFreeMapTestCopyKey::m_copies.load() != 1)
    {
        return false;
    }
    map.clearAndFreeMemory();
    return map.retainedNodeCount() == 0 && map.retainedValueCount() == 0 && map.lockFreeMapStats().indexBytes == 0;
}

/** 在摘除后的空保护确认与引用清理之间发布旧地址提示，检查计划拥有引用不被遗失
@return 普通维护保留可疑借用，已确认摘除的转交路径完整归还键和值时true
*/
static bool CheckDetachedPlanCleanup()
{
    LockFreeMapConfig config;
    LockFreeMapIndexStore<int, int, std::less<int>> store(config);
    if (store.m_nodes.initialize() != LOCK_FREE_MAP_OK || store.m_values.initialize() != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    LockFreeMapGuard owner(store.m_domain), late(store.m_domain);
    if (owner.m_record == nullptr || late.m_record == nullptr)
    {
        return false;
    }
    LockFreeMapStatus status = LOCK_FREE_MAP_INVALID;
    auto* value = store.m_values.emplace(1, owner, status, LockFreeMapTestNoIndex, 77);
    if (value == nullptr)
    {
        return false;
    }
    auto* node = store.m_nodes.emplace(0, owner, status, LockFreeMapTestNoIndex, 7, store.m_values, value);
    if (node == nullptr)
    {
        store.m_values.release(value);
        return false;
    }
    // 重建删除已提交且省略项已归还的状态，只剩计划持有的一份键引用和一份版本引用。
    store.m_values.retain(value);
    store.m_values.release(node->mutableValue().m_value.exchange(nullptr));
    LockFreeMapIndexEntry<int, int> entry = { node };
    LockFreeMapIndex<int, int> plan;
    plan.m_state.store(1);
    plan.m_entries = &entry;
    plan.m_count.store(1);
    plan.m_decision.store(2);
    plan.m_omitted = 0;
    plan.m_omittedReleased = true;
    plan.m_overridePosition = 1;
    plan.m_target = node;
    plan.m_expected = value;
    store.m_root.store(&plan);
    owner.m_record->m_pointer[0].store(&plan);
    store.m_root.store(nullptr);
    if (store.m_domain.protectsRoot(&plan, owner.m_record))
    {
        return false;
    }
    // 完成空保护确认之后才发布旧提示；它不解引用计划，重新验证源必然失败。
    late.m_record->m_pointer[0].store(&plan);
    if (store.m_root.load() == &plan || !store.m_domain.protectsRoot(&plan, owner.m_record))
    {
        return false;
    }
    store.clean(&plan, owner.m_record);
    if (plan.m_target != node || plan.m_expected != value ||
        store.m_nodes.stats().retained != 1 || store.m_values.stats().retained != 1)
    {
        return false;
    }
    // 源转交不能重复采样而遗忘拥有引用；这里只清理计划，不转交无效的晚到借用。
    store.clean(&plan, owner.m_record, true);
    return plan.m_target == nullptr && plan.m_expected == nullptr &&
        store.m_nodes.stats().retained == 0 && store.m_values.stats().retained == 0;
}

bool LockFreeMapTests::sharedIndex()
{
    if (!CheckDetachedPlanCleanup())
    {
        return false;
    }
    for (int bounded = 0; bounded < 2; ++bounded)
    {
        LockFreeMap<int, int> map;
        LockFreeMapConfig config;
        config.nodes.initialCapacity = 128;
        config.nodes.maximumCapacity = 128;
        config.values.initialCapacity = 256;
        config.values.maximumCapacity = bounded == 0 ? 256 : -1;
        if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK)
        {
            return false;
        }
        int expected[128];
        for (int key = 0; key < 128; ++key)
        {
            expected[key] = key;
            if (!map.set(key, key))
            {
                return false;
            }
        }
        LockFreeMapToken old;
        int value = -1;
        if (map.lockFreeMapGet(7, value, old) != LOCK_FREE_MAP_OK || value != 7 || !old.m_identity || old.m_version == 0)
        {
            return false;
        }
        const uint64_t allocations = LockFreeMapTestFaults::m_allocations.load();
        LockFreeMapTestFaults::m_failAfter.store(0);
        bool passed = true;
        for (int iteration = 0; iteration < 10000; ++iteration)
        {
            const int key = iteration % 128;
            expected[key] = iteration + 1000;
            passed = map.erase(key) && !map.contains(key) && map.size() == 127 &&
                map.insert(key, expected[key]) && map.size() == 128 && map.value(key) == expected[key] && passed;
        }
        passed = LockFreeMapTestFaults::m_failAfter.exchange(-1) == 0 && passed && allocations == LockFreeMapTestFaults::m_allocations.load();
        for (int key = 0; key < 128; ++key)
        {
            passed = map.get(key, value) && value == expected[key] && passed;
        }
        LockFreeMapToken current;
        passed = map.lockFreeMapGet(7, value, current) == LOCK_FREE_MAP_OK && value == expected[7] &&
            current.m_identity == old.m_identity && current.m_version != 0 && current.m_version != old.m_version &&
            map.lockFreeMapErase(7, old) == LOCK_FREE_MAP_CONFLICT && map.value(7) == expected[7] && passed;
        passed = map.erase(127) && passed;
        int key = -1;
        LockFreeMapToken last;
        passed = map.lockFreeMapLast(key, value, last) == LOCK_FREE_MAP_OK && key == 126 &&
            value == expected[126] && last.m_identity && last.m_version != 0 && passed;
        size_t released = 0;
        for (int pass = 0; pass < 512; ++pass)
        {
            passed = map.lockFreeMapMaintain(1, released) == LOCK_FREE_MAP_OK && passed;
        }
        if (!passed || map.retainedNodeCount() != 127 || map.retainedValueCount() != 127 ||
            !map.set(1000, 1000) || map.size() != 128)
        {
            return false;
        }
    }
    LockFreeMapConfig config;
    LockFreeMapIndexStore<int, int, std::less<int>> store(config);
    if (store.m_nodes.initialize() != LOCK_FREE_MAP_OK || store.m_values.initialize() != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    LockFreeMapGuard producer(store.m_domain);
    if (producer.m_record == nullptr)
    {
        return false;
    }
    LockFreeMapStatus status = LOCK_FREE_MAP_INVALID;
    for (int key = 1; key <= 2; ++key)
    {
        LockFreeMapPoolSlot<int>* value = store.m_values.emplace(key, producer, status, LockFreeMapTestNoIndex, key * 11);
        if (value == nullptr)
        {
            return false;
        }
        auto* node = store.m_nodes.emplace(0, producer, status, LockFreeMapTestNoIndex, key, store.m_values, value);
        if (node == nullptr)
        {
            store.m_values.release(value);
            return false;
        }
        auto* source = store.protect(producer);
        if (key == 1 ? source != nullptr : source == nullptr || source->count() != 1)
        {
            store.m_nodes.release(node);
            return false;
        }
        auto* next = store.build(source, key - 1, false, node, nullptr, producer, status);
        if (next == nullptr)
        {
            store.m_nodes.release(node);
            return false;
        }
        store.m_root.store(next);
        store.complete(next, source, producer);
    }
    LockFreeMapGuard reader(store.m_domain);
    if (reader.m_record == nullptr)
    {
        return false;
    }
    auto* oldView = store.protect(reader);
    auto* source = store.protect(producer);
    if (oldView == nullptr || oldView != source || oldView->count() != 2 ||
        oldView->entry(0).m_key == nullptr || oldView->entry(1).m_key == nullptr)
    {
        return false;
    }
    // 读者保持旧数组时删除首项并在同一排序位置插入不同键；旧视图不能被补写改变
    auto* removed = store.build(source, 0, true, nullptr, nullptr, producer, status, true);
    if (removed == nullptr)
    {
        return false;
    }
    store.m_root.store(removed);
    store.complete(removed, source, producer);
    source = store.protect(producer);
    if (source != removed || source->count() != 1 || source->entry(0).m_key == nullptr)
    {
        return false;
    }
    auto* replacementValue = store.m_values.emplace(9, producer, status, LockFreeMapTestNoIndex, 99);
    if (replacementValue == nullptr)
    {
        return false;
    }
    auto* replacement = store.m_nodes.emplace(0, producer, status, LockFreeMapTestNoIndex, 0, store.m_values, replacementValue);
    if (replacement == nullptr)
    {
        store.m_values.release(replacementValue);
        return false;
    }
    auto* replaced = store.build(source, 0, false, replacement, nullptr, producer, status);
    if (replaced == nullptr)
    {
        store.m_nodes.release(replacement);
        return false;
    }
    store.m_root.store(replaced);
    store.complete(replaced, source, producer);
    if (oldView->count() != 2 || oldView->entry(0).m_key == nullptr || oldView->entry(0).m_key->value().m_key != 1 ||
        replaced->count() != 2 || replaced->entry(0).m_key == nullptr || replaced->entry(0).m_key->value().m_key != 0 ||
        replaced->m_merged.load() != 0)
    {
        return false;
    }
    source = store.protect(producer);
    if (source != replaced || source->count() != 2)
    {
        return false;
    }
    auto* value = store.m_values.emplace(3, producer, status, LockFreeMapTestNoIndex, 33);
    if (value == nullptr)
    {
        return false;
    }
    auto* added = store.m_nodes.emplace(0, producer, status, LockFreeMapTestNoIndex, 3, store.m_values, value);
    if (added == nullptr)
    {
        store.m_values.release(value);
        return false;
    }
    auto* pending = store.build(source, 2, false, added, nullptr, producer, status);
    if (pending == nullptr)
    {
        store.m_nodes.release(added);
        return false;
    }
    store.m_root.store(pending);
    bool progressed = false;
    /** 测试线程已汇合或处于受控暂停时，检查根与旧视图中每一项
    @param [in] current 此时应有四项的已发布视图
    @return 两个视图的完整键值都与预期相同时为真
    */
    const auto checkViews = [oldView](LockFreeMapIndex<int, int>* current) -> bool
    {
        if (!current || current->count() != 4 || oldView->count() != 2)
        {
            return false;
        }
        const int keys[] = { 0, 2, 3, 4, 1, 2 };
        const int values[] = { 99, 22, 33, 44, 11, 22 };
        for (size_t index = 0; index < 6; ++index)
        {
            auto* entry = index < 4 ? current->entry(index).m_key : oldView->entry(index - 4).m_key;
            auto* data = entry ? entry->value().m_value.load() : nullptr;
            if (!data || entry->value().m_key != keys[index] || data->value() != values[index])
            {
                return false;
            }
        }
        return true;
    };
    // 发布者尚未完成引用转交时暂停；另一个调用者必须可从该视图继续发布
    // 工作结果在 join 后读取，输入对象始终由测试作用域和源保护保持存活
    /** 在原发布者尚未完成时从已发布视图继续提交，记录独立帮助结果
    */
    LockFreeMapTestThread helper([&]()
    {
        LockFreeMapGuard guard(store.m_domain);
        if (guard.m_record == nullptr)
        {
            return;
        }
        auto* view = store.protect(guard);
        if (view != pending || view->count() != 3 || view->m_state.load() != 1)
        {
            return;
        }
        LockFreeMapStatus result = LOCK_FREE_MAP_INVALID;
        auto* nextValue = store.m_values.emplace(4, guard, result, LockFreeMapTestNoIndex, 44);
        if (nextValue == nullptr)
        {
            return;
        }
        auto* node = store.m_nodes.emplace(0, guard, result, LockFreeMapTestNoIndex, 4, store.m_values, nextValue);
        if (node == nullptr)
        {
            store.m_values.release(nextValue);
            return;
        }
        auto* next = store.build(view, 3, false, node, nullptr, guard, result);
        if (next == nullptr)
        {
            store.m_nodes.release(node);
            return;
        }
        auto* expected = view;
        if (store.m_root.compare_exchange_strong(expected, next))
        {
            store.complete(next, view, guard);
            progressed = store.m_root.load() == next && checkViews(next);
        }
        else
        {
            store.discard(next);
        }
    });
    helper.join();
    const uint64_t before = LockFreeMapTestFaults::m_allocations.load();
    LockFreeMapTestFaults::m_failAfter.store(0);
    store.complete(pending, source, producer);
    if (LockFreeMapTestFaults::m_failAfter.exchange(-1) != 0 || !progressed ||
        before != LockFreeMapTestFaults::m_allocations.load() ||
        oldView->count() != 2 || oldView->entry(1).m_key == nullptr || oldView->entry(1).m_key->value().m_key != 2)
    {
        return false;
    }
    source = store.protect(producer);
    if (!checkViews(source))
    {
        return false;
    }
    value = store.m_values.emplace(5, producer, status, LockFreeMapTestNoIndex, 55);
    if (value == nullptr)
    {
        return false;
    }
    added = store.m_nodes.emplace(0, producer, status, LockFreeMapTestNoIndex, 5, store.m_values, value);
    if (added == nullptr)
    {
        store.m_values.release(value);
        return false;
    }
    auto* discarded = store.build(source, 4, false, added, nullptr, producer, status);
    if (discarded == nullptr)
    {
        store.m_nodes.release(added);
        return false;
    }
    store.m_root.store(nullptr);
    auto* expected = source;
    const bool wronglyPublished = store.m_root.compare_exchange_strong(expected, discarded);
    if (wronglyPublished)
    {
        store.complete(discarded, source, producer);
        return false;
    }
    store.discard(discarded);
    reader.m_record->m_pointer[0].store(nullptr);
    producer.m_record->m_pointer[0].store(nullptr);
    size_t released = 0;
    for (int pass = 0; pass < 512; ++pass)
    {
        store.collect(1, nullptr, true);
        if (store.m_nodes.maintain(1, released) != LOCK_FREE_MAP_OK ||
            store.m_values.maintain(1, released) != LOCK_FREE_MAP_OK)
        {
            return false;
        }
    }
    return store.m_root.load() == nullptr && store.m_nodes.stats().retained == 0 &&
        store.m_values.stats().retained == 0 && store.m_indexBytes.load() == 0;
}

/** 两条记录下，一条执行维护，另一条必须始终可供业务领取
@return 缓存转移只取得空槽、并发重复扫描不占用第二条记录时为真
*/
static bool CheckCacheRecordBudget()
{
    LockFreeMapReclamation domain(2);
    LockFreeMapGuard maintenance(domain);
    if (!maintenance.m_record)
    {
        return false;
    }
    int pool = 0, slot = 0;
    LockFreeMapHazardRecord* idle = nullptr;
    {
        LockFreeMapGuard previous(domain);
        idle = previous.m_record;
        if (!idle || !idle->m_poolCache[1].is_lock_free() || !idle->m_poolOwner[1].is_lock_free())
        {
            return false;
        }
        // 只验证转交协议，使用本地地址作为不解引用的池和空槽标识。
        idle->m_poolOwner[1].store(&pool);
        idle->m_poolCache[1].store(&slot);
        if (domain.takeIdleCache(&pool, 1) || domain.active() != 2)
        {
            return false;
        }
    }
    void* observed = idle->m_poolCache[1].load();
    if (observed != &slot || domain.takeIdleCache(&pool, 1) != &slot || domain.active() != 1)
    {
        return false;
    }
    // 在维护者仍保留已取走的槽时复用原记录。迟到的观察不能取得同一槽。
    {
        LockFreeMapGuard current(domain);
        if (current.m_record != idle || idle->m_poolCache[1].compare_exchange_strong(observed, nullptr) ||
            observed != nullptr || domain.active() != 2)
        {
            return false;
        }
    }
    std::atomic<bool> ready(false), start(false);
    unsigned acquired = 0;
    /** 只有本线程需要第二条记录，每次领取都应成功 */
    LockFreeMapTestThread reader([&]()
    {
        const uint64_t begin = LockFreeMapClock::milliseconds();
        ready.store(true);
        while (!start.load() && LockFreeMapTestWithin(begin, 5000))
        {
            std::this_thread::yield();
        }
        if (!start.load() || !LockFreeMapTestWithin(begin, 5000))
        {
            return;
        }
        for (unsigned visit = 0; visit < 20000; ++visit)
        {
            LockFreeMapGuard business(domain);
            if (business.m_record != idle)
            {
                return;
            }
            ++acquired;
        }
    });
    const uint64_t begin = LockFreeMapClock::milliseconds();
    while (!ready.load() && LockFreeMapTestWithin(begin, 5000))
    {
        std::this_thread::yield();
    }
    bool valid = ready.load() && LockFreeMapTestWithin(begin, 5000);
    start.store(true);
    for (unsigned visit = 0; visit < 20000; ++visit)
    {
        if (domain.takeIdleCache(&pool, 1))
        {
            valid = false;
        }
    }
    return reader.join() && valid && acquired == 20000 && domain.active() == 1;
}

/** 大块接近满载时，空闲记录的缓存应优先于远处公共槽
@return 依次取得缓存与公共槽、没有增长且释放后全部归还时为真
*/
static bool CheckNearFullCache()
{
    LockFreeMapReclamation domain(2);
    LockFreeMapPoolConfig config;
    config.initialCapacity = 4096;
    config.maximumCapacity = 4096;
    LockFreeMapPool<int> pool(config, domain, true);
    LockFreeMapGuard owner(domain);
    if (pool.initialize() != LOCK_FREE_MAP_OK || !owner.m_record)
    {
        return false;
    }
    LockFreeMapStatus status = LOCK_FREE_MAP_INVALID;
    std::vector<LockFreeMapPoolSlot<int>*> slots(4096);
    for (size_t index = 0; index < slots.size(); ++index)
    {
        slots[index] = pool.emplace(index + 1, owner, status, LockFreeMapTestNoIndex, static_cast<int>(index));
        if (!slots[index] || status != LOCK_FREE_MAP_OK || slots[index]->value() != static_cast<int>(index))
        {
            return false;
        }
    }
    {
        LockFreeMapGuard second(domain);
        if (!second.m_record)
        {
            return false;
        }
        pool.release(slots[3072], second.m_record);
    }
    pool.release(slots[2048]);
    auto* cached = pool.emplace(4097, owner, status, LockFreeMapTestNoIndex, 70);
    if (cached != slots[3072] || status != LOCK_FREE_MAP_OK || cached->value() != 70)
    {
        return false;
    }
    auto* fallback = pool.emplace(4098, owner, status, LockFreeMapTestNoIndex, 80);
    if (fallback != slots[2048] || status != LOCK_FREE_MAP_OK || fallback->value() != 80 ||
        pool.stats().retained != 4096 || pool.stats().successfulGrowCount != 0)
    {
        return false;
    }
    for (size_t index = 0; index < slots.size(); ++index)
    {
        pool.release(slots[index]);
    }
    return pool.stats().retained == 0 && pool.stats().reusable == 4096;
}

bool LockFreeMapTests::slotCache()
{
    if (!CheckCacheRecordBudget() || !CheckNearFullCache())
    {
        return false;
    }
    // 只有一条操作记录时，显式维护也必须能归还本次独占的空槽。
    {
        LockFreeMap<int, int> map(false);
        LockFreeMapConfig setup;
        setup.operationRecordLimit = 1;
        setup.nodes.initialCapacity = 1;
        setup.values.initialCapacity = 2;
        size_t released = 0;
        if (map.lockFreeMapConfigure(setup) != LOCK_FREE_MAP_OK || !map.set(1, 11) || !map.set(1, 22) ||
            map.lockFreeMapMaintain(64, released) != LOCK_FREE_MAP_OK || released != 0)
        {
            return false;
        }
        const LockFreeMapStats current = map.lockFreeMapStats();
        if (current.values.retained != 1 || current.values.reusable != current.values.capacity - 1 ||
            !map.set(1, 33) || map.value(1) != 33) { return false; }
    }
    // 清空源保护不代表归还操作记录，重入者不能提前取得仍在使用的私有缓存
    {
        LockFreeMapReclamation single(1);
        int protectedValue = 0;
        {
            LockFreeMapGuard owner(single);
            if (owner.m_record == nullptr || single.active() != 1)
            {
                return false;
            }
            owner.m_record->m_pointer[0].store(&protectedValue);
            if (!single.protectsRoot(&protectedValue))
            {
                return false;
            }
            owner.m_record->m_pointer[0].store(nullptr);
            LockFreeMapGuard nested(single);
            if (nested.m_record != nullptr || single.active() != 1 || single.protectsRoot(&protectedValue))
            {
                return false;
            }
        }
        LockFreeMapGuard reused(single);
        if (reused.m_record == nullptr || single.active() != 1)
        {
            return false;
        }
    }
    LockFreeMapReclamation domain(4);
    LockFreeMapPoolConfig config;
    config.initialCapacity = 1;
    config.maximumCapacity = 1;
    LockFreeMapPool<LockFreeMapTestValue> pool(config, domain, true);
    LockFreeMapPool<LockFreeMapTestValue> other(config, domain, true);
    if (pool.initialize() != LOCK_FREE_MAP_OK || other.initialize() != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    const int alive = LockFreeMapTestValue::m_live.load();
    LockFreeMapPoolSlot<LockFreeMapTestValue>* cached = nullptr;
    {
        LockFreeMapGuard owner(domain);
        if (owner.m_record == nullptr)
        {
            return false;
        }
        LockFreeMapStatus status = LOCK_FREE_MAP_INVALID;
        cached = pool.emplace(1, owner, status, LockFreeMapTestNoIndex, 11);
        if (cached == nullptr)
        {
            return false;
        }
        pool.release(cached, owner.m_record);
        if (LockFreeMapTestValue::m_live.load() != alive || pool.stats().retained != 0 ||
            owner.m_record->m_poolCache[1].load() != cached || domain.takeIdleCache(&pool, 1) != nullptr)
        {
            return false;
        }
        bool progressed = false;
        // 主线程停在持有空槽的调用内；其他线程须返回明确容量状态，不能等它退出
        /** 在另一调用持有空槽时申请，要求明确返回容量状态而非等待
        */
        LockFreeMapTestThread contender([&]()
        {
            LockFreeMapGuard guard(domain);
            if (guard.m_record == nullptr)
            {
                return;
            }
            LockFreeMapStatus result = LOCK_FREE_MAP_INVALID;
            auto* value = pool.emplace(2, guard, result, LockFreeMapTestNoIndex, 22);
            progressed = value == nullptr && result == LOCK_FREE_MAP_CAPACITY;
            pool.release(value, guard.m_record);
        });
        contender.join();
        if (!progressed)
        {
            return false;
        }
        // 同域另一池不能把本池的原始槽当作自己的容量
        auto* different = other.emplace(3, owner, status, LockFreeMapTestNoIndex, 33);
        if (different == nullptr || different == cached || different->value().m_value != 33)
        {
            other.release(different);
            return false;
        }
        other.release(different, owner.m_record);
    }
    // 从已返回的操作记录转取满池缓存，不扩大容量也不执行对象复制
    void* moved = domain.takeIdleCache(&pool, 1);
    if (moved != cached || domain.takeIdleCache(&pool, 1) != nullptr)
    {
        return false;
    }
    {
        LockFreeMapGuard next(domain);
        if (next.m_record == nullptr)
        {
            return false;
        }
        next.m_record->m_poolOwner[1].store(&pool);
        next.m_record->m_poolCache[1].store(moved);
        LockFreeMapStatus status = LOCK_FREE_MAP_INVALID;
        auto* value = pool.emplace(4, next, status, LockFreeMapTestNoIndex, 44);
        if (value != cached || value->m_version != 4 || value->value().m_value != 44 || pool.stats().capacity != 1)
        {
            pool.release(value);
            return false;
        }
        pool.release(value, next.m_record);
        LockFreeMapTestValue candidate(55);
        LockFreeMapTestValue::m_throwCopy.store(1);
        value = pool.emplace(5, next, status, LockFreeMapTestNoIndex, candidate);
        LockFreeMapTestValue::m_throwCopy.store(0);
        if (value != nullptr || status != LOCK_FREE_MAP_USER_EXCEPTION || pool.stats().retained != 0)
        {
            pool.release(value);
            return false;
        }
        value = pool.emplace(6, next, status, LockFreeMapTestNoIndex, 66);
        if (value == nullptr || value->value().m_value != 66)
        {
            pool.release(value);
            return false;
        }
        pool.release(value, next.m_record);
        size_t freed = 0;
        if (pool.maintain(0, freed, true, next.m_record) != LOCK_FREE_MAP_OK || freed != 0 ||
            next.m_record->m_poolCache[1].load() != value || pool.stats().reusable != 0 ||
            pool.maintain(1, freed, true, next.m_record) != LOCK_FREE_MAP_OK || freed != 0 ||
            next.m_record->m_poolCache[1].load() != nullptr || pool.stats().reusable != 1)
        {
            return false;
        }
        // 重新建立缓存，保留后续释放并重建时清理空槽提示的覆盖。
        value = pool.emplace(7, next, status, LockFreeMapTestNoIndex, 67);
        if (value == nullptr || status != LOCK_FREE_MAP_OK || value->value().m_value != 67)
        {
            return false;
        }
        pool.release(value, next.m_record);
    }
    pool.freeMemory();
    other.freeMemory();
    if (LockFreeMapTestValue::m_live.load() != alive || pool.stats().capacity != 0)
    {
        return false;
    }
    {
        LockFreeMapGuard rebuilt(domain);
        if (rebuilt.m_record == nullptr)
        {
            return false;
        }
        LockFreeMapStatus status = LOCK_FREE_MAP_INVALID;
        auto* value = pool.emplace(7, rebuilt, status, LockFreeMapTestNoIndex, 77);
        if (value == nullptr || value->value().m_value != 77 || value->m_version != 7)
        {
            pool.release(value);
            return false;
        }
        pool.release(value, rebuilt.m_record);
    }
    size_t released = 0;
    return pool.maintain(4, released) == LOCK_FREE_MAP_OK &&
        LockFreeMapTestValue::m_live.load() == alive && pool.stats().retained == 0 && pool.stats().reusable == 1;
}