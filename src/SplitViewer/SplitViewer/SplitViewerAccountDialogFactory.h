#pragma once
#include "DialogManager/DialogManagerAPI.h"

/** 账户内容交给DialogManager登记与回收，复用现有产品直角标题外壳。 */
class SplitViewerAccountDialogFactory : public CustomDialogFactory
{
public:
    /** 创建完整托管窗口，不自行显示。
    @param [in] param 账户页派生参数
    @return 成功后交管理器持有，失败为nullptr
    */
    CustomDialog* createDialog(const DialogParam& param) override;
    /** 向管理器声明非模态路由，不能只在createDialog里设置窗口模式。
    @param [in] param 已登记类型的窗口参数
    @return 普通非模态模式
    */
    DialogShowMode showMode(const DialogParam& param) const override;
    /** 在创建模块销毁工厂。
    @param [in] factory 管理器归还的所属实例
    */
    static void destroy(CustomDialogFactory* factory);
};