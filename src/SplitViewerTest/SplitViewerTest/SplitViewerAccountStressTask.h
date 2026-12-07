#pragma once
#include "SplitViewerCore/SplitViewerCoreAPI.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <QString>
#include <atomic>
#include <functional>
#include <set>
#include <vector>

/** 两个真实账户共享业务服务的有界压力任务；全部Account和Sender调用归同一owner。
*/
class SplitViewerAccountStressTask : public CTask
{
public:
    /** 仅保存独占报告目录和测试网关PID，不在GUI连接
    @param [in] directory 本项输出目录
    @param [in] gatewayPid 本轮隔离客户端网关PID
    */
    SplitViewerAccountStressTask(const QString& directory, int32_t gatewayPid);
    /** 在有限CTask执行者运行，包含失败路径的正常关闭。 */
    void doTask() override;
    /** 请求协作停止，不在调用线程释放网络资源。 */
    void stopTask() override;
    /** GUI仅观察Task并推进事件循环，实际停止后才回收上下文
    @param [in] directory 本项独占输出目录
    @return 真实业务、延迟及收尾全部通过为true
    */
    static bool run(const QString& directory);

private:
    /** 推进两发送器至独立条件或固定截止
    @param [in] condition 只观察当前owner数据
    @param [in] timeoutMs 固定总观察期限
    @return 期限内满足且未取消为true
    */
    bool wait(const std::function<bool()>& condition, uint32_t timeoutMs);
    /** 创建两独立账户、持续查询及撤压，不依赖测试替身授权
    @return 所有真实账户请求成功且阈值满足为true
    */
    bool exercise();
    /** 有界保存当前客户端的脱敏耗时，由同一Task串行调用
    @param [in] context 本任务内其中一个观察记录器
    @param [in] generation 真实代次
    @param [in] request 原号
    @param [in] operation 账号命令
    @param [in] transport 运输结果
    @param [in] result 真实账号结果
    @param [in] elapsedMs 从提交到应用结果的耗时
    */
    static void finished(void* context, uint64_t generation, uint64_t request, uint32_t operation,
        uint32_t transport, int32_t result, uint64_t elapsedMs);

private:
    /** 单客户端有界终态账目，两个发送器编号空间独立。 */
    struct Samples
    {
        // 有效查询耗时，最多配置的4096条
        std::vector<uint64_t> m_times;
        // 原号及代次用于检测重复终态
        std::set<std::pair<uint64_t, uint64_t>> m_seen;
        // 任何错误、重复或超预算均永久标失败
        bool m_failed;
    };
    // 输出目录
    QString m_directory;
    // 固定本轮诊断PID
    int32_t m_gatewayPid;
    // 协作取消及完成跨线程可见
    std::atomic<bool> m_exit;
    std::atomic<bool> m_done;
    // 仅done后GUI读取
    bool m_passed;
    // 记录器先构造后析构，借用期覆盖两客户端
    Samples m_samples[2];
    // 两个独立Core/Account/Sender，不共享身份
    SplitViewerCoreAccountClient m_clients[2];
};
