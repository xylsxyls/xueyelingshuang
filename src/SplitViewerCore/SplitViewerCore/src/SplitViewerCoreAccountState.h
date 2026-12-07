#pragma once
#include "SplitViewerCoreMacro.h"
#include "SplitViewerCoreAccountCommand.h"
#include <stdint.h>
#include <string>

/** Account返回的显示快照，不包含令牌/密码，不作为离线授权。 */
struct SplitViewerCoreAPI SplitViewerCoreAccountState
{
    /** 初始化非法、未连接、无VIP的状态。 */
    SplitViewerCoreAccountState();
    // 真正网关服务握手已完成，不代表账户合法。
    bool m_connected;
    // Account确认的在线身份，断线/退出后清除。
    bool m_authenticated;
    // 当前请求或必要后续查询未完成。
    bool m_busy;
    // 网关本轮已停止；不可把它展示成仍在无限重试
    bool m_networkStopped;
    // 真实运输错误，与AccountResult分开
    int32_t m_networkError;
    // 真实运输底层诊断
    int32_t m_networkDetail;
    // AccountServer返回的演示答题渠道开关。
    bool m_mathEnabled;
    // 当前订单已取得可展示题目。
    bool m_orderReady;
    // 当前订单已由服务端确认完成。
    bool m_orderFulfilled;
    // Account订单返回的时长秒数，仅展示/核验，不在客户端发放。
    uint32_t m_orderDurationSeconds;
    // 既有AccountResult结果号，界面按Config翻译。
    int32_t m_result;
    // 已确认的本项目VIP等级。
    uint32_t m_vipLevel;
    // 服务端返回的VIP UTC秒截止。
    int64_t m_vipUntil;
    // 最近身份查询的服务端UTC秒。
    int64_t m_serverUtc;
    // 上述观察已过去的单调秒数，仅供倒计时显示。
    uint32_t m_observedAgeSeconds;
    // 当前题目UTC秒截止。
    int64_t m_questionExpires;
    // 完成更新序号，UI无需轮询敏感SDK对象。
    uint64_t m_revision;
    // 最近完成的用户动作，内部刷新不伪装成用户提交。
    SplitViewerCoreAccountAction m_completedAction;
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4251)
#endif
    // UTF8账号及服务端题目；未认证时不保留旧账号显示。
    std::string m_login;
    std::string m_question;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
};