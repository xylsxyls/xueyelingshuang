#ifndef LOCK_FREE_MAP_IMPLEMENTATION_INL
#define LOCK_FREE_MAP_IMPLEMENTATION_INL

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMap<K, V, Less, Levels>::LockFreeMap() :
LockFreeMap(true)
{

}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMap<K, V, Less, Levels>::LockFreeMap(bool initializeImmediately) :
m_store(nullptr),
m_initialStatus(LOCK_FREE_MAP_INVALID)
{
    static_assert(Levels > 0, "LockFreeMap MaxLevel must be positive");
    // 比较器内嵌在普通 C++11 new 分配的存储中，过度对齐会使整块存储失去对齐保证。
    static_assert(std::alignment_of<Less>::value <= std::alignment_of<std::max_align_t>::value,
        "LockFreeMap comparator requires unsupported extended alignment");
    try
    {
        if (initializeImmediately)
        {
            m_initialStatus = lockFreeMapConfigure(LockFreeMapConfig());
        }
    }
    catch (const std::bad_alloc&)
    {
        m_initialStatus = LOCK_FREE_MAP_ALLOCATION_FAILURE;
    }
    catch (...)
    {
        m_initialStatus = LOCK_FREE_MAP_USER_EXCEPTION;
    }
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMap<K, V, Less, Levels>::~LockFreeMap()
{
    delete m_store;
}

template <typename K, typename V, typename Less, size_t Levels>
bool LockFreeMap<K, V, Less, Levels>::lockFreeMapAtomicsSupported() const
{
    // 单独核对各实例化指针类型，不能只凭指针宽度推断目标提供无锁实现。
    std::atomic<void*> pointer(nullptr);
    std::atomic<LockFreeMapIndex<K, V>*> root(nullptr);
    std::atomic<LockFreeMapPoolSlot<V>*> value(nullptr);
    std::atomic<LockFreeMapPoolBlock<LockFreeMapKey<K, V>>*> nodes(nullptr);
    std::atomic<LockFreeMapPoolBlock<V>*> values(nullptr);
    std::atomic<size_t> size(0);
    std::atomic<uint64_t> wide(0);
    std::atomic<uint32_t> word(0);
    return pointer.is_lock_free() && root.is_lock_free() && value.is_lock_free() && nodes.is_lock_free() &&
        values.is_lock_free() && size.is_lock_free() && wide.is_lock_free() && word.is_lock_free();
}

template <typename K, typename V, typename Less, size_t Levels>
bool LockFreeMap<K, V, Less, Levels>::lockFreeMapCanAdd(size_t additional) const
{
    const size_t current = size();
    if (!m_store || additional > (std::numeric_limits<size_t>::max)() - current)
    {
        return false;
    }
    const size_t required = current + additional;
    return required <= m_store->m_entryLimit && m_store->m_nodes.canReachCapacity(required) &&
        m_store->m_values.canReachCapacity(required);
}

template <typename K, typename V, typename Less, size_t Levels>
bool LockFreeMap<K, V, Less, Levels>::lockFreeMapValidConfig(const LockFreeMapConfig& config)
{
    const size_t limit = (std::numeric_limits<size_t>::max)();
    return LockFreeMapPool<LockFreeMapKey<K, V>>::valid(config.nodes) && LockFreeMapPool<V>::valid(config.values) &&
        config.operationRecordLimit != 0 && config.maintenanceBudget != 0 && config.maintenanceInterval != 0 &&
        config.capacitySleepMilliseconds > 0 &&
        config.operationRecordLimit <= (limit / sizeof(LockFreeMapIndex<K, V>) - 4) / 4 &&
        config.operationRecordLimit <= limit / sizeof(LockFreeMapHazardRecord) &&
        config.operationRecordLimit <= limit / 16;
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::lockFreeMapConfigure(const LockFreeMapConfig& config)
{
    if (!lockFreeMapAtomicsSupported())
    {
        return LOCK_FREE_MAP_UNSUPPORTED;
    }
    if (!lockFreeMapValidConfig(config))
    {
        return LOCK_FREE_MAP_INVALID;
    }
    if (m_store != nullptr && (count() != 0 || m_store->m_domain.active() != 0))
    {
        return LOCK_FREE_MAP_INVALID;
    }
    LockFreeMapIndexStore<K, V, Less>* replacement = nullptr;
    LockFreeMapStatus status = LOCK_FREE_MAP_OK;
    try
    {
        replacement = new (std::nothrow) LockFreeMapIndexStore<K, V, Less>(config);
        status = replacement == nullptr || !replacement->m_identity || replacement->m_indexCount == 0 ||
            replacement->m_domain.bytes() == 0 ? LOCK_FREE_MAP_ALLOCATION_FAILURE : replacement->m_nodes.initialize();
        if (status == LOCK_FREE_MAP_OK)
        {
            status = replacement->m_values.initialize();
        }
    }
    catch (const std::bad_alloc&)
    {
        status = LOCK_FREE_MAP_ALLOCATION_FAILURE;
    }
    catch (...)
    {
        status = LOCK_FREE_MAP_USER_EXCEPTION;
    }
    if (status != LOCK_FREE_MAP_OK)
    {
        delete replacement;
        return status;
    }
    delete m_store;
    m_store = replacement;
    m_initialStatus = LOCK_FREE_MAP_OK;
    return LOCK_FREE_MAP_OK;
}

template <typename K, typename V, typename Less, size_t Levels>
template <typename T>
void LockFreeMap<K, V, Less, Levels>::copyOutput(T* output, const T& input, std::true_type)
{
    *output = input;
}

template <typename K, typename V, typename Less, size_t Levels>
template <typename T>
void LockFreeMap<K, V, Less, Levels>::copyOutput(T*, const T&, std::false_type)
{

}

template <typename K, typename V, typename Less, size_t Levels>
template <uint32_t Mode, uint32_t Outputs>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::read(const K* key, K* outputKey, V* outputValue,
    LockFreeMapToken* outputToken) const
#ifdef __EMSCRIPTEN__
noexcept try
#endif
{
    // 配置和析构要求外部静止；当前调用复用固定存储地址，避免跨辅助调用重复加载。
    LockFreeMapIndexStore<K, V, Less>* const store = m_store;
    if (store == nullptr)
    {
        return m_initialStatus;
    }
    // 领取与首次源发布合并，protect 仍完成登记后的根验证
    LockFreeMapGuard guard(store->m_domain, store->m_root);
    if (guard.m_record == nullptr)
    {
        return LOCK_FREE_MAP_RECORD_LIMIT;
    }
    try
    {
        for (;;)
        {
            LockFreeMapIndex<K, V>* root = store->protect(guard);
            // 指定键由 find 同时确认存在及位置；只有边界查询需要另取可见计数。
            const size_t visibleCount = Mode == 0 || root == nullptr ? 0 : root->count();
            if (Mode != 0 && visibleCount == 0)
            {
                return LOCK_FREE_MAP_NOT_FOUND;
            }
            LockFreeMapPoolSlot<LockFreeMapKey<K, V>>* node = nullptr;
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
            if (Mode == 0)
            {
                node = store->findKey(root, *key, guard.m_record);
                if (node == nullptr)
                {
                    return LOCK_FREE_MAP_NOT_FOUND;
                }
            }
            else
#endif
            {
                size_t position = 0;
                bool found = false;
                if (Mode == 2)
                {
                    position = visibleCount - 1;
                }
                else if (Mode != 1)
                {
                    position = store->find(root, *key, found, guard.m_record);
                    if (Mode == 0 && !found)
                    {
                        return LOCK_FREE_MAP_NOT_FOUND;
                    }
                    if (Mode == 4 && found)
                    {
                        ++position;
                    }
                }
                if (Mode != 0 && position >= visibleCount)
                {
                    return LOCK_FREE_MAP_NOT_FOUND;
                }
                node = root->entry(position).m_key;
            }
            LockFreeMapPoolSlot<V>* current = (Outputs & 2) != 0 || (Outputs & 4) != 0 ?
                store->protectValue(node, guard) : node->value().m_value.load();
            // 指定键查询持有该键的旧索引及值保护，可在与删除重叠的区间内完成观察
            // 不相关键改变集合不应迫使它重来；边界查询仍须验证整个集合
            if (Mode == 0 && current == nullptr)
            {
                return LOCK_FREE_MAP_NOT_FOUND;
            }
            if (Mode != 0 && (current == nullptr || root != store->m_root.load()))
            {
                // 放弃本轮观察；下一轮比较器可能长时间停留，不能继续占用旧版本。
                guard.m_record->m_pointer[1].m_value.store(nullptr, std::memory_order_release);
                guard.conflict();
                continue;
            }
            if ((Outputs & 1) != 0)
            {
                copyOutput(outputKey, node->value().m_key, std::integral_constant<bool, (Outputs & 1) != 0>());
            }
            if ((Outputs & 2) != 0)
            {
                copyOutput(outputValue, current->value(), std::integral_constant<bool, (Outputs & 2) != 0>());
            }
            if ((Outputs & 4) != 0)
            {
                outputToken->m_identity = store->m_identity;
                outputToken->m_version = current->m_version;
            }
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
            if ((Outputs & 6) != 0)
            {
                // 有值或版本输出时已发布值保护；所有输出完成后统一归还，不提前开放记录。
                guard.finishRead();
            }
#endif
            return LOCK_FREE_MAP_OK;
        }
    }
    catch (...)
    {
        return LOCK_FREE_MAP_USER_EXCEPTION;
    }
}

#ifdef __EMSCRIPTEN__
catch (...)
{
    return LOCK_FREE_MAP_USER_EXCEPTION;
}

#endif

template <typename K, typename V, typename Less, size_t Levels>
template <typename Function>
bool LockFreeMap<K, V, Less, Levels>::nullCallback(const Function& function, std::true_type)
{
    return function == nullptr;
}

template <typename K, typename V, typename Less, size_t Levels>
template <typename Function>
bool LockFreeMap<K, V, Less, Levels>::nullCallback(const Function&, std::false_type)
{
    return false;
}

template <typename K, typename V, typename Less, size_t Levels>
template <typename FunctionType>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::lockFreeMapVisit(const K& key, const FunctionType& function) const
{
    // 配置和析构要求外部静止；当前调用复用固定存储地址，避免跨辅助调用重复加载。
    LockFreeMapIndexStore<K, V, Less>* const store = m_store;
    if (store == nullptr)
    {
        return m_initialStatus;
    }
    LockFreeMapGuard guard(store->m_domain, store->m_root);
    if (guard.m_record == nullptr)
    {
        return LOCK_FREE_MAP_RECORD_LIMIT;
    }
    try
    {
        LockFreeMapIndex<K, V>* root = store->protect(guard);
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
        auto* node = store->findKey(root, key, guard.m_record);
        if (node == nullptr)
        {
            return LOCK_FREE_MAP_NOT_FOUND;
        }
#else
        bool found = false;
        const size_t position = store->find(root, key, found, guard.m_record);
        if (!found)
        {
            return LOCK_FREE_MAP_NOT_FOUND;
        }
        LockFreeMapPoolSlot<LockFreeMapKey<K, V>>* node = root->entry(position).m_key;
#endif
        LockFreeMapPoolSlot<V>* current = store->protectValue(node, guard);
        if (current == nullptr)
        {
            return LOCK_FREE_MAP_NOT_FOUND;
        }
        // 比较器可重入，紧邻实际调用检查指针，防止查找期间指针被置空。
        if (nullCallback(function, std::is_pointer<FunctionType>()))
        {
            return LOCK_FREE_MAP_INVALID;
        }
        // 所有重试发生在回调之前；回调一旦开始就不能因并发更新再次执行
        function(static_cast<const V&>(current->value()));
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
        guard.finishRead();
#endif
        return LOCK_FREE_MAP_OK;
    }
    catch (...)
    {
        return LOCK_FREE_MAP_USER_EXCEPTION;
    }
}

template <typename K, typename V, typename Less, size_t Levels>
template <uint32_t Mode, bool RetryContention, uint32_t Outputs>
#if defined(__EMSCRIPTEN__) && defined(__clang__) && defined(__OPTIMIZE__)
// 内部重试仍复用原有异常捕获，避免增加热路径的异常调用边界
__attribute__((always_inline)) inline
#endif
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::write(const K* key, const V* value,
    uint64_t expectedVersion, K* outputKey, V* outputValue, LockFreeMapToken* outputToken,
    LockFreeMapSavedInput<K>* savedKey, LockFreeMapSavedInput<V>* savedValue)
#ifdef __EMSCRIPTEN__
noexcept try
#endif
{
    if (m_store == nullptr)
    {
        return m_initialStatus;
    }
    LockFreeMapIndexStore<K, V, Less>* const store = m_store;
    // 维护期间根已变化时，下一次重新保护后跳过一次重复维护
    bool maintainedBeforeRetry = false;
    // 每轮持有独立守卫；内部竞争直接重试，候选及保护记录先在本轮归还
    // 条件操作始终使用原凭据，不将版本失效转成无条件写入
    for (;;)
    {
        // 领取与首次源发布合并，protect 仍完成登记后的根验证
        LockFreeMapGuard guard(store->m_domain, store->m_root);
        if (guard.m_record == nullptr)
        {
            return LOCK_FREE_MAP_RECORD_LIMIT;
        }
        LockFreeMapIndex<K, V>* root = store->protect(guard);
        const size_t count = root == nullptr ? 0 : root->count();
        // 到期操作若因重复键、旧凭据等提前返回，下一次写入仍须承担维护。先比较避免最大间隔回绕。
        const bool maintenanceDue = guard.m_record->m_maintenanceTick == store->m_maintenanceInterval - 1;
        if (!maintenanceDue)
        {
            ++guard.m_record->m_maintenanceTick;
        }
        LockFreeMapPoolSlot<LockFreeMapKey<K, V>>* ownedKey = nullptr;
        LockFreeMapPoolSlot<V>* ownedValue = nullptr;
        LockFreeMapStatus status = LOCK_FREE_MAP_OK;
        uint64_t version = 0;
        try
        {
            bool found = false;
            size_t position = 0;
            if (Mode == 5)
            {
                found = count != 0;
                position = found ? count - 1 : 0;
            }
            else
            {
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
                if (std::is_integral<K>::value && std::is_same<Less, std::less<K>>::value && count == 1)
                {
                    // 单项逻辑视图直接核对真实键；entry仍处理省略项及未合并的覆盖项。
                    // 根保护覆盖键的生命期，不把历史位置提示作为排序或存在性的依据。
                    const K& candidate = root->entry(0).m_key->value().m_key;
                    const Less& less = store->m_less;
                    position = less(candidate, *key) ? 1 : 0;
                    found = position == 0 && !less(*key, candidate);
                }
                else
                {
                    // 多记录且默认整数排序时尝试小步长预测；其他场景保持通用查找。
                    position = Mode == 0 && std::is_integral<K>::value && std::is_same<Less, std::less<K>>::value &&
                        count > 1 && store->m_domain.multipleRecords() ?
                        store->findForWrite(root, *key, found, guard.m_record) :
                        store->find(root, *key, found, guard.m_record);
                }
#else
                position = store->find(root, *key, found, guard.m_record);
#endif
            }
            const bool deleting = Mode == 2 || Mode == 4 || Mode == 5;
            const bool logicalOnly = Mode == 2 && (Outputs & 2) == 0 && !store->m_boundedValues;
            // 无输出的逻辑删除只提交键集合；根 CAS 会验证存在性，不需要读取目标值缓存行
            LockFreeMapPoolSlot<LockFreeMapKey<K, V>>* node = found && !logicalOnly ? root->entry(position).m_key : nullptr;
            LockFreeMapPoolSlot<V>* previous = nullptr;
            if (found && !logicalOnly && Mode != 0)
            {
                // 条件操作及输出复制必须保护旧版本；无输出插入仅观察入口是否关闭，不解引用旧值。
                previous = Mode == 1 && Outputs == 0 ? node->value().m_value.load() : store->protectValue(node, guard);
                if (previous == nullptr)
                {
                    guard.conflict(true);
                    if (!RetryContention)
                    {
                        return LOCK_FREE_MAP_BUSY;
                    }
                    continue;
                }
            }
            if (Mode >= 3 && (!found || previous->m_version != expectedVersion))
            {
                store->m_domain.conditionalMiss(*guard.m_record);
                return LOCK_FREE_MAP_CONFLICT;
            }
            if (Mode >= 2 && !found)
            {
                return LOCK_FREE_MAP_NOT_FOUND;
            }
            if (Mode == 1 && found)
            {
                if (root != store->m_root.load())
                {
                    guard.conflict(true);
                    if (!RetryContention)
                    {
                        return LOCK_FREE_MAP_BUSY;
                    }
                    continue;
                }
                if ((Outputs & 2) != 0)
                {
                    copyOutput(outputValue, previous->value(), std::integral_constant<bool, (Outputs & 2) != 0>());
                }
                if ((Outputs & 4) != 0)
                {
                    outputToken->m_identity = store->m_identity;
                    outputToken->m_version = previous->m_version;
                }
                return LOCK_FREE_MAP_EXISTS;
            }
            // 结构写入先回收旧索引，再判断满池是否需要扩容
            // 已有键覆盖只按固定操作次数分摊策略维护
            const bool maintenanceNeeded = maintenanceDue || ((!found || deleting) && store->m_domain.multipleRecords()) ||
                (!found && (root == nullptr || store->m_boundedPools));
            if (maintainedBeforeRetry)
            {
                // 上一轮回调改变了根，旧保护刚刚解除。先归还旧索引持有的槽，
                // 再尝试申请或询问增长策略；不要在此重复调用缩容回调。
                maintainedBeforeRetry = false;
                store->collectForWrite(count, guard.m_record);
            }
            else if (maintenanceNeeded)
            {
                if (maintenanceDue)
                {
                    guard.m_record->m_maintenanceTick = 0;
                }
                store->collectForWrite(count, guard.m_record);
                size_t released = 0;
                // 自动维护保留已析构的有界槽缓存；容量压力和显式维护才归还空闲缓存，退役对象仍照常回收。
                store->m_nodes.maintain(store->m_maintenanceBudget, released, false);
                store->m_values.maintain(store->m_maintenanceBudget, released, false);
                if (root != store->m_root.load())
                {
                    // 回收可能较慢，不能让旧快照继续构造必败候选；守卫先清理旧借用
                    // 仅紧接的一次尝试跳过重复维护，之后的竞争仍保留原回收频率
                    maintainedBeforeRetry = true;
                    guard.conflict(true);
                    if (!RetryContention)
                    {
                        return LOCK_FREE_MAP_BUSY;
                    }
                    continue;
                }
            }
            if ((Mode == 1 || Mode == 2) && (Outputs & 2) != 0)
            {
                // 输出可能通过自己管理的存储改写甚至释放传入的引用，地址区间无法识别这种关系。
                // 插入位置、发布的键和值、后续冲突或容量重试必须始终使用同一份输入。
                if (root != store->m_root.load())
                {
                    guard.conflict(true);
                    if (!RetryContention)
                    {
                        return LOCK_FREE_MAP_BUSY;
                    }
                    continue;
                }
                key = savedKey->save(*key);
                if (key == nullptr)
                {
                    return LOCK_FREE_MAP_ALLOCATION_FAILURE;
                }
                if (Mode == 1)
                {
                    value = savedValue->save(*value);
                    if (value == nullptr)
                    {
                        return LOCK_FREE_MAP_ALLOCATION_FAILURE;
                    }
                }
            }
            if (Mode == 5 && (Outputs & 1) != 0)
            {
                copyOutput(outputKey, node->value().m_key, std::integral_constant<bool, (Outputs & 1) != 0>());
            }
            if ((Mode == 1 || Mode == 2 || Mode == 5) && (Outputs & 2) != 0)
            {
                copyOutput(outputValue, deleting ? previous->value() : *value, std::integral_constant<bool, (Outputs & 2) != 0>());
            }
            if (!deleting)
            {
                // 新键同时受索引和两个池限制，覆盖仅需独立的候选值槽。
                // 复核根后再返回容量不足，避免使用重入比较或输出赋值前的旧计数。
                if (found ? (store->m_boundedValues && count >= store->m_values.capacityLimit()) :
                    count >= store->m_entryLimit)
                {
                    if (root == store->m_root.load())
                    {
                        return LOCK_FREE_MAP_CAPACITY;
                    }
                    guard.conflict(true);
                    if (!RetryContention)
                    {
                        return LOCK_FREE_MAP_BUSY;
                    }
                    continue;
                }
                if (!store->nextVersion(version, guard))
                {
                    return LOCK_FREE_MAP_VERSION_EXHAUSTED;
                }
                /** 两池缺槽时先推进受保护索引的回收，不能只等周期维护或到达硬上限
                @return 已归还条目或计划引用时为真
                */
                const auto reclaim = [store, count, &guard]() -> bool
                {
                    return store->collectForWrite(count, guard.m_record);
                };
                ownedValue = store->m_values.emplace(version, guard, status, reclaim, *value);
                if (ownedValue == nullptr)
                {
                    guard.conflict(true);
                    if (status == LOCK_FREE_MAP_CONFLICT)
                    {
                        if (!RetryContention)
                        {
                            return LOCK_FREE_MAP_BUSY;
                        }
                        continue;
                    }
                    return status;
                }
                if (!found)
                {
                    // 候选仍是私有对象，直接构造最终指针，根 CAS 才负责发布
                    ownedKey = store->m_nodes.emplace(0, guard, status, reclaim, *key, store->m_values, ownedValue);
                    if (ownedKey == nullptr)
                    {
                        store->m_values.release(ownedValue);
                        guard.conflict(true);
                        if (status == LOCK_FREE_MAP_CONFLICT)
                        {
                            if (!RetryContention)
                            {
                                return LOCK_FREE_MAP_BUSY;
                            }
                            continue;
                        }
                        return status;
                    }
                    ownedValue = nullptr;
                    // 查找后策略及用户构造代码可能改写外部输入。仅按私有新键复核两侧严格顺序，
                    // 避免按旧位置发布乱序或等价的键。比较异常由外层统一归还私有键及其值。
                    const Less& less = store->m_less;
                    const K& actual = ownedKey->value().m_key;
                    if ((position > 0 && !less(root->entry(position - 1).m_key->value().m_key, actual)) ||
                        (position < count && !less(actual, root->entry(position).m_key->value().m_key)))
                    {
                        store->m_nodes.release(ownedKey);
                        return LOCK_FREE_MAP_INVALID;
                    }
                }
            }
            if (found && !deleting)
            {
                if (Mode == 0)
                {
                    previous = node->value().m_value.load();
                }
                bool committed = false;
#if defined(_MSC_VER) && defined(_M_IX86)
                // MSVC 三十二位的六十四位统计读写会执行原子读改写；按有界批次公布失败数
                uint32_t pendingRetries = 0;
#endif
                // 无条件覆盖在值竞争时复用候选；根变化或键关闭后由外层释放候选并重新查找
                while (previous != nullptr && root == store->m_root.load())
                {
                    if (node->mutableValue().m_value.compare_exchange_strong(previous, ownedValue))
                    {
                        committed = true;
                        break;
                    }
                    if (Mode != 0 || !RetryContention)
                    {
                        guard.m_record->addValueRetries(1);
                        break;
                    }
                    guard.conflict(true);
#if defined(_MSC_VER) && defined(_M_IX86)
                    if (++pendingRetries == 32)
                    {
                        guard.m_record->addValueRetries(pendingRetries);
                        pendingRetries = 0;
                    }
#else
                    const uint64_t retries = guard.m_record->m_valueRetries.load(std::memory_order_relaxed);
                    if (retries != (std::numeric_limits<uint64_t>::max)())
                    {
                        guard.m_record->m_valueRetries.store(retries + 1, std::memory_order_relaxed);
                    }
#endif
                }
#if defined(_MSC_VER) && defined(_M_IX86)
                // 无论提交成功还是因根变化退出，都在结束本次循环前公布余数
                if (pendingRetries != 0)
                {
                    guard.m_record->addValueRetries(pendingRetries);
                }
#endif
                if (committed)
                {
                    ownedValue = nullptr;
                    if (Mode >= 3)
                    {
                        // 成功 CAS 已接管旧值的一份拥有引用；借用结束使用 release 发布此前读取完成
                        guard.m_record->m_pointer[1].m_value.store(nullptr, std::memory_order_release);
                    }
#ifndef __EMSCRIPTEN__
                    // 顺序一致摘除后登记高水位仍为一，没有其他调用提前借用旧值；新登记者只能取得新值。
                    // 历史描述符仍拥有引用时，releaseDetached 自行回到引用计数 CAS 路径。
                    if (!store->m_domain.multipleRecords())
                    {
                        store->m_values.releaseDetached(previous, guard.m_record);
                    }
                    else
#endif
                    {
                        store->m_values.release(previous, guard.m_record);
                    }
                    status = LOCK_FREE_MAP_COMMITTED;
                }
                else
                {
                    status = LOCK_FREE_MAP_CONFLICT;
                }
            }
            else
            {
                LockFreeMapIndex<K, V>* candidate = store->build(root, position, found,
                    ownedKey, deleting ? previous : nullptr, guard, status, logicalOnly);
                if (status == LOCK_FREE_MAP_RECORD_LIMIT)
                {
                    store->collectForWrite(count, guard.m_record);
                    candidate = store->build(root, position, found, ownedKey, deleting ? previous : nullptr, guard, status, logicalOnly);
                }
                if (status == LOCK_FREE_MAP_OK)
                {
                    // build 成功后新键属于候选，即使发布失败也由 discard 归还
                    ownedKey = nullptr;
                    LockFreeMapIndex<K, V>* source = root;
                    if (store->m_root.compare_exchange_strong(root, candidate))
                    {
                        status = !deleting || store->help(candidate) == 2 ? LOCK_FREE_MAP_COMMITTED : LOCK_FREE_MAP_CONFLICT;
                        store->complete(candidate, source, guard);
                    }
                    else
                    {
                        status = LOCK_FREE_MAP_CONFLICT;
                        store->discard(candidate);
                        guard.structuralConflict();
                    }
                    // 只计根发布失败或删除计划实际遇到不同值的冲突。构造和预检不计入。
                    if (status == LOCK_FREE_MAP_CONFLICT)
                    {
                        LockFreeMapPool<V>::increment(store->m_retries);
                    }
                }
            }
            if (Mode == 1 && status == LOCK_FREE_MAP_COMMITTED && (Outputs & 4) != 0)
            {
                outputToken->m_identity = store->m_identity;
                outputToken->m_version = version;
            }
            if (status == LOCK_FREE_MAP_COMMITTED)
            {
                // 候选已转交，辅助保护已在提交分支解除；结束根保护后不再访问记录
                guard.finishWrite();
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
                if (Mode >= 3)
                {
                    // 只响应同类条件操作的竞争提示，普通覆盖及查询没有提交后退避
                    store->m_domain.finishConditional();
                }
#endif
                return LOCK_FREE_MAP_COMMITTED;
            }
            if (status == LOCK_FREE_MAP_CONFLICT || status == LOCK_FREE_MAP_RECORD_LIMIT ||
                status == LOCK_FREE_MAP_RESERVED || status == LOCK_FREE_MAP_CAPACITY)
            {
                guard.conflict(true);
            }
        }
        // 内部申请失败由索引和池单独报告。比较器及输出赋值抛出的异常均属于用户操作。
        catch (...)
        {
            status = LOCK_FREE_MAP_USER_EXCEPTION;
        }
        if (ownedKey != nullptr)
        {
            store->m_nodes.release(ownedKey);
        }
        if (ownedValue != nullptr)
        {
            store->m_values.release(ownedValue);
        }
        if (status != LOCK_FREE_MAP_CONFLICT)
        {
            return status;
        }
        if (!RetryContention)
        {
            return LOCK_FREE_MAP_BUSY;
        }
    }
}

#ifdef __EMSCRIPTEN__
// 完整包住保护记录取得、提交及清理，私有入口才可声明不向调用者抛出
catch (const std::bad_alloc&)
{
    return LOCK_FREE_MAP_ALLOCATION_FAILURE;
}

catch (...)
{
    return LOCK_FREE_MAP_USER_EXCEPTION;
}

#endif

template <typename T>
LockFreeMapSavedInput<T>::LockFreeMapSavedInput() :
m_copy(nullptr)
{

}

template <typename T>
LockFreeMapSavedInput<T>::~LockFreeMapSavedInput()
{
    if (m_copy != nullptr)
    {
        if (sizeof(T) <= 128)
        {
            m_copy->~T();
        }
        else
        {
            ::delete m_copy;
        }
    }
}

template <typename T>
const T* LockFreeMapSavedInput<T>::save(const T& source)
{
    if (m_copy == nullptr)
    {
        void* storage = &m_storage;
        m_copy = sizeof(T) <= 128 ? ::new (storage) T(source) : ::new (std::nothrow) T(source);
    }
    return m_copy;
}

template <typename K, typename V, typename Less, size_t Levels>
template <uint32_t Mode, uint32_t Outputs>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::writeRetry(const K* key, const V* value,
    const LockFreeMapToken* token, K* outputKey, V* outputValue, LockFreeMapToken* outputToken,
    bool retryContention, bool retryCapacity)
{
    // 比较器和输出赋值可重入并改写调用方凭据。身份与版本必须来自入口处的同一次观察。
    uint64_t expectedVersion = 0;
    if (Mode >= 3)
    {
        if (m_store == nullptr)
        {
            return m_initialStatus;
        }
        if (token == nullptr || token->m_identity != m_store->m_identity || token->m_version == 0)
        {
            return LOCK_FREE_MAP_CONFLICT;
        }
        expectedVersion = token->m_version;
    }
    LockFreeMapSavedInput<K> savedKey;
    LockFreeMapSavedInput<V> savedValue;
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    uint32_t capacityRetries = 0;
#endif
    for (;;)
    {
        const bool save = (Mode == 1 || Mode == 2) && (Outputs & 2) != 0;
        if (save && savedKey.m_copy != nullptr)
        {
            key = savedKey.m_copy;
        }
        if (save && savedValue.m_copy != nullptr)
        {
            value = savedValue.m_copy;
        }
        const LockFreeMapStatus status = retryContention ?
            write<Mode, true, Outputs>(key, value, expectedVersion, outputKey, outputValue, outputToken,
                save ? &savedKey : nullptr, save && Mode == 1 ? &savedValue : nullptr) :
            write<Mode, false, Outputs>(key, value, expectedVersion, outputKey, outputValue, outputToken,
                save ? &savedKey : nullptr, save && Mode == 1 ? &savedValue : nullptr);
        if (!retryCapacity || (status != LOCK_FREE_MAP_CAPACITY && status != LOCK_FREE_MAP_RESERVED &&
            status != LOCK_FREE_MAP_RECORD_LIMIT))
        {
            return status;
        }
        // 单线程宿主不能在同步调用期间释放资源，保留真实错误，不伪报系统故障。
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
        return status;
#else
        // 模块共享实例内的记录可识别跨 DLL 重入；命中只拒绝等待，不授予任何所有权。
        if (m_store == nullptr || m_store->m_domain.mayBeHeldByCurrentThread())
        {
            return status;
        }
        if (!LockFreeMapClock::waitCapacity(capacityRetries, m_store->m_capacityFastRetries, m_store->m_capacitySleepMilliseconds))
        {
            return LOCK_FREE_MAP_SYSTEM_ERROR;
        }
#endif
    }
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::trySet(const K& key, const V& value, bool retryContention, bool retryCapacity)
{
    return writeRetry<0>(std::addressof(key), std::addressof(value), nullptr, nullptr, nullptr, nullptr, retryContention, retryCapacity);
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::tryInsert(const K& key, const V& value, bool retryContention, bool retryCapacity)
{
    return writeRetry<1>(std::addressof(key), std::addressof(value), nullptr, nullptr, nullptr, nullptr, retryContention, retryCapacity);
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::tryGetOrInsert(const K& key, const V& candidate, V& value, LockFreeMapToken& token, bool retryContention, bool retryCapacity)
{
    return writeRetry<1, 6>(std::addressof(key), std::addressof(candidate), nullptr, nullptr, std::addressof(value), std::addressof(token), retryContention, retryCapacity);
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::tryUpdate(const K& key, const LockFreeMapToken& token, const V& value, bool retryContention, bool retryCapacity)
{
    return writeRetry<3>(std::addressof(key), std::addressof(value), std::addressof(token), nullptr, nullptr, nullptr, retryContention, retryCapacity);
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::tryErase(const K& key, bool retryContention, bool retryCapacity)
{
    return writeRetry<2>(std::addressof(key), nullptr, nullptr, nullptr, nullptr, nullptr, retryContention, retryCapacity);
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::tryEraseIf(const K& key, const LockFreeMapToken& token, bool retryContention, bool retryCapacity)
{
    return writeRetry<4>(std::addressof(key), nullptr, std::addressof(token), nullptr, nullptr, nullptr, retryContention, retryCapacity);
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::tryExtract(const K& key, V& value, bool retryContention, bool retryCapacity)
{
    return writeRetry<2, 2>(std::addressof(key), nullptr, nullptr, nullptr, std::addressof(value), nullptr, retryContention, retryCapacity);
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::tryExtractLast(const LockFreeMapToken& token, K& key, V& value, bool retryContention, bool retryCapacity)
{
    return writeRetry<5, 3>(nullptr, nullptr, std::addressof(token), std::addressof(key), std::addressof(value), nullptr, retryContention, retryCapacity);
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::lockFreeMapGet(const K& key, V& value, LockFreeMapToken& token) const
{
    return read<0, 6>(std::addressof(key), nullptr, std::addressof(value), std::addressof(token));
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::lockFreeMapGetOrInsert(const K& key, const V& candidate, V& value, LockFreeMapToken& token)
{
    return tryGetOrInsert(key, candidate, value, token, true, false);
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::lockFreeMapUpdate(const K& key, const LockFreeMapToken& token, const V& value)
{
    return tryUpdate(key, token, value, true, false);
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::lockFreeMapErase(const K& key, const LockFreeMapToken& token)
{
    return tryEraseIf(key, token, true, false);
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::lockFreeMapExtract(const K& key, V& value)
{
    return tryExtract(key, value, true, false);
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::lockFreeMapLast(K& key, V& value, LockFreeMapToken& token) const
{
    return read<2, 7>(nullptr, std::addressof(key), std::addressof(value), std::addressof(token));
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::lockFreeMapExtractLast(const LockFreeMapToken& token, K& key, V& value)
{
    return tryExtractLast(token, key, value, true, false);
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::lockFreeMapSet(const K& key, const V& value)
{
    return write<0, true>(std::addressof(key), std::addressof(value), 0, nullptr, nullptr, nullptr);
}

template <typename K, typename V, typename Less, size_t Levels>
bool LockFreeMap<K, V, Less, Levels>::set(const K& key, const V& value)
{
    return lockFreeMapSet(key, value) == LOCK_FREE_MAP_COMMITTED;
}

template <typename K, typename V, typename Less, size_t Levels>
bool LockFreeMap<K, V, Less, Levels>::insert(const K& key, const V& value)
{
    return write<1, true>(std::addressof(key), std::addressof(value), 0, nullptr, nullptr, nullptr) == LOCK_FREE_MAP_COMMITTED;
}

template <typename K, typename V, typename Less, size_t Levels>
bool LockFreeMap<K, V, Less, Levels>::erase(const K& key)
{
    return write<2, true>(std::addressof(key), nullptr, 0, nullptr, nullptr, nullptr) == LOCK_FREE_MAP_COMMITTED;
}

template <typename K, typename V, typename Less, size_t Levels>
bool LockFreeMap<K, V, Less, Levels>::remove(const K& key)
{
    return erase(key);
}

template <typename K, typename V, typename Less, size_t Levels>
bool LockFreeMap<K, V, Less, Levels>::get(const K& key, V& value) const
{
    return read<0, 2>(std::addressof(key), nullptr, std::addressof(value), nullptr) == LOCK_FREE_MAP_OK;
}

template <typename K, typename V, typename Less, size_t Levels>
V LockFreeMap<K, V, Less, Levels>::value(const K& key, const V& defaultValue) const
{
    V result = defaultValue;
    get(key, result);
    return result;
}

template <typename K, typename V, typename Less, size_t Levels>
bool LockFreeMap<K, V, Less, Levels>::contains(const K& key) const
{
    return read<0, 0>(std::addressof(key), nullptr, nullptr, nullptr) == LOCK_FREE_MAP_OK;
}

template <typename K, typename V, typename Less, size_t Levels>
size_t LockFreeMap<K, V, Less, Levels>::count(const K& key) const
{
    return contains(key) ? 1 : 0;
}

template <typename K, typename V, typename Less, size_t Levels>
size_t LockFreeMap<K, V, Less, Levels>::count() const
{
    if (m_store == nullptr)
    {
        return 0;
    }
    // 目录记录在实例内常驻，但旧根退出后可能清零或复用。只读取原子字段，换根时重新观察。
    for (;;)
    {
        LockFreeMapIndex<K, V>* root = m_store->m_root.load();
        if (root == nullptr)
        {
            return 0;
        }
        const uint64_t generation = root->m_generation.load(std::memory_order_acquire);
        const size_t visible = root->count();
        if (root == m_store->m_root.load() && generation == root->m_generation.load(std::memory_order_acquire))
        {
            return visible;
        }
    }
}

template <typename K, typename V, typename Less, size_t Levels>
size_t LockFreeMap<K, V, Less, Levels>::size() const
{
    return count();
}

template <typename K, typename V, typename Less, size_t Levels>
bool LockFreeMap<K, V, Less, Levels>::empty() const
{
    return count() == 0;
}

template <typename K, typename V, typename Less, size_t Levels>
void LockFreeMap<K, V, Less, Levels>::clear()
{
    if (m_store != nullptr)
    {
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
        // 观察到空根即可在本次读取处完成清空；后来的写入可在线性化点之后提交
        if (m_store->m_root.load() == nullptr)
        {
            return;
        }
#endif
        m_store->m_root.exchange(nullptr);
    }
}

template <typename K, typename V, typename Less, size_t Levels>
void LockFreeMap<K, V, Less, Levels>::clearAndFreeMemory()
{
    if (m_store != nullptr)
    {
        m_store->freeMemory();
    }
}

template <typename K, typename V, typename Less, size_t Levels>
template <bool Plain, bool KeysOnly, typename Function>
void LockFreeMap<K, V, Less, Levels>::visitView(LockFreeMapIndexStore<K, V, Less>* store,
    LockFreeMapIndex<K, V>* root, LockFreeMapGuard& guard, Function& function, size_t& completed)
{
    // 根已完成决策且受保护，逻辑条目数和省略位置在本次遍历中固定。
    const size_t rawCount = root->m_count.load();
    const bool removed = !Plain && rawCount != 0 && root->m_decision.load() == 2;
    const size_t omitted = removed ? root->m_omitted : rawCount;
    // 保护期间数组地址和覆盖位置固定；用户回调可重入，不能让别名迫使每项重读这些字段。
    const size_t overridden = Plain ? rawCount : root->m_overridePosition;
    const LockFreeMapIndexEntry<K, V>* const entries = root->m_entries;
    LockFreeMapPoolSlot<LockFreeMapKey<K, V>>* const overrideKey =
        overridden < rawCount && overridden != omitted ? root->m_overrideEntry.m_key : nullptr;
    for (size_t position = 0; position < rawCount; ++position)
    {
        if (!Plain && position == omitted)
        {
            continue;
        }
        LockFreeMapPoolSlot<LockFreeMapKey<K, V>>* node = !Plain && position == overridden ? overrideKey : entries[position].m_key;
        // 键已由根保护。纯键导出只确认条目仍有值，绝不解引用未受保护的值槽。
        LockFreeMapPoolSlot<V>* value = KeysOnly ? node->value().m_value.load() : store->protectValue(node, guard);
        if (value != nullptr)
        {
            function(node->value().m_key, KeysOnly ? nullptr : std::addressof(value->value()));
            ++completed;
        }
    }
}

template <typename K, typename V, typename Less, size_t Levels>
template <bool KeysOnly, typename Function, typename Element>
void LockFreeMap<K, V, Less, Levels>::visitAll(Function& function, size_t& completed, std::vector<Element>* output) const
{
    LockFreeMapIndexStore<K, V, Less>* const store = m_store;
    if (store == nullptr)
    {
        return;
    }
    LockFreeMapGuard guard(store->m_domain, store->m_root);
    if (guard.m_record == nullptr)
    {
        return;
    }
    LockFreeMapIndex<K, V>* root = store->protect(guard);
    if (root != nullptr)
    {
        if (output != nullptr)
        {
            output->reserve(root->count());
        }
        // 根保护固定键视图；只有已合并且无省略项时才直接遍历连续数组。
        if (root->m_decision.load() != 2 && root->m_merged.load(std::memory_order_acquire) != 0)
        {
            visitView<true, KeysOnly>(store, root, guard, function, completed);
        }
        else
        {
            visitView<false, KeysOnly>(store, root, guard, function, completed);
        }
    }
}

template <typename K, typename V, typename Less, size_t Levels>
template <typename Function>
size_t LockFreeMap<K, V, Less, Levels>::forEach(Function function) const
{
    if (nullCallback(function, std::is_pointer<Function>()))
    {
        return 0;
    }
    size_t completed = 0;
    try
    {
        /** 将受保护的非空值指针转换为公开接口约定的只读引用
        @param [in] key 当前借用键
        @param [in] value 本次回调期间有效的借用值
        */
        const auto visit = [&function](const K& key, const V* value)
        {
            function(key, *value);
        };
        visitAll<false>(visit, completed, static_cast<std::vector<K>*>(nullptr));
    }
    catch (...)
    {
        return completed;
    }
    return completed;
}

template <typename K, typename V, typename Less, size_t Levels>
template <bool KeysOnly, typename Element, typename Append>
void LockFreeMap<K, V, Less, Levels>::copyAll(std::vector<Element>& result, Append append) const
{
    try
    {
        size_t completed = 0;
        visitAll<KeysOnly>(append, completed, &result);
    }
    catch (...)
    {
        // 首次复制失败即退出遍历，归还保护后再销毁已复制的前缀和预留空间。
        std::vector<Element>().swap(result);
    }
}

template <typename K, typename V, typename Less, size_t Levels>
std::vector<K> LockFreeMap<K, V, Less, Levels>::keys() const
{
    std::vector<K> result;
    /** 复制当前借用键
    @param [in] key 本项键
    @param [in] value 纯键导出时为空
    */
    copyAll<true>(result, [&result](const K& key, const V* value)
    {
        (void)value;
        result.push_back(key);
    });
    return result;
}

template <typename K, typename V, typename Less, size_t Levels>
std::vector<V> LockFreeMap<K, V, Less, Levels>::values() const
{
    std::vector<V> result;
    /** 复制当前借用值
    @param [in] key 本项键，导出值时忽略
    @param [in] value 本项值
    */
    copyAll<false>(result, [&result](const K& key, const V* value)
    {
        (void)key;
        result.push_back(*value);
    });
    return result;
}

template <typename K, typename V, typename Less, size_t Levels>
std::vector<std::pair<K, V>> LockFreeMap<K, V, Less, Levels>::toVector() const
{
    std::vector<std::pair<K, V>> result;
    /** 从受保护条目直接构造输出键值对
    @param [in] key 本项键
    @param [in] value 本项值
    */
    copyAll<false>(result, [&result](const K& key, const V* value)
    {
        result.emplace_back(key, *value);
    });
    return result;
}

template <typename K, typename V, typename Less, size_t Levels>
bool LockFreeMap<K, V, Less, Levels>::first(K& key, V& value) const
{
    return read<1, 3>(nullptr, std::addressof(key), std::addressof(value), nullptr) == LOCK_FREE_MAP_OK;
}

template <typename K, typename V, typename Less, size_t Levels>
bool LockFreeMap<K, V, Less, Levels>::last(K& key, V& value) const
{
    return read<2, 3>(nullptr, std::addressof(key), std::addressof(value), nullptr) == LOCK_FREE_MAP_OK;
}

template <typename K, typename V, typename Less, size_t Levels>
bool LockFreeMap<K, V, Less, Levels>::lowerBound(const K& key, K& foundKey, V& value) const
{
    return read<3, 3>(std::addressof(key), std::addressof(foundKey), std::addressof(value), nullptr) == LOCK_FREE_MAP_OK;
}

template <typename K, typename V, typename Less, size_t Levels>
bool LockFreeMap<K, V, Less, Levels>::upperBound(const K& key, K& foundKey, V& value) const
{
    return read<4, 3>(std::addressof(key), std::addressof(foundKey), std::addressof(value), nullptr) == LOCK_FREE_MAP_OK;
}

template <typename K, typename V, typename Less, size_t Levels>
size_t LockFreeMap<K, V, Less, Levels>::maxLevel() const
{
    return Levels;
}

template <typename K, typename V, typename Less, size_t Levels>
size_t LockFreeMap<K, V, Less, Levels>::retainedNodeCount() const
{
    return m_store == nullptr ? 0 : m_store->m_nodes.retained();
}

template <typename K, typename V, typename Less, size_t Levels>
size_t LockFreeMap<K, V, Less, Levels>::retainedValueCount() const
{
    return m_store == nullptr ? 0 : m_store->m_values.retained();
}

template <typename K, typename V, typename Less, size_t Levels>
#ifdef _MSC_VER
__forceinline
#else
inline
#endif
MapValueProxy<K, V, Less, Levels> LockFreeMap<K, V, Less, Levels>::operator[](const K& key)
{
    return MapValueProxy<K, V, Less, Levels>(this, key);
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStatus LockFreeMap<K, V, Less, Levels>::lockFreeMapMaintain(size_t budget, size_t& releasedCapacity)
{
    releasedCapacity = 0;
    if (m_store == nullptr)
    {
        return m_initialStatus;
    }
    LockFreeMapGuard guard(m_store->m_domain);
    if (guard.m_record == nullptr)
    {
        return LOCK_FREE_MAP_RECORD_LIMIT;
    }
    m_store->collect(budget, nullptr, true);
    size_t nodes = 0;
    size_t values = 0;
    LockFreeMapStatus first = m_store->m_nodes.maintain(budget, nodes, true, guard.m_record);
    LockFreeMapStatus second = m_store->m_values.maintain(budget, values, true, guard.m_record);
    releasedCapacity = nodes > (std::numeric_limits<size_t>::max)() - values ? (std::numeric_limits<size_t>::max)() : nodes + values;
    return first != LOCK_FREE_MAP_OK ? first : second;
}

template <typename K, typename V, typename Less, size_t Levels>
LockFreeMapStats LockFreeMap<K, V, Less, Levels>::lockFreeMapStats() const
{
    LockFreeMapStats result = {};
    if (m_store != nullptr)
    {
        result.nodes = m_store->m_nodes.stats();
        result.values = m_store->m_values.stats();
        result.indexBytes = m_store->m_indexBytes.load();
        const size_t metadata[] = { sizeof(*m_store), sizeof(*this), sizeof(LockFreeMapIdentity),
            m_store->m_domain.bytes(), m_store->m_nodes.metadataBytes(), m_store->m_values.metadataBytes(),
            m_store->m_indexCount * sizeof(LockFreeMapIndex<K, V>),
            m_store->m_indexCount * sizeof(LockFreeMapIndexBuffer<K, V>) };
        const size_t limit = (std::numeric_limits<size_t>::max)();
        for (size_t index = 0; index < sizeof(metadata) / sizeof(metadata[0]); ++index)
        {
            result.metadataBytes = result.metadataBytes > limit - metadata[index] ? limit : result.metadataBytes + metadata[index];
        }
        // 合计字节超过 size_t 时饱和，避免统计回绕
        const size_t parts[] = { result.nodes.bytes, result.values.bytes, result.indexBytes, result.metadataBytes };
        for (size_t index = 0; index < sizeof(parts) / sizeof(parts[0]); ++index)
        {
            result.totalBytes = result.totalBytes > limit - parts[index] ? limit : result.totalBytes + parts[index];
        }
        result.activeOperations = m_store->m_domain.active();
        const uint64_t structural = m_store->m_retries.load();
        const uint64_t values = m_store->m_domain.valueRetries();
        const uint64_t maximum = (std::numeric_limits<uint64_t>::max)();
        result.casRetries = structural > maximum - values ? maximum : structural + values;
    }
    return result;
}

#endif