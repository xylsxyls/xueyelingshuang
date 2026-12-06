#pragma once
#include "AccountServerState.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"

// 专用工作执行者拥有账号库连接，网络Task只排队，不运行慢密码推导。
class AccountDatabaseTask : public CTask
{
  public:
    /** 借用覆盖整个任务的共享状态
    @param [in] configuration 已校验配置
    @param [in] state 队列及停止状态
    @param [in] workerIndex 固定执行者序号，0创建根服务
    */
    AccountDatabaseTask(const AccountServerConfiguration& configuration, AccountServerState& state, uint32_t workerIndex = 0);

    /** 构造/执行/关闭同一数据库服务句柄
    */
    virtual void doTask();

    /** 唤醒停止，由所属执行者释放资源
    */
    virtual void stopTask();

  private:
    /** 验证根产品，提交前取消校验，生成共享RPC响应
    @param [in] service 当前工作执行者服务句柄
    @param [in,out] request 当前请求
    @return NI_OK或编码错误
    */
    int32_t execute(AccountServiceHandle service, AccountServerRequest& request);

  private:
    AccountServerConfiguration m_configuration;
    AccountServerState& m_state;
    // 仅0创建共享配置根，最后一个执行者为短查询预留
    uint32_t m_workerIndex;
};