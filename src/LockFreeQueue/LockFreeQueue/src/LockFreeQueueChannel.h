#pragma once

#include "LockFreeQueueChannelModels.h"
#include "LockFreeQueueProgress.h"
#include <stddef.h>
#include <stdint.h>
#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
#include <intrin.h>
#endif

// 每条调用线程独享的交付采样，只保存数值标识，不拥有或解引用队列、登记和业务数据。
struct LockFreeQueueShareSample
{
    // 采样所属通道的地址数值，只用于匹配同一条线程最近使用的队列。
    uintptr_t m_key;
    // 最近一次参与统计的时间片编号，模 2^24。
    uint32_t m_epoch;
    // 上次看到的全队列累计采样数，模 2^20。
    uint32_t m_total;
    // 本线程领先于同时活跃生产者的累计份额，负数表示落后。
    int32_t m_lead;
    // 还需成功提交多少项才再取样。
    uint8_t m_skip;
    // 距离允许再次短暂退避的采样次数。
    uint8_t m_cooldown;
};

// SegmentPool contract:
// acquire(): exclusive, reset, non-null segment OR explicit allocation failure.
// release(candidate): return an unpublished, exclusively owned candidate.
// retire(segment): sole consumer; do not reset/free until all hazards exclude it.
// Pool operations must never wait for a particular paused participant.
template <class Node, class SegmentPool, class RecordType>
class LockFreeQueueChannel
{
public:
    typedef LockFreeQueueChannelSegment<Node> Segment;
    typedef RecordType Record;

    /** 借用首段并建立唯一消费者游标；发布段的分配及销毁由SegmentPool负责
    @param [in] first 当前生命周期首段，nullptr 表示未初始化
    */
    explicit LockFreeQueueChannel(Segment* first);

    /** 重置独占或外部静止状态；不得与仍借用该对象的线程并发
    @param [in] first 当前生命周期首段，nullptr 表示未初始化
    @param [in] cancelableReservations 是否使用可取消预约顺序，默认保持发布 CAS 顺序
    */
    void reset(Segment* first, bool cancelableReservations = false);

    /** 外部静止时设置消费者的有界协作间隔，重置剩余预算
    @param [in] operations 由所属队列验证为1..65536的操作数量
    */
    void configureConsumerYieldInterval(uint32_t operations);

    /** 成功发布且已释放临时登记后，按调用线程采样并主动让出过多的执行机会
    */
    void balanceProducers();

    /** 检查采样计数的原子操作能否无锁执行
    @return 平台可无锁访问该计数时为 true
    */
    bool shareLockFree() const;

    /** 将完整载荷以槽位 CAS 发布；成功后生产者不再解引用载荷
    @param [in,out] node 本次操作拥有或唯一消费者借用的非空节点
    @param [in,out] record 本次操作独占的登记槽；借用至返回
    @param [in,out] pool 发布段申请回收适配器；借用至返回
    @return true表示载荷已发布并转交队列；false表示未提交，调用者仍须回滚自己的额度
    */
    bool publish(Node* node, Record& record, SegmentPool& pool);

    /** 唯一消费者封闭观察为空的当前段；最多一个未消费封口，不生成空段链
    @param [in,out] pool 发布段申请回收适配器；借用至返回
    @return true表示已建立本次封口；观察非空、已有待消费封口或后继段申请失败时返回false
    */
    bool seal(SegmentPool& pool);

    /** 取得当前首项的短期借用；默认方式最多跨一个段，预约方式可越过冻结范围内的空洞
    @param [in,out] pool 发布段申请回收适配器；借用至返回
    @return 当前就绪载荷的编码地址，借用至消费提交；空观察或未初始化返回nullptr
    */
    Node* front(SegmentPool& pool);

    /** 唯一消费者只读探测当前首槽，不推进段或消费游标
    @return false 表示观察到首槽为空或尚未初始化；true 表示可能就绪，需要正常 front 确认
    */
    bool possiblyReady() const;

    /** 复用 front 已读取的首槽，读取同段连续就绪的前缀，不移动消费位置
    @param [in] firstNode 当前消费位置上刚由 front 返回的地址，空指针表示无可用项
    @param [out] nodes 可为空，非空时至少容纳 min(maximum,256) 个 Output 指针
    @param [in] maximum 本次最多观察数量
    @param [in] clearMask 只可包含发布地址携带的标记位，调用方保证清除后为 Output 地址
    @return 当前段的就绪前缀长度，仅唯一消费者调用
    */
    template <class Output>
    size_t readyPrefix(Node* firstNode, Output** nodes, size_t maximum, uintptr_t clearMask = 0) const;

    /** 输出赋值成功后推进唯一消费者游标；仅消费当前段已经观察到的就绪前缀
    @param [in] count 已经成功赋值的连续项数，不越过当前段边界；零表示未消费
    */
    void consume(size_t count = 1);

    /** 唯一消费者取得当前头段；借用至下一次段切换
    @return 当前头段的借用地址，未初始化时为nullptr；不得保存到下一次段切换之后
    */
    Segment* consumerSegment() const;

private:
    // 初始化后冻结；预约模式允许唯一登记生产者省去预约，新增登记后转入通用预约路径
    bool m_cancelableReservations;
    // Sole-consumer cache of irreversible registration history; reset only when quiescent.
    bool m_reservedConsumerConcurrent;
    // 每次投递读取的冻结模式与消费者游标隔离，避免只读配置被游标写入反复失效
    char m_configurationPadding[64];
    // 唯一消费者的当前段
    Segment* m_head;
    // 唯一消费者当前逻辑槽位
    size_t m_headIndex;
    // 当前槽的稳定地址；段末及未初始化时为空，避免空检查重复计算映射下标
    LockFreeQueueAtomic<uintptr_t>* m_frontCell;
    // 唯一消费者尚未越过的部分封口，防止生成空段链
    Segment* m_pendingSeal;
    // 唯一消费者距离下次协作记账阈值的剩余额度，范围1..m_consumerInterval
    uint32_t m_consumerRemaining;
    // 初始化前设置的记账阈值，范围1..65536；reset保留配置
    uint32_t m_consumerInterval;
    // 缓存行隔离填充，不承载业务状态
    char m_consumerPadding[64];
    // 发布尾段或已验证的前缀提示，均不预占载荷位置
    LockFreeQueueAtomic<Segment*> m_tail;
    // 缓存行隔离填充，不承载业务状态
    char m_tailPadding[56];
    // 高 24 位为时间片，中间 20 位为累计取样数，低两组 10 位为前片和本片参与数。
    LockFreeQueueAtomic<uint64_t> m_share;

private:
    /** 读取单调时钟，按 512 毫秒分片，仅供线程参与度估算
    @return 低 24 位时间片序号
    */
    static uint32_t shareEpoch();

    /** 低频更新成功量，超过公平份额时做一次有限退让
    @param [in,out] sample 当前线程独占的采样记录，不保存业务对象的引用
    */
    void updateShare(LockFreeQueueShareSample& sample);

    /** 累积唯一消费者的实际工作；达到有界预算后让出调度机会
    @param [in] count 本轮消费或探测数量；0不计费，达到剩余额度只让步一次，超额不结转
    */
    void advanceConsumer(size_t count = 1);

    /** 重置有界消费者预算并让出执行机会，隔离低频调度调用
    */
    void yieldConsumer();

    /** 越过一个已结束的段；冷路径不扩大常见首槽读取的内联代码
    @param [in,out] pool 发布段回收适配器
    @return 下一段首项或空指针
    */
    Node* advance(SegmentPool& pool);

    /** 唯一消费者从非空头段切换到已链接的下一段并退役旧段
    @param [in,out] pool 发布段回收适配器
    @return 已切换返回 true，尚无后继时不改游标并返回 false
    */
    bool advanceSegment(SegmentPool& pool);

    /** 接续已满尾段，或由唯一消费者封闭空闲头段；不提交任何载荷
    @param [in,out] segment 生产者持续保护的尾段，或消费者持有的头段
    @param [in,out] pool 段申请与未发布候选段归还接口
    @param [in,out] record 生产者独占登记，传 nullptr 表示消费者封段并只从初始池取段
    @return 后继已链接时返回 true，申请失败返回 false，尾提示允许被其他线程先推进
    */
    bool advanceTail(Segment* segment, SegmentPool& pool, Record* record);

    /** Publish by slot CAS; Reserved selects the sole-reservation transition checks
    @param [in,out] node This producer's fully constructed, still-private node
    @param [in,out] record Exclusively held producer record
    @param [in,out] pool Segment allocation and registration view
    @return True after this node's publication; false leaves it with the caller
    */
    template <bool Reserved>
    bool publishSequential(Node* node, Record& record, SegmentPool& pool);

    /** 保护并验证尾段。保护对象变化或旧保护被清除时重置位置提示，发布保护并复查尾指针
    @param [in,out] record 本次操作独占的登记槽；借用至返回
    @return 通过尾段验证并由record保护的段；try竞争中断返回nullptr，保护随本操作或租约管理
    */
    Segment* protect(Record& record);

    /** 默认模式推进已发布前缀；预约切换时使完成槽对有界空洞扫描可见
    @param [in,out] segment 受保护或独占的发布段；借用至返回
    @param [in] position 当前段已确认的发布前缀长度，段末允许为 256
    */
    static void help(Segment* segment, size_t position);

    /** 发布段结束标记；任何生产者均可帮助，不能等待原关闭者
    @param [in,out] segment 受保护或独占的发布段；借用至返回
    @param [in] position 预约模式为实际读取的尾游标，普通模式为已确认的发布前缀长度
    */
    void close(Segment* segment, size_t position);

    /** 预约方式发布完整载荷，预约被取消则重新选择位置；不转交失败载荷
    @param [in,out] node 本调用独占的完整载荷
    @param [in,out] record 本调用独占并持续保护发布段的登记
    @param [in,out] pool 发布段申请和归还接口
    @return 是否成功提交载荷；失败发生在所有权转交前
    */
    bool publishReserved(Node* node, Record& record, SegmentPool& pool);

    /** 唯一消费者跳过可取消预约；首次空观察冻结范围，不追赶后来的无限发布
    @param [in,out] pool 发布段退休接口
    @return 已发布载荷，或在本次观察范围内为空
    */
    Node* frontReserved(SegmentPool& pool);

    /** 唯一消费者在冻结的末段内寻找已提交项，用于判断能否取消前面的预约
    @param [in] boundaryIndex 此段内观察上界，不超过段容量
    @return 当前游标到上界之前是否存在已发布的项，不移动消费游标
    */
    bool publishedBefore(size_t boundaryIndex);

    /** 禁止复制或移动；所有权、登记与原子状态不能按位转移
    @param [in] other 禁止复制或移动的源对象
    */
    LockFreeQueueChannel(const LockFreeQueueChannel& other) = delete;

    /** 禁止复制或移动；所有权、登记与原子状态不能按位转移
    @param [in] other 禁止复制或移动的源对象
    @return 不可调用；此赋值操作已禁用
    */
    LockFreeQueueChannel& operator=(const LockFreeQueueChannel& other) = delete;

};

#include "LockFreeQueueChannel.inl"