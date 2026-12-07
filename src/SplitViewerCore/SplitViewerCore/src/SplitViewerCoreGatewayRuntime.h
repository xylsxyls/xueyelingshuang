#pragma once
#include "SplitViewerCoreGatewayClient.h"
#include "SplitViewerCoreGatewaySdk.h"
#include <atomic>

/** 网关唯一owner的SDK状态；原生NetWork回调只更新原子字段并转交借用输入
*/
class SplitViewerCoreGatewayRuntime : public NetSessionListener
{
public:
    /** 复制不可变配置和回调，不创建SDK
    @param [in] config 已校验配置
    @param [in] callbacks 回调context借用至实际释放
    */
    SplitViewerCoreGatewayRuntime(const SplitViewerCoreGatewayConfig& config,
        const NetInterfaceClientCallbacks& callbacks);

    /** 在原准备总期限内创建并连接；只由owner调用
    @return NI_READY等待继续、NI_OK停止或负数失败
    */
    int32_t poll();

    /** 复制owner状态与回调原子字段
    @return 本次一致的运输快照；不作为请求完成判定
    */
    SplitViewerCoreGatewayState state() const;

    /** 按正式SDK配置连接，不固定共同接口的PID
    @return SDK接纳结果
    */
    int32_t connect();

#if !defined(SPLITVIEWER_IN_PROCESS_GATEWAY)
    /** 最后一个自动连接的实例销毁句柄后，解除本进程与驻留网关的登记。由同一生命周期执行者调用。
    @return NI_OK 表示已解除或本实例无需解绑，其他值允许下轮重试
    */
    int32_t releaseRegistration();
#endif

    /** 协议原总期限的单调毫秒时钟
    @return 单调毫秒数
    */
    static uint64_t now();

    /** 就绪回调，仅复制原子字段并转交
    @param [in] generation 真实连接代次
    @param [in] requests 协商请求预算
    @param [in] chunk 协商单块字节预算
    */
    void onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk) override;

    /** 结果回调，不解析或复制业务规则
    @param [in] generation 来源代次
    @param [in] request 原请求号
    @param [in] product 来源产品
    @param [in] operation 业务类型
    @param [in] status 唯一传输终态
    @param [in] bytes 借用正文，仅回调期间有效
    @param [in] size 正文字节数
    */
    void onSessionResult(uint64_t generation, uint64_t request, uint32_t product,
        uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size) override;

    /** 转交借用数据帧，不让Core解释账户或文件授权
    @param [in] generation 来源代次
    @param [in] frame 借用帧
    @return 宿主是否完整接纳
    */
    bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame) override;

    /** 记录实际关闭原因，恢复是否继续由SDK的poll结果决定
    @param [in] generation 来源代次
    @param [in] reason 真实关闭原因
    @param [in] detail 底层诊断
    */
    void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail) override;

    /** 关闭业务回调入口并等已进入的短回调退出；仅由后台owner销毁阶段调用。
        SDK停止失败时仍保留本Runtime，后续回调只读关闭标记。
    */
    void stopForwarding();

    // 创建后不可变；context是借用，不由Core释放
    SplitViewerCoreGatewayConfig m_config;
    // 宿主回调表不变，context活到实际释放
    NetInterfaceClientCallbacks m_callbacks;
    // 唯一owner拥有，禁止回调销毁
    NetSenderClient* m_handle;
    // prepare成功后才允许配置和连接；临时失败在原期限内重试同一静止客户端
    bool m_prepared;
    // 原准备总期限，不因一次失败重置
    uint64_t m_prepareDeadline;
    // 下次允许创建时刻
    uint64_t m_retryAt;
    // owner请求停止，不再接纳业务
    bool m_closing;
    // SDK已经报告停止
    bool m_stopped;
    // 本地关闭只提交一次
    bool m_closeSent;
    // 唯一owner保存的关闭意图
    int32_t m_closeReason;
    // 兜底析构前关闭宿主回调，避免故障SDK触及已销毁业务
    std::atomic<bool> m_forward;
    // 先登记再检查入口，关闭方可证明业务context不再被访问
    std::atomic<uint32_t> m_activeCallbacks;
    // 回调更新的真实就绪状态
    std::atomic<bool> m_ready;
    // 回调更新的最近代次
    std::atomic<uint64_t> m_generation;
    // 最近真实运输错误
    std::atomic<int32_t> m_error;
    // 回调给出的底层详情
    std::atomic<int32_t> m_detail;

#if !defined(SPLITVIEWER_IN_PROCESS_GATEWAY)
private:
    // SDK 按进程登记，同一执行者串行管理所有自动连接；显式 PID 的诊断连接不参与计数。
    static size_t s_automaticClients;
    // 从首次尝试自动连接起持有，包含 SDK 登记后在后续连接步骤失败的情况。
    bool m_automaticClient;
#endif
};
