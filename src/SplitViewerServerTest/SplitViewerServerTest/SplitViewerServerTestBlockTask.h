#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>

/** 受控阻塞一个业务执行者，验证另一个执行者可以完成真实分派Task。 */
class SplitViewerServerTestBlockTask : public CTask
{
public:
    /** 借用两个通知，测试主线程收敛Task后才销毁通知。
    @param [in,out] started 已进入阻塞阶段
    @param [in,out] release 允许退出，不使用固定sleep模拟完成
    */
    SplitViewerServerTestBlockTask(Semaphore& started, Semaphore& release);
    /** 通知开始后等待测试放行。 */
    void doTask() override;
    /** 只置标志并唤醒，支持失败清理。 */
    void stopTask() override;
private:
    // 通知生命周期由测试作用域持有。
    Semaphore& m_started;
    Semaphore& m_release;
    // 原子取消状态。
    std::atomic<bool> m_exit;
};