#pragma once
#include "BatchPrinterServerPacket.h"
#include <atomic>
#include <memory>

/** 一个已预留请求独占的完成兜底槽；仅队列拒绝时使用，不扩张业务容量
*/
struct BatchPrinterServerCompletionSlot
{
public:
    // 工作者写入packet后release发布；唯一消费者acquire读取后取走，释放预算前清零。
    std::atomic<bool> m_ready;
    // 由该请求的唯一完成方写入；网络线程只在ready发布后访问。
    std::shared_ptr<BatchPrinterServerPacket> m_packet;
public:
    /** 建立空槽，发布给工作者后不移动槽地址
    */
    BatchPrinterServerCompletionSlot();
};