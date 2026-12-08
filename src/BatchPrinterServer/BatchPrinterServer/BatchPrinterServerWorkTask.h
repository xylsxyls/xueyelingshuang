#pragma once
#include "BatchPrinterServerState.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"

/** 有限业务Task：离开网络回调后校验请求，将结果异步交回网络拥有者
*/
class BatchPrinterServerWorkTask : public CTask
{
public:
    /** 持有已预留预算的请求副本，任务结束前保持共享状态存活
    */
    BatchPrinterServerWorkTask(const std::shared_ptr<BatchPrinterServerState>& state,
                            const std::shared_ptr<BatchPrinterServerPacket>& packet);
    /** 尚未发表结果时提交丢弃终态，由唯一消费者归还预算
    */
    ~BatchPrinterServerWorkTask();
    /** 仅在确定未提交时由网络执行者调用，预算由调用方直接归还。 */
    void withdraw();
    /** 在所属执行线程处理本任务，异常转为终态并保留有序回收
    */
    void doTask() override;
    /** 只请求停止并唤醒等待，不等待当前线程退出
    */
    void stopTask() override;

private:
    // 保持结果队列及独占兜底槽存活；工作者不直接修改网络线程的预算和索引
    std::shared_ptr<BatchPrinterServerState> m_state;
    // 该CTask独占处理的消息副本，shared_ptr保持正文及元信息存活
    std::shared_ptr<BatchPrinterServerPacket> m_packet;
    // 跨线程停止标志；设置后停止接纳并协作退出，不强杀线程
    std::atomic<bool> m_exit;
    // 结果是否已交给网络邮箱；未交付时析构负责交回丢弃终态
    bool m_delivered;
};