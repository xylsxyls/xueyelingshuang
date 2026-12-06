#pragma once
#include <stdint.h>
#include <string>

struct AccountTestEntry
{
    int32_t m_id;
    const char* m_name;
    void (*m_run)(const std::string& path);
    bool m_stress;
    uint32_t m_timeoutMs;
    bool (*m_network)(const std::string& path, std::string& error);
};

// 新增ID从既有最大100之后追加，瞬时/压力由元数据独立标记
enum AccountNetworkTestId
{
    // 真实NetWork和Account C++账号功能闭环
    ACCOUNT_TEST_NETWORK_NATIVE = 101,
    // 真实桌面IPC和纯C Account
    ACCOUNT_TEST_NETWORK_DESKTOP = 102,
    // 四产品共用身份和独立会话
    ACCOUNT_TEST_NETWORK_PRODUCTS = 103,
    // 非法输入及取消边界
    ACCOUNT_TEST_NETWORK_NEGATIVE = 104,
    // 串行post责任和预留后反向提交顺序
    ACCOUNT_TEST_NETWORK_DELIVERY = 105,
    // 阶梯查询压力
    ACCOUNT_TEST_STRESS_QUERIES = 106,
    // 四产品混合读写压力
    ACCOUNT_TEST_STRESS_MIXED = 107,
    // 生产认证限额压力
    ACCOUNT_TEST_STRESS_AUTHENTICATION = 108,
    // 超载、取消和撤压恢复
    ACCOUNT_TEST_STRESS_OVERLOAD = 109,
    // 持续有效负载和资源趋势
    ACCOUNT_TEST_STRESS_STABILITY = 110,
    // 反复创建和关闭
    ACCOUNT_TEST_STRESS_LIFECYCLE = 111,
    // 独立账号服务重启
    ACCOUNT_TEST_NETWORK_RECOVERY = 112,
    // 测试设施正反判定
    ACCOUNT_TEST_NETWORK_FACILITIES = 113,
    // 原生Peer单执行者
    ACCOUNT_TEST_NETWORK_PEER = 114,
    // 禁用后的真实在线核验与隔离
    ACCOUNT_TEST_NETWORK_DISABLED = 115,
    // 两个独立账号进程共享权威
    ACCOUNT_TEST_NETWORK_INSTANCES = 116,
    // 单接口刷新压力和资源
    ACCOUNT_TEST_STRESS_REFRESH = 117,
    // 多来源刷新退出和新登录竞争
    ACCOUNT_TEST_STRESS_SESSION_RACE = 118,
    // 旧会话通知与新登录响应交错
    ACCOUNT_TEST_LATE_LOGIN_EVENT = 119,
    // 同机整组服务退出后的回环切换及旧节点回归
    ACCOUNT_TEST_NETWORK_LOCAL_FAILOVER = 120,
    // 跨产品撤权通知不影响本产品
    ACCOUNT_TEST_EVENT_PRODUCT = 121,
    // 跨产品拒绝响应不清除本产品身份
    ACCOUNT_TEST_RESPONSE_PRODUCT = 122,
    // 演示订单第五次才耗尽尝试
    ACCOUNT_TEST_ANSWER_BUDGET = 123,
    // SQL成本及参数隔离
    ACCOUNT_TEST_SQL_COST = 124,
    // 刷新回滚和连接语句生命周期
    ACCOUNT_TEST_REFRESH_FAILURE = 125,
    // 同一真实客户端的登录、状态及刷新分项耗时
    ACCOUNT_TEST_NETWORK_LATENCY = 126,
    ACCOUNT_TEST_EXECUTION_WAKE = 127,
    ACCOUNT_TEST_QUERY_PRESSURE = 128,
    ACCOUNT_TEST_NETWORK_PARALLEL = 129
};

/** 检查统一取消与单项固定时限，失败抛出由runner记录 */
void accountTestCheckpoint();