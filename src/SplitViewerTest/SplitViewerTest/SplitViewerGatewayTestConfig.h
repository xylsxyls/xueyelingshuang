#pragma once
#include <stdint.h>

/** 新网关开发期测试的固定预算；不从产品实现推导预期
*/
class SplitViewerGatewayTestConfig
{
public:
    /** 取得进程内测试配置
    @return 正常启动阶段首次取得的配置
    */
    static SplitViewerGatewayTestConfig& instance();

    // 普通连接/往返总观察预算，毫秒
    uint32_t m_timeoutMs;
    // 故障恢复总观察预算，毫秒
    uint32_t m_recoveryTimeoutMs;
    // 后台推进间隔，毫秒
    uint32_t m_stepMs;
    // 每实例串行真实请求数量
    uint32_t m_requests;
    // 取消/期限的独立轮数
    uint32_t m_cancelRounds;
    // 独立自产正文长度，字节
    uint32_t m_bodyBytes;

private:
    /** 构造只初始化测试数值
    */
    SplitViewerGatewayTestConfig();
};

#define g_gatewayTestConfig SplitViewerGatewayTestConfig::instance()