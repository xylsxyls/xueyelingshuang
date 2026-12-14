#pragma once
#include "LockFreeMap/LockFreeMapAPI.h"
#ifdef LOCK_FREE_MAP_BENCHMARK_STD_MUTEX
#include "LockFreeMapBenchmarkMutex.h"
template <typename Key, typename Value>
using LockFreeMapBenchmarkMap = LockFreeMapBenchmarkMutex<Key, Value>;
#else
template <typename Key, typename Value>
using LockFreeMapBenchmarkMap = LockFreeMap<Key, Value>;
#endif
#include <ostream>
#include <cstdio>
#include <streambuf>
#include <map>
#include <utility>
#include <string>
#include <vector>
#include <stdint.h>

/** 为独立基准提供已核验的普通文件流，检查和写入始终使用同一文件句柄
*/
class LockFreeMapBenchmarkReport : public std::streambuf
{
private:
    // 已打开的二进制报告，交给标准库缓冲，关闭后置空
    std::FILE* m_file;

public:
    /** 打开报告但暂不清空，正式报告等预热成功后再写
    @param [in] path 非空报告路径
    */
    explicit LockFreeMapBenchmarkReport(const char* path);

    /** 异常或提前返回时归还文件句柄
    */
    ~LockFreeMapBenchmarkReport();

    /** 检查实际打开的文件类型
    @return 普通磁盘文件返回 true
    */
    bool valid() const;

    /** 核对预热文件与正式文件的身份，清空即将写入的报告
    @param [in] measurement 预热时传正式报告，其他场景传空指针
    @return 成功时供输出流借用，失败返回空指针
    */
    std::streambuf* start(const LockFreeMapBenchmarkReport* measurement = nullptr);

    /** 核对写入、刷新和关闭结果
    @return 写入及关闭均成功时返回 true
    */
    bool close();

private:
    /** 单个句柄只能由一个报告持有
    @param [in] other 禁止复制的源报告
    */
    LockFreeMapBenchmarkReport(const LockFreeMapBenchmarkReport& other) = delete;

    /** 禁止复制句柄所有权
    @param [in] other 禁止赋值的源报告
    @return 当前报告
    */
    LockFreeMapBenchmarkReport& operator=(const LockFreeMapBenchmarkReport& other) = delete;

    /** 写入单个字符
    @param [in] character 输出字符或流结束标记
    @return 成功时返回非结束标记，失败返回流结束标记
    */
    int_type overflow(int_type character) override;

    /** 写入一段报告文本
    @param [in] data 文本起始位置
    @param [in] count 待写字符数
    @return 实际写入字符数
    */
    std::streamsize xsputn(const char* data, std::streamsize count) override;

    /** 刷新报告缓冲
    @return 成功为零，失败为负数
    */
    int sync() override;
};

/** 测量当前容器和标准库加锁对照的公共负载
*/
class LockFreeMapBenchmark
{
public:
    // 基准分配器观察到的当前申请字节
    static std::atomic<size_t> m_bytes;
    // 当前阶段申请字节峰值
    static std::atomic<size_t> m_peak;
    // 累计系统申请次数
    static std::atomic<uint64_t> m_newCalls;
    // 整体计时的每线程操作数；较长负载用于降低短时抢占对结果的影响
    static int m_iterations;
    // 稳态模式先完整预热，再延长逐次采样阶段；常规模式使用短批次
    static bool m_steady;
    // 仅额外的 Windows 稳态诊断固定工作线程位置，普通模式保持运行库调度
    static bool m_pinWorkers;
    // 每个可用物理核心选一个逻辑处理器，避免两版随机使用不同的超线程组合
    static std::vector<uintptr_t> m_workerMasks;

public:
    /** 从进程许可的处理器中建立固定放置方案，不修改系统或其他进程
    @return 不需要固定放置或成功取得方案时返回 true
    */
    static bool initializePlacement();

    /** 在计时开始前固定当前工作线程，失败记入测试错误
    @param [in] worker 从零开始的工作线程编号
    @return 当前模式不要求固定放置或系统调用成功时返回 true
    */
    static bool placeWorker(unsigned worker);

public:
    /** 执行全部基准阶段并写出原始数据
    @param [out] report 已打开的报告
    @return 独立验证全部通过时返回零
    */
    static int run(std::ostream& report);

    /** 独立测量128键插删，便于隔离Wasm异常桥接和编译后端开销
    @param [out] report 含短测、整批吞吐、内容校验及可选桥接计数的报告
    @return 完整执行并通过最终内容检查时返回零
    */
    static int diagnoseErase(std::ostream& report);

    /** 对多个交错运行的同负载报告计算中位数和范围
    @param [in] argc 参数数，至少包含输出文件和一对输入文件
    @param [in] argv 输出文件及交替排列的基准组与被测组报告路径
    @return 完整读取且写入成功时返回零，不把性能回退伪装成通过
    */
    static int compare(int argc, char** argv);

    /** 严格读取一次基准报告中的全部负载和错误计数，失败时保留原输出
    @param [in] path 报告路径
    @param [out] values 各负载每秒速率与实际计量单位数量
    @param [out] iterations 报告实际使用的整体计时负载长度
    @param [out] steady 是否完整预热并延长逐次采样，禁止与原短测混合比较
    @param [out] placement 工作线程放置方案，禁止比较不同方案
    @return 数据完整且所有操作错误为零时返回 true
    */
    static bool read(const char* path, std::map<std::string, std::pair<double, unsigned>>& values, unsigned& iterations,
        bool& steady, std::string& placement);

    /** 核对报告行的实际操作数及固定输入，避免同一总量标记掩盖负载差异
    @param [in] fields 已拆分的原始报告行
    @param [in] iterations 整体计时阶段每线程次数
    @param [in] steady 是否延长逐次采样阶段
    @param [in] single 是否为单线程运行时
    @param [out] count 验证通过后的操作数或轮数
    @return 名称、键数、线程数、种子及操作数量均符合本负载时返回 true
    */
    static bool validWorkload(const std::vector<std::string>& fields, unsigned iterations, bool steady, bool single, unsigned& count);

    /** 测量需要实际复制内存的长键插入和删除
    @param [out] report 本批次性能报告
    @return 独立操作及最终空容器校验的失败数
    */
    static int longKeyChurn(std::ostream& report);

    /** 整批计时循环删除并重插128键，保留短采样负载用于批长对照
    @param [out] report 报告速率以完整删除加重插的轮数每秒计
    @return 每步结果及独立最终内容检查的失败数
    */
    static int eraseInsertBulk(std::ostream& report);

    /** 在整个负载外计时，测量每次真正改变值的更新
    @param [out] report 本批次性能报告
    @param [in] keys 有序活跃键的数量
    @param [in] workers 并发调用数，为一时直接在调用线程执行
    @return 独立操作及最终值校验的失败数
    */
    static int changing(std::ostream& report, int keys, int workers);

    /** 测量随机分布的真实更新，并与独立最终值对照
    @param [out] report 本批次性能报告
    @param [in] keys 实际存入的键数
    @return 独立验证失败数
    */
    static int randomUpdates(std::ostream& report, int keys);

    /** 只测量原有两次计时采样循环，不含容器操作
    @param [out] report 本批次性能报告
    @param [in] count 采样次数，五千次时与原始短负载一致
    @return 计时验证失败数，此处速率不是容器吞吐
    */
    static int timerOverhead(std::ostream& report, int count);

    /** 测量固定负载并计入所有操作失败
    @param [out] report 本批次性能报告
    @param [in,out] map 被测容器
    @param [in] name CSV 负载名称
    @param [in] kind 操作类型
    @return 独立预期的失败数
    */
    static int phase(std::ostream& report, LockFreeMapBenchmarkMap<int, int>& map, const char* name, int kind);
};