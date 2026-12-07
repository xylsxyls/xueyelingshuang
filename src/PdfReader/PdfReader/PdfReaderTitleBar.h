#pragma once
#include "QtControls/Widget.h"
#include "PdfReaderAccountBridge.h"
#include <functional>
#include <QPoint>
#include <QTimer>

class Label;
class PushButton;

/** 产品标题栏，标题/窗口操作与登录、充值入口共存，控件复用QtControls
*/
class PdfReaderTitleBar : public Widget
{
public:
    /** 创建标题和账号入口；借用门面及操作回调的生命周期由主窗口覆盖
    */
    PdfReaderTitleBar(QWidget* parent, PdfReaderAccountBridge* account, const std::function<void()>& login,
                      const std::function<void()>& recharge);

protected:
    /** 布局变化后重新计算文件名及账号显示区域
    */
    void resizeEvent(QResizeEvent* event) override;
    /** 左键开始标题拖动并记录全局偏移
    */
    void mousePressEvent(QMouseEvent* event) override;
    /** 按住左键时移动未最大化的主窗口
    */
    void mouseMoveEvent(QMouseEvent* event) override;
    /** 结束本次标题拖动
    */
    void mouseReleaseEvent(QMouseEvent* event) override;
    /** 双击标题切换最大化或还原
    */
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    /** 读取账号副本，刷新标题入口和文件名省略显示
    */
    void refresh();
    /** 使用现有窗口最大化/还原，保持PDF和登录状态
    */
    void toggleMaximized();
    // 账号门面或库句柄；所有权及访问线程以本类职责说明为准
    PdfReaderAccountBridge* m_account;
    // 显示产品和PDF文件名的QtControls标签
    Label* m_title;
    // 显示登录入口或省略账号名及完整VIP等级的按钮
    PushButton* m_login;
    // 主标题最大化或还原按钮，由标题栏Qt父子关系回收
    PushButton* m_maximize;
    // GUI定时器，只读取Core副本及更新控件，不执行网络业务
    QTimer m_timer;
    // 标题按下时鼠标与窗口左上角的屏幕偏移
    QPoint m_dragOffset;
    // 主标题左键拖动手势是否有效，不作为程序配置
    bool m_dragging;
};