#pragma once
#define BATCHPRINTERCORE_USE_C_API
#include "BatchPrinterCore/BatchPrinterCoreAPI.h"
#include <atomic>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <thread>
#include <vector>

/** 测试拥有的有限逐请求账目；回调只复制，console收尾后才汇总输出
*/
class BatchPrinterRequestMetrics
{
public:
    /** 预留4096份测试记录，不创建线程或文件
    */
    BatchPrinterRequestMetrics();
    /** 接受Core诊断回调，不抛异常、不调用账号或网络
    @param [in] context 活到Core Destroy返回的本类实例
    @param [in] metric 本次回调借用的完整诊断结构
    */
    static void observe(void* context, const BatchPrinterCoreAccountRequestMetric* metric);
    /** 检查指定操作是否有本次真实成功终态
    @param [in] operation Account操作号
    @return 是否存在真实成功样本且采集未出错
    */
    bool succeeded(uint32_t operation);
    /** 采集未发生重复、异常或容量错误，不代替业务成功
    @return 当前诊断账目是否完整
    */
    bool valid() const;
    /** 读取真实请求终态回调所在的线程，供多会话用例核对共享执行者。
    @return 尚无样本返回默认构造的线程ID
    */
    std::thread::id observerThread();
    /** 在Core已退出后生成原始样本及分接口分位数，无秘密正文
    @return CSV行，失败/超限标记保留，不能将其算作接口通过
    */
    std::string report();

private:
    // 仅保护本测试进程中的样本和去重集合，不跨DLL传STL
    std::mutex m_mutex;
    // 首次回调捕获的线程，后续回调也必须来自该执行者。
    std::thread::id m_observerThread;
    // 以账号代次和原始请求号识别重复终态
    std::set<std::pair<uint64_t, uint64_t>> m_seen;
    // 样本最多4096项，超过容量标失败，不无界增长
    std::vector<BatchPrinterCoreAccountRequestMetric> m_samples;
    // 异常/重复/容量故障保持可见，不抛回Core执行者
    std::atomic<bool> m_failed;
};