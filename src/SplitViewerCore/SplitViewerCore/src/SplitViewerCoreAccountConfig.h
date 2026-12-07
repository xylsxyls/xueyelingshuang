#pragma once
#include "SplitViewerCoreGatewayConfig.h"

/** 无Qt账户接入配置；不包含VIP发放、密码或题目业务规则。 */
struct SplitViewerCoreAPI SplitViewerCoreAccountConfig : public SplitViewerCoreGatewayConfig
{
public:
    // 正常账户状态刷新间隔，1000至60000毫秒
    uint32_t m_refreshIntervalMs;
    // 回调副本数量预算；单请求账户链默认32项
    uint32_t m_maxEvents;
    // ready/result/closed保留项，普通可背压事件不得占用
    uint32_t m_eventControlReserve;
    // 同时进入邮箱的最大生产者数，桌面与原生回调共用有界保护记录
    uint32_t m_eventProducers;
    // 账户消息副本上限，字节；由本项目已支持Account消息范围确定
    uint32_t m_maxBodyBytes;
    // 请求完成观察者的借用上下文；必须活到本AccountClient实际销毁，默认空
    void* m_observerContext;
    /** 唯一Account执行者交付脱敏终态统计，不允许重入Account或抛异常
    @param [in] context 借用的观察上下文
    @param [in] generation 本连接代次
    @param [in] request 原预留号，提交前失败为0
    @param [in] operation 公开Account命令
    @param [in] transport NetInterfaceRpcStatus，包含本地取消或未接纳失败
    @param [in] result AccountResult，不等同于传输成功
    @param [in] elapsedMs 本地提交开始至本地业务终态的单调毫秒，含排队
    */
    void (*m_requestFinished)(void* context, uint64_t generation, uint64_t request,
        uint32_t operation, uint32_t transport, int32_t result, uint64_t elapsedMs);

public:
    /** 初始化桌面默认预算，不建立连接。 */
    SplitViewerCoreAccountConfig();
    /** 核对预算与非零持久设备标识。
    @return 配置可交给既有SDK时返回true
    */
    bool isValid() const;
};