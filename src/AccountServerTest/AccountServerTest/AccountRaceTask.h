#pragma once
#include "AccountDatabaseTestCases.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>

// 两个真实工作线程各自打开独立MySQL连接，同时提交同一订单。
class AccountRaceTask : public CTask
{
public:
    /** 保存测试独占输入，等待同步起跑
    @param [in] path 测试库
    @param [in] token 有效测试令牌
    @param [in] order 同一订单
    @param [in] gate 起跑信号
    */
    AccountRaceTask(const std::string& path, const std::string& token, const AccountMathOrder& order, Semaphore& gate);

    /** 有界重试BUSY，其余结果保留给独立断言
    */
    virtual void doTask();

    /** 取消等待，不关闭其他线程的数据库
    */
    virtual void stopTask();

public:
    std::atomic<bool> m_done;
    std::atomic<int32_t> m_result;
    std::atomic<int64_t> m_until;

private:
    std::string m_path;
    std::string m_token;
    AccountMathOrder m_order;
    Semaphore& m_gate;
    std::atomic<bool> m_stop;
};