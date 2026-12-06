#pragma once
#include "PlayerCompletionDelivery.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>
#include <vector>
#include <memory>

/** 有界结果派发任务；无锁队列登记信封，Semaphore唤醒，只有派发线程消费
*/
class PlayerCompletionTask : public CTask
{
public:
    /** 初始化空队列
    */
    PlayerCompletionTask();

    /** 提交前登记结果信封；接受之后发布结果不再分配队列节点
    @param [in] delivery 未发布的信封
    @return false表示退出或达到容量上限，不能接受业务请求
    */
    bool reserve(const std::shared_ptr<PlayerCompletionDelivery>& delivery);

    /** 发布已登记信封，保证通知与等待之间不丢唤醒
    @param [in] delivery 完成或取消结果
    */
    void publish(const std::shared_ptr<PlayerCompletionDelivery>& delivery);

    /** 等待并发送结果，停止时排空；线程未启动就关闭时允许协调方补排空
    */
    virtual void doTask();

    /** 生产者及提交者全部结束后排空退出，不允许中途强杀回调
    */
    virtual void stopTask();

private:
    // 每实例最大未交付请求数，达到上限直接拒绝新提交
    static const size_t kCapacity = 4096;
    // 多提交者登记、唯一派发线程消费；接受请求之前完成节点申请
    LockFreeQueue<std::shared_ptr<PlayerCompletionDelivery>> m_incoming;
    // 仅派发线程拥有的尚未完成信封，构造时预留容量，不在结果发布时分配
    std::vector<std::shared_ptr<PlayerCompletionDelivery>> m_waiting;
    // 严格在途额度，包含发布中的队列项与待完成信封，不能使用近似size判定
    std::atomic<size_t> m_reserved;
    // 队列预初始化是否成功，失败拒绝所有提交
    bool m_initialized;
    // 通知失败仍由有界等待周期复查ready，不丢已发布结果
    Semaphore m_ready;
    // 生产者全部静止后设置，排空所有已接受结果再退出
    std::atomic<bool> m_exit;
};