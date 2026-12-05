#include "NetSenderLocalInboxPools.h"

NetSenderLocalInboxPools::NetSenderLocalInboxPools() :
m_routeBuckets(128),
m_importBudget(1344),
m_queueMaintenance(16),
m_routeMaintenance(16),
m_clearMaintenance(128),
m_queueMaintenanceInterval(64),
m_queueMaintenanceBudget(8),
m_queueConsumerYieldInterval(4096),
m_queueCapacityRetriesBeforeSleep(4096),
m_queueCapacitySleepMilliseconds(1),
m_queueDistributedCounters(false),
m_queueCancelableReservations(false)
{
    m_queue.initialCapacity = 128;
    m_queue.maximumCapacity = 65536;
    m_queue.maximumProducers = 128;
    m_routes.initialCapacity = 128;
    m_routes.maximumCapacity = 65536;
    m_routes.directoryCapacity = 128;
    m_routes.lookupCacheCapacity = 0;
}