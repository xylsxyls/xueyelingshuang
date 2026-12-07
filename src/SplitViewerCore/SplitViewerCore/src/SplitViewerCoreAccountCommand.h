#pragma once
#include "SplitViewerCoreMacro.h"
#include <stdint.h>
#include <string>

/** 已接入的账户界面动作；映射到Account既有命令，不定义另一套账户协议。 */
enum SplitViewerCoreAccountAction
{
    // 没有动作，不能提交。
    SPLITVIEWER_ACCOUNT_NONE,
    // 账号密码登录。
    SPLITVIEWER_ACCOUNT_LOGIN,
    // 使用既有接口注册并登录。
    SPLITVIEWER_ACCOUNT_REGISTER,
    // 刷新当前账户及本项目VIP。
    SPLITVIEWER_ACCOUNT_REFRESH,
    // 退出当前账户。
    SPLITVIEWER_ACCOUNT_LOGOUT,
    // 创建或恢复同一演示答题订单。
    SPLITVIEWER_ACCOUNT_CREATE_ORDER,
    // 当前订单换题。
    SPLITVIEWER_ACCOUNT_REFRESH_QUESTION,
    // 提交答案，校验及发放均在Account。
    SPLITVIEWER_ACCOUNT_ANSWER,
    // 查询当前订单的真实终态。
    SPLITVIEWER_ACCOUNT_QUERY_ORDER,
    // 旋转当前产品会话，仍由Account保管新令牌。
    SPLITVIEWER_ACCOUNT_RENEW_SESSION,
    // 取消当前演示订单，实际结果以服务端为准。
    SPLITVIEWER_ACCOUNT_CANCEL_ORDER
};

/** 一次可复制的输入；所有持有密码的副本析构时擦除本模块缓冲。 */
struct SplitViewerCoreAPI SplitViewerCoreAccountCommand
{
    /** 初始化为空动作。 */
    SplitViewerCoreAccountCommand();
    /** 擦除本实例密码缓冲。 */
    ~SplitViewerCoreAccountCommand();
    // 用户动作，不接受任意Account命令直通。
    SplitViewerCoreAccountAction m_action;
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4251)
#endif
    // UTF8账号，由Account执行规则验证。
    std::string m_login;
    // UTF8密码，不用于日志或显示快照。
    std::string m_password;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // UI解析后的有符号答案，仅作请求参数，不在本地核对。
    int32_t m_answer;
};