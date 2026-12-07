#pragma once
#include "SplitViewerAccountTask.h"
#include "SplitViewerTaskContext.h"
#include <QObject>
#include <QPointer>
#include <QRect>

class QTimer;
class QWidget;

/** GUI账户呈现/托管窗口协调者；网络业务始终留在Core及其唯一Task执行者。 */
class SplitViewerAccountController : public QObject
{
public:
    /** 借用主窗口及画布作为弹窗的父窗口/居中区域。
    @param [in] host GUI拥有者
    @param [in] canvas 正文灰色画布
    */
    SplitViewerAccountController(QWidget* host, QWidget* canvas);
    /** 只提交异步收尾，不在GUI等待线程。 */
    ~SplitViewerAccountController();
    /** 准备设备ID并启动单个所属Task。
    @return 是否成功提交
    */
    bool init();
    /** 复制显示状态。
    @return 非离线授权的快照
    */
    SplitViewerCoreAccountState state() const;
    /** 提交界面输入。
    @param [in] command 用户动作
    @return 是否接纳
    */
    bool submit(const SplitViewerCoreAccountCommand& command);
    /** 通过DialogManager创建/复用窗口。
    @param [in] recharge true为VIP页，未登录自动先显示登录内容
    */
    void show(bool recharge);
    /** 关闭本实例窗口、停止生产并异步回收Task。 */
    void stop();
    /** 关闭阶段是否仍需保留GUI循环。
    @return 仍未完成所属队列回收时为true
    */
    bool closingBusy() const;
private:
    // Qt父子关系持有，QPointer只借用。
    QPointer<QWidget> m_host;
    QPointer<QWidget> m_canvas;
    // 网络任务不持有任何QObject。
    std::shared_ptr<SplitViewerAccountTask> m_task;
    // 复用既有生命周期协调者回收所属ID。
    std::shared_ptr<SplitViewerTaskContext> m_context;
    // 两种托管窗口的最近ID；只按本实例ID关闭，不DestroyAll。
    quint64 m_dialogIds[2];
    // GUI线程幂等停止状态。
    bool m_stopping;
};