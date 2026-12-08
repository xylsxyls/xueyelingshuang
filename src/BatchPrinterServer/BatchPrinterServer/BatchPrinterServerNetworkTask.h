#pragma once
#include "BatchPrinterServerDispatcher.h"
#include <map>
#include <vector>

/** 网络回调只提交CTask，send/proxy统一在唯一网络执行者的回调外推进
*/
class BatchPrinterServerNetworkTask : public CTask, private NetSenderServiceListener
{
public:
    /** 借用生命周期更长的调度器，网络资源在doTask内创建
    */
    BatchPrinterServerNetworkTask(const BatchPrinterServerConfig& config, BatchPrinterServerDispatcher& dispatcher);
    /** 在所属执行线程处理本任务，异常转为终态并保留有序回收
    */
    void doTask() override;
    /** 只请求停止并唤醒等待，不等待当前线程退出
    */
    void stopTask() override;
    /** 读取网络执行者是否已完成资源回收
    */
    bool done() const;
    /** 读取网络执行者的最终NetInterface错误码
    */
    int32_t error() const;

private:
    /** 回调仅封装就绪通知并投递CTask
    */
    void onServiceReady(uint64_t endpoint) override;
    /** 回调仅复制借用帧并投递CTask，不解析账号业务
    */
    bool onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin) override;
    /** 回调仅封装关闭通知并投递CTask
    */
    void onServiceClosed(int32_t reason) override;
    /** 回调外重试尚未接纳的控制通知，只保留当前连接的一份就绪和一份关闭
    */
    void postNotifications();
    /** 回调外消费任务结果，原期限内重试背压，不等待业务
    */
    void flush();
    /** true表示已完成或丢弃，可释放该结果的预算
    */
    bool deliver(BatchPrinterServerPacket& packet);
    /** 断代并清除网络等待，迟到worker结果按epoch拒绝
    */
    void reset();
    // 初始化时复制的启动参数，任务运行中不读取GUI可变配置
    BatchPrinterServerConfig m_config;
    // 借用外层固定worker调度器，生命周期覆盖整个网络任务
    BatchPrinterServerDispatcher& m_dispatcher;
    // 保持工作者结果队列存活；本执行者独占接纳预算、负载和请求索引
    std::shared_ptr<BatchPrinterServerState> m_state;
    // 跨线程停止标志；设置后停止接纳并协作退出，不强杀线程
    std::atomic<bool> m_exit;
    // 网络执行者已完成自身资源回收的原子通知
    std::atomic<bool> m_done;
    // 网络执行者的最终NetInterface错误码，供外层确定退出结果
    std::atomic<int32_t> m_error;
    // NetSender回调缓冲，由唯一网络执行者持有和消费
    NetSenderLocalInbox m_inbox;
    // 回调与poll均归网络执行者；固定槽避免背压时扩张或因通知拒绝退出整服务。
    uint64_t m_readyEndpoint;
    int32_t m_closedReason;
    bool m_closedPending;
    // 仅网络执行者创建、调用和销毁的服务通道
    std::unique_ptr<NetSenderService> m_service;
    // 仅网络执行者使用的Account转发器，不进入业务worker
    std::unique_ptr<NetSenderServiceProxy> m_proxy;
    // 网络执行者尚未发送或丢弃的结果，仍持有全局预算
    std::vector<std::shared_ptr<BatchPrinterServerPacket>> m_pending;
    // 尚需拦截迟到根请求的取消墓碑及其单调失效时刻
    std::map<uint64_t, uint64_t> m_cancelled;
};