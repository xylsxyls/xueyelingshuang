#include "LockFreeMapStatusTest.h"
#include "LockFreeMapTest.h"
#include "LockFreeMap/LockFreeMapAPI.h"
#include <stdexcept>
#include <new>
#include <limits>

LockFreeMapPolicyCopyFault::LockFreeMapPolicyCopyFault(bool allocation) :
m_allocation(allocation)
{

}

LockFreeMapPolicyCopyFault::LockFreeMapPolicyCopyFault(const LockFreeMapPolicyCopyFault& other) :
m_allocation(other.m_allocation)
{
    if (m_allocation)
    {
        throw std::bad_alloc();
    }
    throw std::runtime_error("policy copy");
}

std::size_t LockFreeMapPolicyCopyFault::operator()(const LockFreeMapGrowContext& context) const
{
    (void)context;
    return 0;
}

LockFreeMapShrinkDecision LockFreeMapPolicyCopyFault::operator()(const LockFreeMapShrinkContext& context) const
{
    (void)context;
    return LockFreeMapShrinkDecision();
}

void LockFreeMapPolicyCopyFault::operator()(std::size_t added, uint64_t count) const
{
    (void)added;
    (void)count;
}

LockFreeMapStatusKey::LockFreeMapStatusKey(int value, std::function<void()>* compare) :
m_value(value),
m_compare(compare)
{

}

LockFreeMapStatusKey::LockFreeMapStatusKey(const LockFreeMapStatusKey& other) :
m_value(other.m_value),
m_compare(nullptr)
{

}

LockFreeMapStatusKey& LockFreeMapStatusKey::operator=(const LockFreeMapStatusKey& other)
{
    m_value = other.m_value;
    m_compare = nullptr;
    return *this;
}

bool LockFreeMapStatusKey::operator<(const LockFreeMapStatusKey& other) const
{
    std::function<void()>* action = m_compare != nullptr ? m_compare : other.m_compare;
    if (action != nullptr)
    {
        (*action)();
    }
    return m_value < other.m_value;
}

LockFreeMapStatusValue::LockFreeMapStatusValue(int value, std::function<void()>* assign) :
m_value(value),
m_assign(assign),
m_failCopy(false),
m_partial(false)
{

}

LockFreeMapStatusValue::LockFreeMapStatusValue(const LockFreeMapStatusValue& other) :
m_value(other.m_value),
m_assign(nullptr),
m_failCopy(false),
m_partial(other.m_partial)
{
    if (other.m_failCopy)
    {
        throw std::bad_alloc();
    }
}

LockFreeMapStatusValue& LockFreeMapStatusValue::operator=(const LockFreeMapStatusValue& other)
{
    if (m_partial)
    {
        m_value = -12345;
        throw 1;
    }
    if (m_assign != nullptr)
    {
        (*m_assign)();
    }
    m_value = other.m_value;
    return *this;
}

bool LockFreeMapStatusValue::operator<(const LockFreeMapStatusValue& other) const
{
    return m_value < other.m_value;
}

bool LockFreeMapConstLess::operator()(int left, int right) const
{
    return left < right;
}

LockFreeMapIndirectValue::LockFreeMapIndirectValue(int number) :
m_number(new int(number)),
m_assign(nullptr)
{
}

LockFreeMapIndirectValue::LockFreeMapIndirectValue(const LockFreeMapIndirectValue& other) :
m_number(new int(*other.m_number)),
m_assign(nullptr)
{
}

LockFreeMapIndirectValue& LockFreeMapIndirectValue::operator=(const LockFreeMapIndirectValue& other)
{
    *m_number = *other.m_number;
    if (m_assign != nullptr)
    {
        (*m_assign)();
    }
    return *this;
}

/** 保持间接键地址不变，验证插入顺序及输出回调改根后的提取目标
@param [in] ordinary 为真执行普通入口，为假执行显式允许竞争重试的 try 入口
@return 键序、版本、值、提取对象及重试次数均匹配时返回真
*/
static bool CheckIndirectKey(bool ordinary)
{
    typedef LockFreeMapIndirectValue Value;
    LockFreeMap<int, Value, LockFreeMapConstLess> map;
    Value output(2), candidate(7), stored;
    LockFreeMapToken verified;
    const int* const original = output.m_number.get();
    LockFreeMapToken token;
    if (!map.set(5, Value(50)))
    {
        return false;
    }
    const LockFreeMapStatus added = ordinary ? map.lockFreeMapGetOrInsert(*original, candidate, output, token) :
        map.tryGetOrInsert(*original, candidate, output, token, true, false);
    if (added != LOCK_FREE_MAP_COMMITTED || original != output.m_number.get() || *original != 7 ||
        map.size() != 2 || map.contains(7) || !token.m_identity || token.m_version == 0 ||
        map.lockFreeMapGet(2, stored, verified) != LOCK_FREE_MAP_OK || *stored.m_number != 7 ||
        verified.m_identity != token.m_identity || verified.m_version != token.m_version ||
        map.lockFreeMapUpdate(2, token, Value(8)) != LOCK_FREE_MAP_COMMITTED)
    {
        return false;
    }
    const auto items = map.toVector();
    if (items.size() != 2 || items[0].first != 2 || *items[0].second.m_number != 8 ||
        items[1].first != 5 || *items[1].second.m_number != 50 || !map.set(8, Value(99)))
    {
        return false;
    }
    unsigned calls = 0;
    bool changed = false;
    /** 第一次赋值后强制原根失效，重试不能改删键八 */
    std::function<void()> churn = [&]()
    {
        if (++calls == 1)
        {
            changed = map.set(1, Value(11));
        }
    };
    *output.m_number = 2;
    output.m_assign = &churn;
    const LockFreeMapStatus taken = ordinary ? map.lockFreeMapExtract(*original, output) :
        map.tryExtract(*original, output, true, false);
    output.m_assign = nullptr;
    Value remaining;
    return taken == LOCK_FREE_MAP_COMMITTED && changed && calls == 2 && *original == 8 && !map.contains(2) &&
        map.size() == 3 && map.get(8, remaining) && *remaining.m_number == 99;
}

/** 使输出与查询键或候选重叠，检查发布顺序和重试输入
@return 两种公开入口都保留原输入且未删错键时true
*/
static bool CheckOverlappingArguments()
{
    for (int mode = 0; mode != 2; ++mode)
    {
        LockFreeMap<int, int> map;
        int key = 2;
        LockFreeMapToken token;
        if (!map.set(5, 50))
        {
            return false;
        }
        const LockFreeMapStatus result = mode == 0 ? map.lockFreeMapGetOrInsert(key, 7, key, token) :
            map.tryGetOrInsert(key, 7, key, token, true, false);
        if (result != LOCK_FREE_MAP_COMMITTED || key != 7 || map.contains(7) || map.value(2) != 7 ||
            map.value(5) != 50 || map.lockFreeMapUpdate(2, token, 8) != LOCK_FREE_MAP_COMMITTED)
        {
            return false;
        }
        // 输出与候选或查询键重叠时，临时副本的用户构造异常仍归 USER_EXCEPTION。
        LockFreeMap<LockFreeMapStatusValue, LockFreeMapStatusValue> alias;
        LockFreeMapStatusValue faulty(3), normal(4);
        faulty.m_failCopy = true;
        const LockFreeMapStatus keyFault = mode == 0 ? alias.lockFreeMapGetOrInsert(faulty, normal, faulty, token) :
            alias.tryGetOrInsert(faulty, normal, faulty, token);
        const LockFreeMapStatus valueFault = mode == 0 ? alias.lockFreeMapGetOrInsert(normal, faulty, faulty, token) :
            alias.tryGetOrInsert(normal, faulty, faulty, token);
        if (keyFault != LOCK_FREE_MAP_USER_EXCEPTION || valueFault != LOCK_FREE_MAP_USER_EXCEPTION || !alias.empty() ||
            faulty.m_value != 3 || !alias.set(normal, normal))
        {
            return false;
        }
        LockFreeMap<int, LockFreeMapStatusValue> nested;
        if (!nested.set(5, LockFreeMapStatusValue(7)) || !nested.set(7, LockFreeMapStatusValue(99)))
        {
            return false;
        }
        unsigned calls = 0;
        bool changed = false;
        /** 首次复制输出时修改无关键，迫使外层提取重新验证根
        */
        std::function<void()> churn = [&]()
        {
            if (++calls == 1)
            {
                changed = nested.set(1, LockFreeMapStatusValue(1));
            }
        };
        LockFreeMapStatusValue output(5, &churn);
        const LockFreeMapStatus taken = mode == 0 ? nested.lockFreeMapExtract(output.m_value, output) :
            nested.tryExtract(output.m_value, output, true, false);
        if (taken != LOCK_FREE_MAP_COMMITTED || calls != 2 || !changed || output.m_value != 7 ||
            nested.contains(5) || !nested.contains(7))
        {
            return false;
        }
        calls = 0;
        /** 写输出时改变候选原对象，仍须提交调用开始时的候选
        */
        churn = [&]()
        {
            if (++calls == 1)
            {
                output.m_value = 123;
                changed = nested.erase(1);
            }
        };
        const LockFreeMapStatus created = mode == 0 ? nested.lockFreeMapGetOrInsert(3, output, output, token) :
            nested.tryGetOrInsert(3, output, output, token, true, false);
        if (created != LOCK_FREE_MAP_COMMITTED || calls != 2 || !changed || output.m_value != 7 ||
            nested.value(3).m_value != 7)
        {
            return false;
        }
        LockFreeMap<LockFreeMapStatusValue, LockFreeMapToken> priorities;
        const LockFreeMapToken payload;
        LockFreeMapToken out;
        LockFreeMapStatusValue selected;
        if (!priorities.set(LockFreeMapStatusValue(4), payload) ||
            priorities.lockFreeMapLast(selected, out, token) != LOCK_FREE_MAP_OK)
        {
            return false;
        }
        out = token;
        calls = 0;
        /** 键输出第一次赋值时插入较低优先级，随后值输出覆盖原凭据
        */
        churn = [&]()
        {
            if (++calls == 1)
            {
                changed = priorities.set(LockFreeMapStatusValue(1), payload);
            }
        };
        selected.m_assign = &churn;
        const LockFreeMapStatus last = mode == 0 ? priorities.lockFreeMapExtractLast(out, selected, out) :
            priorities.tryExtractLast(out, selected, out, true, false);
        if (last != LOCK_FREE_MAP_COMMITTED || calls != 2 || !changed || selected.m_value != 4 ||
            out.m_identity || out.m_version != 0 || priorities.size() != 1 || !priorities.contains(LockFreeMapStatusValue(1)))
        {
            return false;
        }
    }
    return true;
}

/** 比较清空后首次写入使用不同自动维护预算的实际回收量
@param [in] budget 待验证的正预算
@param [out] retained 成功时仍然存活的键对象数
@return 配置、插入和清空后的新键提交都成功时true
*/
static bool ObserveMaintenance(size_t budget, size_t& retained)
{
    LockFreeMapConfig config;
    LockFreeMap<int, int> map(false);
    if (config.setMaintenanceBudget(budget) != LOCK_FREE_MAP_OK ||
        map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    for (int key = 0; key != 12; ++key)
    {
        if (!map.insert(key, key))
        {
            return false;
        }
    }
    map.clear();
    if (!map.insert(31, 45))
    {
        return false;
    }
    retained = map.retainedNodeCount();
    return map.size() == 1 && map.value(31) == 45;
}

/** 验证手动维护的零预算只限制回收工作，双池策略仍执行且失败后可继续使用
@return 策略调用次数、异常状态、槽位、操作记录和原条目均符合预期时为 true
*/
static bool CheckZeroMaintenanceBudget()
{
    unsigned nodeCalls = 0, valueCalls = 0, fault = 0;
    LockFreeMapConfig config;
    /** 记录键池调用，按开关注入策略异常
    @param [in] context 键池容量快照
    @return 请求缩减空闲槽位
    */
    const auto nodes = [&](const LockFreeMapShrinkContext& context)
    {
        ++nodeCalls;
        if (fault == 1)
        {
            throw std::runtime_error("node shrink");
        }
        return LockFreeMapShrinkDecision(context.reusableCapacity, 1);
    };
    /** 独立检查值池策略，键池异常时也应收到维护请求
    @param [in] context 值池容量快照
    @return 请求缩减空闲槽位
    */
    const auto values = [&](const LockFreeMapShrinkContext& context)
    {
        ++valueCalls;
        if (fault == 2)
        {
            throw std::runtime_error("value shrink");
        }
        return LockFreeMapShrinkDecision(context.reusableCapacity, 1);
    };
    LockFreeMap<int, int> map(false);
    if (config.setOperationRecordLimit(1) != LOCK_FREE_MAP_OK ||
        config.nodes.setShrink(nodes) != LOCK_FREE_MAP_OK || config.values.setShrink(values) != LOCK_FREE_MAP_OK ||
        map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.insert(7, 23))
    {
        return false;
    }
    const LockFreeMapStats before = map.lockFreeMapStats();
    // 先正常调用，再分别令两池抛异常，最后关闭故障复查唯一操作记录可用。
    const unsigned faults[] = { 0, 1, 2, 0 };
    for (size_t index = 0; index < sizeof(faults) / sizeof(faults[0]); ++index)
    {
        fault = faults[index];
        nodeCalls = valueCalls = 0;
        size_t released = (std::numeric_limits<size_t>::max)();
        const LockFreeMapStatus expected = fault == 0 ? LOCK_FREE_MAP_OK : LOCK_FREE_MAP_POLICY_EXCEPTION;
        if (map.lockFreeMapMaintain(0, released) != expected || released != 0 || nodeCalls != 1 || valueCalls != 1)
        {
            return false;
        }
        const LockFreeMapStats after = map.lockFreeMapStats();
        if (after.activeOperations != 0 || after.nodes.capacity != before.nodes.capacity ||
            after.values.capacity != before.values.capacity || map.size() != 1 || map.value(7) != 23)
        {
            return false;
        }
    }
    return map.set(7, 24) && map.value(7) == 24;
}

/** 验证单个操作记录在指定写入次数时触发维护，覆盖之间不发生缺槽或结构变化
@param [in] interval 待设置的正间隔
@param [in] lastAttempt 含首次插入在内的写入次数
@return 每次覆盖后的值与维护回调次数均符合独立预期时为true
*/
static bool CheckMaintenanceInterval(uint32_t interval, unsigned lastAttempt)
{
    LockFreeMapConfig config;
    unsigned calls = 0;
    /** 只记录键池维护，不要求释放块
    @note 未命名参数为键池容量观察
    @return 不缩容
    */
    const auto observe = [&calls](const LockFreeMapShrinkContext&)
    {
        ++calls;
        return LockFreeMapShrinkDecision();
    };
    LockFreeMap<int, int> map(false);
    if (config.setMaintenanceInterval(interval) != LOCK_FREE_MAP_OK ||
        config.setMaintenanceInterval(0) != LOCK_FREE_MAP_INVALID ||
        config.nodes.setShrink(observe) != LOCK_FREE_MAP_OK ||
        map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.insert(9, 1))
    {
        return false;
    }
    // 首次插入空表会触发结构维护，也占一次写入计数。
    unsigned expected = calls;
    for (unsigned attempt = 2; attempt <= lastAttempt; ++attempt)
    {
        const int value = static_cast<int>(attempt);
        if (attempt % interval == 0)
        {
            ++expected;
        }
        if (!map.set(9, value) || map.value(9) != value || calls != expected)
        {
            return false;
        }
    }
    // 第九次尝试恰为重复插入，未进行维护。下一次覆盖仍须处理到期任务，随后重新计数。
    if (interval == 3 && lastAttempt == 7)
    {
        LockFreeMapToken prior, after;
        int value = -1;
        if (!map.set(9, 8) || map.lockFreeMapGet(9, value, prior) != LOCK_FREE_MAP_OK || value != 8 ||
            !prior.m_identity || !prior.m_version || map.tryInsert(9, 9) != LOCK_FREE_MAP_EXISTS ||
            map.value(9) != 8 || map.lockFreeMapGet(9, value, after) != LOCK_FREE_MAP_OK || value != 8 ||
            prior.m_identity != after.m_identity || prior.m_version != after.m_version || calls != expected ||
            !map.set(9, 10) || calls != expected + 1 || !map.set(9, 11) || calls != expected + 1 ||
            map.value(9) != 11 || map.lockFreeMapStats().casRetries != 0)
        {
            return false;
        }
    }
    return true;
}

/** 检查双池零容量起步的默认增长边界及清空后的槽复用
@return 两池仅在缺槽时从零增至16再增至32，清空与维护后可复用时返回true
*/
static bool CheckDefaultPoolGrowth()
{
    LockFreeMapConfig config;
    LockFreeMap<int, int> map(false);
    if (config.nodes.setCapacity(0, -1) != LOCK_FREE_MAP_OK || config.values.setCapacity(0, -1) != LOCK_FREE_MAP_OK ||
        map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK)
    {
        return false;
    }
    const LockFreeMapStats initial = map.lockFreeMapStats();
    if (initial.nodes.capacity != 0 || initial.values.capacity != 0)
    {
        return false;
    }
    for (int key = 0; key <= 16; ++key)
    {
        if (!map.insert(key, key + 10))
        {
            return false;
        }
        const size_t expected = key < 16 ? 16 : 32;
        const uint64_t grows = key < 16 ? 1 : 2;
        const LockFreeMapStats stats = map.lockFreeMapStats();
        if (stats.nodes.capacity != expected || stats.values.capacity != expected ||
            stats.nodes.successfulGrowCount != grows || stats.values.successfulGrowCount != grows)
        {
            return false;
        }
    }
    map.clear();
    size_t released = 0;
    if (map.lockFreeMapMaintain(512, released) != LOCK_FREE_MAP_OK || released != 0 || !map.empty() ||
        !map.insert(23, 37) || map.value(23) != 37)
    {
        return false;
    }
    const LockFreeMapStats reused = map.lockFreeMapStats();
    return reused.nodes.capacity == 32 && reused.values.capacity == 32 &&
        reused.nodes.successfulGrowCount == 2 && reused.values.successfulGrowCount == 2;
}

/** 分别验证键池和值池硬限、目录与策略边界，预检不能分配槽或调用增长策略
@param [in] nodes 为 true 时限制键池，否则限制值池
@return 配置校验、可达性与实际写入结果一致时为 true
*/
static bool CheckCapacityPreview(bool nodes)
{
    typedef LockFreeMap<int, int> Map;
    Map map(false);
    LockFreeMapConfig config;
    LockFreeMapPoolConfig& pool = nodes ? config.nodes : config.values;
    const size_t limit = (std::numeric_limits<size_t>::max)();
    // 目录中每个描述符都可能保留新旧两份数组。不实际申请大表即可验证预检边界。
    const size_t indexLimit = limit / 2 / sizeof(LockFreeMapIndexEntry<int, int>) /
        (config.operationRecordLimit * 4 + 4);
    Map unlimited;
    if (!unlimited.lockFreeMapCanAdd(indexLimit) || unlimited.lockFreeMapCanAdd(indexLimit + 1))
    {
        return false;
    }
    size_t calls = 0;
    /** 记录实际扩容，供预检副作用断言使用
    @param [in] context 调用时的容量快照
    @return 每次申请一个槽
    */
    const auto grow = [&calls](const LockFreeMapGrowContext& context) -> size_t
    {
        (void)context;
        ++calls;
        return 1;
    };
    /** 容量预检不得真实申请槽或改变既有占用
    @param [in] count 新增项数
    @param [in] expected 预期的可达性
    @return 预检结果正确且两池的容量、预留、保留和系统申请次数不变时为真
    */
    const auto preview = [&](size_t count, bool expected) -> bool
    {
        const LockFreeMapStats before = map.lockFreeMapStats();
        const size_t saved = calls;
        const bool actual = map.lockFreeMapCanAdd(count);
        const LockFreeMapStats after = map.lockFreeMapStats();
        return actual == expected && calls == saved && before.totalBytes == after.totalBytes &&
            before.nodes.capacity == after.nodes.capacity && before.values.capacity == after.values.capacity &&
            before.nodes.reserved == after.nodes.reserved && before.values.reserved == after.values.reserved &&
            before.nodes.retained == after.nodes.retained && before.values.retained == after.values.retained &&
            before.nodes.systemAllocations == after.nodes.systemAllocations &&
            before.values.systemAllocations == after.values.systemAllocations;
    };
    if (!preview(0, false) || !Map::lockFreeMapValidConfig(config) ||
        pool.setCapacity(1, 2) != LOCK_FREE_MAP_OK || pool.setGrow(grow) != LOCK_FREE_MAP_OK ||
        map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !preview(2, true) ||
        !preview(3, false) || !map.insert(1, 10) || !preview(limit, false) ||
        !preview(1, true) || calls != 0 || !map.insert(2, 20) || calls != 1 ||
        !preview(0, true) || !preview(1, false))
    {
        return false;
    }
    const LockFreeMapStats full = map.lockFreeMapStats();
    if (map.tryInsert(3, 30) != LOCK_FREE_MAP_CAPACITY || calls != 1 ||
        map.lockFreeMapStats().nodes.systemAllocations != full.nodes.systemAllocations ||
        map.lockFreeMapStats().values.systemAllocations != full.values.systemAllocations ||
        map.size() != 2 || map.value(1) != 10 || map.value(2) != 20 || map.contains(3))
    {
        return false;
    }
    map.clearAndFreeMemory();
    // 分别绕过设置函数填写越界参数，预检和初始化必须拒绝，并保留旧配置。
    for (int field = 0; field < 11; ++field)
    {
        LockFreeMapConfig invalid;
        LockFreeMapPoolConfig& target = nodes ? invalid.nodes : invalid.values;
        if (field == 0)
        {
            invalid.operationRecordLimit = limit;
        }
        else if (field == 1)
        {
            target.blockRecordLimit = limit;
        }
        else if (field == 2)
        {
            target.initialCapacity = limit;
        }
        else if (field == 3)
        {
            target.maximumCapacity = (std::numeric_limits<int64_t>::max)();
        }
        else if (field == 4)
        {
            invalid.maintenanceInterval = 0;
        }
        else if (field == 5)
        {
            invalid.maintenanceBudget = 0;
        }
        else if (field == 6)
        {
            invalid.operationRecordLimit = 0;
        }
        else if (field == 7)
        {
            target.blockRecordLimit = 0;
        }
        else if (field == 8)
        {
            target.maximumCapacity = 1;
        }
        else
        {
            invalid.capacitySleepMilliseconds = field == 9 ? 0 : -1;
        }
        if (Map::lockFreeMapValidConfig(invalid) || map.lockFreeMapConfigure(invalid) != LOCK_FREE_MAP_INVALID ||
            !map.lockFreeMapCanAdd(2) || map.lockFreeMapCanAdd(3))
        {
            return false;
        }
    }
    pool.maximumCapacity = -2;
    if (Map::lockFreeMapValidConfig(config) || map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_INVALID ||
        !map.lockFreeMapCanAdd(2) || map.lockFreeMapCanAdd(3))
    {
        return false;
    }
    if (!map.set(3, 31) || !map.set(4, 41) || map.trySet(5, 51) != LOCK_FREE_MAP_CAPACITY ||
        map.size() != 2 || map.value(3) != 31 || map.value(4) != 41)
    {
        return false;
    }
    map.clearAndFreeMemory();
    if (pool.setCapacity(1, -1) != LOCK_FREE_MAP_OK || pool.setBlockRecordLimit(1) != LOCK_FREE_MAP_OK ||
        map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.lockFreeMapCanAdd(1) ||
        map.lockFreeMapCanAdd(2) || !map.insert(1, 10) || map.tryInsert(2, 20) != LOCK_FREE_MAP_RECORD_LIMIT)
    {
        return false;
    }
    map.clearAndFreeMemory();
    if (pool.setBlockRecordLimit(2) != LOCK_FREE_MAP_OK ||
        pool.setGrow(std::function<size_t(const LockFreeMapGrowContext&)>()) != LOCK_FREE_MAP_OK ||
        map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.lockFreeMapCanAdd(1) ||
        map.lockFreeMapCanAdd(2) || !map.insert(1, 10) || map.tryInsert(2, 20) != LOCK_FREE_MAP_GROW_DENIED ||
        map.size() != 1 || map.value(1) != 10)
    {
        return false;
    }
    map.clearAndFreeMemory();
    if (map.lockFreeMapCanAdd(1) || map.tryInsert(2, 20) != LOCK_FREE_MAP_GROW_DENIED || !map.empty())
    {
        return false;
    }
    const LockFreeMapStats freed = map.lockFreeMapStats();
    return (nodes ? freed.nodes.capacity : freed.values.capacity) == 0;
}

bool LockFreeMapConfigurationTest()
{
    if (!CheckCapacityPreview(true) || !CheckCapacityPreview(false) || !CheckDefaultPoolGrowth() ||
        !CheckZeroMaintenanceBudget())
    {
        return false;
    }
    LockFreeMapConfig config;
    LockFreeMap<int, int> defaults;
    const LockFreeMapStats initial = defaults.lockFreeMapStats();
    const LockFreeMapShrinkContext idle = { 16, 1, 32, 32, true, 10000 };
    if (initial.nodes.capacity != 16 || initial.values.capacity != 16 || config.operationRecordLimit != 64 ||
        config.maintenanceBudget != 64 || config.maintenanceInterval != 64 ||
        config.nodes.maximumCapacity != -1 || config.nodes.blockRecordLimit != 256 ||
        config.nodes.growFreeThreshold != 0 || config.nodes.m_onGrowth || !config.nodes.grow || !config.nodes.shrink ||
        config.values.maximumCapacity != -1 || config.values.blockRecordLimit != 256 ||
        config.values.growFreeThreshold != 0 || config.values.m_onGrowth || !config.values.grow || !config.values.shrink)
    {
        return false;
    }
    const LockFreeMapShrinkDecision nodeDecision = config.nodes.shrink(idle);
    const LockFreeMapShrinkDecision valueDecision = config.values.shrink(idle);
    if (nodeDecision.idleMilliseconds != 0 || nodeDecision.shrinkCount != 0 ||
        valueDecision.idleMilliseconds != 0 || valueDecision.shrinkCount != 0)
    {
        return false;
    }
    size_t growth = 0, shrinks = 0;
    /** 每批新增三个槽，拒绝不符合预期的上下文
    @param [in] context 增长前的初始及当前容量
    @return 初始容量符合测试配置时为三
    */
    const auto grow = [](const LockFreeMapGrowContext& context) -> size_t
    {
        return context.initialCapacity == 2 && context.currentCapacity >= 2 ? 3 : 0;
    };
    /** 统计实际发布数，不计初始容量及失败增长
    @param [in] added 本次实际新增槽数
    @param [in] count 已成功增长的次数
    */
    const auto notify = [&](size_t added, uint64_t count)
    {
        growth += count == 1 ? added : 1000;
    };
    /** 记录缩容回调的调用，保持容量以检查预增长
    @param [in] context 当前容量观察
    @return 禁用释放的决策
    */
    const auto shrink = [&](const LockFreeMapShrinkContext& context)
    {
        shrinks += context.initialCapacity == 2 ? 1 : 0;
        return LockFreeMapShrinkDecision();
    };
    config.nodes.setGrowFreeThreshold(1);
    if (config.nodes.setCapacity(2, 4) != LOCK_FREE_MAP_OK || config.nodes.setCapacity(3, 1) != LOCK_FREE_MAP_INVALID ||
        config.nodes.setCapacity(0, -2) != LOCK_FREE_MAP_INVALID || config.nodes.setBlockRecordLimit(2) != LOCK_FREE_MAP_OK ||
        config.nodes.setBlockRecordLimit(0) != LOCK_FREE_MAP_INVALID || config.nodes.setGrow(grow) != LOCK_FREE_MAP_OK ||
        config.nodes.setShrink(shrink) != LOCK_FREE_MAP_OK || config.nodes.setOnGrowth(notify) != LOCK_FREE_MAP_OK ||
        config.values.setCapacity(8, -1) != LOCK_FREE_MAP_OK || config.setOperationRecordLimit(1) != LOCK_FREE_MAP_OK ||
        config.setOperationRecordLimit(0) != LOCK_FREE_MAP_INVALID || config.setMaintenanceBudget(0) != LOCK_FREE_MAP_INVALID)
    {
        return false;
    }
    LockFreeMap<int, int> map(false);
    if (map.lockFreeMapStats().totalBytes != 0 || map.lockFreeMapSet(1, 1) != LOCK_FREE_MAP_INVALID ||
        map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK ||
        map.lockFreeMapStats().nodes.capacity != 2 || map.lockFreeMapStats().values.capacity != 8 ||
        !map.insert(1, 1) || growth != 2 || shrinks == 0 || map.lockFreeMapStats().nodes.capacity != 4)
    {
        return false;
    }
    const LockFreeMapStats used = map.lockFreeMapStats();
    if (!used.indexBytes || !used.nodes.bytes || !used.values.bytes || !used.metadataBytes ||
        used.totalBytes != used.indexBytes + used.nodes.bytes + used.values.bytes + used.metadataBytes)
    {
        return false;
    }
    LockFreeMapStatus nested = LOCK_FREE_MAP_OK;
    /** 唯一记录已由访问回调占用，重入写入应明确报告记录不足
    @param [in] value 当前借用的值
    */
    const auto reenter = [&](const int& value) { nested = map.lockFreeMapSet(9, value); };
    if (map.lockFreeMapVisit(1, reenter) != LOCK_FREE_MAP_OK || nested != LOCK_FREE_MAP_RECORD_LIMIT ||
        !map.insert(2, 2) || !map.insert(3, 3) || !map.insert(4, 4) ||
        map.tryInsert(5, 5) != LOCK_FREE_MAP_CAPACITY || map.contains(5))
    {
        return false;
    }
    map.clearAndFreeMemory();
    const LockFreeMapStats freed = map.lockFreeMapStats();
    if (freed.metadataBytes != used.metadataBytes || freed.totalBytes != used.metadataBytes ||
        freed.nodes.bytes || freed.values.bytes || freed.indexBytes || freed.activeOperations)
    {
        return false;
    }
    config.nodes.setGrowFreeThreshold(0);
    if (config.nodes.setCapacity(2, -1) != LOCK_FREE_MAP_OK || config.nodes.setBlockRecordLimit(1) != LOCK_FREE_MAP_OK ||
        map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.insert(1, 1) || !map.insert(2, 2) ||
        map.tryInsert(3, 3) != LOCK_FREE_MAP_RECORD_LIMIT)
    {
        return false;
    }
    map.clearAndFreeMemory();
    if (config.nodes.setCapacity(0, 0) != LOCK_FREE_MAP_OK ||
        config.nodes.setGrow(std::function<size_t(const LockFreeMapGrowContext&)>()) != LOCK_FREE_MAP_OK ||
        map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || map.trySet(1, 1) != LOCK_FREE_MAP_CAPACITY ||
        !map.empty())
    {
        return false;
    }
    // 只放宽上限，保持零初始容量和刚清除的增长策略，区分额度用完和策略拒绝。
    if (config.nodes.setCapacity(0, -1) != LOCK_FREE_MAP_OK || map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK ||
        map.tryInsert(7, 9) != LOCK_FREE_MAP_GROW_DENIED || !map.empty() || map.lockFreeMapStats().nodes.capacity != 0)
    {
        return false;
    }
    // 独立配置值池。首次插入触发预增长，覆盖仍只替换值；两次操作都不应增长键池。
    LockFreeMapConfig valueConfig;
    growth = 0;
    shrinks = 0;
    valueConfig.values.setGrowFreeThreshold(1);
    if (valueConfig.values.setCapacity(2, 6) != LOCK_FREE_MAP_OK ||
        valueConfig.values.setBlockRecordLimit(2) != LOCK_FREE_MAP_OK ||
        valueConfig.values.setGrow(grow) != LOCK_FREE_MAP_OK ||
        valueConfig.values.setGrow(LockFreeMapPolicyCopyFault(true)) != LOCK_FREE_MAP_ALLOCATION_FAILURE ||
        valueConfig.values.setGrow(LockFreeMapPolicyCopyFault(false)) != LOCK_FREE_MAP_USER_EXCEPTION ||
        valueConfig.values.setShrink(shrink) != LOCK_FREE_MAP_OK ||
        valueConfig.values.setShrink(LockFreeMapPolicyCopyFault(true)) != LOCK_FREE_MAP_ALLOCATION_FAILURE ||
        valueConfig.values.setShrink(LockFreeMapPolicyCopyFault(false)) != LOCK_FREE_MAP_USER_EXCEPTION ||
        valueConfig.values.setOnGrowth(notify) != LOCK_FREE_MAP_OK ||
        valueConfig.values.setOnGrowth(LockFreeMapPolicyCopyFault(true)) != LOCK_FREE_MAP_ALLOCATION_FAILURE ||
        valueConfig.values.setOnGrowth(LockFreeMapPolicyCopyFault(false)) != LOCK_FREE_MAP_USER_EXCEPTION ||
        map.lockFreeMapConfigure(valueConfig) != LOCK_FREE_MAP_OK || !map.insert(1, 17) ||
        !map.set(1, 23) || map.value(1) != 23 || growth != 3 || shrinks == 0)
    {
        return false;
    }
    const LockFreeMapStats valueStats = map.lockFreeMapStats();
    if (valueStats.nodes.capacity != 16 || valueStats.nodes.successfulGrowCount != 0 ||
        valueStats.values.capacity != 5 || valueStats.values.successfulGrowCount != 1)
    {
        return false;
    }
    // 清除已安装策略后重新配置，确认增长仍生效，但旧的通知和缩容回调均不再执行。
    map.clearAndFreeMemory();
    const size_t previousGrowth = growth, previousShrinks = shrinks;
    size_t released = 1;
    const std::function<LockFreeMapShrinkDecision(const LockFreeMapShrinkContext&)> noShrink;
    const std::function<void(size_t, uint64_t)> noNotify;
    if (valueConfig.values.setShrink(noShrink) != LOCK_FREE_MAP_OK ||
        valueConfig.values.setOnGrowth(noNotify) != LOCK_FREE_MAP_OK ||
        valueConfig.values.shrink || valueConfig.values.m_onGrowth ||
        map.lockFreeMapConfigure(valueConfig) != LOCK_FREE_MAP_OK || !map.insert(2, 37) ||
        map.lockFreeMapMaintain(4096, released) != LOCK_FREE_MAP_OK || released != 0 ||
        map.value(2) != 37 || map.lockFreeMapStats().values.capacity != 5 ||
        map.lockFreeMapStats().values.successfulGrowCount != 1 || growth != previousGrowth || shrinks != previousShrinks)
    {
        return false;
    }
    // 覆盖已有键也需要一个新值槽。分别只放宽容量和块目录，检查两种失败原因。
    LockFreeMapConfig limit;
    LockFreeMap<int, int> bounded(false);
    if (limit.values.setCapacity(1, 1) != LOCK_FREE_MAP_OK || limit.values.setBlockRecordLimit(1) != LOCK_FREE_MAP_OK ||
        bounded.lockFreeMapConfigure(limit) != LOCK_FREE_MAP_OK || !bounded.set(1, 10) ||
        bounded.trySet(1, 20) != LOCK_FREE_MAP_CAPACITY || bounded.value(1) != 10)
    {
        return false;
    }
    bounded.clearAndFreeMemory();
    if (limit.values.setCapacity(1, -1) != LOCK_FREE_MAP_OK || bounded.lockFreeMapConfigure(limit) != LOCK_FREE_MAP_OK ||
        !bounded.set(1, 10) || bounded.trySet(1, 20) != LOCK_FREE_MAP_RECORD_LIMIT || bounded.value(1) != 10)
    {
        return false;
    }
    bounded.clearAndFreeMemory();
    if (limit.values.setBlockRecordLimit(2) != LOCK_FREE_MAP_OK || bounded.lockFreeMapConfigure(limit) != LOCK_FREE_MAP_OK ||
        !bounded.set(1, 10) || bounded.trySet(1, 20) != LOCK_FREE_MAP_COMMITTED || bounded.value(1) != 20 ||
        bounded.lockFreeMapStats().values.capacity != 2)
    {
        return false;
    }
    size_t retainedSmall = 0, retainedLarge = 0;
    return ObserveMaintenance(1, retainedSmall) && ObserveMaintenance(64, retainedLarge) &&
        retainedSmall > retainedLarge && retainedLarge == 1 &&
        CheckMaintenanceInterval(1, 3) && CheckMaintenanceInterval(3, 7) && CheckMaintenanceInterval(64, 129) &&
        CheckMaintenanceInterval((std::numeric_limits<uint32_t>::max)(), 129);
}

/** 核对六个条件入口均拒绝不适用于当前末项的凭据
@param [in,out] map 键二为末项的已配置容器
@param [in] invalid 空凭据、其他键的凭据或上一次配置的凭据
@param [in] expected 当前键二的有效凭据
@return 六次冲突后键二仍为末项，版本与值均未变时为真
*/
static bool CheckRejectedCondition(LockFreeMap<int, int>& map, const LockFreeMapToken& invalid,
    const LockFreeMapToken& expected)
{
    int key = -1, value = -1;
    LockFreeMapToken actual;
    if (map.lockFreeMapUpdate(2, invalid, 30) != LOCK_FREE_MAP_CONFLICT ||
        map.tryUpdate(2, invalid, 40) != LOCK_FREE_MAP_CONFLICT ||
        map.lockFreeMapErase(2, invalid) != LOCK_FREE_MAP_CONFLICT ||
        map.tryEraseIf(2, invalid) != LOCK_FREE_MAP_CONFLICT ||
        map.lockFreeMapExtractLast(invalid, key, value) != LOCK_FREE_MAP_CONFLICT ||
        map.tryExtractLast(invalid, key, value) != LOCK_FREE_MAP_CONFLICT)
    {
        return false;
    }
    key = value = -1;
    return map.lockFreeMapLast(key, value, actual) == LOCK_FREE_MAP_OK && key == 2 && value == 20 &&
        actual.m_identity == expected.m_identity && actual.m_version == expected.m_version;
}

/** 在键二已删除且尚未重插的窗口区分条件冲突和无条件未命中
@param [in,out] map 只剩键一或已清空的表
@param [in] removed 键二被删除前的有效凭据
@return 全部条件入口冲突、无条件入口未命中且键二仍不存在时为真
*/
static bool CheckMissingCondition(LockFreeMap<int, int>& map, const LockFreeMapToken& removed)
{
    int key = -1, value = -1;
    return map.lockFreeMapUpdate(2, removed, 33) == LOCK_FREE_MAP_CONFLICT &&
        map.tryUpdate(2, removed, 34) == LOCK_FREE_MAP_CONFLICT &&
        map.lockFreeMapErase(2, removed) == LOCK_FREE_MAP_CONFLICT &&
        map.tryEraseIf(2, removed) == LOCK_FREE_MAP_CONFLICT &&
        map.lockFreeMapExtractLast(removed, key, value) == LOCK_FREE_MAP_CONFLICT &&
        map.tryExtractLast(removed, key, value) == LOCK_FREE_MAP_CONFLICT &&
        map.tryErase(2) == LOCK_FREE_MAP_NOT_FOUND &&
        map.lockFreeMapExtract(2, value) == LOCK_FREE_MAP_NOT_FOUND &&
        map.tryExtract(2, value) == LOCK_FREE_MAP_NOT_FOUND && !map.contains(2);
}

/** 同表不同键、空凭据、零版本及成功重配置后的凭据隔离
@return 两次配置的当前凭据均可提交，错误凭据均无法提交时为真
*/
static bool CheckTokenScope()
{
    LockFreeMap<int, int> map;
    LockFreeMapToken first, lower, next;
    int value = -1;
    if (!map.set(2, 20) || !map.set(1, 20) ||
        map.lockFreeMapGet(2, value, first) != LOCK_FREE_MAP_OK || value != 20 ||
        map.lockFreeMapGet(1, value, lower) != LOCK_FREE_MAP_OK || value != 20 ||
        !first.m_identity || first.m_identity != lower.m_identity ||
        first.m_version == 0 || lower.m_version == 0 || first.m_version == lower.m_version)
    {
        return false;
    }
    // 单线程重复旧版本不能阻断后续有效更新，也不能把业务冲突归入 CAS 失败统计。
    const LockFreeMapToken stale = first;
    if (!map.set(2, 20))
    {
        return false;
    }
    for (unsigned attempt = 0; attempt < 32; ++attempt)
    {
        if (map.lockFreeMapUpdate(2, stale, 0) != LOCK_FREE_MAP_CONFLICT)
        {
            return false;
        }
    }
    for (unsigned attempt = 0; attempt < 16; ++attempt)
    {
        if (map.lockFreeMapGet(2, value, first) != LOCK_FREE_MAP_OK || value != 20 ||
            map.lockFreeMapUpdate(2, first, 20) != LOCK_FREE_MAP_COMMITTED)
        {
            return false;
        }
    }
    if (map.lockFreeMapGet(2, value, first) != LOCK_FREE_MAP_OK || value != 20 || map.lockFreeMapStats().casRetries != 0)
    {
        return false;
    }
    LockFreeMapToken zero = first;
    zero.m_version = 0;
    if (!CheckRejectedCondition(map, LockFreeMapToken(), first) || !CheckRejectedCondition(map, zero, first) ||
        !CheckRejectedCondition(map, lower, first) || map.size() != 2 || map.value(1) != 20 ||
        map.lockFreeMapErase(2, first) != LOCK_FREE_MAP_COMMITTED || !CheckMissingCondition(map, first) ||
        map.size() != 1 || map.value(1) != 20 || map.lockFreeMapErase(1, lower) != LOCK_FREE_MAP_COMMITTED ||
        !CheckMissingCondition(map, first) || !map.empty())
    {
        return false;
    }
    // 在同一对象上重新初始化并重现首个版本号，单凭版本号不能判定成功。
    return map.lockFreeMapConfigure(LockFreeMapConfig()) == LOCK_FREE_MAP_OK && map.set(2, 20) &&
        map.lockFreeMapGet(2, value, next) == LOCK_FREE_MAP_OK && value == 20 &&
        next.m_identity && next.m_identity != first.m_identity && next.m_version == stale.m_version &&
        CheckRejectedCondition(map, stale, next) && map.tryUpdate(2, next, 21) == LOCK_FREE_MAP_COMMITTED &&
        map.size() == 1 && map.value(2) == 21;
}

/** 比较期间把过期凭据改成其他表的凭据，核对条件写不能混合两次观察
@return 普通和 try 入口均拒绝过期版本，用户操作异常分类一致，原值和凭据保持有效时为真
*/
static bool CheckStableCondition()
{
    LockFreeMap<LockFreeMapStatusKey, int> map, other;
    const LockFreeMapStatusKey key(7);
    LockFreeMapToken expired, current, foreign, supplied;
    int value = 0;
    if (!map.set(key, 1) || map.lockFreeMapGet(key, value, expired) != LOCK_FREE_MAP_OK || value != 1 ||
        !map.set(key, 2) || map.lockFreeMapGet(key, value, current) != LOCK_FREE_MAP_OK || value != 2 ||
        !other.set(key, 10) || !other.set(key, 20) || other.lockFreeMapGet(key, value, foreign) != LOCK_FREE_MAP_OK ||
        value != 20 || !expired.m_identity || expired.m_identity != current.m_identity || !foreign.m_identity ||
        expired.m_version == 0 || current.m_version == 0 || expired.m_version == current.m_version ||
        foreign.m_version != current.m_version ||
        foreign.m_identity == current.m_identity)
    {
        return false;
    }
    LockFreeMapStatusKey extracted;
    // 两张表的版本号相同，六个条件入口都必须核实实例身份。
    if (map.lockFreeMapUpdate(key, foreign, 3) != LOCK_FREE_MAP_CONFLICT ||
        map.tryUpdate(key, foreign, 4) != LOCK_FREE_MAP_CONFLICT ||
        map.lockFreeMapErase(key, foreign) != LOCK_FREE_MAP_CONFLICT ||
        map.tryEraseIf(key, foreign) != LOCK_FREE_MAP_CONFLICT ||
        map.lockFreeMapExtractLast(foreign, extracted, value) != LOCK_FREE_MAP_CONFLICT ||
        map.tryExtractLast(foreign, extracted, value) != LOCK_FREE_MAP_CONFLICT ||
        map.lockFreeMapGet(key, value, supplied) != LOCK_FREE_MAP_OK || value != 2 ||
        supplied.m_identity != current.m_identity || supplied.m_version != current.m_version)
    {
        return false;
    }
    // 只替换外部凭据，键值和比较顺序不变。
    std::function<void()> replace = [&supplied, &foreign]() { supplied = foreign; };
    const LockFreeMapStatusKey reentrant(7, &replace);
    for (int index = 0; index < 4; ++index)
    {
        supplied = expired;
        const LockFreeMapStatus status = index == 0 ? map.lockFreeMapUpdate(reentrant, supplied, 3) :
            index == 1 ? map.lockFreeMapErase(reentrant, supplied) :
            index == 2 ? map.tryUpdate(reentrant, supplied, 4) : map.tryEraseIf(reentrant, supplied);
        if (status != LOCK_FREE_MAP_CONFLICT || supplied.m_identity != foreign.m_identity ||
            !map.get(key, value) || value != 2)
        {
            return false;
        }
    }
    /** 若误调回调，异常状态也会使本用例失败
    @param [in] borrowed 借用值，不应实际传入
    */
    void (*callback)(const int&) = [](const int& borrowed)
    {
        (void)borrowed;
        throw 1;
    };
    /** 比较时撤销调用者提供的原始函数指针 */
    std::function<void()> clearCallback = [&callback]() { callback = nullptr; };
    const LockFreeMapStatusKey clearing(7, &clearCallback);
    if (map.lockFreeMapVisit(clearing, callback) != LOCK_FREE_MAP_INVALID ||
        callback != nullptr || map.lockFreeMapStats().activeOperations != 0)
    {
        return false;
    }
    // 比较器或输出对象内部抛出的 bad_alloc 属于用户操作异常。
    std::function<void()> fail = []() { throw std::bad_alloc(); };
    const LockFreeMapStatusKey throwing(7, &fail);
    if (map.lockFreeMapGet(throwing, value, supplied) != LOCK_FREE_MAP_USER_EXCEPTION ||
        map.lockFreeMapSet(throwing, 8) != LOCK_FREE_MAP_USER_EXCEPTION ||
        map.lockFreeMapErase(key, current) != LOCK_FREE_MAP_COMMITTED || !map.empty())
    {
        return false;
    }
    LockFreeMap<int, LockFreeMapStatusValue> values;
    LockFreeMapStatusValue output(0, &fail);
    return values.set(7, LockFreeMapStatusValue(42)) &&
        values.lockFreeMapGet(7, output, supplied) == LOCK_FREE_MAP_USER_EXCEPTION &&
        values.lockFreeMapExtract(7, output) == LOCK_FREE_MAP_USER_EXCEPTION && values.contains(7);
}

/** 逐次触发一个输出位置的部分赋值，失败后复查原条目，再重走成功路径
@param [in] mode 依次为按键读取、已有键、新键、按键提取、末项读取键和值、末项提取键和值
@param [in] useTry 有对应 try 入口时选择该入口
@return 错误归属、凭据、条目及恢复结果正确时为真
*/
static bool CheckPartialOutput(int mode, bool useTry)
{
    typedef LockFreeMapStatusValue Item;
    LockFreeMap<Item, Item> map, other;
    const Item key(5), next(9), candidate(90);
    Item read;
    LockFreeMapToken current, marker;
    if (!map.set(key, Item(50)) || map.lockFreeMapGet(key, read, current) != LOCK_FREE_MAP_OK ||
        read.m_value != 50 || !current.m_identity || !current.m_version ||
        !other.set(key, Item(31)) || !other.set(key, Item(32)) ||
        other.lockFreeMapGet(key, read, marker) != LOCK_FREE_MAP_OK || read.m_value != 32 ||
        !marker.m_identity || marker.m_identity == current.m_identity || !marker.m_version ||
        marker.m_version == current.m_version)
    {
        return false;
    }
    Item outKey(-1), output(-1);
    LockFreeMapToken supplied = marker;
    const bool failKey = mode == 4 || mode == 6;
    outKey.m_partial = failKey;
    output.m_partial = !failKey;
    /** 同一组入参分别执行带故障和撤销故障的调用
    @return 被测公开接口的实际状态
    */
    const auto invoke = [&]() -> LockFreeMapStatus
    {
        if (mode == 0)
        {
            return map.lockFreeMapGet(key, output, supplied);
        }
        if (mode == 1 || mode == 2)
        {
            const Item& target = mode == 1 ? key : next;
            return useTry ? map.tryGetOrInsert(target, candidate, output, supplied) :
                map.lockFreeMapGetOrInsert(target, candidate, output, supplied);
        }
        if (mode == 3)
        {
            return useTry ? map.tryExtract(key, output) : map.lockFreeMapExtract(key, output);
        }
        if (mode < 6)
        {
            return map.lockFreeMapLast(outKey, output, supplied);
        }
        return useTry ? map.tryExtractLast(current, outKey, output) :
            map.lockFreeMapExtractLast(current, outKey, output);
    };
    if (invoke() != LOCK_FREE_MAP_USER_EXCEPTION || map.lockFreeMapStats().activeOperations != 0 ||
        (failKey ? outKey.m_value : output.m_value) != -12345 ||
        supplied.m_identity != marker.m_identity || supplied.m_version != marker.m_version ||
        map.size() != 1 || map.contains(next))
    {
        return false;
    }
    LockFreeMapToken verified;
    read.m_value = -1;
    if (map.lockFreeMapGet(key, read, verified) != LOCK_FREE_MAP_OK || read.m_value != 50 ||
        verified.m_identity != current.m_identity || verified.m_version != current.m_version)
    {
        return false;
    }
    outKey.m_partial = output.m_partial = false;
    outKey.m_value = output.m_value = -1;
    const LockFreeMapStatus expected = mode == 1 ? LOCK_FREE_MAP_EXISTS :
        mode == 0 || mode == 4 || mode == 5 ? LOCK_FREE_MAP_OK : LOCK_FREE_MAP_COMMITTED;
    if (invoke() != expected || map.lockFreeMapStats().activeOperations != 0 ||
        output.m_value != (mode == 2 ? 90 : 50) || (mode >= 4 && outKey.m_value != 5))
    {
        return false;
    }
    if (mode == 3 || mode >= 6)
    {
        return map.empty() && !map.contains(key);
    }
    if (mode == 2)
    {
        return map.size() == 2 && map.lockFreeMapGet(next, read, verified) == LOCK_FREE_MAP_OK &&
            read.m_value == 90 && supplied.m_identity == current.m_identity && supplied.m_version != 0 &&
            supplied.m_version != current.m_version && supplied.m_version == verified.m_version &&
            verified.m_identity == supplied.m_identity && map.lockFreeMapErase(key, current) == LOCK_FREE_MAP_COMMITTED;
    }
    return supplied.m_identity == current.m_identity && supplied.m_version == current.m_version &&
        map.lockFreeMapErase(key, current) == LOCK_FREE_MAP_COMMITTED && map.empty();
}

bool LockFreeMapPartialAssignmentTest()
{
    LockFreeMap<int, LockFreeMapStatusValue> map;
    LockFreeMapStatusValue fallback(77);
    fallback.m_partial = true;
    if (!map.set(1, LockFreeMapStatusValue(11)) || map.value(1, fallback).m_value != -12345 ||
        map[1].value(fallback).m_value != -12345 || map.value(2, fallback).m_value != 77 ||
        map[2].value(fallback).m_value != 77 || fallback.m_value != 77 ||
        map.value(1).m_value != 11 || map.size() != 1 || map.lockFreeMapStats().activeOperations != 0)
    {
        return false;
    }
    for (int mode = 0; mode < 8; ++mode)
    {
        const bool hasTry = (mode >= 1 && mode <= 3) || mode >= 6;
        if (!CheckPartialOutput(mode, false) || (hasTry && !CheckPartialOutput(mode, true)))
        {
            return false;
        }
    }
    return true;
}

/** 维护间隔取最大值，防止覆盖在旧索引仍有可回收值时等待下一次周期维护
@return 普通、非等待及等待入口均复用已有槽且成功覆盖或插入时为真
*/
static bool CheckCapacityProgress()
{
    // 固定上限下验证三种覆盖入口，其余组合检查是否在增长前复用值槽或键槽。
    for (int mode = 0; mode < 9; ++mode)
    {
        const bool bounded = mode < 3;
        const bool insert = mode >= 5;
        const size_t valueCapacity = mode >= 7 ? 3 : 2;
        size_t growths = 0;
        LockFreeMapConfig config;
        config.nodes.initialCapacity = 2;
        config.values.initialCapacity = valueCapacity;
        if (bounded)
        {
            config.nodes.maximumCapacity = config.values.maximumCapacity = 2;
        }
        else if (mode % 2 != 0)
        {
            /** 观察是否在可回收旧槽时错误地调用了增长策略
            @param [in] context 当前扩容上下文
            @return 零表示拒绝增长
            */
            config.nodes.grow = config.values.grow = [&growths](const LockFreeMapGrowContext& context) -> size_t
            {
                (void)context;
                ++growths;
                return 0;
            };
        }
        config.maintenanceBudget = 1;
        config.maintenanceInterval = (std::numeric_limits<uint32_t>::max)();
        LockFreeMap<int, int> map(false);
        if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.set(1, 10) || !map.set(2, 20))
        {
            return false;
        }
        map.clear();
        if (!map.set(3, 30) || map.size() != 1 || map.retainedValueCount() != 2)
        {
            return false;
        }
        const LockFreeMapStatus status = insert ? map.lockFreeMapSet(4, 40) :
            (mode == 1 || mode == 2 ? map.trySet(3, 31, true, mode == 2) : map.lockFreeMapSet(3, 31));
        const auto stats = map.lockFreeMapStats();
        if (status != LOCK_FREE_MAP_COMMITTED || map.value(3) != (insert ? 30 : 31) ||
            (insert && map.value(4) != 40) || map.size() != (insert ? 2U : 1U) || growths != 0 ||
            stats.nodes.capacity != 2 || stats.values.capacity != valueCapacity ||
            stats.nodes.retained != map.size() || stats.values.retained != map.size()) { return false; }
    }
    return true;
}

int LockFreeMapStatusContract()
{
    try
    {
        if (!CheckCapacityProgress())
        {
            return 32;
        }
        if (!LockFreeMapPartialAssignmentTest() || !CheckTokenScope() || !CheckStableCondition())
        {
            return 29;
        }
        if (!CheckIndirectKey(true) || !CheckIndirectKey(false))
        {
            return 30;
        }
        if (!CheckOverlappingArguments())
        {
            return 28;
        }
        // 分别启用键池和值池的缩容路径，逐个核对成功写入归还唯一操作记录及最终载荷。
        // 单记录预算使遗漏归还不能被另一个空闲记录掩盖；此检查也在单线程 Wasm 执行。
        for (unsigned flags = 0; flags < 4; ++flags)
        {
            LockFreeMap<int, int> trial(false);
            LockFreeMapConfig settings;
            settings.operationRecordLimit = 1;
            settings.nodes.initialCapacity = settings.values.initialCapacity = 4;
            settings.nodes.maximumCapacity = settings.values.maximumCapacity = 64;
            settings.nodes.growFreeThreshold = settings.values.growFreeThreshold = 1;
            if ((flags & 1) != 0)
            {
                /** 为节点池启用短空闲缩容，覆盖自动回收路径
                @note 第1个未命名参数是同步借用输入，本回调不使用其内容
                @return 请求释放4槽并要求连续空闲1毫秒
                */
                settings.nodes.shrink = [](const LockFreeMapShrinkContext&)
                {
                    return LockFreeMapShrinkDecision(4, 1);
                };
            }
            if ((flags & 2) != 0)
            {
                /** 为值池启用短空闲缩容，覆盖自动回收路径
                @note 第1个未命名参数是同步借用输入，本回调不使用其内容
                @return 请求释放4槽并要求连续空闲1毫秒
                */
                settings.values.shrink = [](const LockFreeMapShrinkContext&)
                {
                    return LockFreeMapShrinkDecision(4, 1);
                };
            }
            if (trial.lockFreeMapConfigure(settings) != LOCK_FREE_MAP_OK)
            {
                return 20;
            }
            // 只观察公开统计，未在生产库插入任何检查或测试分支。
            /** 在串行用例中观察操作记录是否已归还
            @return activeOperations观察值为零时返回true，不代替生命周期同步
            */
            const auto idle = [&trial]() { return trial.lockFreeMapStats().activeOperations == 0; };
            for (unsigned iteration = 0; iteration < 32; ++iteration)
            {
                int result = 0, highest = 0;
                LockFreeMapToken current;
                if (!trial.set(1, 10) || !idle() ||
                    trial.lockFreeMapSet(1, 11) != LOCK_FREE_MAP_COMMITTED || !idle())
                {
                    return 21;
                }
                if (trial.lockFreeMapGetOrInsert(2, 20, result, current) != LOCK_FREE_MAP_COMMITTED ||
                    result != 20 || !idle() || trial.lockFreeMapUpdate(2, current, 21) != LOCK_FREE_MAP_COMMITTED || !idle())
                {
                    return 22;
                }
                if (trial.lockFreeMapGet(2, result, current) != LOCK_FREE_MAP_OK || result != 21 ||
                    trial.lockFreeMapErase(2, current) != LOCK_FREE_MAP_COMMITTED || !idle())
                {
                    return 23;
                }
                if (trial.lockFreeMapGetOrInsert(3, 30, result, current) != LOCK_FREE_MAP_COMMITTED || result != 30 || !idle())
                {
                    return 24;
                }
                result = -1;
                if (trial.lockFreeMapExtract(3, result) != LOCK_FREE_MAP_COMMITTED || result != 30 || !idle())
                {
                    return 24;
                }
                if (!trial.set(4, 40) || !idle() || trial.lockFreeMapLast(highest, result, current) != LOCK_FREE_MAP_OK ||
                    highest != 4 || result != 40 || !idle())
                {
                    return 25;
                }
                highest = -1;
                result = -1;
                if (trial.lockFreeMapExtractLast(current, highest, result) != LOCK_FREE_MAP_COMMITTED ||
                    highest != 4 || result != 40 || !idle() || !trial.erase(1) || !idle() || !trial.empty())
                {
                    return 25;
                }
                size_t released = 0;
                if (trial.lockFreeMapMaintain(128, released) != LOCK_FREE_MAP_OK ||
                    trial.lockFreeMapMaintain(128, released) != LOCK_FREE_MAP_OK ||
                    trial.retainedNodeCount() != 0 || trial.retainedValueCount() != 0)
                {
                    return 26;
                }
            }
            trial.clearAndFreeMemory();
            if (!idle() || trial.retainedNodeCount() != 0 || trial.retainedValueCount() != 0)
            {
                return 27;
            }
        }
        LockFreeMap<LockFreeMapStatusKey, LockFreeMapStatusValue> map;
        const LockFreeMapStatusKey key(5), lower(1), other(100);
        unsigned changes = 0, errors = 0;
        // 只修改较小的无关键；最大项和值版本均不变，每轮重新发布一个根
        /** 至多256次修改较小无关键，保留最大项及其值版本
        */
        std::function<void()> churn = [&map, &changes, &errors, &lower]()
        {
            if (changes < 256)
            {
                ++changes;
                errors += map.set(lower, LockFreeMapStatusValue(1)) && map.erase(lower) ? 0 : 1;
            }
        };
        const LockFreeMapStatusKey query(5, &churn);
        LockFreeMapStatusValue value;
        LockFreeMapToken token;
        if (!map.set(key, LockFreeMapStatusValue(7)) ||
            map.lockFreeMapSet(query, LockFreeMapStatusValue(8)) != LOCK_FREE_MAP_COMMITTED || changes != 256)
        {
            return 1;
        }
        changes = 0;
        if (map.lockFreeMapGetOrInsert(query, LockFreeMapStatusValue(9), value, token) != LOCK_FREE_MAP_EXISTS ||
            changes != 256 || value.m_value != 8)
        {
            return 2;
        }
        changes = 0;
        if (map.lockFreeMapUpdate(query, token, LockFreeMapStatusValue(10)) != LOCK_FREE_MAP_COMMITTED ||
            changes != 256 || map.lockFreeMapUpdate(key, token, LockFreeMapStatusValue(11)) != LOCK_FREE_MAP_CONFLICT)
        {
            return 3;
        }
        if (map.lockFreeMapGet(key, value, token) != LOCK_FREE_MAP_OK || value.m_value != 10)
        {
            return 4;
        }
        changes = 0;
        if (map.lockFreeMapErase(query, token) != LOCK_FREE_MAP_COMMITTED || changes != 256 || !map.empty())
        {
            return 5;
        }
        // 插入尚不存在的键也必须重试；保留稳定锚点，确保每轮都触发比较交错
        if (!map.set(other, LockFreeMapStatusValue(100)))
        {
            return 6;
        }
        changes = 0;
        if (map.lockFreeMapGetOrInsert(query, LockFreeMapStatusValue(12), value, token) != LOCK_FREE_MAP_COMMITTED ||
            changes != 256 || value.m_value != 12 || !map.erase(other))
        {
            return 7;
        }
        changes = 0;
        value.m_value = -1;
        if (map.lockFreeMapExtract(query, value) != LOCK_FREE_MAP_COMMITTED || changes != 256 ||
            value.m_value != 12 || map.lockFreeMapExtract(key, value) != LOCK_FREE_MAP_NOT_FOUND)
        {
            return 8;
        }
        if (!map.set(key, LockFreeMapStatusValue(13)) || map.lockFreeMapGet(key, value, token) != LOCK_FREE_MAP_OK ||
            value.m_value != 13 || !token.m_identity || token.m_version == 0)
        {
            return 9;
        }
        changes = 0;
        value.m_value = -1;
        value.m_assign = &churn;
        LockFreeMapStatusKey extracted;
        if (map.lockFreeMapExtractLast(token, extracted, value) != LOCK_FREE_MAP_COMMITTED || changes != 256 ||
            extracted.m_value != 5 || value.m_value != 13 || !map.empty())
        {
            return 10;
        }
        value.m_assign = nullptr;
        // 输出复制期间出现更高键，条件已失效，不能刷新凭据后改取新条目
        if (!map.set(key, LockFreeMapStatusValue(14)) || map.lockFreeMapGet(key, value, token) != LOCK_FREE_MAP_OK ||
            value.m_value != 14 || !token.m_identity || token.m_version == 0)
        {
            return 11;
        }
        /** 在输出赋值阶段插入更高键，制造末项条件失效
        */
        std::function<void()> higher = [&map, &other, &errors]()
        {
            errors += map.set(other, LockFreeMapStatusValue(100)) ? 0 : 1;
        };
        value.m_assign = &higher;
        if (map.lockFreeMapExtractLast(token, extracted, value) != LOCK_FREE_MAP_CONFLICT || map.size() != 2)
        {
            return 12;
        }
        value.m_assign = nullptr;
        // 回调替换值后旧值仅受保护，已无拥有引用。构造删除计划时无法保留旧值，
        // 尚未发布根或执行值 CAS，必须重试并取出新值，不能把预检失败计为 CAS 冲突。
        unsigned replacements = 0;
        /** 仅首次输出赋值时覆盖目标值，制造条目版本失效
        */
        std::function<void()> replace = [&map, &key, &replacements, &errors]()
        {
            if (replacements++ == 0)
            {
                errors += map.set(key, LockFreeMapStatusValue(15)) ? 0 : 1;
            }
        };
        value.m_assign = &replace;
        const uint64_t beforeReplace = map.lockFreeMapStats().casRetries;
        if (map.lockFreeMapExtract(key, value) != LOCK_FREE_MAP_COMMITTED || value.m_value != 15 ||
            replacements != 2 || map.contains(key) || map.lockFreeMapStats().casRetries != beforeReplace)
        {
            return 13;
        }
        // 用户复制异常不应重试，也不能删除已经存在的条目
        unsigned exceptions = 0;
        /** 记录输出赋值次数后抛受控异常，验证未提交回滚
        */
        std::function<void()> fail = [&exceptions]()
        {
            ++exceptions;
            throw std::runtime_error("controlled output failure");
        };
        value.m_assign = &fail;
        if (map.lockFreeMapExtract(other, value) != LOCK_FREE_MAP_USER_EXCEPTION || exceptions != 1 || !map.contains(other))
        {
            return 14;
        }
        value.m_assign = nullptr;
        map.clearAndFreeMemory();
        LockFreeMapConfig config;
        config.nodes.initialCapacity = 1;
        config.nodes.maximumCapacity = 1;
        config.values.initialCapacity = 2;
        config.values.maximumCapacity = 2;
        config.operationRecordLimit = 1;
        if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.set(key, LockFreeMapStatusValue(16)) ||
            map.lockFreeMapSet(other, LockFreeMapStatusValue(17)) != LOCK_FREE_MAP_CAPACITY)
        {
            return 15;
        }
        bool exhausted = false;
        // 活动借用确实占满保护记录，重入调用必须返回资源错误，不能等待自己归还
        /** 在唯一操作记录被外层借用占用时重入提取，记录资源拒绝
        @note 第1个未命名参数是同步借用输入，本回调不使用其内容
        */
        if (map.lockFreeMapVisit(key, [&map, &key, &exhausted](const LockFreeMapStatusValue&)
        {
            LockFreeMapStatusValue result;
            exhausted = map.lockFreeMapExtract(key, result) == LOCK_FREE_MAP_RECORD_LIMIT;
        }) != LOCK_FREE_MAP_OK || !exhausted || !map.contains(key))
        {
            return 16;
        }
        if (map.lockFreeMapExtract(key, value) != LOCK_FREE_MAP_COMMITTED || value.m_value != 16 ||
            map.lockFreeMapSet(other, LockFreeMapStatusValue(18)) != LOCK_FREE_MAP_COMMITTED)
        {
            return 17;
        }
        map.clearAndFreeMemory();
        if (errors != 0 || map.retainedNodeCount() != 0 || map.retainedValueCount() != 0)
        {
            return 18;
        }
        // 维护回调删除旧键后，原保护刚结束；容量一的池必须先回收再接纳新键
        for (int mode = 0; mode < 4; ++mode)
        {
            unsigned growCalls = 0;
            bool replaceDuringMaintenance = false;
            unsigned removedDuringMaintenance = 0;
            LockFreeMap<int, int> bounded;
            LockFreeMapConfig boundedConfig;
            boundedConfig.nodes.initialCapacity = 1;
            boundedConfig.nodes.maximumCapacity = 1;
            boundedConfig.values.initialCapacity = 2;
            boundedConfig.values.maximumCapacity = 2;
            if (mode != 0)
            {
                boundedConfig.values.initialCapacity = 1;
                if ((mode & 1) != 0)
                {
                    boundedConfig.nodes.maximumCapacity = -1;
                }
                if ((mode & 2) != 0)
                {
                    boundedConfig.values.maximumCapacity = -1;
                }
                boundedConfig.maintenanceInterval = 1;
                /** 可回收旧槽足够，不应该再次请求扩容
                @note 第一个参数为此次增长上下文，本测试只统计调用次数
                @return 零表示拒绝新增槽位
                */
                boundedConfig.nodes.grow = boundedConfig.values.grow = [&growCalls](const LockFreeMapGrowContext&) -> size_t
                {
                    ++growCalls;
                    return 0;
                };
            }
            /** 在测试策略中一次性重入删除，制造维护与根变化交错
            @note 第1个未命名参数是同步借用输入，本回调不使用其内容
            @return 返回该受控场景的缩容决策；此重入仅用于白盒交错测试
            */
            boundedConfig.nodes.shrink = [&bounded, &replaceDuringMaintenance, &removedDuringMaintenance](const LockFreeMapShrinkContext&)
            {
                if (replaceDuringMaintenance)
                {
                    replaceDuringMaintenance = false;
                    if (bounded.erase(0))
                    {
                        ++removedDuringMaintenance;
                    }
                }
                return LockFreeMapShrinkDecision();
            };
            if (bounded.lockFreeMapConfigure(boundedConfig) != LOCK_FREE_MAP_OK || !bounded.set(0, 10))
            {
                return 20;
            }
            replaceDuringMaintenance = true;
            if (bounded.lockFreeMapSet(1, 20) != LOCK_FREE_MAP_COMMITTED || removedDuringMaintenance != 1 ||
                bounded.contains(0) || bounded.size() != 1)
            {
                return 21;
            }
            int boundedValue = 0;
            if (!bounded.get(1, boundedValue) || boundedValue != 20)
            {
                return 22;
            }
            const LockFreeMapStats stats = bounded.lockFreeMapStats();
            if (growCalls != 0 || stats.nodes.capacity != 1 || stats.values.capacity != (mode == 0 ? 2U : 1U))
            {
                return 31;
            }
            bounded.clearAndFreeMemory();
            if (bounded.retainedNodeCount() != 0 || bounded.retainedValueCount() != 0)
            {
                return 23;
            }
        }
        return 0;
    }
    catch (...)
    {
        return 19;
    }
}