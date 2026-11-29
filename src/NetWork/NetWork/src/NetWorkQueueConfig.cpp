#include "NetWorkQueueConfig.h"

NetWorkQueueConfig::NetWorkQueueConfig() :
m_maintenanceInterval(64),
m_maintenanceBudget(8),
m_consumerYield(4096),
m_capacityRetries(4096),
m_capacitySleepMs(1),
m_distributedCounters(false),
m_cancelableReservations(false)
{

}