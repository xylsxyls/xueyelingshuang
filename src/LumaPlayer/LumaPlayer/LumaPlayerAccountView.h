#pragma once
#include "LumaPlayerAccount.h"
#include "DialogManager/DialogManagerAPI.h"
#include <QPointer>
#include <QTimer>

class QLabel;
class QLineEdit;
class QPushButton;
class QWindow;

struct LumaPlayerAccountParam : public CustomDialogParam
{
    /** 指定独立的账户或充值窗口类型
    @param [in] task 借用共享账号任务，存活至窗口销毁
    @param [in] recharge true显示充值，否则显示登录
    */
    explicit LumaPlayerAccountParam(const std::shared_ptr<LumaPlayerAccountTask>& task, bool recharge = false);
    // 账号执行者的强引用，不在GUI推进网络
    std::shared_ptr<LumaPlayerAccountTask> m_task;
    // 是否使用充值内容
    bool m_recharge;
};

/** DialogManager拥有界面；定时器只读取已完成的状态，不执行网络。 */
class LumaPlayerAccountView : public CustomViewBase
{
public:
    /** 构造内容，窗口所有权交DialogManager
    @param [in] task 共享账号任务
    @param [in] recharge 充值或账户内容模式
    */
    explicit LumaPlayerAccountView(const std::shared_ptr<LumaPlayerAccountTask>& task, bool recharge = false);

    /** 在GUI线程创建内容，不执行网络
    @param [in] param 管理器借用的窗口参数
    @return 初始化是否成功
    */
    virtual bool initView(const DialogParam& param);

    /** 返回对应内容期望的窗口尺寸
    @return 逻辑像素尺寸
    */
    virtual QSize preferredSize() const;

    /** 指定首次显示时的输入焦点
    @return 借用的账号或答案输入控件
    */
    virtual QWidget* defaultFocusWidget() const;

protected:
    /** 首次显示时相对父窗口居中，不接管销毁
    @param [in] watched 被观察的窗口
    @param [in] event GUI事件
    @return 是否消费事件
    */
    virtual bool eventFilter(QObject* watched, QEvent* event);

private:
    /** 复制输入并向唯一账号执行者提交命令
    @param [in] operation Account公开命令号
    */
    void command(uint32_t operation);

    /** 从一致状态副本刷新呈现和控件可用性
    */
    void refresh();

    /** 创建共享状态样式的业务按钮
    @param [in] text 文案
    @param [in] name 自动化控件身份
    @param [in] operation 点击提交的Account命令
    @return 由Qt父子关系持有的按钮
    */
    QPushButton* button(const QString& text, const char* name, uint32_t operation);

private:
    // 任务强引用，窗口不销毁其网络句柄
    std::shared_ptr<LumaPlayerAccountTask> m_task;
    // 用于首次居中的父窗口弱引用
    QPointer<QWindow> m_parent;
    // 身份及本项目等级显示
    QLabel* m_identity;
    // 最近操作结果
    QLabel* m_status;
    // 充值题目，仅充值模式创建
    QLabel* m_question;
    // 账号输入，仅登录模式创建
    QLineEdit* m_login;
    // 密码输入，提交后及时清空
    QLineEdit* m_password;
    // 答案输入，仅充值模式创建
    QLineEdit* m_answer;
    // 提交答案控件，非充值页为空
    QPushButton* m_submitAnswer;
    // 获取题目控件，非充值页为空
    QPushButton* m_newQuestion;
    // 在线刷新身份，离线终态时复用为显式重连
    QPushButton* m_refresh;
    // 所有业务按钮的借用集合
    std::vector<QPushButton*> m_buttons;
    // GUI状态刷新，不驱动网络
    QTimer m_timer;
    // 是否已执行首次居中
    bool m_centered;
    // 内容模式由创建参数确定，不在运行时偷换类型
    bool m_recharge;
};

/** 由DialogManager持有，分别为账户和充值类型注册独立实例
*/
class LumaPlayerAccountFactory : public CustomViewFactory
{
public:
    /** 依据产品派生参数创建内容
    @param [in] param 调用期间借用
    @return 新内容或参数错误时为空
    */
    virtual CustomViewBase* createView(const DialogParam& param);

    /** 在分配模块释放已注册的工厂
    @param [in] factory 需要回收的工厂
    */
    static void destroy(CustomViewFactory* factory);
};