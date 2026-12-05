#pragma once
#include <stdexcept>
#include <string>
#include <stdint.h>
#include <vector>

struct SenderTestCase;

// 用例主动响应停止的返回码，由报告与普通失败分别统计。
const int kSenderTestCancelled = 3;

// 携带断言或子进程的具体失败证据，从用例传至当前批次。
class SenderTestFailure : public std::runtime_error
{
public:
    /** 构造含失败判据的用例诊断
    @param [in] file 检查失败的源文件
    @param [in] line 检查失败的行号
    @param [in] detail 失败表达式或子进程诊断
    @param [in] code 用例或子进程的退出码
    */
    SenderTestFailure(const char* file, int line, const std::string& detail, int code = 1);

    // 写入当前用例的原始失败码。
    const int m_code;
};

#define SENDER_TEST_CHECK(expr) do { if (!(expr)) { throw SenderTestFailure(__FILE__, __LINE__, #expr); } } while (false)

// 一次公开测试调用独占一个批次目录；用例正文仍由原调度器执行。
class NetSenderTestReport
{
public:
    /** 保存所请求的输出父目录和选择参数，在首个合法用例开始时才创建批次
    @param [in] output 父目录 UTF-8 路径，空值使用测试程序同级 reports
    @param [in] selection 交给 PlatformTest 的命令行选择
    @param [in] purpose 本次验证阶段，来自已校验的批次选项
    */
    NetSenderTestReport(const std::string& output, const std::string& selection, const std::string& purpose);

    /** 在调用用例前保存运行中状态
    @param [in] item 已由 PlatformTest 选中的注册项
    @return true 已开始；false 因本批停止而未执行
    */
    bool start(const SenderTestCase& item);

    /** 查询本 CLI 批次目录里的 STOP 标记；在本进程内一旦观察到就保持停止请求
    @return 已观察到本批次停止请求时为 true
    */
    static bool stopRequested();

    /** 立即关闭本项的终态文件，写失败抛出含路径的异常
    @param [in] item 当前注册项
    @param [in] code 用例实际退出码
    @param [in] cancelled 用例是否在运行中响应了停止请求
    @param [in] milliseconds 本项单调耗时
    @param [in] detail 失败原因或异常信息
    */
    void finish(const SenderTestCase& item, int code, bool cancelled, uint64_t milliseconds, const std::string& detail);

    /** 完成批次，记录未选项及实际执行统计
    @param [in] cases 注册表首项
    @param [in] count 注册表项数
    */
    void complete(const SenderTestCase* cases, size_t count);

private:
    // --output 指定的 UTF-8 父目录，未指定时为空。
    std::string m_output;
    // 交给 PlatformTest 的用例选择。
    std::string m_selection;
    // 批次用途，取 preliminary、development 或 formal。
    std::string m_purpose;
    // 本次进程独占的批次绝对路径。
    std::string m_batch;
    // 当前实际可执行文件的 SHA-256，随用例版本记录。
    std::string m_executableHash;
    // 已结束的用例编号。
    std::vector<unsigned> m_finished;
    // 属于本次选择、因停止尚未开始的编号。
    std::vector<unsigned> m_skipped;
    // 已开始并在安全点取消的用例数。
    unsigned m_cancelled;
    // 已失败的实际用例数。
    unsigned m_failed;
    // 已结束的压力用例数。
    unsigned m_stress;
    // 批次起始单调时刻。
    uint64_t m_started;
};

/** 释放本测试PID取得的隔离租约并删除POSIX测试文件，不能清理生产常驻租约
@param [in] role 实际取得租约的固定测试角色
@param [in] scope 取得租约时使用的隔离后缀
@param [in,out] state 本用例独占的租约句柄数组，返回后清空
@return 租约与测试文件全部回收为true；失败打印诊断，且不向析构路径抛异常
*/
bool SenderReleaseTestLease(const std::string& role, const std::string& scope, std::vector<uint64_t>& state);