#pragma once
#include "CookApiService.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"

/** 一个已认证请求的有限Task；只在工作线程执行并把结果交回网络 */
class CookGatewayWorker : public CTask
{
  public:
    /** 宿主保证两个引用存活至实际退出
    @param [in] api 业务实现
    @param [in] queue 有界工作队列
    @param [in] call 独占请求和取消身份
    */
    CookGatewayWorker(CookApiService& api, CookGatewayQueue& queue, const std::shared_ptr<CookGatewayCall>& call);
    /** 执行已认证业务并排队回复 */
    virtual void doTask();
    /** 通知协作停止，排队请求返回取消 */
    virtual void stopTask();

  private:
    CookApiService& m_api;
    CookGatewayQueue& m_queue;
    // 请求由Task持有至实际完成，网络只能写取消标志
    std::shared_ptr<CookGatewayCall> m_call;
    // 管理器协作停止，不复用取消后的Task
    std::atomic<bool> m_exit;
};