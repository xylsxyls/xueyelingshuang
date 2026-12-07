#pragma once
#include <QString>
#include <stdint.h>

/** 账户接入验证的独立预算和自产夹具，不读取真实账户。 */
class SplitViewerAccountTestConfig
{
public:
    /** 取得测试配置。 */
    static SplitViewerAccountTestConfig& instance();
    // 连接/请求及外层夹具的等待预算，毫秒。
    int m_timeoutMs;
    // 所属线程回收预算及GUI事件推进间隔，毫秒。
    int m_closeTimeoutMs;
    int m_eventStepMs;
    // 单项最多保存的逐请求延迟样本数，超限判失败
    uint32_t m_maxLatencyRecords;
    // 双账户查询压力的预热/撤压及持续时间，毫秒
    uint32_t m_stressIdleMs;
    uint32_t m_stressDurationMs;
    // 每轮两请求的提交间隔、每客户端最低样本和固定延迟门槛
    uint32_t m_stressIntervalMs;
    uint32_t m_stressMinSamples;
    uint32_t m_stressP95Ms;
    // 仅临时本机数据库使用的固定测试密码，不是实际凭据。
    QString m_password;
    // 测试进程与外层隔离MySQL夹具的阶段文件。
    QString m_fixtureLoginFile;
    QString m_fixtureReadyFile;
private:
    /** 初始化独立预期及测试数据。 */
    SplitViewerAccountTestConfig();
};

#define g_accountTestConfig SplitViewerAccountTestConfig::instance()