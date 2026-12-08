#ifndef BATCH_PRINTER_TASK_H
#define BATCH_PRINTER_TASK_H

#include "BatchPrinterRuntime.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"

/** 有限阶段任务；运行时活到线程收敛，工作数据由shared_ptr独立持有 */
class BatchPrinterTask : public CTask
{
public:
    /** 保存阶段参数，不执行业务
    @param [in] runtime 非空，借用到线程结束
    @param [in] work 请求数据，退出任务可空
    @param [in] stage 当前阶段
    @return 无
    */
    BatchPrinterTask(BatchPrinterRuntime* runtime, const std::shared_ptr<BatchPrinterWork>& work,
        BatchPrinterTaskStage stage);

    /** 运行阶段，异常在Runtime边界处理
    @return 无
    */
    virtual void doTask();

    /** 只标记取消，不阻塞回收；退出任务仍须执行清理
    @return 无
    */
    virtual void stopTask();

private:
    // 借用运行时
    BatchPrinterRuntime* m_runtime;
    // 拥有当前请求
    std::shared_ptr<BatchPrinterWork> m_work;
    // 固定阶段
    BatchPrinterTaskStage m_stage;
    // 管理器取消标记
    std::atomic<bool> m_exit;
};

#endif