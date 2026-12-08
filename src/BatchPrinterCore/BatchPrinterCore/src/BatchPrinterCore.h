#pragma once
#include "BatchPrinterCoreC.h"

class BatchPrinterRuntime;

class BatchPrinterCoreAPI BatchPrinterCore
{
public:
    /** 初始化空对象，不启动业务
    @return 无
    */
    BatchPrinterCore();

    /** 兜底释放；应先异步退出
    @return 无
    */
    ~BatchPrinterCore();

    /** 初始化配置及任务线程
    @param [in] config 按值复制的配置
    @param [in] callback 非空结果函数
    @param [in] userData 借用到uninit结束
    @return BatchPrinterResult
    */
    int32_t init(const BpcConfig& config, BpcEventCallback callback, void* userData);

    /** 异步提交命令
    @param [in] command 同C接口协议
    @param [out] requestId 非空
    @return BatchPrinterResult
    */
    int32_t submit(const BpcCommand& command, uint64_t* requestId);

    /** 协作取消
    @param [in] requestId 当前请求身份
    @return BatchPrinterResult
    */
    int32_t cancel(uint64_t requestId);

    /** 开始异步退出
    @return BatchPrinterResult
    */
    int32_t requestShutdown();

    /** 阻塞收尾，只在宿主退出阶段且不在回调中调用
    @return 无
    */
    void uninit();

private:
    /** 禁止复制线程所有权
    @param [in] other 原对象
    @return 无
    */
    BatchPrinterCore(const BatchPrinterCore& other);

    /** 禁止复制线程所有权
    @param [in] other 原对象
    @return 当前对象引用
    */
    BatchPrinterCore& operator=(const BatchPrinterCore& other);

private:
    // 唯一拥有，内存在Core内部创建并释放
    BatchPrinterRuntime* m_runtime;
};