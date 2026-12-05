#pragma once
#include "NetSenderMacro.h"
#include <stdint.h>

class NetSenderLocal;
class NetEndpointRouter;
class NetSenderServiceGateway;
class NetGatewayClientChannel;

// 一个业务服务实例的启动配置。回调只设置传入的真实组件，不保留引用或推进生命周期。
struct NetSenderAPI NetSenderServiceConfig
{
    /** 设置默认期限、重连间隔及推进预算，配置回调默认为空
    */
    NetSenderServiceConfig();

    // 配置回调借用的业务上下文，存活到服务停止；可为空
    void* m_context;
    // connect 前配置本机 TLS 运输，返回 NI_OK 继续，负数中止
    int32_t (*m_configureLocal)(void* context, NetSenderLocal& local);
    // connectManaged 登记首个端点前配置实际路由器和入站网关，返回 NI_OK 继续
    int32_t (*m_configureManaged)(void* context, NetEndpointRouter& router, NetSenderServiceGateway& gateway);
    // 每次新建 Account 依赖通道、连接前调用；可设置该方向独立的 TLS、窗口和预算
    int32_t (*m_configureDependency)(void* context, NetGatewayClientChannel& channel);
    // 本机服务登记超时毫秒，默认 5000，必须大于零
    uint32_t m_registrationMs;
    // Account 业务 TLS 握手期限毫秒，默认 5000，范围 100 至 60000
    uint32_t m_dependencyTlsMs;
    // Account 应用握手期限毫秒，100 至 60000，默认 5000
    uint32_t m_dependencyHandshakeMs;
    // Account 应用握手的能力位，默认 7，必须包含基础能力位
    uint32_t m_dependencyCapabilities;
    // Account 应用握手的块大小，1024 至 65536 字节，默认 65536
    uint32_t m_dependencyChunk;
    // Account 重连初始及最大退避毫秒，初始值至少 1，最大值不得较小
    uint32_t m_retryInitialMs;
    // 重连间隔上界，默认 5000 毫秒
    uint32_t m_retryMaximumMs;
    // Account 心跳间隔毫秒，默认 15000，须小于空闲期限
    uint32_t m_heartbeatMs;
    // Account 会话无输入期限毫秒，默认 45000
    uint32_t m_idleMs;
    // 本地转发队列持续背压期限毫秒，默认 5000，必须大于零
    uint32_t m_backpressureMs;
    // 每路队列每次 poll 最多交付的记录数，默认 32，必须大于零
    uint32_t m_queueBudget;
};