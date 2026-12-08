#pragma once
#include "../../BatchPrinterCore/BatchPrinterCore/src/BatchPrinterAccountEventQueue.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <atomic>

/** 有限跨线程生产者，只验证回调邮箱的副本及每生产者顺序，不模拟账号成功
*/
class BatchPrinterGatewayProducerTask : public CTask
{
public:
    /** 持有测试上下文；即使线程登记回收失败也不借用已经离开作用域的栈对象
    @param [in] queue 共享有界队列
    @param [in] producer 生产者编号0..3
    @param [in,out] failed 失败标志，置位后保留
    */
    BatchPrinterGatewayProducerTask(const std::shared_ptr<BatchPrinterAccountEventQueue>& queue, uint32_t producer,
        const std::shared_ptr<std::atomic<bool>>& failed);

    /** 投递固定16份副本，任何拒绝均作为测试失败
    */
    void doTask() override;

    /** 只请求协作停止，不释放测试上下文
    */
    void stopTask() override;

private:
    // 与外层共同持有队列，队列自身负责并发同步。
    std::shared_ptr<BatchPrinterAccountEventQueue> m_queue;
    // 只用于构造独立可验证的请求号及正文
    uint32_t m_producer;
    // 外层持有的共享失败标志
    std::shared_ptr<std::atomic<bool>> m_failed;
    // Task取消状态，不重置复用
    std::atomic<bool> m_exit;
};