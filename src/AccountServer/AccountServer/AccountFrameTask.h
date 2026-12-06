#pragma once
#include "AccountServerState.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"

// 有限入口任务：回调只复制并PostTask；校验在独立执行者，回复留网络执行者
class AccountFrameTask : public CTask
{
  public:
    /** 持有复制后的帧；共享状态覆盖线程回收
    @param [in] request 本次独占请求
    @param [in,out] state 有界网络邮箱
    */
    AccountFrameTask(const std::shared_ptr<AccountServerRequest>& request, AccountServerState& state);

    /** 校验原RPC期限、命令和产品，拷贝正文后交回网络邮箱
    */
    virtual void doTask();

    /** 仅置取消位
    */
    virtual void stopTask();

  private:
    // 当前帧和正文的强引用
    std::shared_ptr<AccountServerRequest> m_request;
    // 借用，宿主在入口线程回收后才销毁
    AccountServerState* m_state;
    // 管理器只提出协作取消
    std::atomic<bool> m_exit;
};