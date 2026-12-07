#pragma once
#include "SplitViewerServerRequest.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <memory>
#include "Semaphore/SemaphoreAPI.h"

/** 一次有限业务分派；不等待数据库、Account或网络结果。 */
class SplitViewerServerDispatchTask : public CTask
{
public:
    /** 持有独立帧直至结果被网络执行者消费。
    @param [in] request 唯一工作快照，业务线程独占修改其结果
    @param [in] wake 结果发布后通知网络执行者；独立执行任务时可为空
    */
    explicit SplitViewerServerDispatchTask(const std::shared_ptr<SplitViewerServerRequest>& request,
        const std::shared_ptr<Semaphore>& wake = std::shared_ptr<Semaphore>());
    /** 在业务执行者校验命令/线格式并发布唯一完成。 */
    void doTask() override;
    /** 仅置取消标志，允许与执行并发。 */
    void stopTask() override;
private:
    // 原始帧和结果的共同生命周期。
    std::shared_ptr<SplitViewerServerRequest> m_request;
    // 独立持有完成通知，线程退出顺序不影响其寿命。
    std::shared_ptr<Semaphore> m_wake;
    // 协作停止，不在StopTask释放资源或调用管理器。
    std::atomic<bool> m_exit;
};