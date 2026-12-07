#pragma once
#include "DialogManager/DialogManagerAPI.h"
#include "SplitViewerCore/SplitViewerCoreAPI.h"
#include <QPointer>
#include <QPixmap>

class SplitViewerAccountController;
class Widget;
class Label;
class LineEdit;
class PushButton;
class QTimer;

/** 账户/充值内容，只有布局和交互；Account负责所有验证与发放。 */
class SplitViewerAccountView : public CustomViewBase
{
public:
    /** 创建空视图，计时器由Qt父子关系持有。 */
    SplitViewerAccountView();
    /** 建立控件，接入主窗口账户控制器。
    @param [in] param 账户派生参数
    @return 参数及控制器有效时创建成功
    */
    bool initView(const DialogParam& param) override;
    /** 对应页的默认外壳尺寸。
    @return 逻辑像素尺寸
    */
    QSize preferredSize() const override;
    /** 未登录定位账号，已登录充值定位答案。
    @return 本视图持有的焦点控件
    */
    QWidget* defaultFocusWidget() const override;
private:
    /** 创建沿用QtControls状态化QSS的按钮。
    @param [in] text 文案
    @param [in] action 用户动作
    @param [in] primary 是否主操作配色
    @return Qt父子关系持有的按钮
    */
    PushButton* button(const QString& text, SplitViewerCoreAccountAction action, bool primary = false);
    /** 收集输入并异步提交，不在GUI等待结果。
    @param [in] action 用户动作
    */
    void command(SplitViewerCoreAccountAction action);
    /** 按不可变快照展示，不操作SDK。 */
    void refresh();
    /** 生成明确标记为演示的矩阵图片，不包含收款数据。
    @return GUI拥有的图片值
    */
    QPixmap placeholder() const;
    // 主窗口持有控制器，本视图只安全借用。
    QPointer<SplitViewerAccountController> m_account;
    // 本视图的模式，构造参数之后不变。
    bool m_recharge;
    // 只自动尝试取得题目一次，失败由用户主动重试。
    bool m_requestedQuestion;
    // 检测退出/重新登录，清除旧输入。
    bool m_wasAuthenticated;
    // 最近显示快照序号，避免覆盖用户正在输入的内容。
    uint64_t m_revision;
    // 全部控件由Qt父子关系持有，下列只借用。
    Widget* m_loginGroup;
    Widget* m_accountActions;
    Widget* m_rechargeGroup;
    Label* m_summary;
    Label* m_expiry;
    Label* m_status;
    Label* m_question;
    LineEdit* m_login;
    LineEdit* m_password;
    LineEdit* m_answer;
    PushButton* m_loginButton;
    PushButton* m_registerButton;
    PushButton* m_getQuestion;
    PushButton* m_refreshQuestion;
    PushButton* m_submitAnswer;
    QTimer* m_timer;
    // 原位输入错误，只属于当前视图，不修改Account状态。
    QString m_localError;
};