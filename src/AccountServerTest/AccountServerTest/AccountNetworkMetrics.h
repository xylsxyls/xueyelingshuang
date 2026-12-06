#pragma once
#include "AccountNetworkClient.h"
#include <map>
#include <vector>
#include <string>

// 单接口/产品的完整终态与毫秒直方图，容量固定为10001个桶，不随请求数增长
struct AccountNetworkMetric
{
    /** 初始化计数及固定延迟桶
    */
    AccountNetworkMetric();

    // Actual issued request count.
    uint64_t m_issued;
    // All terminal results, including drain.
    uint64_t m_completed;
    // Actual successful business terminal count.
    uint64_t m_success;
    // Successful completions within the fixed window.
    uint64_t m_windowSuccess;
    // Explicit business rejection terminals.
    uint64_t m_businessRejected;
    // Capacity or rate-limit rejection count.
    uint64_t m_busy;
    // Unexpected transport failures.
    uint64_t m_failed;
    // Actual timeout terminals.
    uint64_t m_timeout;
    // Actual cancellation terminals.
    uint64_t m_cancelled;
    // Maximum full-cohort latency in milliseconds.
    uint64_t m_maximum;
    // Bounded all-terminal latency histogram.
    std::vector<uint64_t> m_latency;
};

// 结果在测试业务owner累计；不记录密码、token和请求正文
class AccountNetworkMetrics
{
public:
    /** 初始化空观察窗口
    */
    AccountNetworkMetrics();

    /** 固定观察窗口，窗口外完成仍进入账目和延迟，不能倒灌有效吞吐
    @param [in] start 单调起点毫秒
    @param [in] finish 原定结束毫秒
    */
    void window(uint64_t start, uint64_t finish);

    /** 记录实际发起
    @param [in] product 产品
    @param [in] operation 账号命令
    */
    void issued(uint32_t product, uint32_t operation);

    /** 记录唯一实际终态
    @param [in] product 产品
    @param [in] request 已完成请求
    */
    void completed(uint32_t product, const AccountNetworkRequest& request);

    /** 统计给定接口的实际毫秒分位上界
    @param [in] metric 某产品/接口统计
    @param [in] percentile 1至100
    @return 毫秒分位上界，10000桶包含超上限样本，原最大值另报
    */
    static uint64_t percentile(const AccountNetworkMetric& metric, uint32_t percentile);

    /** 完整写出本窗口指标，不覆盖其他批次
    @param [in] path 绝对CSV路径
    @param [in] elapsedMs 稳定观察窗口毫秒
    @param [in] pendingPeak 实际客户端在途峰值，不冒充服务端队列
    @return 全部写入并关闭成功
    */
    bool save(const std::string& path, uint64_t elapsedMs, uint64_t pendingPeak) const;

    /** 核对账目、有效成功及预先固定性能目标
    @param [in] elapsedMs 观察窗口
    @param [in] allowRejected 是否负向限流/超载场景
    @param [out] error 无秘密原因
    @param [in] clients 实际客户端数，查询吞吐按至多8份单客户端目标缩放
    @return 本窗口符合断言，未完成也算失败
    */
    bool validate(uint64_t elapsedMs, bool allowRejected, std::string& error, uint32_t clients = 1) const;

    /** 取得全部分组供场景附加断言
    @return owner只读统计
    */
    const std::map<uint64_t, AccountNetworkMetric>& values() const;

private:
    // Per-product / operation owner-only aggregates.
    std::map<uint64_t, AccountNetworkMetric> m_values;
    // Fixed stable observation window start.
    uint64_t m_begin;
    // Fixed stable observation window end.
    uint64_t m_end;
};