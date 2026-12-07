#pragma once
#include <QtCore/QPoint>
#include <QtCore/QObject>
#include <QtGui/qwindowdefs.h>

/** 钩子交给GUI的拥有值；对象身份通过订阅代次核对，指针只作查表键。 */
struct SplitViewerNativeEvent
{
    // 原订阅代次，禁止复用旧通知
    quint64 m_generation;
    // 按下/移动/抬起/右键事件编号；0由管理器合成，取消溢出前的旧手势
    int m_event;
    // 屏幕坐标副本
    QPoint m_point;
    // 原始顶层窗口标识
    WId m_window;
};