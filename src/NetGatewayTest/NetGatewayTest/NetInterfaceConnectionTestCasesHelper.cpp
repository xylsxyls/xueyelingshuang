#include "NetInterfaceConnectionTestCasesHelper.h"
#include "NetInterface/NetInterfaceAPI.h"

uint64_t NetInterfaceConnectionTestCasesHelper::recoveryTestNow()
{
    return NetInterface::monotonicMilliseconds();
}