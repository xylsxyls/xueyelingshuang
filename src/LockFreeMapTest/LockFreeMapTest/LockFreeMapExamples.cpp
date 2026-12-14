#include "LockFreeMap/LockFreeMapAPI.h"
#if defined(_WIN32) && (defined(min) || defined(max))
#error LockFreeMapAPI.h must not introduce min or max macros
#endif
#include "LockFreeMapTestCopyKey.h"
#include <algorithm>
#include <memory>
#include <type_traits>

/** 代理内部临时值构造或赋值失败时，检查异常身份、错误优先级、键值及凭据
@return 各次失败均保留原有数据、无残留借用且恢复后赋值成功时为真
*/
static bool CheckProxyConstructionFailure()
{
    LockFreeMap<int, LockFreeMapProxyValue> map;
    LockFreeMapToken oldSource, oldTarget, current;
    LockFreeMapProxyValue value(0);
    if (!map.set(1, LockFreeMapProxyValue(10)) || !map.set(2, LockFreeMapProxyValue(20)) ||
        map.lockFreeMapGet(1, value, oldSource) != LOCK_FREE_MAP_OK || value.m_value != 10 ||
        map.lockFreeMapGet(2, value, oldTarget) != LOCK_FREE_MAP_OK || value.m_value != 20)
    {
        return false;
    }
    auto source = map[1];
    auto target = map[2];
    auto& alias = target;
    MapValueProxy<int, LockFreeMapProxyValue, std::less<int>, 16> empty(nullptr, 2);
    for (int mode = 0; mode != 4; ++mode)
    {
        bool threw = false;
        LockFreeMapStatus observed = LOCK_FREE_MAP_OK;
        LockFreeMapProxyValue::m_failDefault = mode != 3;
        LockFreeMapProxyValue::m_failAssignment = mode == 3;
        try
        {
            if (mode == 0)
            {
                if (std::addressof(target = alias) != std::addressof(target))
                {
                    observed = LOCK_FREE_MAP_INVALID;
                }
            }
            else
            {
                (mode == 2 ? empty : target) = source;
            }
        }
        catch (const LockFreeMapError& error)
        {
            threw = true;
            observed = error.m_status;
        }
        catch (...)
        {
            observed = LOCK_FREE_MAP_SYSTEM_ERROR;
        }
        LockFreeMapProxyValue::m_failDefault = false;
        LockFreeMapProxyValue::m_failAssignment = false;
        if (threw != (mode != 0) ||
            observed != (mode == 0 ? LOCK_FREE_MAP_OK : mode == 2 ? LOCK_FREE_MAP_INVALID : LOCK_FREE_MAP_USER_EXCEPTION))
        {
            return false;
        }
        if (map.size() != 2 || map.lockFreeMapGet(1, value, current) != LOCK_FREE_MAP_OK ||
            value.m_value != 10 || current.m_identity != oldSource.m_identity || current.m_version != oldSource.m_version ||
            map.lockFreeMapGet(2, value, current) != LOCK_FREE_MAP_OK || value.m_value != 20 ||
            current.m_identity != oldTarget.m_identity || current.m_version != oldTarget.m_version ||
            map.lockFreeMapStats().activeOperations != 0)
        {
            return false;
        }
    }
    return std::addressof(target = source) == std::addressof(target) && map.size() == 2 &&
        map.lockFreeMapGet(2, value, current) == LOCK_FREE_MAP_OK && value.m_value == 10 &&
        current.m_identity == oldTarget.m_identity && current.m_version != oldTarget.m_version &&
        map.lockFreeMapGet(1, value, current) == LOCK_FREE_MAP_OK && value.m_value == 10 &&
        current.m_identity == oldSource.m_identity && current.m_version == oldSource.m_version &&
        map.lockFreeMapStats().activeOperations == 0;
}

/** 检查代理直接读取、复制赋值及源不可用时的异常合同
@return 接口行为、异常状态与最终内容均符合预期时为真
*/
static bool CheckProxyOperations()
{
    LockFreeMap<int, int> map, unconfigured(false);
    MapValueProxy<int, int, std::less<int>, 16> empty(nullptr, 5);
    int value = -1;
    if (empty.get(value) || empty.value(8) != 8 || static_cast<int>(empty) != 0 ||
        !map.set(1, 27) || !map[1].get(value) || value != 27 || map[9].get(value))
    {
        return false;
    }
    int key = 1;
    auto original = map[key];
    MapValueProxy<int, int, std::less<int>, 16> copy(original);
    key = 9;
    if (!original.get(value) || value != 27 || copy.value(-1) != 27 ||
        std::addressof(copy = 31) != std::addressof(copy) || original.value() != 31 ||
        std::addressof(original = 27) != std::addressof(original) || copy.value() != 27 ||
        map.size() != 1 || map.contains(key) || map.value(1) != std::max(1, 27))
    {
        return false;
    }
    for (int mode = 0; mode < 3; ++mode)
    {
        try
        {
            if (mode == 0)
            {
                empty = 9;
            }
            else if (mode == 1)
            {
                map[1] = empty;
            }
            else
            {
                map[1] = unconfigured[9];
            }
            return false;
        }
        catch (const LockFreeMapError& error)
        {
            const char* message = error.what();
            if (error.m_status != LOCK_FREE_MAP_INVALID || !message || !*message ||
                map.size() != 1 || map.value(1) != 27)
            {
                return false;
            }
        }
    }
    // 同一代理自赋值不插入。两个不同的代理，即使键相同，也应按源缺失写入默认值。
    auto missing = map[9];
    auto& alias = missing;
    if (std::addressof(missing = alias) != std::addressof(missing) || map.contains(9))
    {
        return false;
    }
    map[9] = map[9];
    if (map.value(9, -1) != 0 || !map.remove(9))
    {
        return false;
    }
    LockFreeMap<int, int> other;
    if (!other.set(1, 63))
    {
        return false;
    }
    map[1] = other[1];
    if (map.value(1) != 63 || other.value(1) != 63 || map.size() != 1 || other.size() != 1)
    {
        return false;
    }
    map[1] = map[9];
    if (map.contains(9) || map.value(1, -1) != 0 || !map.remove(1) || map.remove(1) || !map.empty())
    {
        return false;
    }
    LockFreeMapToken old;
    return map.set(1, 19) && map.lockFreeMapGet(1, value, old) == LOCK_FREE_MAP_OK && value == 19 &&
        old.m_identity && old.m_version != 0 &&
        map.tryErase(1) == LOCK_FREE_MAP_COMMITTED && !map.contains(1) && map.tryErase(1) == LOCK_FREE_MAP_NOT_FOUND &&
        map.set(1, 23) && map.lockFreeMapErase(1, old) == LOCK_FREE_MAP_CONFLICT && map.value(1) == 23;
}

/** 无保护记录时遍历和导出不能访问内容，外层借用结束后应恢复
@return 延迟配置、记录饱和、恢复及重入容量不足四种状态均符合预期时为真
*/
static bool CheckBorrowLimits()
{
    LockFreeMap<int, int> map(false);
    LockFreeMapConfig config;
    unsigned calls = 0;
    bool valid = true;
    /** 只允许访问唯一条目
    @param [in] key 访问的键
    @param [in] value 借用的值
    */
    const auto count = [&](const int& key, const int& value)
    {
        ++calls;
        valid = valid && key == 7 && value == 11;
    };
    /** 检查无保护记录时的几种只读入口
    @param [in] expected 维护调用应返回的状态
    @return 未触发回调且未导出元素时为真
    */
    const auto unavailable = [&](LockFreeMapStatus expected) -> bool
    {
        size_t released = 1;
        return map.forEach(count) == 0 && calls == 0 && map.keys().empty() && map.values().empty() &&
            map.toVector().empty() && map.lockFreeMapMaintain(64, released) == expected && !released;
    };
    if (!unavailable(LOCK_FREE_MAP_INVALID) || config.setOperationRecordLimit(1) != LOCK_FREE_MAP_OK ||
        map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || map.forEach(count) != 0 || calls ||
        !map.set(7, 11))
    {
        return false;
    }
    unsigned visits = 0;
    /** 唯一记录由本次访问占用
    @param [in] borrowed 被保护的值
    */
    const auto sole = [&](const int& borrowed)
    {
        ++visits;
        valid = valid && borrowed == 11 && unavailable(LOCK_FREE_MAP_RECORD_LIMIT);
    };
    if (map.lockFreeMapVisit(7, sole) != LOCK_FREE_MAP_OK || visits != 1 || !valid ||
        map.forEach(count) != 1 || calls != 1 || !valid ||
        map.keys() != std::vector<int>(1, 7) || map.values() != std::vector<int>(1, 11) ||
        map.toVector() != std::vector<std::pair<int, int>>(1, std::make_pair(7, 11)))
    {
        return false;
    }
    map.clearAndFreeMemory();
    if (config.setOperationRecordLimit(2) != LOCK_FREE_MAP_OK ||
        config.values.setCapacity(2, 2) != LOCK_FREE_MAP_OK ||
        map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.set(7, 11))
    {
        return false;
    }
    /** 可领取第二条保护记录，但旧借用使剩余值槽无法回收
    @param [in] borrowed 第一个版本的值
    */
    const auto pinned = [&](const int& borrowed)
    {
        ++visits;
        valid = valid && map.set(7, 22) && map.trySet(7, 33, true, true) == LOCK_FREE_MAP_CAPACITY &&
            map.value(7) == 22 && borrowed == 11;
    };
    return map.lockFreeMapVisit(7, pinned) == LOCK_FREE_MAP_OK && visits == 2 && valid &&
        map.lockFreeMapStats().activeOperations == 0 && map.value(7) == 22 &&
        map.trySet(7, 33) == LOCK_FREE_MAP_COMMITTED && map.value(7) == 33;
}

/** 检查非空重配置、读取失败、短暂更高优先级和中途遍历异常
@return 原表及凭据仍有效、提取生效、遍历仅返回成功前缀时为真
*/
static bool CheckPublicBoundaries()
{
    LockFreeMap<int, int> map;
    LockFreeMapConfig config;
    int key = -1, value = -1;
    LockFreeMapToken token;
    size_t released = 1;
    LockFreeMap<int, int, std::less<int>, 7> custom;
    if (map.maxLevel() != 16 || custom.maxLevel() != 7 || map.count() != 0 || map.size() != 0 ||
        map.first(key, value) || map.last(key, value) ||
        map.lockFreeMapLast(key, value, token) != LOCK_FREE_MAP_NOT_FOUND ||
        map.lockFreeMapMaintain(0, released) != LOCK_FREE_MAP_OK || released != 0)
    {
        return false;
    }
    if (!map.set(1, 11) || map.lockFreeMapLast(key, value, token) != LOCK_FREE_MAP_OK ||
        key != 1 || value != 11 || !token.m_identity || token.m_version == 0)
    {
        return false;
    }
    key = value = -1;
    if (map.count() != 1 || map.size() != 1 || !map.first(key, value) || key != 1 || value != 11)
    {
        return false;
    }
    key = value = -1;
    if (!map.last(key, value) || key != 1 || value != 11)
    {
        return false;
    }
    const LockFreeMapToken copy = token;
    const LockFreeMapStats before = map.lockFreeMapStats();
    if (config.nodes.setCapacity(1, 1) != LOCK_FREE_MAP_OK || map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_INVALID)
    {
        return false;
    }
    const LockFreeMapStats after = map.lockFreeMapStats();
    if (after.nodes.capacity != before.nodes.capacity || after.values.capacity != before.values.capacity ||
        map.value(1) != 11 || map.lockFreeMapGet(2, value, token) != LOCK_FREE_MAP_NOT_FOUND ||
        copy.m_identity != token.m_identity || copy.m_version != token.m_version ||
        !map.set(2, 22) || !map.remove(2))
    {
        return false;
    }
    key = -1;
    value = -1;
    if (map.lockFreeMapExtractLast(token, key, value) != LOCK_FREE_MAP_COMMITTED || key != 1 ||
        value != 11 || !map.empty())
    {
        return false;
    }
    const int order[] = { 3, 1, 4, 2 };
    for (int position = 0; position < 4; ++position)
    {
        const int index = order[position];
        if (!map.set(index, index * 11))
        {
            return false;
        }
    }
    int firstKey = -1, firstValue = -1, lastKey = -1, lastValue = -1;
    if (map.count() != 4 || map.size() != 4 || !map.first(firstKey, firstValue) || firstKey != 1 || firstValue != 11 ||
        !map.last(lastKey, lastValue) || lastKey != 4 || lastValue != 44)
    {
        return false;
    }
    int calls = 0;
    bool ordered = true;
    /** 在第三项抛出受控异常，之前的两项应进入完成计数
    @param [in] current 当前借用的键
    @param [in] data 当前借用的值
    */
    const size_t completed = map.forEach([&](const int& current, const int& data)
    {
        ++calls;
        ordered = ordered && current == calls && data == calls * 11;
        if (calls == 3)
        {
            throw 3;
        }
    });
    if (completed != 2 || calls != 3 || !ordered || map.size() != 4 || map.lockFreeMapStats().activeOperations != 0 ||
        map.lockFreeMapGet(2, value, token) != LOCK_FREE_MAP_OK || value != 22 ||
        !token.m_identity || token.m_version == 0 || map.tryEraseIf(2, token) != LOCK_FREE_MAP_COMMITTED ||
        map.contains(2) || map.size() != 3 || !map.insert(2, 25) || map.tryEraseIf(2, token) != LOCK_FREE_MAP_CONFLICT)
    {
        return false;
    }
    return map.count() == 4 && map.value(2) == 25;
}

/** 进程缓存淘汰和有序桶退役的接口编译及执行样例
@return 样例执行通过时返回零
*/
int LockFreeMapCompileExamples()
{
    // 每个目标编译完全相同的 C++ 接口合同
    // 不得替换为 Wasm 专用 C 句柄或包装接口
    typedef LockFreeMap<int, int> Map;
    typedef LockFreeMapStatus (Map::*Configure)(const LockFreeMapConfig&);
    typedef LockFreeMapStatus (Map::*Get)(const int&, int&, LockFreeMapToken&) const;
    typedef void (*Borrow)(const int&);
    typedef LockFreeMapStatus (Map::*Visit)(const int&, const Borrow&) const;
    typedef LockFreeMapStatus (Map::*GetOrInsert)(const int&, const int&, int&, LockFreeMapToken&);
    typedef LockFreeMapStatus (Map::*Update)(const int&, const LockFreeMapToken&, const int&);
    typedef LockFreeMapStatus (Map::*Erase)(const int&, const LockFreeMapToken&);
    typedef LockFreeMapStatus (Map::*Extract)(const int&, int&);
    typedef LockFreeMapStatus (Map::*Last)(int&, int&, LockFreeMapToken&) const;
    typedef LockFreeMapStatus (Map::*ExtractLast)(const LockFreeMapToken&, int&, int&);
    typedef LockFreeMapStatus (Map::*Set)(const int&, const int&);
    typedef LockFreeMapStatus (Map::*Maintain)(size_t, size_t&);
    typedef LockFreeMapStats (Map::*Stats)() const;
    typedef bool (Map::*Atomics)() const;
    static_assert(std::is_same<decltype(&Map::lockFreeMapConfigure), Configure>::value, "common configure signature");
    static_assert(std::is_same<decltype(&Map::lockFreeMapGet), Get>::value, "common get signature");
    static_assert(std::is_same<decltype(static_cast<Visit>(&Map::lockFreeMapVisit<Borrow>)), Visit>::value, "common borrowed visit signature");
    static_assert(std::is_same<decltype(&Map::lockFreeMapGetOrInsert), GetOrInsert>::value, "common get-or-insert signature");
    static_assert(std::is_same<decltype(&Map::lockFreeMapUpdate), Update>::value, "common update signature");
    static_assert(std::is_same<decltype(&Map::lockFreeMapErase), Erase>::value, "common erase signature");
    static_assert(std::is_same<decltype(&Map::lockFreeMapExtract), Extract>::value, "common extract signature");
    static_assert(std::is_same<decltype(&Map::lockFreeMapLast), Last>::value, "common last signature");
    static_assert(std::is_same<decltype(&Map::lockFreeMapExtractLast), ExtractLast>::value, "common conditional maximum signature");
    static_assert(std::is_same<decltype(&Map::lockFreeMapSet), Set>::value, "common set signature");
    static_assert(std::is_same<decltype(&Map::lockFreeMapMaintain), Maintain>::value, "common maintain signature");
    static_assert(std::is_same<decltype(&Map::lockFreeMapStats), Stats>::value, "common stats signature");
    static_assert(std::is_same<decltype(&Map::lockFreeMapAtomicsSupported), Atomics>::value, "common atomic capability signature");
    typedef bool (Map::*LegacyWrite)(const int&, const int&);
    typedef bool (Map::*LegacyErase)(const int&);
    typedef bool (Map::*LegacyRead)(const int&, int&) const;
    typedef bool (Map::*Contains)(const int&) const;
    typedef bool (Map::*Edge)(int&, int&) const;
    typedef bool (Map::*Bound)(const int&, int&, int&) const;
    typedef size_t (Map::*CountKey)(const int&) const;
    typedef size_t (Map::*Count)() const;
    typedef void (Map::*Clear)();
    typedef int (Map::*Value)(const int&, const int&) const;
    typedef std::vector<int> (Map::*Vector)() const;
    typedef std::vector<std::pair<int, int>> (Map::*Pairs)() const;
    typedef void (*Callback)(const int&, const int&);
    typedef size_t (Map::*ForEach)(Callback) const;
    static_assert(std::is_same<decltype(&Map::set), LegacyWrite>::value, "common legacy set");
    static_assert(std::is_same<decltype(&Map::insert), LegacyWrite>::value, "common legacy insert");
    static_assert(std::is_same<decltype(&Map::erase), LegacyErase>::value, "common legacy erase");
    static_assert(std::is_same<decltype(&Map::remove), LegacyErase>::value, "common legacy remove");
    static_assert(std::is_same<decltype(&Map::get), LegacyRead>::value, "common legacy get");
    static_assert(std::is_same<decltype(&Map::contains), Contains>::value, "common contains");
    static_assert(std::is_same<decltype(&Map::first), Edge>::value, "common first");
    static_assert(std::is_same<decltype(&Map::last), Edge>::value, "common legacy last");
    static_assert(std::is_same<decltype(&Map::lowerBound), Bound>::value, "common lower bound");
    static_assert(std::is_same<decltype(&Map::upperBound), Bound>::value, "common upper bound");
    static_assert(std::is_same<decltype(static_cast<CountKey>(&Map::count)), CountKey>::value, "common key count");
    static_assert(std::is_same<decltype(static_cast<Count>(&Map::count)), Count>::value, "common count");
    static_assert(std::is_same<decltype(&Map::size), Count>::value, "common size");
    static_assert(std::is_same<decltype(&Map::maxLevel), Count>::value, "common maxLevel");
    static_assert(std::is_same<decltype(&Map::retainedNodeCount), Count>::value, "common retained keys");
    static_assert(std::is_same<decltype(&Map::retainedValueCount), Count>::value, "common retained values");
    static_assert(std::is_same<decltype(&Map::empty), Atomics>::value, "common empty");
    static_assert(std::is_same<decltype(&Map::clear), Clear>::value, "common clear");
    static_assert(std::is_same<decltype(&Map::clearAndFreeMemory), Clear>::value, "common free");
    static_assert(std::is_same<decltype(&Map::value), Value>::value, "common value");
    static_assert(std::is_same<decltype(&Map::keys), Vector>::value, "common keys");
    static_assert(std::is_same<decltype(&Map::values), Vector>::value, "common values");
    static_assert(std::is_same<decltype(&Map::toVector), Pairs>::value, "common pairs");
    static_assert(std::is_same<decltype(static_cast<ForEach>(&Map::forEach<Callback>)), ForEach>::value, "common traversal");
    static_assert(std::is_same<decltype(&Map::operator[]), MapValueProxy<int, int, std::less<int>, 16> (Map::*)(const int&)>::value,
        "common subscript proxy");

    if (!CheckProxyOperations() || !CheckProxyConstructionFailure() || !CheckPublicBoundaries() || !CheckBorrowLimits())
    {
        return 11;
    }
    LockFreeMap<int, std::shared_ptr<int>> cache;
    LockFreeMapConfig config;
    config.nodes.maximumCapacity = 1024;
    config.values.maximumCapacity = 2048;
    /** 演示固定增量的节点池扩容策略
    @note 第1个未命名参数是同步借用输入，本回调不使用其内容
    @return 返回期望新增32个槽
    */
    config.nodes.grow = [](const LockFreeMapGrowContext&) -> size_t
    {
        return 32;
    };
    /** 演示按当前容量计算值池增量
    @param [in] context 借用的扩缩容观察上下文，不代表容量预留
    @return 返回当前容量的一半加一，单位为槽
    */
    config.values.grow = [](const LockFreeMapGrowContext& context) -> size_t
    {
        return context.currentCapacity / 2 + 1;
    };
    if (cache.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK)
    {
        return 1;
    }
    std::shared_ptr<int> candidate(new int(7));
    std::shared_ptr<int> channel;
    LockFreeMapToken identity;
    LockFreeMapStatus status = cache.lockFreeMapGetOrInsert(123, candidate, channel, identity);
    if (status != LOCK_FREE_MAP_COMMITTED || channel != candidate || !identity.m_identity || identity.m_version == 0)
    {
        return 2;
    }
    const long references = candidate.use_count();
    unsigned visits = 0;
    bool borrowedValid = false;
    // 借用不增加载荷 shared_ptr 的拥有计数，七端均直接使用同一模板接口
    /** 验证借用对象、载荷及共享引用计数，记录调用次数
    @param [in] borrowed 本次输入值；引用仅在当前回调期间借用，不向外保存
    */
    status = cache.lockFreeMapVisit(123, [&candidate, &visits, &borrowedValid, references](const std::shared_ptr<int>& borrowed)
    {
        ++visits;
        borrowedValid = borrowed.get() == candidate.get() && borrowed.use_count() == references && *borrowed == 7;
    });
    if (status != LOCK_FREE_MAP_OK || visits != 1 || !borrowedValid)
    {
        return 6;
    }

    Map borrowedMap;
    if (!borrowedMap.set(5, 7))
    {
        return 7;
    }
    visits = 0;
    borrowedValid = false;
    // 回调重入清空和重插后，当前借用仍指向原来的不可变版本
    /** 在借用回调中重入清空及维护，检查原借用值仍存活
    @param [in] borrowed 本次输入值；引用仅在当前回调期间借用，不向外保存
    */
    status = borrowedMap.lockFreeMapVisit(5, [&borrowedMap, &visits, &borrowedValid](const int& borrowed)
    {
        ++visits;
        borrowedMap.clear();
        size_t released = 0;
        borrowedValid = borrowedMap.lockFreeMapMaintain(8, released) == LOCK_FREE_MAP_OK &&
            borrowedMap.set(5, 9) && borrowed == 7;
    });
    if (status != LOCK_FREE_MAP_OK || visits != 1 || !borrowedValid)
    {
        return 8;
    }
    // 找不到键不得执行回调；用户回调异常由接口转为状态，保护记录必须归还
    visits = 0;
    /** 记录一次回调后抛受控异常，验证接口的异常隔离
    @note 第1个未命名参数是同步借用输入，本回调不使用其内容
    */
    const auto throwing = [&visits](const int&)
    {
        ++visits;
        throw 7;
    };
    if (borrowedMap.lockFreeMapVisit(6, throwing) != LOCK_FREE_MAP_NOT_FOUND || visits != 0 ||
        borrowedMap.lockFreeMapVisit(5, throwing) != LOCK_FREE_MAP_USER_EXCEPTION || visits != 1)
    {
        return 9;
    }
    int borrowedValue = 0;
    if (!borrowedMap.get(5, borrowedValue) || borrowedValue != 9)
    {
        return 10;
    }
    // 退役缓存引用不能关闭正在使用的通道
    status = cache.lockFreeMapErase(123, identity);
    if (status != LOCK_FREE_MAP_COMMITTED || !channel || *channel != 7)
    {
        return 3;
    }

    LockFreeMap<int, std::shared_ptr<int>> priorities;
    const std::shared_ptr<int> lower = channel;
    const std::shared_ptr<int> higher = std::make_shared<int>(21);
    if (!priorities.set(1, lower) || !priorities.set(2, higher) || priorities.size() != 2)
    {
        return 4;
    }
    int priority = 0;
    LockFreeMapToken selection;
    if (priorities.lockFreeMapLast(priority, channel, selection) != LOCK_FREE_MAP_OK || priority != 2 || channel != higher)
    {
        return 4;
    }
    // 桶退役前须独立关闭准入并等待在途生产者结束
    // 移除索引并不同时原子选中桶内的某个任务
    priority = 0;
    channel.reset();
    status = priorities.lockFreeMapExtractLast(selection, priority, channel);
    return status == LOCK_FREE_MAP_COMMITTED && priority == 2 && channel == higher && priorities.size() == 1 &&
        !priorities.contains(2) && priorities.get(1, channel) && channel == lower ? 0 : 5;
}