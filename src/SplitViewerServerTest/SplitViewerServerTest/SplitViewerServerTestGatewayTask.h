#pragma once
#include "SplitViewerServerTestEchoTask.h"
#include "NetSender/NetSenderAPI.h"
#include <deque>
#include <string>

/** 隔离网络工具的唯一owner；公开测试入口必须显式选择，绝不充当AccountServer
*/
class SplitViewerServerTestGatewayTask : public CTask, public NetSenderServiceListener
{
public:
    /** 复制本批诊断目标和停止路径
    @param [in] gatewayPid 本批Node的正PID
    @param [in] stopFile 本批独占UTF8停止文件
    */
    SplitViewerServerTestGatewayTask(int32_t gatewayPid, const std::string& stopFile);

    /** 构建内部0测试运输端及有限回显执行者
    */
    void doTask() override;

    /** 只置停止标志
    */
    void stopTask() override;

    /** 回调只记录真实注册完成
    @param [in] endpoint 认证后的端点
    */
    void onServiceReady(uint64_t endpoint);

    /** 回调只复制并投递有限Task
    @param [in] frame 借用帧
    @param [in] origin 认证来源
    @return 已接纳副本为true；false完全无副作用
    */
    bool onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin);

    /** 回调只标记关闭
    @param [in] reason 关闭原因
    */
    void onServiceClosed(int32_t reason);

    /** 解析显式工具命令并收敛全部所属线程
    @param [in] argc 参数数
    @param [in] argv 含--transport-fixture/--gateway-pid/--stop-file
    @return 实际成功0，失败1，非法参数2
    */
    static int run(int argc, char** argv);

    // 真实完成后发布
    std::atomic<bool> m_done;
    // 真实错误状态
    std::atomic<bool> m_failed;

private:
    // 本批Node，不发现或拉起正式网关
    int32_t m_gatewayPid;
    // 本批独占停止文件
    std::string m_stopFile;
    // 协作退出标志
    std::atomic<bool> m_exit;
    // 由网络owner注册并保证活到接收停止
    NetSenderLocalInbox m_inbox;
    // 唯一有限回显执行者ID
    uint32_t m_workerId;
    // 有界32项，所有完成/延后响应都计入
    std::deque<std::shared_ptr<SplitViewerServerTestEchoTask>> m_pending;
    // 回调标记，不在回调输出
    uint64_t m_readyEndpoint;
    // 回调只置位，外层退出
    bool m_closed;
};