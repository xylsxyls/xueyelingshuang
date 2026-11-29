#pragma once
#include "NetWorkQueueConfig.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <memory>

// 每类协议执行者的启动配置。仅由唯一生命周期 owner 在工作者创建前替换。
struct NetWorkWorkerConfig
{
public:
    // 创建、连接及释放命令队列，各工作者独立分配
    NetWorkQueueConfig m_commands;
    // 空时沿用任务管理器的默认线程配置；设置时复制显式对象，其策略捕获的外部状态由调用者维护
    std::shared_ptr<const CTaskThreadConfig> m_thread;
    // 每轮最多执行的生命周期命令数，须为正
    uint32_t m_commandBudget;
    // 单个执行者的活动会话数上限，-1 不限，0 拒绝登记新会话
    int64_t m_maximumClients;
    // 等待事件的最长毫秒数，须为正且不超过 INT32_MAX
    uint32_t m_idleWaitMs;
    // 本地等待的最长毫秒数，命令、提交和停止会提前唤醒，范围 1 至 INT32_MAX
    uint32_t m_fallbackWaitMs;
    // 无事件宿主或事件等待失败时，本执行者使用的本地通知和等待池
    SemaphoreConfig m_fallbackSignal;

public:
    /** 默认每轮处理64条命令，客户端数不设上限，沿用管理器的线程配置
    */
    NetWorkAPI NetWorkWorkerConfig();
};