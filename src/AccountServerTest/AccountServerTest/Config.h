#pragma once
#include <stdint.h>
#include <string>
#include <vector>

// 测试输入和负载预算；只在main选择批次时设置，运行后不并发修改
class Config
{
public:
    /** 取得测试进程配置，不启动资源
    @return 进程内唯一配置
    */
    static Config& instance();

public:
    // 必须是隔离NetServerManager1.2，不自动寻找或启动正式网关
    std::string m_gateway;
    // 桌面IPC用例显式提供隔离NetGatewayTest1.0的client-stack-host
    std::string m_clientGateway;
    // 本批明确选择的独立账号服务EXE
    std::string m_accountServer;
    // 按100至103提供产品夹具，空值使用本测试程序的纯转发子进程
    std::vector<std::string> m_services;
    // 当前测试程序绝对路径，用于设施自检子进程
    std::string m_testExecutable;
    // 报告所在目录，不依赖启动工作目录
    std::string m_reportDirectory;
    // 正式600秒，开发期可缩小但必须在报告标实际时长
    uint32_t m_durationMs;
    // 单阶段稳定窗口，正式30000毫秒，开发10000毫秒
    uint32_t m_stageMs;
    // 本轮发生器最多16客户端，容量负向用例可明确增加在途请求
    uint32_t m_clients;
    // 真实请求固定总期限，上限10000毫秒
    uint32_t m_requestTimeoutMs;
    // 目标与实际负载分别记录，0为有界并发闭环
    uint32_t m_ratePerSecond;
    // 反复启停次数，正式32轮
    uint32_t m_cycles;
    // 开发/正式属性只选择实际负载，不减少正确性断言
    bool m_development;
    // 单客户端有效查询RPS下限，阶梯乘min(客户端数,8)，0只测量
    double m_minQueryRps;
    // 本轮正式尾延迟上限，由基线后在执行前固定
    uint32_t m_maxP95Ms;
    // 本轮正式P99上限
    uint32_t m_maxP99Ms;

private:
    /** 初始化安全默认值，不创建客户端、文件或进程
    */
    Config();

    /** 禁止复制进程配置
    @param [in] other 原配置
    */
    Config(const Config& other);

    /** 禁止赋值
    @param [in] other 原配置
    @return 不可调用
    */
    Config& operator=(const Config& other);
};

#define g_config Config::instance()