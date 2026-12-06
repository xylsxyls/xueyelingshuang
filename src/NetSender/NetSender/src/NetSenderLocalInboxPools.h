#pragma once
#include "NetSenderMacro.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"

// IPC接收资源配置；数据、控制和未知OPEN隔离实际存储，不再设置每通道包数门槛
struct NetSenderAPI NetSenderLocalInboxPools
{
public:
    // 路由表固定桶数，默认128，须大于零
    size_t m_routeBuckets;
    // 每次从跨线程入口导入的最大消息数，默认1344，须大于零
    uint32_t m_importBudget;
    // 每次导入后对入口队列和路由池分别维护的预算，默认各16
    uint32_t m_queueMaintenance;
    // 路由表维护预算，与入口队列独立
    uint32_t m_routeMaintenance;
    // 停止并清除路由后归还退役槽的维护预算，默认128
    uint32_t m_clearMaintenance;
    // 已识别通道数据的正文槽，直到TLS或透明协议消费完成才归还
    NetBufferPoolConfig m_data;
    // ACK和END独立正文槽，数据满池不会占用此池
    NetBufferPoolConfig m_control;
    // 未识别OPEN独立正文槽，洪泛不挪用已建通道的数据或控制池
    NetBufferPoolConfig m_open;
    // 回调MPSC入口节点池，出队后正文仍继续占用对应正文池
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeQueuePoolConfig m_queue;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 并发路由索引实际池，包含候选和退役节点
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeHashMapPoolConfig m_routes;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 入口队列增长策略；空使用基础队列默认算法，调用方提供的策略可被生产者并发调用
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeQueueGrowPolicy m_queueGrowPolicy;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 入口队列缩容策略；空关闭自动缩容，由唯一消费者维护时调用
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LockFreeQueueShrinkPolicy m_queueShrinkPolicy;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 每消费多少项触发队列自动维护，默认64，至少1；独立于每次导入后的显式维护
    uint32_t m_queueMaintenanceInterval;
    // 每次自动维护的工作预算，默认8，至少1
    size_t m_queueMaintenanceBudget;
    // 消费者每累计多少项协作让步，范围1至65536，默认4096
    uint32_t m_queueConsumerYieldInterval;
    // 队列等待容量前的重试数，默认4096，0表示直接进入休眠阶段；收件回调遇满即返回
    uint32_t m_queueCapacityRetriesBeforeSleep;
    // 队列等待容量时每次休眠毫秒数，默认1，至少1；收件回调不等待容量
    uint32_t m_queueCapacitySleepMilliseconds;
    // 分散生产者计数，默认false使用统一计数
    bool m_queueDistributedCounters;
    // 并发入队按最终有效预约排序，默认false按成功发布排序；同一生产者保持FIFO
    bool m_queueCancelableReservations;

public:
    /** 采用可增长的默认物理池；maximumCapacity均由基础池直接执行
    */
    NetSenderLocalInboxPools();
};