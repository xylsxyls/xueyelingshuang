#pragma once
#include "NetWorkMacro.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "NetWorkQueueConfig.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <memory>

// 原生文件后端的实际存储；生命周期owner在创建文件后端前配置，文件块大小遵守传输协议
struct NetWorkAPI NetWorkFilePools
{
public:
    // 复制输入和待读结果，结果被consume前始终占有实际缓冲
    NetBufferPoolConfig m_bodies;
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    // 请求对象，从接纳到结果被consume持续占有
    LockFreeHashMapPoolConfig m_entries;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    // 实际文件句柄记录，从打开到系统句柄关闭持续占有
    LockFreeHashMapPoolConfig m_files;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    // owner到文件执行者的交接队列，与结果持有的记录池独立
    NetWorkQueueConfig m_queue;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    // 本类文件任务专属线程配置；空时使用任务管理器默认配置，设置时复制显式对象，策略捕获的外部状态由调用者维护
    std::shared_ptr<const CTaskThreadConfig> m_thread;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    // 文件工作线程通知，独立于任务线程管理器使用的信号量
    SemaphoreConfig m_wake;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 空闲重查间隔，单位毫秒，须为正且不超过 INT32_MAX
    uint32_t m_idleWaitMs;
    // 空闲时队列维护量，须为正
    size_t m_maintenanceBudget;
    // 单次文件摘要读取的字节数，范围 1 至 65536；决定取消检查粒度
    uint32_t m_hashChunkBytes;

public:
    /** 默认预热128条记录，记录与句柄各约8MiB，队列按基础组件配置增长
    */
    NetWorkFilePools();
};