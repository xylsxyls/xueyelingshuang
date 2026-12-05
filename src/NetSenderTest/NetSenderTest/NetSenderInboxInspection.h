#pragma once
#include "NetSenderTestMembers.h"
#include "NetSender/NetSenderLocalState.h"

typedef LockFreeQueue<NetSenderLocalInput*> SenderTestInboxQueue;
/** 核对收件箱底层队列实际采用的等待、预约和维护设置
@param [in] inbox 已按当前配置初始化的收件箱
@param [in] pools 本用例独立给出的配置预期
@return 六个底层字段均与本实例的预期相符时返回 true
*/
bool SenderTestInboxQueueMatches(const NetSenderLocalInbox& inbox, const NetSenderLocalInboxPools& pools);

// 独立测试标签用于登记七个真实成员定位符
struct SenderInboxInspectionTag {};
template<NetSenderLocalInboxState* NetSenderLocalInbox::*State,
    uint32_t SenderTestInboxQueue::*Retries, uint32_t SenderTestInboxQueue::*SleepMs, bool SenderTestInboxQueue::*Distributed, bool SenderTestInboxQueue::*Cancelable,
    uint32_t SenderTestInboxQueue::*MaintenanceInterval, size_t SenderTestInboxQueue::*MaintenanceBudget>
struct SenderTestInboxQueueInspection
{
    // 显式实例化时登记成员，不触碰任何生产实例
    static const bool m_registered;
};

#include "NetSenderInboxInspection.inl"