#pragma once
#include "SplitViewerVideoRequest.h"
#include <atomic>

/** 后台播放器启动事务；完成前独占进程句柄，取消或GUI未接纳时关闭自身创建的进程。 */
class SplitViewerVideoLaunch
{
public:
    /** 复制启动输入，不借用窗口或Core节点。
    @param [in] program 播放器绝对路径
    @param [in] path 视频绝对路径
    */
    SplitViewerVideoLaunch(const QString& program, const QString& path);
    /** 回收未交付的进程身份，不等待GUI，也不按进程名结束其他实例。 */
    ~SplitViewerVideoLaunch();
    /** 在CTask执行者中启动；仅调用一次，不在GUI执行CreateProcess。
    @param [in] exit 所属执行任务停止标志
    @return 成功持有身份且未取消为true
    */
    bool start(const std::atomic<bool>& exit);
    /** GUI只登记取消，不并发访问后台填写的进程身份。 */
    void cancel();
    /** 完成结果已交回GUI后转移身份，只能调用一次。
    @param [in,out] request 不持有进程身份的原GUI请求
    */
    void transfer(SplitViewerVideoRequest& request);
private:
    /** 禁止复制独占的原生身份。
    @param [in] other 不可复制的源
    */
    SplitViewerVideoLaunch(const SplitViewerVideoLaunch& other) = delete;
    /** 禁止赋值独占的原生身份。
    @param [in] other 不可赋值的源
    @return 不提供实现
    */
    SplitViewerVideoLaunch& operator=(const SplitViewerVideoLaunch& other) = delete;
    // 初始化后只读的输入副本，不包含GUI对象
    QString m_program;
    QString m_path;
    // 后台独占填写，完成发布之后才由GUI读取并取走
    quintptr m_processToken;
    qint64 m_processId;
    // 撤销排队或执行中的本次启动
    std::atomic<bool> m_cancelled;
};