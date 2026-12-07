#pragma once
#include "SplitViewerGatewayTestProbe.h"
#include "SplitViewerGatewayTestConfig.h"
#include "SplitViewerCore/SplitViewerCoreAPI.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <QString>
#include <atomic>
#include <functional>

/** 真实网关用例的唯一网络owner；测试GUI只观察完成，不推进网络或等待线程
*/
class SplitViewerGatewayTestTask : public CTask
{
public:
    /** 固定本次用例及夹具路径，不在构造连接
    @param [in] id 235至240
    @param [in] directory 本例独占输出目录
    @param [in] gatewayPid 隔离夹具的 Manager PID；0 用于验证客户端自动启动
    @param [in] control 本批所属重启协调目录
    */
    SplitViewerGatewayTestTask(int32_t id, const QString& directory, int32_t gatewayPid, const QString& control);

    /** 执行生产Core网关和独立断言，返回前释放拥有的资源
    */
    void doTask() override;

    /** 只置协作停止标志
    */
    void stopTask() override;

    // 在done之后读取的实际结果
    bool m_passed;
    // 整例已经完成或失败，输出可读取
    std::atomic<bool> m_done;

private:
    /** 推进两个独立客户端直到真实条件或原观察总期限
    @param [in] condition 与本号/代次关联的观察
    @param [in] timeoutMs 本次总预算
    @return 条件真实满足且未取消为true
    */
    bool wait(const std::function<bool()>& condition, uint32_t timeoutMs);

    /** 检查配置的成功边界和非法反例
    @return 每个独立边界满足预期为true
    */
    bool config();

    /** 在无有效网关时验证重复初始化及真实收尾
    @return 创建/关闭/复建均符合契约为true
    */
    bool lifecycle();

    /** 初始化并等待实际102握手，不使用Account业务
    @param [in,out] client 本例拥有的门面
    @param [in,out] probe 本例回调观察器
    @return 实际ready为true
    */
    bool connect(SplitViewerCoreGatewayClient& client, SplitViewerGatewayTestProbe& probe);

    /** 真实原号往返及输入副本验证
    @param [in,out] client 当前就绪门面
    @param [in,out] probe 对应观察器
    @param [in] marker 工具正文标记，0xdd延迟700毫秒，0xee供故障在途
    @return 正文/原号/产品/类型/代次和唯一成功均正确为true
    */
    bool echo(SplitViewerCoreGatewayClient& client, SplitViewerGatewayTestProbe& probe, uint8_t marker);

    /** 取消、原期限与迟到结果隔离
    @return 各本号终态唯一且后续请求正常为true
    */
    bool cancel();

    /** 请求外层仅重启本批102服务，等待新代真实往返
    @return 旧请求唯一失败、新代成功且无重放为true
    */
    bool recovery();

    /** 并发device与Sender分别关闭的隔离
    @return 稳定身份、坏文件保留及另一Sender仍可用为true
    */
    bool isolation();

    /** 在测试进程仍存活时，用已核验的隔离 Guard 查询本进程登记。
    @param [in] bound 预期是否有有效票据
    @return 查询结果符合预期为 true
    */
    bool checkRegistration(bool bound) const;

    /** 后台停止并核对真实Destroy，不强行丢弃句柄
    @param [in,out] client 本例门面
    @return 实际释放为true
    */
    bool release(SplitViewerCoreGatewayClient& client);

private:
    // 用例稳定编号
    int32_t m_id;
    // 本例自产文件目录
    QString m_directory;
    // 本轮诊断 PID 或隔离网关的自动启动值 0
    int32_t m_gatewayPid;
    // 外层本批协调目录
    QString m_control;
    // 协作停止标志
    std::atomic<bool> m_exit;
    // 原owner专用配置快照
    SplitViewerCoreGatewayConfig m_config;
    // 回调目标先构造后析构，生命周期长于两个客户端
    SplitViewerGatewayTestProbe m_firstProbe;
    SplitViewerGatewayTestProbe m_secondProbe;
    // 两个独立实例，不共享句柄或请求状态
    SplitViewerCoreGatewayClient m_first;
    SplitViewerCoreGatewayClient m_second;
};
