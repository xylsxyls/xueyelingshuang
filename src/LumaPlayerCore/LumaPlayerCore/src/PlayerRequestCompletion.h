#pragma once
#include "PlayerCompletionTask.h"
#include <memory>

/** 执行凭据；投递决定与执行结果都到齐后发布已预分配信封，未执行默认Canceled
*/
class PlayerRequestCompletion
{
public:
    /** 提交前准备信封，不调用宿主
    @param [in] request 请求参数副本
    @param [in] callback 回调副本
    @param [in] dispatcher 借用期通过shared_ptr延长，生产者结束后才停止
    */
    PlayerRequestCompletion(const LumaPlayerCoreRequest& request,
        const LumaPlayerCoreCompletionCallback& callback,
        const std::shared_ptr<PlayerCompletionTask>& dispatcher);

    /** 发布终态，不分配内存，不直接执行宿主回调
    */
    ~PlayerRequestCompletion();

public:
    /** 通知提交是否成功。执行可能早于投递接口返回。 */
    void submitted(bool accepted);

    /** 执行者填好结果后通知分发线程；重复通知无副作用。 */
    void finish();

    // 唯一执行者填写的预分配信封
    std::shared_ptr<PlayerCompletionDelivery> m_delivery;

private:
    enum CompletionPhase
    {
        // 提交函数已返回接纳决定。
        SubmissionKnown = 1,
        // 执行结果已经写入或任务已取消。
        ExecutionFinished = 2,
        // 已接纳，向宿主发送结果。
        Accepted = 4
    };

    /** 原子合并投递与执行状态，最后到达的一方只发布一次。 */
    void advance(unsigned flags);

    // 位0为已决定接纳，位1为已结束，位2为成功接纳。
    std::atomic<unsigned> m_phases;
    // 结果任务所有权
    std::shared_ptr<PlayerCompletionTask> m_dispatcher;
};