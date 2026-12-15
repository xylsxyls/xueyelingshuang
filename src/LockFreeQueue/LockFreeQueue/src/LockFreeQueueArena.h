#pragma once

#include "LockFreeQueuePolicy.h"
#include "LockFreeQueueChannel.h"
#include "LockFreeQueueArenaModels.h"
#include <atomic>
#include <new>
#include <limits>
#include <type_traits>
#include <chrono>
#include <utility>

// All payload blocks share this allocator, including initial and grown blocks.
// A claimed bitmap bit owns storage without per-node hazard retirement. Channel
// producers never dereference a published payload, so pop returns its bit directly.
template <class T>
class LockFreeQueueArena
{
public:
    typedef LockFreeQueueArenaNode<T> Node;
    typedef LockFreeQueueArenaBlock<T> Block;
    typedef LockFreeQueueArenaRecord<T> Record;
    typedef LockFreeQueueChannelSegment<Node> Segment;
    typedef LockFreeQueueArenaAuxiliary<T> Auxiliary;

    /** 建立尚未分配存储的池，保存默认参数并清零保护、容量和回收状态
    */
    LockFreeQueueArena();

    /** 在外部静止且无登记租约后释放本池全部块、有效载荷及登记存储
    */
    ~LockFreeQueueArena();

    /** 校验并保存池参数；仅允许未初始化且外部静止时调用
    @param [in] config 节点数配置，最大容量仅允许 -1 或不小于初始容量；借用至返回
    @return Success表示配置已保存；InvalidState或InvalidConfiguration保持原配置，回调复制失败返回AllocationFailure
    */
    LockFreeQueueResult configure(const LockFreeQueuePoolConfig& config);

    /** 静止且未初始化时选择外部载荷专用额度，不构造或领取逐项载荷节点
    @param [in] enabled 是否只使用外部载荷
    @return 已初始化或现有配置超出目标模式寻址上限时拒绝改变模式
    */
    LockFreeQueueResult configureEntryOnly(bool enabled);

    /** 取得本代冻结的载荷模式
    @return 是否只接纳外部载荷
    */
    bool entryOnly() const;

    /** 解码实际节点或外部额度的不透明所属块
    @param [in] credit 已成功领取且尚未归还的节点或额度标识
    @return 受本额度或分配保护覆盖的所属块
    */
    Block* creditOwner(Node* credit) const;

    /** 申请登记区和初始块；外部静止，失败完整回滚
    @return Success表示初始块和登记区均就绪；分配、原子支持或代次错误时回滚本次初始化
    */
    LockFreeQueueResult initialize();

    /** 外部静止下析构有效载荷并释放本实例全部存储；可重复调用
    */
    void destroy();

    /** 外部静止下替换扩容算法；空策略恢复默认，复制失败保留原策略
    @param [in] policy 线程安全、短小、不递归调用本池的策略；保存其副本
    @return Success表示替换完成；复制失败返回AllocationFailure并保留原策略
    */
    LockFreeQueueResult setGrowPolicy(const LockFreeQueueGrowPolicy& policy);

    /** 外部静止下替换缩容算法；空策略禁用自动缩容，已退役块继续回收
    @param [in] policy 线程安全、短小、不递归调用本池的策略；保存其副本
    @return Success表示替换完成；复制失败返回AllocationFailure并保留原策略
    */
    LockFreeQueueResult setShrinkPolicy(const LockFreeQueueShrinkPolicy& policy);

    /** 非阻塞申请一个登记槽；TLS 只缓存数字，不保存对象指针
    @param [in] wait 是否重试已观察空槽上的 CAS 竞争；全部槽被占用时仍返回资源不足
    @param [out] result 可空；失败区分 try 竞争 Busy 与登记额度 CapacityLimit
    @param [in] yielded 本轮是否已执行容量退避，登记被拒时避免重复让步
    @return 独占登记槽，持有到leave或上下文release；未初始化、登记已满或尝试竞争失败时返回nullptr
    */
    Record* enter(bool wait = false, LockFreeQueueResult* result = nullptr, bool yielded = false);

    /** 结束一次节点保护并按需归还登记槽；不得干预活跃的其他生产者
    @param [in,out] record 本次操作独占的登记槽；借用至返回
    @param [in] releaseLease 是否在离开时归还登记租约
    @param [in] retainPublication 是否保留旧段提示保护，回收者仅可从空闲租约清理
    */
    void leave(Record& record, bool releaseLease, bool retainPublication = false);

    /** 先复用安全节点，必要时同步评估增长；失败不接纳载荷
    @param [in,out] record 本次操作独占的登记槽；借用至返回
    @param [out] result 申请结果
    @return 本调用独占的节点或外部额度标识；失败返回nullptr并填写result
    */
    Node* acquireNode(Record& record, LockFreeQueueResult& result);

    /** 归还普通节点或借用项额度；consumer 路径同时提交消费计数
    @param [in,out] node 本次拥有的非空额度；entry-only 模式中为不解引用的块地址编码
    @param [in,out] producer 可空的本线程独占生产者记录；nullptr为唯一消费者归还，借用至返回
    @param [in] externalOwner 非空表示未构造 T 的外部载荷额度，跳过节点读取和析构
    */
    void releaseNode(Node* node, Record* producer = nullptr, Block* externalOwner = nullptr);

    /** 唯一消费者合并归还已取走的额度；本轮不超过 64 个
    @param [in,out] nodes 普通模式为不重复的独占节点；entry-only 中可重复块地址，每项代表不同额度
    @param [in] count 尚未归还的额度数，0 至 64；普通载荷析构须不抛异常
    @param [in] externalOwners 可空数组；非空元素是未构造 T 的外部载荷额度所属块
    */
    void releaseNodes(Node* const* nodes, size_t count, Block* const* externalOwners = nullptr);

    /** 唯一消费者归还同一块中已经取出的外部额度，省去逐项分组
    @param [in,out] block 所有额度共同所属的仍存活块；必须处于 entry-only 模式
    @param [in] count 尚未归还的同块额度数，1..256；不得重复归还
    */
    void releaseEntryCredits(Block& block, size_t count);

    /** 归还当前独占登记槽中的未用节点；槽必须已取得租约
    @param [in,out] record 本次操作独占的登记槽；借用至返回
    @return 实际归还的节点或外部额度数，空缓存返回零
    */
    size_t releaseCache(Record& record);

    /** 申请独占发布段；初始化或唯一消费者可仅使用初始块
    @param [in,out] record 生产者独占登记，initialOnly时允许唯一消费者使用临时记录；借用至返回
    @param [in] initialOnly 是否只从不可摘除的初始块领取发布段
    @param [out] result 申请结果；指针形式允许 nullptr 表示忽略结果
    @return 已重置且本调用独占的段；失败返回nullptr并按需填写result
    */
    Segment* acquireSegment(Record& record, bool initialOnly = false, LockFreeQueueResult* result = nullptr);

    /** 归还未发布或已证明无保护的发布段；归还后不得再解引用
    @param [in,out] segment 归还给池的独占段，交还后调用方不得再访问
    @param [in,out] producer 可空的本线程独占生产者记录；nullptr为唯一消费者归还，借用至返回
    */
    void releaseSegment(Segment* segment, Record* producer = nullptr);

    /** 唯一消费者将摘除段加入退役链；不立即复用
    @param [in,out] segment 已从通道摘除的段，交由池保管至可以安全回收
    */
    void retireSegment(Segment* segment);

    /** 唯一消费者按访问预算扫描退役段；被保护段轮转，不能阻塞其他段
    @param [in] budget 本轮访问类别或退役对象次数上限，零不做工作
    @return 本轮实际安全归还的发布段数量，不是载荷节点数量
    */
    size_t collectSegments(size_t budget);

    /** 唯一消费者观察是否存在待回收发布段
    @return 本地退役链非空
    */
    bool hasRetiredSegments() const;

    /** 唯一消费者执行有预算回收；不启动后台线程，纯空闲需要 owner 主动调用
    @param [in] budget 本轮访问类别或退役对象次数上限，零不做工作
    @return 本轮策略或时钟状态、从空闲登记回收的缓存额度数及物理释放的节点容量
    */
    LockFreeQueueMaintenanceResult maintain(size_t budget);

    /** 取得弱一致池资源快照；发布 CAS 重试统计不包含分配器全部竞争
    @return 容量、可复用量、已用量、保留字节和诊断计数的弱一致快照
    */
    LockFreeQueuePoolStatistics statistics() const;

    /** 观察唯一消费者提交的模计数；与生产者基数配合计算容量和 size
    @return 唯一消费者累计归还数量的size_t模计数；固定池从初始块读取
    */
    size_t consumed() const;

    /** 冷路径汇总各生产者的累计发布预留；调用者不得并发销毁队列
    @return size_t 模计数，仅在分散计数模式下使用
    */
    size_t published() const;

    /** 观察初始化状态；不能与 init 或 destroy 并发
    @return true表示初始块存在且本代初始化成功
    */
    bool initialized() const;

    /** 核实当前目标使用的原子宽度是否由无锁后端支持
    @return true表示当前实例使用的发布、计数和保护原子均由无锁后端支持
    */
    bool atomicsLockFree() const;

    /** 观察是否配置缩容回调；策略更换必须外部静止
    @return true表示保存了非空缩容策略
    */
    bool shrinkEnabled() const;

    /** 判断唯一消费者是否需摊销策略或待释放块维护
    @return true表示存在缩容策略或尚待释放的退役块
    */
    bool automaticMaintenanceNeeded() const;

    /** 取得生命周期内不可自动摘除的基础块；借用至 destroy
    @return 借用的初始块；未初始化返回nullptr，非空地址有效至静止destroy
    */
    Block* initialBlock() const;

    /** 查询固定外部额度池的唯一块，避免消费时重复读取外部载荷元数据
    @return 仅外部模式且上限等于初始容量时返回初始块；其他配置或未初始化返回 nullptr
    */
    Block* fixedEntryBlock() const;

    /** 判断已初始化的池是否只有一个固定块，批量归还时可直接按地址计算槽号
    @return 固定池返回 true，未初始化或可增长池返回 false
    */
    bool fixedCapacity() const;

    /** Observe whether free capacity can absorb a progress quantum per registered producer
    @return Scheduling hint only; false keeps short CPU contention backoff
    */
    bool amplePublisherCapacity() const;

    /** Observe in SC order whether only the first producer record has been registered
    @return True until another record is registered; the bound never decreases before reset
    */
    bool singlePublisherRegistered() const;

private:
    // 静止期设定的容量配置，单位为物理节点
    LockFreeQueuePoolConfig m_config;
    // 冻结模式；外部载荷只占用块额度，不构造池内 T 或节点
    bool m_entryOnly;
    // 拥有的扩容算法副本；普通申请可并发调用
    LockFreeQueueGrowPolicy m_growPolicy;
    // 拥有的缩容算法副本；只由唯一消费者调用
    LockFreeQueueShrinkPolicy m_shrinkPolicy;
    // 对齐的生产者登记数组，无线程退出回调或外部登记器
    Record* m_records;
    // 每个登记槽的次块保护，扫描顺序在主保护之前
    LockFreeQueueAtomic<Block*>* m_traversal;
    // 拥有的登记区原始存储，与辅助段槽位登记共用一次申请
    unsigned char* m_recordStorage;
    // 登记区实际保留字节，含对齐余量
    size_t m_recordBytes;
    // 有界辅助发布段登记表
    Auxiliary* m_auxiliary;
    // 辅助段槽数，4 倍生产者上限加 4
    size_t m_auxiliaryCount;
    // 唯一消费者的辅助槽维护游标
    size_t m_auxiliaryScan;
    // 已使用登记槽下标上界；生命周期内单调增加
    std::atomic<size_t> m_high;
    // 已发布块链头；新增块原子插入，唯一消费者摘除
    LockFreeQueueAtomic<Block*> m_blocks;
    // 不可自动摘除的初始块身份或指针
    Block* m_initial;
    // 固定池的唯一块，同时提供全池空闲量和累计归还量；可增长或未初始化时为空
    Block* m_fixedBlock;
    // 已发布且尚保留的物理节点数，或块内节点数
    std::atomic<size_t> m_capacity;
    // 可增长池的跨块空闲基数，批次领取或回滚时更新
    std::atomic<size_t> m_availableBase;
    // The consumer is the sole writer of returned; producers update base only
    // when claiming a batch or rolling back. Unsigned lifetime wrap is intended.
    // 缓存行隔离填充，不承载业务状态
    char m_returnPadding[64 - sizeof(Block*)];
    // 可增长池的跨块累计归还量；固定池直接读取唯一块
    LockFreeQueueAtomic<size_t> m_returned;
    // 缓存行隔离填充，不承载业务状态
    char m_returnEndPadding[64];
    // 实际保留加未发布预留的总节点额度
    std::atomic<size_t> m_budget;
    // 生命周期内总预留额度峰值
    std::atomic<size_t> m_peak;
    // 已摘除但尚未物理释放的块容量
    std::atomic<size_t> m_retiringCapacity;
    // 实际拥有的动态存储字节数，含元数据
    std::atomic<size_t> m_bytes;
    // 实际保留的节点块数量
    std::atomic<size_t> m_blockCount;
    // 累计成功发布增长次数，饱和不回绕
    std::atomic<uint64_t> m_grows;
    // 实际系统申请尝试次数，含失败申请，饱和不回绕
    std::atomic<uint64_t> m_allocations;
    // 最后成功增长的单调毫秒时刻，零表示无有效时钟记录
    std::atomic<uint64_t> m_lastGrow;
    // 发布段代次来源，耗尽显式拒绝且不回绕
    std::atomic<uint64_t> m_segmentSequence;
    // 每个登记最多批量领取其均分容量的四分之一，回收扫描也用此比例计算边界。
    static const size_t kBatchDivisor = 4;
    // 校验后的有效物理节点上限
    size_t m_limit;
    // 唯一消费者拥有的待安全回收段链头
    Segment* m_retiredSegments;
    // 唯一消费者拥有的待安全回收段链尾
    Segment* m_retiredSegmentTail;
    // 唯一消费者拥有的待物理释放块链头
    Block* m_retiredBlocks;
    // 唯一消费者拥有的待物理释放块链尾
    Block* m_retiredBlockTail;
    // 已摘除、尚未释放的块数，由唯一消费者维护，限定每轮扫描次数
    size_t m_retiredBlockCount;
    // 唯一消费者的块维护游标
    Block* m_scan;
    // 维护游标前驱；仅唯一消费者可摘除
    Block* m_previous;
    // 唯一消费者的空闲登记槽维护游标
    size_t m_recordScan;
    // 跨调用保持的轮转维护类别，预算 1 也不饿死其他类别
    size_t m_maintenanceTurn;

private:
    /** 将刚摘除或仍受保护的块排到退役链尾，由唯一消费者调用，计数由调用方维护
    @param [in,out] block 已脱离所有链表的有效块，入链后由节点池负责回收
    */
    void appendRetiredBlock(Block* block);

    /** Complete a lease scan after the preferred slot was attempted
    @param [in] wait Retry observed CAS competition, never wait for an occupied lease
    @param [out] result Optional result destination, borrowed until return
    @param [in,out] hint Thread-local numeric slot hint, borrowed until return
    @param [in,out] rejections Thread-local rejection cadence, borrowed until return
    @param [in] preferred Valid slot already attempted in this scan
    @param [in] competing Whether that attempt observed a free slot
    @param [in] yielded 本轮是否已因容量不足让步或休眠
    @return Exclusive lease, or nullptr with a resource or try-contention result
    */
    Record* retryEnter(bool wait, LockFreeQueueResult* result, size_t& hint,
        uint32_t& rejections, size_t preferred, bool competing, bool yielded);

    /** Publish a newly used record in the consumer's sequentially consistent scan bound
    @param [in] index Index of the lease exclusively owned by this caller
    @param [in,out] progress Current scan's retry cadence, borrowed until return
    */
    void raiseHigh(size_t index, LockFreeQueueProgress& progress);

    /** 统计位图中置位的数量
    @param [in] bits 待统计位图
    @return bits中置位的数量，范围0..32
    */
    static size_t bitCount(uint32_t bits);

    /** 私有缓存为空时领取节点，保留扩容、资源错误和重试合同
    @param [in,out] record 当前线程独占的生产者记录
    @param [out] result 成功或未领取的具体状态
    @return 独占节点；失败返回nullptr
    */
    Node* acquireUncachedNode(Record& record, LockFreeQueueResult& result);

    /** 取得非零位图最低置位下标
    @param [in] bit 非零位图
    @return 最低置位的零起始下标，范围0..31；调用方保证bit非零
    */
    static size_t lowBit(uint32_t bit);

    /** 将诊断计数饱和递增；不得回绕
    @param [in,out] value 待饱和递增的原子诊断计数；借用至返回
    */
    static void increment(std::atomic<uint64_t>& value);

    /** 读取单调毫秒时钟；不可用时返回零
    @return 单调时钟毫秒值；时钟失败或无法取得有效值时返回0
    */
    static uint64_t now();

    /** 校验节点数、负上限、登记规模与寻址溢出
    @param [in] config 节点数配置，最大容量仅允许 -1 或不小于初始容量；借用至返回
    @param [in] entryOnly 外部模式不预留逐项载荷节点空间
    @param [out] limit 本机寻址与配置共同限制的最大物理节点数
    @return true表示配置可寻址且limit有效；false表示配置不合法
    */
    static bool validate(const LockFreeQueuePoolConfig& config, bool entryOnly, size_t& limit);

    /** 一次申请块描述、节点和发布段存储；仅初始化分配位图
    @param [in] amount 待申请的物理节点数，已取得相同数量的额度
    @param [in] initial 是否基础块，基础块预留一个哨兵额度
    @return 本池拥有的新块，失败返回nullptr；发布前由申请者独占，释放须调用deleteBlock
    */
    Block* createBlock(size_t amount, bool initial);

    /** 释放无人访问的整块；静止销毁时逐项析构仍有效的载荷
    @param [in,out] block 独占并移交销毁的块，删除后原地址不可再用
    @param [in] empty 是否已经证明全空且无人引用；true 可跳过载荷扫描
    */
    static void deleteBlock(Block* block, bool empty = false);

    /** 从当前独占登记槽私有批次取出一个未构造载荷的节点
    @param [in,out] record 本次操作独占的登记槽；借用至返回
    @return 本调用领取的节点或额度标识；私有缓存为空时返回nullptr
    */
    Node* takeCached(Record& record);

    /** 从已领取的值节点位图取一项，只将余下位写回缓存
    @param [in,out] record 独占登记，已保存批次所属块及位图字下标
    @param [in] cached 当前登记独占的非零位图
    @return 本次占用且尚未构造载荷的值节点
    */
    static Node* takeValue(Record& record, uint32_t cached);

    /** 唯一消费者按位图字合并归还值池额度，Fixed 为 true 时所有节点均在唯一块
    @param [in,out] nodes 本次归还的不同值节点，外部载荷借用的额度仍以节点地址表示
    @param [in] count 归还数，2 至 64
    @param [in] externalOwners 可为空，非空元素标记外部载荷，不可按内部值析构
    */
    template <bool Fixed>
    void releaseValueNodes(Node* const* nodes, size_t count, Block* const* externalOwners);

    /** 计算本次可缓存的批量上限，仅用于调节批量，所有权仍由后续 CAS 确认
    @param [in] fixed 当前代是否为不可增长的单块池
    @param [out] shareLastBatch 固定池尾批是否需要逐项共享
    @return 最少 1，值池最多 32，外部额度池最多 128
    */
    size_t claimBatch(bool fixed, bool& shareLastBatch) const;

    /** 从受保护的开放块领取有界节点批次；关闭竞争必须回滚
    @param [in,out] block 受保护或调用者独占的块；借用至返回
    @param [in,out] record 本次操作独占的登记槽；借用至返回
    @return 从本块领取的节点或额度标识；无可用额度或关闭竞争失败时返回nullptr
    */
    Node* takeBlock(Block* block, Record& record);

    /** 固定池直取唯一块，可增长池沿受保护块链领取；遍历中断写入 record 的竞争状态
    @param [in,out] record 本次操作独占的登记槽；借用至返回
    @return 已领取的节点或额度标识；遍历中断或未发现可领取存储时返回nullptr
    */
    Node* findNode(Record& record);

    /** 发布保护并验证块链头；重试只依赖竞争进展
    @param [in,out] record 本次操作独占的登记槽；借用至返回
    @return 由record主保护覆盖的链头；无块或验证被竞争中断时返回nullptr
    */
    Block* protectedFirst(Record& record);

    /** 先保护后继，再验证仍连接的前驱；次保护向主保护转交
    @param [in] block 受保护或调用者独占的块；借用至返回
    @param [in,out] record 本次操作独占的登记槽；借用至返回
    @return 由record主保护接手的后继块；链尾或验证被中断时返回nullptr
    */
    Block* protectedNext(Block* block, Record& record);

    /** 按次保护、主保护顺序扫描；避免遗漏保护转交窗口
    @param [in] block 受保护或调用者独占的块；借用至返回
    @return true表示至少一条主保护或次保护仍引用该块，不能释放
    */
    bool protectedBlock(Block* block) const;

    /** 检查发布段保护；只可取得已空闲登记槽后清除其旧提示保护
    @param [in] segment 受保护或独占的发布段；借用至返回
    @return true表示活跃或绑定登记仍保护该段；false表示本次扫描未发现此类保护
    */
    bool protectedSegment(Segment* segment) const;

    /** 检查整块空闲候选；释放还必须关闭、摘除并通过保护扫描
    @param [in] block 受保护或调用者独占的块；借用至返回
    @return true表示节点额度及发布段均已归还；仍须另行验证摘链和保护条件
    */
    bool completelyFree(Block* block) const;

    /** 尝试归还不活跃登记槽的私有缓存；不等待暂停生产者
    @param [in,out] caller 当前申请者独占记录，不回收它自身的缓存
    @param [in] registered 本次扫描前读取的登记槽使用上界
    @return true表示至少归还了一个其他空闲登记的缓存批次；不会等待活跃登记
    */
    bool reclaimCaches(Record& caller, size_t registered);

    /** 调用一次策略、原子预留额度并发布增长块；失败退还预留
    @param [in,out] record 本次操作独占的生产者登记；指定 push 或 tryPush 的竞争重试方式
    @param [in] required 已实际领取失败时为true；只有观察到新的容量或消费进展且空闲量超过阈值，才取消本次必要扩容并重新领取
    @return Success表示本次增长已完成或已无增长需要；失败返回策略、资源、竞争或分配状态
    */
    LockFreeQueueResult grow(Record& record, bool required = false);

    /** 合成可复用空闲快照；混合快照溢出按零处理，不作为位图接纳许可
    @return 当前可复用节点额度的弱一致数量，不作为独占领取凭据
    */
    size_t available() const;

    /** 复用或申请有界辅助发布段；不突破登记槽总量限制
    @param [in,out] record 本次操作独占的登记槽；借用至返回
    @param [out] result 申请结果；指针形式允许 nullptr 表示忽略结果
    @return 本调用独占且已重置的辅助段；失败返回nullptr并按需填写result
    */
    Segment* acquireAuxiliary(Record& record, LockFreeQueueResult* result);

    /** 为本次段领取保留不回绕的序号，耗尽显式拒绝新发布
    @param [out] result 申请结果；指针形式允许 nullptr 表示忽略结果
    @param [in,out] record 本次操作独占的生产者登记；指定竞争重试方式
    @return true 表示已成功递增序号；false表示竞争中断或序号耗尽，并按需填写result
    */
    bool reserveGeneration(LockFreeQueueResult* result, Record& record);

    /** 禁止复制或移动；所有权、登记与原子状态不能按位转移
    @param [in] other 禁止复制或移动的源对象
    */
    LockFreeQueueArena(const LockFreeQueueArena& other) = delete;

    /** 禁止复制或移动；所有权、登记与原子状态不能按位转移
    @param [in] other 禁止复制或移动的源对象
    @return 不可调用；此赋值操作已禁用
    */
    LockFreeQueueArena& operator=(const LockFreeQueueArena& other) = delete;

};

#include "LockFreeQueueArena.inl"
#include "LockFreeQueueArenaAllocation.inl"
#include "LockFreeQueueArenaMaintenance.inl"
#include "LockFreeQueueArenaAuxiliary.inl"