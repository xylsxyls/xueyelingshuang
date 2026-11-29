#pragma once
#include "NetWorkMacro.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "NetWorkQueueConfig.h"

// 原生宿主桥实际存储池；初始化前配置，各实例独立持有存储，配置不表示消息条数配额
struct NetWorkAPI NetWorkHostPools
{
public:
    // 已复制但尚未交付的正文，包含正在执行回调借用的缓冲
    NetBufferPoolConfig m_bodies;
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    // 连接入口对象，快照和迟到回调仍持有时不提前归还
    LockFreeHashMapPoolConfig m_mail;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    // 输入记录，从生产者复制前到观察者回调退出始终占用实际槽
    LockFreeHashMapPoolConfig m_records;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    // 跨线程连接索引节点，包含基础库退役及快照开销
    LockFreeHashMapPoolConfig m_index;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    // 跨线程输入队列，owner导入后归还队列节点，记录和正文继续保留
    NetWorkQueueConfig m_incoming;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 活动连接索引的桶数，必须为正
    size_t m_indexBuckets;
    // 每轮从输入队列取出的最大记录数，必须为正
    uint32_t m_inputBudget;
    // 每轮向宿主交付的最大次数，必须为正
    uint32_t m_deliveryBudget;
    // 连续通告连接后让出一次数据交付机会的阈值，必须为正
    uint32_t m_announcementBudget;
    // 每轮队列及索引的维护量，必须为正
    size_t m_maintenanceBudget;
    // 入口 CAS 连续竞争多少次后让步，须为正
    uint32_t m_contentionYield;

public:
    /** 默认小额预热，记录及连接对象按实际槽大小设置8MiB最大存储，可由调用方覆盖
    */
    NetWorkHostPools();
};