#pragma once
#include "NetBufferPoolConfig.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"

// 单个提交实例的索引和入口队列策略，随 configurePools 一起在 start 前生效
struct NetInterfaceAPI NetSenderSubmissionOptions
{
public:
    // 请求索引的桶数，0 使用基础库默认值
    size_t m_requestBuckets;
    // 同步回执索引的桶数，与请求索引独立
    size_t m_receiptBuckets;
    // 分散生产者计数，适用于多生产者
    bool m_distributedCounters;
    // 启用基础队列的可撤销预留实现
    bool m_cancelableReservations;
    // 基础队列自动维护触发间隔，至少1
    uint32_t m_maintenanceInterval;
    // 每次自动维护的工作预算，至少1
    size_t m_maintenanceBudget;
    // 底层队列开始容量休眠前的重试次数；0 表示直接进入休眠阶段，仅在等待容量的操作中使用
    uint32_t m_capacityRetriesBeforeSleep;
    // 底层队列的容量休眠毫秒数，至少1；网关提交在满池时直接返回背压
    uint32_t m_capacitySleepMilliseconds;
    // 基础队列消费者的让步间隔，1至65536
    uint32_t m_consumerYieldInterval;
    // owner一次从入口领取的最多批数，默认8，至少1
    uint32_t m_inputBatchBudget;
    // 每批最多领取的完整项数，范围1至32，默认32
    uint32_t m_inputBatchSize;
    // owner 每轮分别交给入口队列、请求索引和回执索引的维护预算，均至少1
    size_t m_queuePollBudget;
    // 请求索引回收与查找维护的单轮预算
    size_t m_requestPollBudget;
    // 回执索引回收与查找维护的单轮预算
    size_t m_receiptPollBudget;
    // 同步 DATA 在交付前的本地期限毫秒，至少1，独立于业务请求的应答期限
    uint32_t m_deliveryTimeoutMs;
    // 入口节点增长策略，空表示使用基础队列默认策略
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeQueueGrowPolicy m_growPolicy;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 入口节点回收策略，空表示使用基础队列默认策略
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeQueueShrinkPolicy m_shrinkPolicy;
#ifdef _MSC_VER
#pragma warning(pop)
#endif

public:
    /** 使用两个128桶索引、分散计数和基础队列的默认维护策略
    */
    NetSenderSubmissionOptions();
};

// 提交层全部物理存储配置；初始化前按实际基础池契约配置，不另设消息条数阈值
struct NetInterfaceAPI NetSenderSubmissionPools
{
public:
    // 请求身份和生命周期记录
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeHashMapPoolConfig m_requests;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 普通长DATA/同步流记录；异步短DATA直接由m_queue节点存储，不占本池
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeHashMapPoolConfig m_frames;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // ACK和取消记录，与普通数据隔离
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeHashMapPoolConfig m_controls;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 并发请求身份
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeHashMapPoolConfig m_fronts;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 同步交付回执，与业务应答隔离
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeHashMapPoolConfig m_receipts;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // RPC/同步及控制的提交记录；异步DATA由队列内联或m_frames拥有，不重复占输入槽
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeHashMapPoolConfig m_inputs;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // RPC/同步正文所有权记录；异步DATA由帧记录直接拥有
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeHashMapPoolConfig m_payloads;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 控制正文所有权记录
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeHashMapPoolConfig m_controlPayloads;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 请求索引含退役节点
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeHashMapPoolConfig m_requestIndex;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 回执索引含退役节点
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeHashMapPoolConfig m_receiptIndex;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // MPSC入口实际节点和生产者记录；异步DATA的至多64字节正文内联在节点中
    // owner持有32个入口项和对应的32个命令工作位，上一批完整释放后复用
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeQueuePoolConfig m_queue;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 普通正文的五级物理池；异步DATA的64字节内联正文不占此池
    NetBufferPoolConfig m_bodies;
    // 控制正文独立保留，避免普通正文耗尽后无法取消
    NetBufferPoolConfig m_controlBodies;

public:
    /** 默认元数据池各约8MiB物理槽预算，正文按大小类独立配置；允许调用者更换初值、上限和增长策略
    */
    NetSenderSubmissionPools();
};