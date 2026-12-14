#pragma once
#include "SemaphoreResult.h"
#include <atomic>
#include <functional>
#include <stddef.h>

class SemaphoreWake;
class SemaphoreDeadline;

/** 扩容策略只计算新增记录数量，快照不包含未发布预留
*/
struct SemaphoreGrowContext
{
    // 配置中的初始记录数
    size_t initialCapacity;
    // 初始化之后成功提交的非零增长批次数
    uint64_t successfulGrowCount;
    // 已转为池所有权、尚未物理释放的记录容量快照
    size_t currentCapacity;
};

/** 缩容快照；没有成功扩容历史时hasLastGrow为false
*/
struct SemaphoreShrinkContext
{
    // 自动缩容的最低记录容量
    size_t initialCapacity;
    // 累计成功增长批次数，缩容不扣减
    uint64_t successfulGrowCount;
    // 池已持有容量快照
    size_t currentCapacity;
    // 空闲记账快照，发布过渡期可能超过 currentCapacity，不能直接用无符号数相减
    size_t freeCapacity;
    // 距上次增长的完整毫秒数，无增长历史为0，配合hasLastGrow判断
    uint64_t millisecondsSinceLastGrow;
    // 是否存在初始化之后的成功增长
    bool hasLastGrow;
};

/** 缩容决策；idleMilliseconds为0禁用自动缩容
*/
struct SemaphoreShrinkDecision
{
    // 本次希望释放的记录数
    size_t shrinkCount;
    // 候选须连续空闲的毫秒数；0禁用缩容
    uint64_t idleMilliseconds;
};

/** 等待记录配置；事件池与计数池分别设置，只在构造或外部静止期更换，回调可并发/重复评估
    回调必须短小、线程安全、不递归调用同一Semaphore；回调内部锁不属于库保证
*/
struct SemaphoreAPI SemaphorePoolConfig
{
public:
    // 默认16个记录，按对应计数池或事件池分别计量
    size_t initialCapacity;
    // 取走记录后空闲数不超过此正阈值时尝试提前扩容。默认0，仅在缺记录时评估
    size_t freeThreshold;
    // 默认-1无配置上限；仍受size_t和分配失败限制
    int64_t maxCapacity;
    // 每次整理最多处理的退役记录数及每次维护最多缩减的容量，1至64，默认64。
    size_t m_maintenanceBudget;
#if defined(_MSC_VER) && !defined(STATIC_LIB)
    // 保留回调配置契约，仅豁免当前载体；跨DLL复制须匹配工具链和CRT
#pragma warning(push)
#pragma warning(disable : 4251)
#endif
    // 空回调使用默认max(16,current/2)增长，返回新增数
    std::function<size_t(const SemaphoreGrowContext&)> grow;
#if defined(_MSC_VER) && !defined(STATIC_LIB)
#pragma warning(pop)
#endif
#if defined(_MSC_VER) && !defined(STATIC_LIB)
#pragma warning(push)
#pragma warning(disable : 4251)
#endif
    // 空回调禁用缩容，非空时仅在显式维护中按空闲时间、工作预算和初始下限决定缩容
    std::function<SemaphoreShrinkDecision(const SemaphoreShrinkContext&)> shrink;
#if defined(_MSC_VER) && !defined(STATIC_LIB)
#pragma warning(pop)
#endif

public:
    /** 初始化默认策略与容量
    */
    SemaphorePoolConfig();

    /** 检查本机地址空间、初始槽数、容量上限及维护预算，不分配记录。
    @return 参数可用于构造事件池或计数池时返回 true
    */
    bool valid() const;
};

/** 观测快照；并发字段不构成原子预算承诺
*/
struct SemaphorePoolStats
{
    // 使用中、空闲和退役容量之和的观测值
    size_t capacity;
    // 空闲记账观测值，可能含尚未接链的记录，不能据此保证下次申请成功
    size_t freeCapacity;
    // 已退出但尚待安全回收的记录数
    size_t retiredCapacity;
    // 申请已预留、尚未转交池所有权的额度
    size_t reservedCapacity;
    // 固定池对象加全部已保留/预留记录字节的保守预算
    size_t retainedBytes;
    // 成功增长历史，饱和不回绕
    uint64_t successfulGrowCount;
    // 最近一次实际申请、拒绝增长或策略异常的结果。并发补足后跳过申请时保留原值
    SemaphoreStatus lastGrowStatus;
};

/** 内部记录。next低位标记已退出；只有安全回收后才可复用地址
*/
struct SemaphoreEventRecord
{
public:
    // 登记链，低位为删除标记
    std::atomic<uintptr_t> m_next;
    // 0等待，1已提示，2取消，3等待者已结束访问，4已预留物理释放，5退役大计数正文
    std::atomic<uint32_t> m_state;
    // 登记期间初值为0，摘链和等待结束先到者置最高位。入栈后低位计引用，最高位表示待重新入栈。
    std::atomic<uint32_t> m_retiredReferences;
    // 空闲/退役链只在相应独占阶段修改
    SemaphoreEventRecord* m_freeNext;
    // 与freeNext分开，旧空闲链读者可能仍借用freeNext
    SemaphoreEventRecord* m_retiredNext;
    // 空闲记录保存连续安全空闲的纳秒起点，大计数记录在发布期间保存不可变的许可数
    uint64_t m_idleSince;

public:
    /** 初始化尚未发布记录
    */
    SemaphoreEventRecord();

    /** 标记删除；调用者须拥有等待者访问权或持有池读者保护
    链只在头部插入，同一登记代次的尾节点不再增加后继，故空尾只需发布删除标记
    @return 标记之后的后继地址，不含删除位
    */
    uintptr_t markRemoved();
};

/** 标明回收时读者保护的归属和可否推迟回收
*/
enum class SemaphoreReclaimMode
{
    // 显式维护，按预算尝试回收
    Maintenance,
    // 交还已有读者保护，耗尽后仍须离开
    Protected,
    // 登记前，保留耗尽或提前增长时的回收机会
    Admission,
    // 交付或退出，不需要借位
    Optional
};

/** 事件登记表和有预算的记录池，Harris删除标记与读者静止回收
    暂停扫描者只阻止退役记录复用，不阻止其他通知/登记；有限预算满则明确拒绝
*/
class SemaphoreEventPool
{
public:
    /** 预建初始容量。进入构造函数体后，配置校验或资源申请失败会回滚并写入初始化结果
    @param [in] config 静止期配置，复制回调可能在进入构造函数体前抛异常，由创建方捕获
    */
    explicit SemaphoreEventPool(const SemaphorePoolConfig& config);

    /** 仅在所有等待者/通知者退出后销毁
    */
    ~SemaphoreEventPool();

    /** 查询构造时的初始化结果，不抛出异常
    @return OK可使用；失败时保留具体原因
    */
    SemaphoreResult initializationResult() const;

    /** 分配并登记等待者，成功CAS到head是登记线性化点
    @param [out] record 成功后的独占等待记录
    @param [in] deadline 有限等待沿用调用者的截止时间，空指针表示无限等待
    @return OK或未登记失败
    */
    SemaphoreResult begin(SemaphoreEventRecord*& record, const SemaphoreDeadline* deadline = nullptr);

    /** 超时与通知竞争后标记退出，状态3发布之前等待者仍拥有记录访问权
    @param [in] record 本次等待独占记录
    @return true通知先获胜，false超时先获胜
    */
    bool finish(SemaphoreEventRecord* record);

    /** 发布事件；广播固定扫描开始时的登记链，新登记只加在head之前
    不分配内存、不运行策略；直接提示失败不会撤销已提交记录
    @param [in] all 是否提示全部快照登记者
    @param [in] wake 非空时直接唤醒每个已提交记录；调用者已确认地址后端可用，指针仅本次借用
    @return 无目标时OK且未提交，单发竞争失利且还有候选时返回BUSY，提示失败可与已提交并存
    */
    SemaphoreResult notify(bool all, SemaphoreWake* wake = nullptr);

    /** 有界维护，最多检查64个缩容候选，两次回收合计最多尝试摘取64条退役记录
    CAS竞争重试和用户策略执行不承诺硬实时上限；没有其他读者时才实际复用或释放
    @param [out] released 实际释放记录数
    @return 维护结果，策略异常可观察
    */
    SemaphoreResult maintain(size_t& released);

    /** 取得池观测快照
    @return 包含退役、预留及元数据字节，不包含用户回调自身申请
    */
    SemaphorePoolStats statistics() const;

protected:
    // 内部计数等待复用以下分配与回收能力，不向业务对象开放。

    /** 由唯一等待者确认交付，否则尝试取消，竞争结果由原子状态决定
    @param [in,out] record 尚未交还访问权的登记记录
    @return 已交付时为真，取消成功时为假
    */
    static bool confirmDelivery(SemaphoreEventRecord* record);

    /** 在受保护的快照链中选择最早仍在等待的记录，不让新登记者越过旧等待者
    @param [in] head 本次通知开始时的链头
    @param [out] previous 可选，返回选中记录的前驱链接，链头没有前驱
    @param [in] probe 只探测是否尚有候选时不必遍历剩余记录
    @return 通常返回最早合格记录，探测时返回首个命中项；调用者须保持读者保护
    */
    SemaphoreEventRecord* oldest(uintptr_t head, std::atomic<uintptr_t>** previous = nullptr, bool probe = false) const;

    /** 保护链读取，计数上限时拒绝
    @return 是否成功进入
    */
    bool enter();

    /** 离开链读取保护，不等待其他参与者
    */
    void leave();

    /** 取得可复用记录，调用者已enter。开启缩容后，维护先检查较早归还的一批。
    @param [in] maintenance true为缩容检查，false为业务借用
    @return 记录或空
    */
    SemaphoreEventRecord* takeFree(bool maintenance = false);

    /** 按需增长并初始化记录，调用前需进入读者保护，成功时保留保护，尚未向等待链发布
    @param [in,out] record 已取出的空闲记录或空指针，成功时持有一条待登记记录
    @param [in] deadline 登记增长使用的总期限，空指针不限制增长
    @param [in,out] admissionBudget 登记时传剩余回收预算，失败时由本函数离开保护；大计数替换传空，始终由调用者离开
    @return 成功、超时或增长失败原因，增长成功但记录已被其他线程取走时返回RETRY
    */
    SemaphoreResult prepareRecord(SemaphoreEventRecord*& record, const SemaphoreDeadline* deadline, size_t* admissionBudget = nullptr);

    /** 发布一串已经安全的空闲记录
    @param [in] first 链头
    @param [in] last 链尾
    */
    void putFree(SemaphoreEventRecord* first, SemaphoreEventRecord* last);

    /** 摘链者与等待者分别交还访问权，后到者负责入栈。返回后不得再以该身份访问记录。
    @param [in] record 已登记的记录
    @param [in] detached true为摘链成功，false为等待者结束访问
    @return 已经收到双方的交还时返回true
    */
    bool releaseRegistration(SemaphoreEventRecord* record, bool detached);

    /** 把已确认无旧读者、引用已清零的独占记录归还空闲链
    @param [in] record 归还后不得再按原身份访问
    */
    void returnIdle(SemaphoreEventRecord* record);

    /** 等待者自行摘头后独占记录。无旧读者则直接返回空闲链，有旧读者则延后回收
    @param [in] record 已取得摘链和等待两份访问权的记录，归还后不再访问
    */
    void recycleHead(SemaphoreEventRecord* record);

    /** 独占记录直接退役，发布后不再访问
    @param [in] record 没有其他登记所有者的记录
    */
    void retire(SemaphoreEventRecord* record);

    /** 将独占退役记录交回栈；旧借用者尚未退出时由最后一份引用帮助发布，不等待
    @param [in] record 已计入退役容量、当前不在退役栈中的记录
    */
    void queueRetired(SemaphoreEventRecord* record);

    /** 发布已经没有退役栈借用者的记录，成功前保留重新入栈责任
    @param [in] record 引用计数为零且已设置待入栈标记的记录
    */
    void publishRetired(SemaphoreEventRecord* record);

    /** 在读者保护内摘取一条退役记录，借用引用保证next不被并发重写，避免栈ABA
    @param [in,out] budget 本次剩余摘取尝试数，每次观察候选都扣减
    @return 独占记录或空；其他线程仍可能持有只读借用，尚不能直接释放
    */
    SemaphoreEventRecord* takeRetired(size_t& budget);

    /** 帮助摘除已标记记录，调用者持有读者保护或独占析构
    @param [in] target 为零时只协助一次扫描，非零时遇冲突重试至摘下目标或遍历到底，仅比较地址
    */
    void sweep(uintptr_t target = 0);

    /** 按预算摘取退役记录，不扫描剩余链尾，不等待读者；静止时才复用或释放
    @param [in,out] budget 剩余摘取尝试数，单批至多64条，调用方可在多次回收间共享预算
    @param [in] mode 回收场景，仅 Protected 转交现有读者保护，由本函数负责释放
    @return 本次物理释放记录数
    */
    size_t reclaim(size_t& budget, SemaphoreReclaimMode mode);

    /** 申请并完整发布一批记录，运行期增长先原子预留总预算
    @param [in] count 新增记录数
    @param [in] initial 是否初始化批次
    @return 结果，失败无半发布批次
    */
    SemaphoreResult allocate(size_t count, bool initial);

    /** 每次需求最多评估一次策略，只读取容量快照
    @param [out] count 成功时返回请求新增条数，零表示拒绝增长
    @param [in] deadline 登记期限，空指针表示不限制，回调前后均核对
    @return 计算成功返回OK，策略异常返回POLICY，超时不再开始申请
    */
    SemaphoreResult requestGrowth(size_t& count, const SemaphoreDeadline* deadline);

    /** 在读者保护下复查库存，再按上限分配
    @param [in,out] record 已取得的记录保持不变，空指针可能接收复查时取到的空闲记录
    @param [in] count 请求新增条数
    @return 已满足需求或增长成功返回OK，拒绝增长或容量耗尽返回CAPACITY，申请失败返回NO_MEMORY
    */
    SemaphoreResult grow(SemaphoreEventRecord*& record, size_t count);

protected:
    // 构造结束后只读；失败对象不发布到共享状态
    SemaphoreResult m_initialization;
    // 策略在对象活动期只读
    SemaphorePoolConfig m_config;
    // 登记链入口，低位始终为0
    std::atomic<uintptr_t> m_head;
    // 两批安全空闲记录。未启用缩容时只用第0批；启用后新归还的记录不挡住正在检查的旧批次。
    std::atomic<SemaphoreEventRecord*> m_free[2];
    // 新归还记录的批次索引，维护取完旧批后轮换，不移动整条链。
    std::atomic<uint32_t> m_recent;
    // 提前增长失败也可通过统计观察
    std::atomic<uint32_t> m_lastGrowStatus;
    // 已摘除、尚不安全的链
    std::atomic<SemaphoreEventRecord*> m_retired;
    // 共享链遍历前增加读者数，全部seq_cst；finish对自身记录另有状态3发布前的访问权
#ifdef _MSC_VER
    // 池也允许直接栈构造，显式对齐64位原子并使MSVC x86重对齐包含它的栈帧
    __declspec(align(8))
#endif
    std::atomic<uint64_t> m_readers;
    // 已分配和未发布预留的总预算
    std::atomic<size_t> m_allocated;
    // 已发布且尚未物理释放的容量
    std::atomic<size_t> m_capacity;
    // 安全可复用空闲数量
    std::atomic<size_t> m_freeCount;
    // 等待回收数量
    std::atomic<size_t> m_retiredCount;
    // 启用缩容时为已发布容量减已预留缩容，否则为0。独立预算防止并发释放突破下限
    std::atomic<size_t> m_unreservedCapacity;
    // 尚在退出且可能需要帮助的等待者数。只决定是否扫描，不负责互斥、所有权或复用。
    std::atomic<size_t> m_exiting;
    // 成功扩容次数，饱和不回绕
    std::atomic<uint64_t> m_grows;
    // 仅配置缩容时记录最近成功扩容的单调纳秒时刻，m_grows为0表示无历史
    std::atomic<uint64_t> m_lastGrow;
};