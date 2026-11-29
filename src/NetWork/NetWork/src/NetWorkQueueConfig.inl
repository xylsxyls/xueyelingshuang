#pragma once

template<class T>
LockFreeQueueResult NetWorkQueueConfig::apply(LockFreeQueue<T>& queue) const
{
    LockFreeQueueResult result = queue.configurePool(*this);
    if (result == LockFreeQueueSuccess)
    {
        result = queue.configureAutomaticMaintenance(m_maintenanceInterval, m_maintenanceBudget);
    }
    if (result == LockFreeQueueSuccess)
    {
        result = queue.configureConsumerYieldInterval(m_consumerYield);
    }
    if (result == LockFreeQueueSuccess)
    {
        result = queue.configureCapacityWait(m_capacityRetries, m_capacitySleepMs);
    }
    if (result == LockFreeQueueSuccess)
    {
        result = queue.configureProducerCounters(m_distributedCounters);
    }
    if (result == LockFreeQueueSuccess)
    {
        result = queue.configureCancelableReservations(m_cancelableReservations);
    }
    if (result == LockFreeQueueSuccess)
    {
        result = queue.setGrowPolicy(m_grow);
    }
    if (result == LockFreeQueueSuccess)
    {
        result = queue.setShrinkPolicy(m_shrink);
    }
    return result;
}