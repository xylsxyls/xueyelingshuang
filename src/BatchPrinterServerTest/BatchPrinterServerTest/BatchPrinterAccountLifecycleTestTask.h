#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>

/** 多个独立宿主同时创建、读取及销毁产品账号句柄，使用不可连接的诊断PID。 */
class BatchPrinterAccountLifecycleTestTask : public CTask
{
public:
    /** 建立尚未获准开始的测试任务。 */
    BatchPrinterAccountLifecycleTestTask();
    /** 收到统一起跑信号后执行有限次完整生命周期。 */
    void doTask() override;
    /** 解除尚未开始的等待，允许测试超时清理。 */
    void stopTask() override;
    // 每个工作者先报告就绪，负责人再统一发放起跑许可。
    Semaphore m_ready;
    Semaphore m_start;
    std::atomic<bool> m_passed;
private:
    std::atomic<bool> m_exit;
};