#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>

/** 受控延迟一个worker；超时和失败清理均唤醒，不依赖真实业务恰好执行很久
*/
class BatchPrinterServerTestGateTask : public CTask
{
public:
    /** 初始化测试屏障，只有被PostTask后才占用worker
    */
    BatchPrinterServerTestGateTask();
    /** 在所属执行线程处理本任务，异常转为终态并保留有序回收
    */
    void doTask() override;
    /** 只请求停止并唤醒等待，不等待当前线程退出
    */
    void stopTask() override;
    // 测试屏障通知：worker已进入受控任务
    Semaphore m_entered;
    // 测试屏障信号：允许受控任务结束；停止清理也会唤醒
    Semaphore m_release;
    // 跨线程停止标志；设置后停止接纳并协作退出，不强杀线程
    std::atomic<bool> m_exit;
};