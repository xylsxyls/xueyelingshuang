#pragma once
#include "LockFreeQueueTestTool.h"

// 分组计算中位数所需的数值序列。具名类型避免 VS2013 嵌套容器符号过长。
struct LockFreeQueueTestMetrics
{
public:
    // 记录数和不同计划轮号分开统计，同轮多种编译变体可以各自产生独立观察值。
    size_t m_samples;
    // 未标轮号的独立运行按记录计数。
    std::set<int32_t> m_rounds;
    // 键是指标名，保留各轮实际可用的数值。
    std::map<std::string, std::vector<double>> m_values;

    /** 初始化有效轮次计数 */
    LockFreeQueueTestMetrics();
};

/** Independent checks on raw workload output, plus paired median/percentage exports. */
class LockFreeQueueTestResults
{
public:
    /** Parse finite numeric/string fields and reject duplicate keys
    @param [in] line One workload output line
    @return Field object; invalid numeric evidence throws
    */
    static Json::Value fields(const std::string& line);

    /** 判断样本是否仅作诊断，不能记为队列正式用例
    @param [in] meta 已冻结的负载身份和规模
    @return 加锁对照和缩量共享指针负载返回 true
    */
    static bool diagnostic(const Json::Value& meta);

    /** Validate the workload counts and independent oracles
    @param [in] text Complete raw log, interpreted as UTF8/ASCII fields
    @param [in] meta Frozen workload identity and expected outcome
    @param [in] exitCode Actual child status
    @param [in] childSeconds 子进程实际用时，单位秒。单独解析无进程记录的样本时省略。
    @return Validated tables; incomplete or failed evidence throws
    */
    static Json::Value parse(const std::string& text, const Json::Value& meta, int32_t exitCode, double childSeconds = -1);

    /** 复核正式完成凭据、制品登记及原始记录，供续跑与汇总共用
    @param [in] batch 批次目录
    @param [in] record 待验证的完成凭据
    @param [in] expected 对应计划项
    @param [in] hashes 已复核的冻结清单
    @return 重新解析并核对摘要后的测试记录，证据无效时抛出异常
    */
    static Json::Value verifyReceipt(const std::string& batch, const Json::Value& record,
        const Json::Value& expected, const Json::Value& hashes);

    /** 检查批次目录内的冻结文件是否仍与摘要相符
    @param [in] batch 本批次的根目录
    @param [in] hashes 文件相对路径及对应 SHA256
    */
    static void verifyFrozen(const std::string& batch, const Json::Value& hashes);

    /** Reparse all logs and verify the complete frozen plan before exporting
    @param [in] batch Checked absolute batch path, output goes to batch/reports
    @param [in] frozen Optional in-memory manifest retained by the active runner
    */
    static void summarize(const std::string& batch, const Json::Value* frozen = nullptr);

    /** Export every field, using N/A for unavailable values
    @param [in] path Checked report destination
    @param [in] rows Array of flat result objects
    */
    static void csv(const std::string& path, const Json::Value& rows);

    /** Calculate a sample median
    @param [in,out] values Finite samples from the summary only, sorted in place. Raw rows retain their order.
    @return Middle value, or mean of the middle pair
    */
    static double median(std::vector<double>& values);

    /** Describe repeated observed ranges on the same metric, including touching endpoints
    @param [in] leftCount Number of measured samples in the first group
    @param [in] leftMin Smallest observed first-group value
    @param [in] leftMax Largest observed first-group value
    @param [in] rightCount Number of measured samples in the comparison group
    @param [in] rightMin Smallest observed comparison value
    @param [in] rightMax Largest observed comparison value
    @return Sample-range label for the export, independent of whether larger values are preferable
    */
    static const char* rangeEvidence(size_t leftCount, double leftMin, double leftMax,
        size_t rightCount, double rightMin, double rightMax);

    /** Derive throughput and separately charged maintenance cost
    @param [in,out] sample Workload row enriched in place after preserving raw evidence
    @param [in] extraMaintenanceNs Nonnegative maintenance outside the timed loop
    */
    static void rates(Json::Value& sample, double extraMaintenanceNs);

private:

    /** Require an exact nonnegative integer within an explicit upper bound
    @param [in] values Parsed evidence object
    @param [in] key Required numeric field
    @param [in] maximum Inclusive upper bound, no greater than 2^53-1
    @return Validated integer; absent, fractional or out-of-range evidence throws
    */
    static double whole(const Json::Value& values, const char* key, double maximum);

    /** Require a finite number with the declared sign
    @param [in] values Evidence fields
    @param [in] key Required field name
    @param [in] positive Whether zero is forbidden
    @return Validated number; malformed evidence throws
    */
    static double number(const Json::Value& values, const char* key, bool positive);

    /** Independently enumerate the retained performance workload contract
    @param [in] suite 35, 38, 40 or extra
    @param [in] reference std::list and mutex comparison without queue pool APIs
    @param [in] common Include shared workloads for this phase and round
    @param [in] checkRejection Include the full-pool check for this nonblocking entry point
    @return Scenario/cycle keys mapped to exact item or operation counts
    */
    static std::map<std::string, double> scenarios(const std::string& suite, bool reference, bool common, bool checkRejection);
};