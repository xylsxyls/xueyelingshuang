#include "NetWorkWorkerConfig.h"

NetWorkWorkerConfig::NetWorkWorkerConfig() :
m_commandBudget(64),
m_maximumClients(-1),
m_idleWaitMs(100),
m_fallbackWaitMs(2)
{

}