#pragma once
#include "LumaPlayerAccount.h"
#include <QObject>
#include <QTimer>
#include <QElapsedTimer>

class LumaPlayer;

/** 真实Qt窗口和真实账号网络任务；服务进程由外层独立测试宿主拥有。 */
class LumaAccountGuiProbe : public QObject
{
public:
    LumaAccountGuiProbe(LumaPlayer* player, const std::shared_ptr<LumaPlayerAccountTask>& task, const QString& output,
        bool connectionRecovery = false);
    void start();
    bool completed() const;
    /** 有界并发测试，使用真实桌面发送器并核对每次请求结算
    @param [in] clients 独立账号任务数，1至8
    @param [in] seconds 暖机后的查询窗口，1至30秒
    @param [in] output 独占报告目录
    @return 真实请求全部结算、阈值和资源收尾符合预期时返回0
    */
    static int32_t runLoad(int32_t clients, int32_t seconds, const QString& output);
    /** 通过真实Account C接口验证缓存校时、到期及非法负时间，不连接服务
    @param [in] output 独占报告目录
    @return 所有状态边界符合预期时返回0
    */
    static int32_t runStateTests(const QString& output);

private:
    void tick();
    void finish(bool success, const QString& reason);
    /** 从实际播放器标题区域触发指定入口
    @param [in] recharge true点击充值，false点击账户
    */
    void clickTitle(bool recharge);
    LumaPlayer* m_player;
    std::shared_ptr<LumaPlayerAccountTask> m_task;
    QString m_output;
    QString m_login;
    QTimer m_timer;
    QElapsedTimer m_elapsed;
    int32_t m_stage;
    int64_t m_entered;
    bool m_completed;
    // 独立解析服务端算术题后计算的答案
    QString m_answer;
    // 正确答复提交前UTC秒，校验180秒有效期下界
    uint64_t m_answerSubmittedUtc;
    // 首次已完成订单的到期值，重复提交必须不变
    uint64_t m_grantedUntil;
    // 0等待打开失败页，1等待超时及外层服务就绪，2已进入原账户闭环
    int32_t m_recoveryStage;
};