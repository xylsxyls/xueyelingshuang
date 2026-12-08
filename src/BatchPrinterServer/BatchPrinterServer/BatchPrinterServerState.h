#pragma once
#include "BatchPrinterServerConfig.h"
#include "BatchPrinterServerPacket.h"
#include "BatchPrinterServerCompletionSlot.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include <atomic>
#include <memory>
#include <set>

/** 业务Task经无锁队列交付结果；预算和请求索引只由唯一网络执行者维护
*/
class BatchPrinterServerState
{
public:
    /** 校验容量后初始化预算和每个worker的负载计数
    */
    explicit BatchPrinterServerState(const BatchPrinterServerConfig& config);
    /** 同一网络执行者在分配或复制正文前检查容量；成功仅代表可继续尝试预留。
    @param [in] disposition 生命周期通知可使用两个专用名额
    @param [in] bytes 实际需要复制的正文长度
    */
    bool canReserve(BatchPrinterServerDisposition disposition, size_t bytes) const;
    /** 网络执行者预留排队到发送的总预算和独占兜底槽，并选择最少在途worker
    */
    bool reserve(BatchPrinterServerPacket& packet);
    /** 完成Task将拥有的数据投回网络执行者，不直接调用service.send
    @param [in] packet 已持有预算的完成副本
    @return true已交付；false表示调用未持有效槽，应收敛服务
    */
    bool publish(const std::shared_ptr<BatchPrinterServerPacket>& packet);
    /** 网络执行者取一个结果，不释放仍可能背压的预算
    */
    std::shared_ptr<BatchPrinterServerPacket> take();
    /** 仅网络执行者在最终发送/丢弃后归还预算；退出join后由协调方接管
    @param [in] packet 原接纳对象；重复或不匹配归还会报告故障，不改变计数
    */
    void release(const BatchPrinterServerPacket& packet);
    /** 检查根请求是否仍在worker/完成/发送等待阶段；只保留这些请求的取消墓碑
    @param [in] requestId 当前代次根请求号
    @return 已预留且尚未最终释放返回true
    */
    bool hasPendingRoot(uint64_t requestId);
    /** 单调毫秒，用于跨队列保持原请求总期限
    */
    static uint64_t now();
    // 服务连接代次，断代后旧任务和旧结果只能丢弃
    std::atomic<uint64_t> m_epoch;
    // 停止接纳标志，退出阶段所有新投递均被拒绝
    std::atomic<bool> m_stopping;
    // 分派、分配或网络协议异常标志，通知网络执行者收敛服务
    std::atomic<bool> m_failed;

private:
    // 初始化时复制的启动参数，任务运行中不读取GUI可变配置
    BatchPrinterServerConfig m_config;
    // 各worker尚未发送或丢弃完成的请求数，选择负载最小者接纳
    std::vector<uint32_t> m_loads;
    // 全局已接纳尚未归还的任务数，包含执行和结果发送背压
    uint32_t m_pending;
    // 所有已接纳任务拥有的正文合计字节数
    uint32_t m_bytes;
    // 仅网络执行者访问；连接代次隔离旧请求，取消包释放不删除同号根请求。
    std::set<std::pair<uint64_t, uint64_t>> m_pendingRoots;
    // 业务Task发表给网络执行者的结果邮箱，总量受在途预算限制
    LockFreeQueue<std::shared_ptr<BatchPrinterServerPacket>> m_completed;
    // 网络执行者维护空闲槽和接纳对象身份；工作者不访问预算、负载或索引。
    std::vector<uint32_t> m_freeSlots;
    std::vector<const BatchPrinterServerPacket*> m_reserved;
    // 每个接纳请求已预留一个独占槽；队列拒绝时仍能无分配交回完成责任。
    std::unique_ptr<BatchPrinterServerCompletionSlot[]> m_completionFallback;
    // 跨线程仅作扫描提示，不用于容量判定；发布ready之前增加，消费后减少。
    std::atomic<uint32_t> m_fallbackCount;
    // 唯一消费者轮转扫描，避免高下标的兜底结果饥饿。
    size_t m_fallbackCursor;
};