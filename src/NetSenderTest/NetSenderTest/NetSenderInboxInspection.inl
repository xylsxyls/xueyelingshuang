template<NetSenderLocalInboxState* NetSenderLocalInbox::*State,
    uint32_t SenderTestInboxQueue::*Retries, uint32_t SenderTestInboxQueue::*SleepMs, bool SenderTestInboxQueue::*Distributed, bool SenderTestInboxQueue::*Cancelable,
    uint32_t SenderTestInboxQueue::*MaintenanceInterval, size_t SenderTestInboxQueue::*MaintenanceBudget>
const bool SenderTestInboxQueueInspection<State, Retries, SleepMs, Distributed, Cancelable, MaintenanceInterval, MaintenanceBudget>::m_registered =
    (SenderTestMemberSlot<SenderInboxInspectionTag, NetSenderLocalInboxState* NetSenderLocalInbox::*, 0>::value() = State,
     SenderTestMemberSlot<SenderInboxInspectionTag, uint32_t SenderTestInboxQueue::*, 1>::value() = Retries,
     SenderTestMemberSlot<SenderInboxInspectionTag, uint32_t SenderTestInboxQueue::*, 2>::value() = SleepMs,
     SenderTestMemberSlot<SenderInboxInspectionTag, bool SenderTestInboxQueue::*, 3>::value() = Distributed,
     SenderTestMemberSlot<SenderInboxInspectionTag, bool SenderTestInboxQueue::*, 4>::value() = Cancelable,
     SenderTestMemberSlot<SenderInboxInspectionTag, uint32_t SenderTestInboxQueue::*, 5>::value() = MaintenanceInterval,
     SenderTestMemberSlot<SenderInboxInspectionTag, size_t SenderTestInboxQueue::*, 6>::value() = MaintenanceBudget, true);

inline bool SenderTestInboxQueueMatches(const NetSenderLocalInbox& inbox, const NetSenderLocalInboxPools& pools)
{
    const auto State = SenderTestMemberSlot<SenderInboxInspectionTag, NetSenderLocalInboxState* NetSenderLocalInbox::*, 0>::value();
    const auto Retries = SenderTestMemberSlot<SenderInboxInspectionTag, uint32_t SenderTestInboxQueue::*, 1>::value();
    const auto SleepMs = SenderTestMemberSlot<SenderInboxInspectionTag, uint32_t SenderTestInboxQueue::*, 2>::value();
    const auto Distributed = SenderTestMemberSlot<SenderInboxInspectionTag, bool SenderTestInboxQueue::*, 3>::value();
    const auto Cancelable = SenderTestMemberSlot<SenderInboxInspectionTag, bool SenderTestInboxQueue::*, 4>::value();
    const auto MaintenanceInterval = SenderTestMemberSlot<SenderInboxInspectionTag, uint32_t SenderTestInboxQueue::*, 5>::value();
    const auto MaintenanceBudget = SenderTestMemberSlot<SenderInboxInspectionTag, size_t SenderTestInboxQueue::*, 6>::value();
    if (State == nullptr || Retries == nullptr || SleepMs == nullptr || Distributed == nullptr || Cancelable == nullptr || MaintenanceInterval == nullptr || MaintenanceBudget == nullptr)
    {
        return false;
    }
    const SenderTestInboxQueue& queue = (inbox.*State)->m_incoming;
    return queue.*Retries == pools.m_queueCapacityRetriesBeforeSleep && queue.*SleepMs == pools.m_queueCapacitySleepMilliseconds &&
        queue.*Distributed == pools.m_queueDistributedCounters && queue.*Cancelable == pools.m_queueCancelableReservations &&
        queue.*MaintenanceInterval == pools.m_queueMaintenanceInterval && queue.*MaintenanceBudget == pools.m_queueMaintenanceBudget;
}