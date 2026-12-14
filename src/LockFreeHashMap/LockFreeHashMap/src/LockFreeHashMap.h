#pragma once
#include "LockFreeHashMapMacro.h"
#include "HashMapValueProxy.h"
#include "HashMapNode.h"
#include "LockFreeHashMapPool.h"
#include "LockFreeHashMapValueCache.h"
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>
#include <string>

/** 表与节点池的协作接口，构造和重配共用入口，不开放未验证的池初始化
*/
template <typename KeyType, typename ValueType, typename EqualType>
class LockFreeHashMapTableStorage : public LockFreeHashMapPool<LockFreeHashMapNode<KeyType, ValueType>>
{
private:
    typedef LockFreeHashMapPool<LockFreeHashMapNode<KeyType, ValueType>> Storage;
public:
    using Storage::acquireImpl;
    using Storage::hasRetired;
    using Storage::reclaimImpl;

    /** 按配置准备私有缓存和池，检查通过后由构造或重配调用者统一接管
    @param [in] config 启动参数，先检查池形状和实际启用的缓存字节上限
    @param [out] storage 临时拥有新池，调用失败时随作用域释放
    @param [out] cache 临时拥有新缓存，调用失败时随作用域释放
    @return 配置或申请状态，未捕获异常由调用者的统一边界处理
    */
    static LockFreeHashMapStatus prepareStorage(const LockFreeHashMapPoolConfig& config,
        std::unique_ptr<LockFreeHashMapTableStorage>& storage, LockFreeHashMapValueCache<KeyType, ValueType, EqualType>& cache);
};

/** 固定桶并发哈希表，拥有节点池，不保证键排序；数据操作可与 clear 并发，析构和配置须外部静止，键值析构不得抛异常
哈希器与比较器必须支持并发 const 调用，等价键必须得到相同哈希值，借用键在整次调用及重入期间必须有效且身份不变，已发布键的身份不得改变
普通写入重试竞争但不等待资源；只有 try 接口显式开启 retryCapacity 才等待容量，调用方负责保证恢复条件
*/
template <typename KeyType, typename ValueType, typename HashType = std::hash<KeyType>, typename EqualType = std::equal_to<KeyType>>
class LockFreeHashMap
{
public:
#if !defined(__cpp_aligned_new)
    // 普通 new 不支持扩展对齐时，内嵌的哈希和比较对象必须在构造前满足基本对齐要求。
    static_assert(std::alignment_of<HashType>::value <= std::alignment_of<std::max_align_t>::value &&
        std::alignment_of<EqualType>::value <= std::alignment_of<std::max_align_t>::value,
        "Over-aligned hash or equality functors require aligned new");
#endif
    typedef LockFreeHashMapSnapshot<ValueType> Snapshot;
    typedef LockFreeHashMapNode<KeyType, ValueType> Node;
    typedef LockFreeHashMapPoolSlot<Node> Slot;
    typedef LockFreeHashMapPool<Node> Storage;

    /** 仅当键不存在时发布候选，不准备输出快照；已存在时不覆盖
    @param [in] key 调用期间借用的键，发布时复制
    @param [in] value 调用期间借用的候选值，失败不消费输入所有权
    @param [in] retryContention true持续重试竞争，false允许返回ReservationBusy
    @param [in] retryCapacity true等待容量；4096次后每次等待1毫秒
    @return Ok且m_committed为true表示插入，Exists表示已有条目，其余为未提交原因
    */
    LockFreeHashMapResult tryInsert(const KeyType& key, const ValueType& value, bool retryContention = false, bool retryCapacity = false);

    /** 仅当键不存在时发布候选，存在时返回本次观察到的胜者快照
    @param [in] key 调用期间借用的键，发布时复制
    @param [in] value 调用期间借用的候选值，失败不消费输入所有权
    @param [out] output 插入成功时返回新值，Exists时返回胜者，其余失败保持原值
    @param [in] retryContention true持续重试竞争，false允许返回ReservationBusy
    @param [in] retryCapacity true等待容量；4096次后每次等待1毫秒
    @return Ok且m_committed为true表示插入，Exists表示输出已有条目，其余为失败原因
    */
    LockFreeHashMapResult tryInsertIfAbsent(const KeyType& key, const ValueType& value, Snapshot& output, bool retryContention = false, bool retryCapacity = false);

    /** 仅替换匹配版本，重试仍使用原凭据，提交前准备可选快照
    @param [in] key 调用期间借用的键
    @param [in] version 同一实例中与旧值同次取得的版本，不可伪造
    @param [in] value 调用期间借用的替换值，失败不消费输入所有权
    @param [out] output 必须显式传参，可为nullptr；非空时成功写入新快照，失败保持原值
    @param [in] retryContention true持续重试竞争，false允许返回ReservationBusy
    @param [in] retryCapacity true等待容量；4096次后每次等待1毫秒
    @return m_committed表示替换成功；不存在为NotFound，版本不匹配为VersionMismatch
    */
    LockFreeHashMapResult tryCompareExchange(const KeyType& key, const LockFreeHashMapVersion& version, const ValueType& value, Snapshot* output, bool retryContention = false, bool retryCapacity = false);

    /** 仅删除匹配版本，不申请候选槽位，重试不刷新条件凭据
    @param [in] key 调用期间借用的键
    @param [in] version 同一实例中与旧值同次取得的版本，不可伪造
    @param [in] retryContention true持续重试竞争，false允许返回ReservationBusy
    @param [in] retryCapacity true等待容量；4096次后每次等待1毫秒
    @return m_committed表示删除成功；不存在为NotFound，版本不匹配为VersionMismatch
    */
    LockFreeHashMapResult tryEraseIf(const KeyType& key, const LockFreeHashMapVersion& version, bool retryContention = false, bool retryCapacity = false);

    /** 准备独立副本后删除当前条目，同一版本只有一个调用者能取走
    @param [in] key 调用期间借用的键
    @param [out] output 提交成功时写入独立快照，未提交时保持原值
    @param [in] retryContention true持续重试竞争，false允许返回ReservationBusy
    @param [in] retryCapacity true等待容量；4096次后每次等待1毫秒
    @return m_committed表示本次取走，未提交时本调用不删除条目
    */
    LockFreeHashMapResult tryTake(const KeyType& key, Snapshot& output, bool retryContention = false, bool retryCapacity = false);

    /** 创建桶表和默认池，内部失败由 status 查询；用户哈希器及比较器构造异常由调用方处理
    @param [in] bucketCount 桶数量，0 使用 1024，其余向上取整为 2 的幂
    */
    explicit LockFreeHashMap(size_t bucketCount = 1024);

    /** 使用初始化前准备的完整配置建表，内部失败通过 status 查询，用户哈希器和比较器构造异常由调用方处理
    @param [in] config 构造时读取桶数、复制池参数和回调句柄；之后可独立复用配置对象
    */
    explicit LockFreeHashMap(const LockFreeHashMapConfig& config);

    /** 直接按指定参数建立节点池，避免先构造默认池再替换，用户哈希器和比较器构造异常由调用方处理，内部失败由 status 查询
    @note 键和值对齐超出std::max_align_t时返回Unsupported，避免C++11快照和导出分配错位
    @param [in] bucketCount 桶数量，0 使用 1024，其余向上取整为 2 的幂
    @param [in] config 池容量和策略，构造期间复制，规则与 configurePool 一致
    */
    LockFreeHashMap(size_t bucketCount, const LockFreeHashMapPoolConfig& config);

    /** 外部停止所有操作和回调后销毁资源，独立快照可以继续存活
    */
    ~LockFreeHashMap();

    /** 查询构造时的初始化结果
    @return 初始化状态，Ok 表示可用
    */
    LockFreeHashMapStatus status() const;

    /** 外部静止且逻辑为空时替换池，失败保留原池
    @param [in] config 复制容量和策略所有权句柄，不借用配置对象
    @return 配置状态，m_committed 为 false，不修改逻辑数据
    */
    LockFreeHashMapResult configurePool(const LockFreeHashMapPoolConfig& config);

    /** 外部静止时替换策略所有权句柄，不复制用户回调对象
    @param [in] grow 扩容策略，空句柄恢复默认算法
    @param [in] shrink 缩容策略，空句柄关闭自动缩容
    @return 配置状态，m_committed 为 false
    */
    LockFreeHashMapResult setPoolPolicies(const LockFreeHashMapGrowPolicy& grow,
        const LockFreeHashMapShrinkPolicy& shrink);

    /** 同次观察取得独立值副本和条目版本，失败保持输出不变
    @param [in] key 调用期间借用的键
    @param [out] output 成功时写入独立快照，失败保持原值
    @return Ok、NotFound 或明确失败原因，不修改表
    */
    LockFreeHashMapResult find(const KeyType& key, Snapshot& output) const;

    /** 仅当键不存在时发布完整候选，Exists 时返回竞争胜者，其他失败保持输出不变
    @param [in] key 调用期间借用的键
    @param [in] value 待复制的值，调用期间借用
    @param [out] output 提交时返回新值，Exists 时返回胜者，其余失败保持原值
    @return m_committed 表示插入，Exists 表示已有条目，其余为失败原因
    */
    LockFreeHashMapResult insertIfAbsent(const KeyType& key, const ValueType& value, Snapshot& output);

    /** 仅替换同一实例的指定条目版本，提交前准备可选快照，失败保持输出不变
    @param [in] key 调用期间借用的键
    @param [in] version 与值同次读取的同一实例条目身份，不可伪造
    @param [in] value 待复制的值，调用期间借用
    @param [out] output 可为空以跳过快照，提交前准备，失败保持原值
    @return m_committed 表示替换成功，有效实例的键已删除时返回 NotFound，版本不符时返回 VersionMismatch
    */
    LockFreeHashMapResult compareExchange(const KeyType& key, const LockFreeHashMapVersion& version,
        const ValueType& value, Snapshot* output = nullptr);

    /** 按指定条目版本删除，不申请池槽位，不误删后来版本
    @param [in] key 调用期间借用的键
    @param [in] version 与值同次读取的同一实例条目身份，不可伪造
    @return m_committed 表示删除成功，失败不删除其他版本
    */
    LockFreeHashMapResult eraseIf(const KeyType& key, const LockFreeHashMapVersion& version);

    /** 删除当前条目并取得独立副本，复制失败时本调用不删除且保持输出不变
    @param [in] key 调用期间借用的键
    @param [out] output 成功时写入独立快照，失败保持原值
    @return m_committed 表示本次取走条目，失败不阻止其他并发调用修改该键
    */
    LockFreeHashMapResult take(const KeyType& key, Snapshot& output);

    /** 插入或替换完整值，提交后不伪报可重试失败，失败不消费输入所有权
    @param [in] key 调用期间借用的键
    @param [in] value 待复制的值，调用期间借用
    @param [out] output 可为空以跳过快照，提交前准备，失败保持原值
    @param [in] retryContention true持续重试竞争，false允许返回未提交的ReservationBusy
    @param [in] retryCapacity true等待可复用容量；前4096次快速重试，之后每次等待1毫秒
    @return m_committed 表示本次写入，失败不消费输入所有权
    */
    LockFreeHashMapResult trySet(const KeyType& key, const ValueType& value, Snapshot* output = nullptr,
        bool retryContention = false, bool retryCapacity = false);

    /** 删除当前条目，不申请池槽位，不存在时返回 NotFound
    @param [in] key 调用期间借用的键
    @param [in] retryContention true持续重试竞争，false允许返回未提交的ReservationBusy
    @param [in] retryCapacity true允许等待保护记录等资源；不为删除申请候选槽位
    @return 删除成功时 m_committed 为 true，不存在为 NotFound
    */
    LockFreeHashMapResult tryErase(const KeyType& key, bool retryContention = false, bool retryCapacity = false);

    /** 原子切换可见代次；重叠清空可共用已发生的推进，代次耗尽后拒绝写入
    @param [in] retryContention 保留统一签名；重叠清空无需重试，因此不使用此开关
    @param [in] retryCapacity 保留统一调用签名；清空不申请容量，因此不触发容量等待
    @return 发生或共用清空时m_committed为true，耗尽同时报VersionExhausted；调用前已耗尽则报该错误且未提交
    */
    LockFreeHashMapResult tryClear(bool retryContention = false, bool retryCapacity = false);

    /** 由唯一外部维护者分摊回收，可与数据操作并发，摘除旧桶时处理整个旧链
    @param [in] workBudget 清理桶数和回收位图字数的预算，零不维护；整条标记前缀不按节点分割，启用缩容策略还会扫描目录、保护记录与开放块的占用位图
    @return 维护状态及实际释放的整块槽位数 m_count，策略抛异常时仍可能释放此前关闭的块
    */
    LockFreeHashMapResult maintain(size_t workBudget = 64);

    /** 取得池的弱一致观测，查询失败保持输出不变
    @param [out] output 成功时写入统计，失败保持原值
    @return 查询状态，并发字段不构成事务快照
    */
    LockFreeHashMapResult poolStats(LockFreeHashMapPoolStats& output) const;

    /** 创建借用本表的下标代理，表须存活到代理最后使用；键复制异常由调用方处理
    @param [in] key 调用期间借用的键
    @return 借用本表的代理，赋值未提交时通过 LockFreeHashMapAssignmentError 提供失败状态
    */
    HashMapValueProxy<KeyType, ValueType, HashType, EqualType> operator[](const KeyType& key);

    /** 兼容写入包装，详细失败原因使用 trySet
    @param [in] key 调用期间借用的键
    @param [in] value 待复制的值，调用期间借用
    @return 仅本次提交成功为 true
    */
    bool set(const KeyType& key, const ValueType& value);

    /** 兼容仅插入包装，已存在或失败均返回 false
    @param [in] key 调用期间借用的键
    @param [in] value 待复制的值，调用期间借用
    @return 仅本次提交成功为 true
    */
    bool insert(const KeyType& key, const ValueType& value);

    /** 兼容删除包装
    @param [in] key 调用期间借用的键
    @return 仅本次提交成功为 true
    */
    bool erase(const KeyType& key);

    /** 提供 erase 的兼容别名
    @param [in] key 调用期间借用的键
    @return 仅本次提交成功为 true
    */
    bool remove(const KeyType& key);

    /** 保护当前版本并赋值，用户赋值抛异常可能部分修改输出
    @param [in] key 调用期间借用的键
    @param [out] value 找到时赋值，用户赋值异常可能部分修改输出
    @return 查找并赋值成功为 true，异常或不存在为 false
    */
    bool get(const KeyType& key, ValueType& value) const;

    /** 取得值或默认值副本，默认值及返回值构造异常由调用方处理
    @param [in] key 调用期间借用的键
    @param [in] defaultValue 未找到时使用的默认值
    @return 值或默认值副本，用户赋值失败可能保留部分修改结果；默认值构造和返回值复制异常由调用者处理
    */
    ValueType value(const KeyType& key, const ValueType& defaultValue = ValueType()) const;

    /** 查询键是否存在，不复制值；兼容接口将查询失败映射为 false
    @param [in] key 调用期间借用的键
    @return 找到为 true，不存在及查询失败为 false
    */
    bool contains(const KeyType& key) const;

    /** 查询单键存在数量，失败与不存在均映射为 0
    @param [in] key 调用期间借用的键
    @return 弱一致条目数量，单键查询为 0 或 1
    */
    size_t count(const KeyType& key) const;

    /** 弱一致地统计条目数量，外部静止时准确，紧凑计数失效后回退遍历
    @return 非负条目观察值，并发记账未完成或遍历失败时可能不完整
    */
    size_t count() const;

    /** 提供 count 的兼容别名
    @return 弱一致条目数量
    */
    size_t size() const;

    /** 弱一致地观察表是否为空，不构成写入预留
    @return count 为 0 时为 true
    */
    bool empty() const;

    /** 兼容清空入口，代次耗尽后保持空表并拒绝写入
    */
    void clear();

    /** 外部静止时清空并释放全部批次，保留元数据和配置；未耗尽身份时可重新增长
    不重置已经耗尽的代次或版本空间，恢复写入须建立新实例
    */
    void clearAndFreeMemory();

    /** 遍历安全借用，回调可以重入，借用不得带出回调
    @note 回调复制须具备异常安全。v120 上目标复制可能抛出的 std::function 请用 std::ref 或 std::cref 借用，并确保回调存活。
    @param [in] function 接收仅在回调期间有效的 const KeyType& 和 const ValueType&
    @return 已正常返回的回调次数，空函数指针为零
    */
    template <typename FunctionType>
    size_t forEach(const FunctionType& function) const;

    /** 转发遍历回调，保留临时对象及只可移动回调的兼容性
    @note 回调复制须具备异常安全。v120 上目标复制可能抛出的 std::function 请用 std::ref 或 std::cref 借用，并确保回调存活。
    @param [in,out] function 左值在内部复制，右值在内部移动，移动后的对象不应继续使用
    @return 已正常返回的回调次数，准备或执行失败返回已完成数量
    */
    template <typename FunctionType>
    size_t forEach(FunctionType&& function) const;

    /** 单次向前弱遍历，跳过终态和非观察代次节点；沿观察后继推进，不重放已完成回调
    @note 回调复制须具备异常安全。v120 上目标复制可能抛出的 std::function 请用 std::ref 或 std::cref 借用，并确保回调存活。
    @param [in] function 接收仅在回调期间有效的 const KeyType& 和 const ValueType&
    @return 状态及已正常完成的回调数 m_count，空函数指针返回 InvalidArgument，回调异常被捕获
    */
    template <typename FunctionType>
    LockFreeHashMapResult forEachResult(const FunctionType& function) const;

    /** 在内部异常边界复制或移动回调，再执行单次向前弱遍历
    @note 回调复制须具备异常安全。v120 上目标复制可能抛出的 std::function 请用 std::ref 或 std::cref 借用，并确保回调存活。
    @param [in,out] function 左值保持原对象，右值允许转移；引用参数仅在回调期间借用
    @return 状态及已完成回调数，复制、移动及调用异常均被转换
    */
    template <typename FunctionType>
    LockFreeHashMapResult forEachResult(FunctionType&& function) const;

    /** 复制弱一致键集合，遍历失败清空结果，返回向量构造异常由调用方处理
    @return 独立键向量
    */
    std::vector<KeyType> keys() const;

    /** 复制弱一致值集合，遍历失败清空结果，返回向量构造异常由调用方处理
    @return 独立值向量
    */
    std::vector<ValueType> values() const;

    /** 复制弱一致键值集合，遍历失败清空结果，返回向量构造异常由调用方处理
    @return 独立键值对向量
    */
    std::vector<std::pair<KeyType, ValueType>> toVector() const;

    /** 查询固定桶数量，与池容量无关
    @return 归一化桶数，非法参数时为 0
    */
    size_t bucketCount() const;

    /** 观察候选、使用中及退役键值占用槽位数，排除可复用空闲槽位
    @return 占用槽位数，查询失败为 0
    */
    size_t retainedNodeCount() const;

private:
    typedef LockFreeHashMapTableStorage<KeyType, ValueType, EqualType> TableStorage;

    /** 在外部静止时清除桶和未完成的扫描，不推进逻辑代次，不释放池自身
    */
    void resetBuckets();

    /** 内置标量、标准字符串及共享指针沿用已有存在性查询路径，不增加值复制
    @param [in] key 调用期间借用的查询键
    @param [in] assignable 已知常用类型的编译期标记，不依赖旧工具链对删除赋值的探测
    @return 找到为true，不存在或查询失败为false
    */
    bool containsValue(const KeyType& key, std::true_type assignable) const;

    /** 其他类型只查询节点，避免实例化与存在性无关的值赋值表达式
    @param [in] key 调用期间借用的查询键
    @param [in] assignable 通用类型的编译期标记，允许复制构造但不可赋值的类型
    @return 找到为true；保护接纳失败或用户哈希、比较异常为false
    */
    bool containsValue(const KeyType& key, std::false_type assignable) const;

    /** 仅内置整数及默认比较器使用整数混合，避免旧标准库逐字节散列
    @param [in] key 完整整数键，高低位都参与混合
    @param [in] integral 编译期选择标记
    @return 内部桶哈希，不承诺与标准库桶位置一致
    */
    size_t hashKey(const KeyType& key, std::true_type integral) const;

    /** 默认字符串使用分块混合，其他情况保留用户哈希器和比较器的调用语义
    @param [in] key 查询键
    @param [in] integral 编译期选择标记
    @return 内部桶哈希或用户哈希值，异常由公共操作捕获
    */
    size_t hashKey(const KeyType& key, std::false_type integral) const;

    /** 计算标准字符串的完整分块哈希，不申请内存或越界读取
    @param [in] key 标准字符串，内容在调用期间不变
    @param [in] builtin 只在标准哈希及标准比较器组合时选择此重载
    @return 内部桶哈希，不承诺与 std::hash 的数值或桶位置一致
    */
    size_t hashString(const KeyType& key, std::true_type builtin) const;

    /** 不符合标准字符串优化条件时原样调用哈希器
    @param [in] key 原查询键，不额外复制
    @param [in] builtin 编译期回退标记
    @return 用户哈希值，保留其异常及调用次数
    */
    size_t hashString(const KeyType& key, std::false_type builtin) const;

    /** 标准整数或字符串哈希无用户调用，命中独立副本时不构造保护对象
    @param [in] key 查询键
    @param [out] value 可空，空表示仅查询存在性
    @param [in] builtin 编译期标准哈希标记；比较器及值复制仍各自使用异常边界
    @return 查询成功为 true
    */
    bool lookupValue(const KeyType& key, ValueType* value, std::true_type builtin) const;

    /** 用户哈希在统一异常边界内执行，再查询副本或受保护节点
    @param [in] key 查询键
    @param [out] value 可空，用户赋值异常可能部分修改输出
    @param [in] integral 编译期通用标记
    @return 查询成功为 true，异常为 false
    */
    bool lookupValue(const KeyType& key, ValueType* value, std::false_type integral) const;

    /** 用户哈希路径的缓存未命中查询，隔离保护对象的栈开销
    @param [in] key 查询键，仍使用调用方原对象
    @param [in] hash 已成功计算的用户哈希，不重复调用哈希器
    @param [out] value 可空，复制和异常语义与受保护查询一致
    @return 查询成功为true；异常仍交由外层查询边界捕获
    */
    bool lookupUncached(const KeyType& key, size_t hash, ValueType* value) const;

    /** 按键值类型分派受保护查询，由具体路径接纳保护并处理赋值异常
    @param [in] key 查询键
    @param [in] hash 已计算哈希
    @param [out] value 可空，空表示不复制值
    @return 查询或赋值失败返回 false
    */
    bool lookupProtected(const KeyType& key, size_t hash, ValueType* value) const;

    /** 标准键的存在性查询或普通字节赋值，不执行用户回调，保留完整代际保护
    @param [in] key 整数或标准字符串键，等价器必须为默认类型
    @param [in] hash 已计算哈希
    @param [out] value 可空；非空时赋值类型必须可平凡复制赋值
    @return 未找到或保护资源不足为 false，失败保留输出
    */
    bool lookupLeaf(const KeyType& key, size_t hash, ValueType* value) const;

    /** 通用赋值路径保留用户代码的重入跟踪和异常边界
    @param [in] key 查询键
    @param [in] hash 已计算哈希
    @param [out] value 可空，非空时在保护内调用用户赋值
    @param [in] shared 编译期通用路径标记
    @return 查询或赋值失败为 false
    */
    bool lookupProtected(const KeyType& key, size_t hash, ValueType* value, std::false_type shared) const;

    /** 标准键比较和共享指针复制不执行用户代码，旧输出在保护外释放
    @param [in] key 整数或标准字符串键
    @param [in] hash 已计算哈希
    @param [out] value 非空，独立共享所有权在退出保护后交付；空输出由分派层交给存在性路径
    @param [in] shared 编译期共享值路径标记
    @return 查询失败为 false，失败保留输出
    */
    bool lookupProtected(const KeyType& key, size_t hash, ValueType* value, std::true_type shared) const;

    /** 通用类型不能跳过用户赋值，交回完整跟踪路径
    @param [out] output 调用方输出，此重载不修改
    @param [in] source 受保护的源值，此重载不复制
    @param [in] stringValue 非标准字符串的编译期标志
    @return false，由调用方执行正常赋值
    */
    static bool copyReadCharacters(ValueType& output, const ValueType& source, std::false_type stringValue);

    /** 支持独占字符存储的标准库中，等长std::string直接覆盖字符，不调整长度或容量
    @param [out] output 调用方独占的标准字符串
    @param [in] source 仍处于保护期内的完整标准字符串
    @param [in] stringValue 精确std::string类型的编译期标志
    @return 支持的后端等长复制完成为true；长度不同或后端不支持时不修改并返回false
    */
    static bool copyReadCharacters(ValueType& output, const ValueType& source, std::true_type stringValue);

    /** 标准键的std::string值先使用只读保护，需要普通赋值时原位转交回调保护
    @param [in] key 不执行用户比较的标准键
    @param [in] hash 已计算的完整哈希
    @param [out] value 调用方提供的非空输出，失败赋值可能部分修改输出
    @return 找到并复制成功为true，保护接纳、查找或赋值失败为false
    */
    bool lookupDeferred(const KeyType& key, size_t hash, ValueType* value) const;

    /** 字符串不能直接复制字符时转交保护并执行普通赋值，异常清理位于独立调用点
    @param [in,out] guard 同线程完整只读保护，函数接管其归还责任
    @param [out] output 调用方独占输出
    @param [in] source 仍受同一条保护记录保护的值
    @return 赋值成功为true，异常被捕获并返回false
    */
    static bool assignDeferred(LockFreeHashMapReadGuard& guard, ValueType& output, const ValueType& source);

    // 标准键比较不进入用户代码。自定义哈希在保护前执行，不影响此条件。
    static const bool kStandardKey = std::is_same<EqualType, std::equal_to<KeyType>>::value &&
        (std::is_integral<KeyType>::value || std::is_same<KeyType, std::string>::value);

    // 仅默认整数键身份可以使用内建混合，不绕过任何用户哈希或等价回调
    typedef std::integral_constant<bool, std::is_integral<KeyType>::value &&
        std::is_same<HashType, std::hash<KeyType>>::value &&
        std::is_same<EqualType, std::equal_to<KeyType>>::value> IntegralHash;

    // 标准整数和标准字符串哈希不执行业务代码；自定义比较器仍在节点读取边界捕获异常。
    typedef std::integral_constant<bool, std::is_same<HashType, std::hash<KeyType>>::value &&
        (std::is_integral<KeyType>::value || std::is_same<KeyType, std::string>::value)> BuiltinHash;

    /** 进入用户哈希、比较和复制回调前固定本次条件，重入刷新快照不改变该条件
    @param [in] version 调用开始时的条目版本
    @return 同一实例的条目序号，跨实例或空凭据为零
    */
    uint64_t conditionSequence(const LockFreeHashMapVersion& version) const;

    /** 限制弱一致计数用于预分配的规模，不限制遍历实际交付的数量
    @return 不超过当前池预算的预留提示，未初始化时为零
    */
    size_t exportHint() const;

    /** 预留结果向量，遍历中复制所选字段，预留或交付失败时丢弃部分结果
    @tparam Item 导出元素类型
    @tparam Append 向量追加操作类型
    @param [in] append 将一次观察的键值复制到结果末尾，不保留节点引用
    @return 独立向量，失败返回空向量
    */
    template <typename Item, typename Append>
    std::vector<Item> collect(const Append& append) const;

    /** 检查是否有清空、迟到发布或尚待摘除的节点，不确认或修改请求
    @return 当前观察到需要扫桶时为 true
    */
    bool needsSweep() const;

    /** 在本轮访问任何桶之前取得请求，不持有节点指针
    @return 仅用于本次完整扫描的初始状态
    */
    LockFreeHashMapSweep beginSweep() const;

    /** 确认完整覆盖所有桶的一轮扫描，保留并发新请求和未完成的工作
    @param [in,out] round 本轮开始时的请求和扫描结果，比较交换后不再复用
    */
    void confirmSweep(LockFreeHashMapSweep& round);

    /** 在本次保护内推进一次分段扫描，仅在本轮覆盖全部桶后确认
    @param [in,out] round 由维护者或当前保护记录独占的扫描状态
    @param [in] limit 本次可扫描的桶数，范围为一至桶总数
    @param [in] offset 同一轮内固定的起点偏移，显式维护从零开始
    */
    void advanceSweep(LockFreeHashMapSweep& round, size_t limit, size_t offset = 0);

    /** 在新的保护内尝试摘除当前写入桶的已删除前缀，不消除其他桶的清理请求
    @param [in] hash 本次写入的散列值
    @return 安全摘除并在保护结束后回收到槽时为 true
    */
    bool recoverHead(size_t hash);

    /** 退出业务保护后尝试回收，需要清理时先检查目标桶，未得槽再完整扫描
    @param [in] hash 已计算的键散列，不为清理重复调用用户散列器
    @return 回收了槽或遇到仍需复查的终态前缀时为 true，调用方限制重试次数
    */
    bool recoverStorage(size_t hash);

    /** 顺序清理一段不会跨越目录尾部的桶，复用已有保护
    @param [in] first 起始桶下标
    @param [in] count 连续桶数，不能超过目录内剩余桶数
    @param [in,out] round 累计需要再次扫描的标记，并复用当前保护期的最小代际
    */
    void sweepRange(size_t first, size_t count, LockFreeHashMapSweep& round) const;

    /** 执行条件写入和竞争恢复，候选和输出在提交之前准备
    @param [in] key 借用键
    @param [in] value 写入值，删除为空
    模板参数 Mode：零为覆盖，一为插入，二为条件替换，三为删除，四为条件删除
    @param [in] expectedVersion 条件操作固定的同实例序号，零表示无效；无条件操作忽略
    @param [out] output 可选快照，失败保持不变
    @param [in] recoverCapacity 允许本轮在资源耗尽时主动扫描回收，显式容量等待中的其他轮次仍执行常规维护
    模板参数 RetryContention 固定竞争策略，内层循环不反复分派运行期开关
    @return 操作状态及提交标志
    */
    template <bool RetryContention, int32_t Mode>
    LockFreeHashMapResult modify(const KeyType& key, const ValueType* value,
        uint64_t expectedVersion, Snapshot* output, bool recoverCapacity = true);

    /** 分派竞争策略，并在退出保护后按开关等待真实资源，不重发已提交结果
    @param [in] key 调用期间借用的键
    @param [in] value 可空候选值
    模板参数 Mode 固定修改种类，含义与modify相同
    @param [in] expectedVersion 条件操作固定的同实例序号，零表示无效；无条件操作忽略
    @param [out] output 可空快照输出
    @param [in] retryContention 是否持续重试竞争及并发清空
    @param [in] retryCapacity 是否等待容量，4096次后每次等待1毫秒
    @return 逐次状态及提交标志
    */
    template <int32_t Mode>
    LockFreeHashMapResult modifyRetry(const KeyType& key, const ValueType* value,
        uint64_t expectedVersion, Snapshot* output, bool retryContention, bool retryCapacity);

    /** 在保护内执行一次修改，调用者捕获异常并分摊回收
    @param [in] key 借用键
    @param [in] value 可选写入值
    @param [in] hash 已计算哈希
    模板参数 Mode 固定修改种类，含义与modify相同
    @param [in] expectedVersion 条件操作固定的同实例序号，零表示无效；无条件操作忽略
    @param [out] output HasOutput为true时必须非空；否则为空且不准备快照
    @param [in,out] guard 已接纳保护；执行复制、分配或用户回调之前登记重入链
    @param [out] deferred 非空时允许主动回收，初始为 false，推迟增长时置为 true
    模板参数 RetryContention 固定竞争策略，内层循环不反复分派运行期开关
    模板参数 HasOutput 固定是否交付快照，不改变失败时保留输出的约定
    @return 操作状态，提交前已备好可选快照，退出时释放旧输出可能调用用户析构函数
    */
    template <bool RetryContention, int32_t Mode, bool HasOutput>
    LockFreeHashMapResult modifyProtected(const KeyType& key, const ValueType* value, size_t hash,
        uint64_t expectedVersion, Snapshot* output, LockFreeHashMapEpochGuard& guard, bool* deferred);

    /** 查找并摘除替换、删除和旧代节点，不分配
    @param [in] key 键，空表示只清理整桶
    @param [in] hash 查询键的哈希，整桶清理时忽略
    @param [in] generation 观察代次
    @param [out] found 匹配的受保护槽，未找到为空
    @param [in,out] link 传入目标桶链接，命中时返回前驱链接，跳过受保护的前缀时可能为空
    @param [in,out] head 传入同一保护内读取的桶头，冲突重试时重新读取，缺键时供发布校验
    @param [in] retryLimit 累计冲突达到此次数即返回 ReservationBusy，0 表示持续重试；快速 try 使用 1，附带维护使用 2
    @param [in,out] round 可空的整轮清理状态，遇到需保留的头标记时只置真，不因后继仍存活而重置
    @return 找到返回 Ok，缺键返回 NotFound，代次变化返回 Cleared，达到冲突次数上限返回 ReservationBusy；比较异常向操作边界传播
    */
    LockFreeHashMapStatus locate(const KeyType* key, size_t hash, uint64_t generation,
        Slot*& found, LockFreeHashMapLink*& link, uintptr_t& head, size_t retryLimit, LockFreeHashMapSweep* round = nullptr) const;

    /** 在受保护的链中跳过连续终态节点，后继一经标记即不再改变
    @param [in] address 起点槽地址或零，已去除标记
    @return 首个未标记槽的地址或零
    */
    static uintptr_t skipMarked(uintptr_t address);

    /** 将成功摘除的连续前缀移交给池，在保护内按原链顺序处理
    @param [in] address 已取得摘除权的第一个槽地址
    @param [in] successor 不属于摘除范围的后继地址，可为零
    */
    void retirePrefix(uintptr_t address, uintptr_t successor) const;

    /** 摘除标记节点；桶头尚有旧观察者时保留标记，不等待其退出，也不恢复旧地址制造ABA
    @param [in] slot 受保护的已标记节点
    @param [in,out] link 桶头或受保护前驱链接
    @param [in,out] successor 摘除后的后继地址，安全头前缀可以合并摘除
    @param [in] deletedHead 是否为需保护旧观察者的桶头删除标记
    @param [in,out] round 可空的清理状态，最小代际只能在同一次连续保护内使用
    @return 零为竞争失败或没有可写前驱，一为摘除成功，二为保留头部删除标记等待代际推进
    */
    int32_t unlink(Slot* slot, LockFreeHashMapLink* link, uintptr_t& successor, bool deletedHead,
        LockFreeHashMapSweep* round = nullptr) const;

    /** 在已登记保护中只读查找，不复制值或执行结构写入
    @param [in] key 查询键
    @param [in] hash 已计算哈希
    @param [in] generation 观察代次
    @return 有效节点，不存在为空，比较异常交由调用方捕获
    */
    Node* read(const KeyType& key, size_t hash, uint64_t generation) const;

    /** 将受保护节点复制为独立快照
    @param [in] node 完整节点
    @param [out] output 成功时替换，失败保持不变
    @param [in,out] record 当前独占且已登记重入链的保护记录
    @note 分配和复制异常由外层查找或修改接口统一转换为状态码
    */
    void snapshot(const Node& node, Snapshot& output, LockFreeHashMapEpochRecord& record) const;

    /** 取得本记录缓存的身份别名，减少不同线程快照对同一共享计数的争用
    @param [in,out] record 当前独占且已登记重入链的保护记录，最多缓存一个拥有者
    @return 指向相同实例身份的拥有句柄；可选缓存分配失败时返回原身份，不影响业务结果
    */
    const std::shared_ptr<const LockFreeHashMapIdentity>& snapshotIdentity(LockFreeHashMapEpochRecord& record) const throw();

    /** 交换完整快照所有权，避免临时结果交付时增加引用计数；不执行值复制
    @param [in,out] left 交换一方，旧引用由交换后的持有者正常释放
    @param [in,out] right 交换另一方，版本和值始终一同交换
    */
    static void swapSnapshot(Snapshot& left, Snapshot& right) throw();

    /** 将与结果向量不重叠的节点副本直接构造到末尾，异常由遍历边界捕获
    @param [in,out] output 本次导出的独立向量
    @param [in] value 受保护节点中的键或值，调用期间不属于 output
    */
    template <typename ExportType>
    static void appendExport(std::vector<ExportType>& output, const ExportType& value);

    /** 兼容 C++11 及 v120 的 vector<bool> 特化，其不提供 emplace_back
    @param [in,out] output 本次导出的布尔向量
    @param [in] value 受保护节点中的布尔副本
    */
    static void appendExport(std::vector<bool>& output, const bool& value);

    /** 分片预留不重复的版本，耗尽不回绕
    @param [in,out] record 独占记录
    @return 非零版本，耗尽为零
    */
    uint64_t nextVersion(LockFreeHashMapEpochRecord& record);

    /** 提交后更新独占分片的弱一致计数
    @param [in,out] record 独占记录
    @param [in] generation 修改代次
    @param [in] difference 插入为一，删除为负一
    */
    void account(LockFreeHashMapEpochRecord& record, uint64_t generation, int64_t difference);

    /** 准备回调副本并执行向前遍历，异常不重放回调
    @tparam Count 对外遍历必须计数；内部向量导出只需状态，可关闭重复计数
    @param [in,out] function 被复制或移动的回调，键值只在回调期间借用
    @return 状态；Count为true时m_count为正常完成回调数，为false时m_count保持零
    */
    template <bool Count = true, typename FunctionType>
    LockFreeHashMapResult forEachProtected(FunctionType&& function) const;

    /** 检查数组字节溢出后向上取整桶数
    @param [in] count 申请桶数，零使用默认一千零二十四
    @return 二次幂桶数，越界为零
    */
    static size_t normalizeBucketCount(size_t count);

    /** 禁止复制独占表
    @param [in] other 不可复制对象
    */
    LockFreeHashMap(const LockFreeHashMap& other);

    /** 禁止隐式共享池所有权
    @param [in] other 不可赋值对象
    @return 无实现
    */
    LockFreeHashMap& operator=(const LockFreeHashMap& other);

private:
    // 固定桶数组，只保存槽地址，桶头不使用逻辑标记
    LockFreeHashMapLink* m_buckets;
    // 桶数与节点池预算无关
    size_t m_bucketCount;
    // 并发安全的用户哈希器
    HashType m_hash;
    // 并发安全的用户等价比较器
    EqualType m_equal;
    // 独占池，仅在外部静止时替换
    TableStorage* m_storage;
    // 独占固定整数副本缓存，所有权与表相同，不引用池槽位
    LockFreeHashMapValueCache<KeyType, ValueType, EqualType> m_cache;
    // 快照持有实例身份，地址复用不会使旧凭据生效
    std::shared_ptr<const LockFreeHashMapIdentity> m_identity;
    // 逻辑代次，零为耗尽后永久关闭
    LOCKFREEHASHMAP_ALIGN_64 std::atomic<uint64_t> m_generation;
    // 已分配版本区间上界
    LOCKFREEHASHMAP_ALIGN_64 std::atomic<uint64_t> m_sequence;
    // 分片计数耗尽后回退遍历
    std::atomic<bool> m_countValid;
    // 最新一次未同步摘除的节点版本，每个节点最多提交一次终态，零表示没有待确认请求
    LOCKFREEHASHMAP_ALIGN_64 std::atomic<uint64_t> m_sweepToken;
    // 跨过清空点才完成发布检查的节点版本。发布和终态可能来自同一个节点，分开确认以免重复版本覆盖新请求。
    LOCKFREEHASHMAP_ALIGN_64 std::atomic<uint64_t> m_latePublish;
    // 已完整清理过的代次，扫桶后才到达的旧代发布由独立请求补扫
    LOCKFREEHASHMAP_ALIGN_64 std::atomic<uint64_t> m_sweptGeneration;
    // 构造时的初始化结果
    LockFreeHashMapStatus m_status;
    // 唯一维护者跨多次小预算调用保留的扫描状态，不借用任何保护记录
    LockFreeHashMapSweep m_maintenance;
};

#include "LockFreeHashMap.inl"