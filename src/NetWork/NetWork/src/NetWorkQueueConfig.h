#pragma once
#include "NetWorkMacro.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"

// NetWork 的指针值队列。容量、生产者和增长通知使用基础队列的同名成员。
struct NetWorkQueueConfig : public LockFreeQueuePoolConfig
{
public:
    // 增长和缩容策略分别为空时采用基础队列的默认行为
    LockFreeQueueGrowPolicy m_grow;
    // 可按空闲时间决定回收量
    LockFreeQueueShrinkPolicy m_shrink;
    // 每消费多少项执行一次自动维护，必须为正
    uint32_t m_maintenanceInterval;
    // 每次自动维护的最大工作量，必须为正
    size_t m_maintenanceBudget;
    // 消费者让步间隔，范围 1 至 65536
    uint32_t m_consumerYield;
    // 等容量前的快速重试次数，零表示直接进入休眠阶段
    uint32_t m_capacityRetries;
    // 容量退避的休眠毫秒数，必须为正
    uint32_t m_capacitySleepMs;
    // 是否分散生产者计数
    bool m_distributedCounters;
    // 是否按可取消的预约顺序发布
    bool m_cancelableReservations;

public:
    /** 沿用基础队列池的默认容量，设置维护预算、容量退避和生产者预约策略
    */
    NetWorkAPI NetWorkQueueConfig();

    // 基础池配置赋值仅替换继承的池设置。
    using LockFreeQueuePoolConfig::operator=;

    /** 把所有设置应用于尚未初始化的实际队列，失败时由创建者放弃本实例。
    @param [in,out] queue 本次创建的值队列；其消费方式要求保留值节点
    @return 首个配置错误或 LockFreeQueueSuccess
    */
    template<class T> LockFreeQueueResult apply(LockFreeQueue<T>& queue) const;
};

#include "NetWorkQueueConfig.inl"