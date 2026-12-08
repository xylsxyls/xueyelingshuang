#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>
#include <memory>
#include "LockFreeQueue/LockFreeQueueAPI.h"

class BatchPrinterAccountTask;

/** 进程内唯一的账号网络执行者，所有会话的网关操作都在同一线程推进。 */
class BatchPrinterAccountRuntime : public CTask
{
public:
    /** 首次使用时构建；只有登记会话时才启动线程。 */
    static std::shared_ptr<BatchPrinterAccountRuntime> instance();

    /** 返回供提交命令和协议通知唤醒执行者的信号量。 */
    Semaphore& wakeSignal();

    /** 登记会话；首个会话启动执行者，未接纳时保持调用方原有状态。
    @param [in] session 尚未创建网络句柄的独立账号会话
    @return ACCOUNT_OK 表示已接纳，执行者启停切换中返回 ACCOUNT_BUSY
    */
    int32_t attach(const std::shared_ptr<BatchPrinterAccountTask>& session);

    /** 移除已收尾的会话；最后一次移除会等待控制平面收敛并回收线程。
    */
    void detach();

    /** 推进所有客户端，等待时可被任意客户端唤醒。 */
    void doTask() override;
    /** 通知执行者有序关闭其管理的会话。 */
    void stopTask() override;

private:
    BatchPrinterAccountRuntime();
    // VS2013不保证函数局部静态对象并发初始化。只在首个显式启动时创建运行时。
    static std::atomic<int32_t> s_initialization;
    static std::shared_ptr<BatchPrinterAccountRuntime> s_runtime;
    /** 仅由取得启停权的调用者回收线程。 */
    void join();
    // 0为空闲，正数为持有线程租约的会话数，-1表示正在启动或收尾。
    std::atomic<int32_t> m_leases;
    LockFreeQueue<std::shared_ptr<BatchPrinterAccountTask>> m_incoming;
    Semaphore m_wake;
    std::atomic<bool> m_exit;
    uint32_t m_thread;
};