#pragma once
#include <QString>
#include <functional>

class QWidget;
class QTextStream;
class SplitViewerAccountController;

/** 运行真实产品账户协调器/界面；外部数据库与网关只使用本轮隔离夹具。 */
class SplitViewerAccountTests
{
public:
    /** 执行登记的229—234之一。
    @param [in] id 稳定编号
    @param [in] directory 本项报告/自产文件目录
    @return 所有独立断言成立
    */
    static bool run(int id, const QString& directory);
private:
    /** 测试线程推进GUI并观察真实条件，不在产品代码等待。
    @param [in] condition 可重复观察的条件
    @param [in] timeoutMs 固定总预算
    @return 是否按期成立
    */
    static bool wait(const std::function<bool()>& condition, int timeoutMs);
    /** 从实际QObject拥有关系找到本窗口控制器，不给产品增设测试接口。
    @param [in] window 主窗口
    @return 借用控制器或nullptr
    */
    static SplitViewerAccountController* controller(QWidget& window);
    /** 找到实际托管账户窗口。
    @return 可见顶层窗口或nullptr
    */
    static QWidget* dialog();
    /** 真实注册/答题/退出及项目独立主流程。
    @param [in] directory 隔离夹具及截图位置
    @return 是否完成全部独立断言
    */
    static bool integration(const QString& directory);
    /** 执行真实业务断言；任何早退都由integration外层关闭并收敛所属窗口
    @param [in] account 本窗口控制器，借用至外层收尾
    @param [in] directory 独占输出目录
    @param [in,out] log 本批已打开的脱敏证据流
    @return 所有独立预期成立为true
    */
    static bool integrationFlow(SplitViewerAccountController* account, const QString& directory, QTextStream& log);
};