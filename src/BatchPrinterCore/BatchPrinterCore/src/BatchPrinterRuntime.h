#ifndef BATCH_PRINTER_RUNTIME_H
#define BATCH_PRINTER_RUNTIME_H

#include "BatchPrinterCatalog.h"
#include "BatchPrinterWork.h"
#include <memory>
#include "LockFreeMap/LockFreeMapAPI.h"

/** 固定任务阶段，不能作为平台线程ID */
enum BatchPrinterTaskStage
{
    BatchPrinterDispatchStage = 1,
    BatchPrinterShutdownStage = 4
};

/** Core独占运行时；单执行者拥有清单与打印顺序，退出协调者等待正在运行的命令 */
class BatchPrinterRuntime
{
public:
    /** 构造不创建线程
    @return 无
    */
    BatchPrinterRuntime();

    /** 兜底收敛，不能从本对象回调内部析构
    @return 无
    */
    ~BatchPrinterRuntime();

    /** 初始化两个有明确归属的线程
    @param [in] config 有效配置
    @param [in] callback 非空回调
    @param [in] userData 借用到uninit结束
    @return 实际初始化结果
    */
    BatchPrinterResult init(const BpcConfig& config, BpcEventCallback callback, void* userData);

    /** 非阻塞投递并复制命令输入
    @param [in] command 待提交命令
    @param [out] requestId 非空，失败为0
    @return 是否接受
    */
    BatchPrinterResult submit(const BpcCommand& command, uint64_t* requestId);

    /** 取消当前请求
    @param [in] requestId 请求身份
    @return 接受或过期
    */
    BatchPrinterResult cancel(uint64_t requestId);

    /** 异步开始收敛
    @return 接受结果
    */
    BatchPrinterResult requestShutdown();

    /** 在宿主退出阶段回收协调线程，不允许回调内调用
    @return 无
    */
    void uninit();

    /** Task唯一执行入口，异常不得穿出工作线程
    @param [in] work 普通阶段非空，退出阶段可空
    @param [in] stage 执行阶段
    @return 无
    */
    void run(const std::shared_ptr<BatchPrinterWork>& work, BatchPrinterTaskStage stage);

private:
    /** 向指定已归属线程投递有限任务
    @param [in] threadId 管理器线程ID
    @param [in] work 命令拥有者，退出时可空
    @param [in] stage 执行阶段
    @return 是否成功投递；关闭协议保证线程在投递期间存在
    */
    bool post(uint32_t threadId, const std::shared_ptr<BatchPrinterWork>& work, BatchPrinterTaskStage stage);

    /** 工作线程校验并顺序执行命令
    @param [in] work 有效请求
    @return 无
    */
    void dispatch(const std::shared_ptr<BatchPrinterWork>& work);

    /** IO线程执行慢操作，不访问Catalog
    @param [in] work 已由逻辑线程准备的请求
    @return 无
    */
    void execute(const std::shared_ptr<BatchPrinterWork>& work);

    /** 逻辑线程合并结果并发送唯一终态
    @param [in] work 当前请求
    @return 无
    */
    void complete(const std::shared_ptr<BatchPrinterWork>& work);

    /** 退出线程收敛IO和逻辑，再补齐取消及关闭通知
    @return 无
    */
    void shutdown();

    /** 发送实际结果；回调内异常被隔离，指针只借用至返回
    @param [in] work 请求，可空表示关闭事件
    @param [in] type 事件类型
    @param [in] includeSnapshot true仅允许逻辑线程或工作全部结束后调用
    @param [in] completed 完成数量
    @param [in] total 总数量
    @param [in] changed 打印进度中变动的一行，空表示无增量
    @return 无
    */
    void notify(const std::shared_ptr<BatchPrinterWork>& work, int32_t type,
        bool includeSnapshot, uint32_t completed, uint32_t total, const BatchPrinterFileEntry* changed = nullptr);

private:
    // 初始化成功
    bool m_initialized;
    // 拒绝新请求并正在退出
    std::atomic<bool> m_closing;
    // 单实例请求序号
    std::atomic<uint64_t> m_nextId;
    // 当前唯一不可重入请求
    LockFreeMap<uint32_t, std::shared_ptr<BatchPrinterWork> > m_active;
    // 配置成功后不再变更
    BatchPrinterCoreConfig m_config;
    // 单逻辑线程拥有的数据
    BatchPrinterCatalog m_catalog;
    // 管理器逻辑线程ID
    uint32_t m_logicId;
    // 管理器退出协调线程ID，由宿主uninit最终回收
    uint32_t m_shutdownId;
    // 借用结果函数
    BpcEventCallback m_callback;
    // 借用上下文
    void* m_userData;
};

#endif
