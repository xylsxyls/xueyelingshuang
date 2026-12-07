#pragma once
#include "SplitViewerAboutDialogParam.h"
#include <QPointer>

class SplitViewerAccountController;

/** 复用既有直角标题外壳与画布居中约定，账户内容独立。 */
struct SplitViewerAccountDialogParam : public SplitViewerAboutDialogParam
{
    /** 初始化账户页类型，不持有GUI拥有者。 */
    SplitViewerAccountDialogParam();
    // GUI控制器由主窗口持有，关闭后自动失效。
    QPointer<SplitViewerAccountController> m_controller;
    // true显示充值内容，非法账户先显示登录区域。
    bool m_recharge;
};