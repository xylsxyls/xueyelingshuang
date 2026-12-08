#pragma once
#include "BatchPrinterAccountEvent.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include <memory>
#include <atomic>

/** 网络回调的有界拥有型邮箱，多生产者提交、唯一账号执行者消费
*/
class BatchPrinterAccountEventQueue
{
public:
    /** 启动时预分配队列节点，不创建线程或网络资源
    @param [in] limit 同时待消费的最大事件数，启动前已校验
    @param [in] byteLimit 待消费正文的字节总预算，启动前已校验
    */
    BatchPrinterAccountEventQueue(uint32_t limit, uint32_t byteLimit);

    /** 原子预留预算并接管消息正文，失败不改变队列
    @param [in,out] event 当前回调的拥有型副本，成功后正文移交队列，失败保持原值
    @return true完整接纳，false预算不足；正文移交不重复复制
    */
    bool push(BatchPrinterAccountEvent& event);

    /** 交换并移除最早消息，由账号执行者处理
    @param [out] event 成功时拥有消息副本，空队列时保持原值
    @return 是否取得一份消息
    */
    bool pop(BatchPrinterAccountEvent& event);

    /** 所有网络回调停止后清理剩余副本并归还预算
    */
    void clear();

private:
    // 唯一消费者取走事件，多生产者移交拥有型副本。
    LockFreeQueue<std::shared_ptr<BatchPrinterAccountEvent>> m_events;
    const uint32_t m_limit;
    const uint32_t m_byteLimit;
    // 高32位是在途条数，低32位是正文字节，单次CAS同时预留两种预算。
    std::atomic<uint64_t> m_reserved;
};