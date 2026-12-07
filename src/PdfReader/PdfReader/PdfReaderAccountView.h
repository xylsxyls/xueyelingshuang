#pragma once
#include "PdfReaderAccountDialogParam.h"
#include "PdfReaderAccountBridge.h"
#include <QTimer>

class Label;
class LineEdit;
class PushButton;

/** 登录/充值视图，窗口生命周期由DialogManager负责，不拥有网络执行者
*/
class PdfReaderAccountView : public CustomViewBase
{
public:
    /** 初始化托管内容视图的空状态，不创建网络资源
    */
    PdfReaderAccountView();
    /** 读取产品派生参数并构建QtControls内容，由DialogManager持有
    */
    bool initView(const DialogParam& param) override;
    /** 返回登录或充值内容的建议逻辑像素尺寸
    */
    QSize preferredSize() const override;
    /** 返回当前内容的初始输入控件，控件由视图持有
    */
    QWidget* defaultFocusWidget() const override;

private:
    /** 只提交输入，成功接纳后清空密码/答案，不等待网络
    */
    void command(uint32_t action);
    /** 只读取Core展示副本，错误及离线不伪装成功
    */
    void refresh();
    /** 使用QtControls并复用产品按钮配置
    */
    PushButton* button(const QString& text, const char* objectName, uint32_t action);
    // 账号门面或库句柄；所有权及访问线程以本类职责说明为准
    PdfReaderAccountBridge* m_account;
    // true构建充值内容，false构建登录和账号状态内容
    bool m_recharge;
    // 从充值引导登录时，身份确认后沿托管关闭协议返回充值流程
    bool m_closeAfterLogin;
    // 本充值视图是否已自动申请或查询过一次题目，失败不无限重试
    bool m_requestedQuestion;
    // 最近已显示的快照版本，用于清除上一操作的即时提交错误
    uint64_t m_revision;
    // 尚未进入Core时的即时接纳错误，不伪装成服务端操作结果
    int32_t m_submitError;
    // 显示账号名与合法性/VIP等级的纯文本标签
    Label* m_identity;
    // 显示服务端VIP到期时刻的标签，仅有效VIP显示
    Label* m_expiry;
    // 显示服务端时钟投影剩余时间的标签，仅用于呈现
    Label* m_remaining;
    // 显示离线、排队、传输或Account业务结果的纯文本标签
    Label* m_status;
    // 显示服务端题目、过期或履约状态的标签
    Label* m_question;
    // 登录或注册的账号输入框
    LineEdit* m_login;
    // 遮蔽显示且不设置明文tooltip的密码输入框
    LineEdit* m_password;
    // 当前题目的十进制答案输入框
    LineEdit* m_answer;
    // 触发既有Account密码登录的QtControls按钮
    PushButton* m_signIn;
    // 触发既有Account注册并登录的QtControls按钮
    PushButton* m_register;
    // 触发服务端会话退出的QtControls按钮
    PushButton* m_logout;
    // 账号模式刷新身份，充值模式查询当前订单的按钮
    PushButton* m_refresh;
    // 向Account申请新数学题订单的按钮
    PushButton* m_generate;
    // 提交当前服务端题目答案的按钮
    PushButton* m_submit;
    // GUI定时器，只读取Core副本及更新控件，不执行网络业务
    QTimer m_timer;
};