#include "NetClientGuardOwnedTest.h"
#include "NetClientWatchdogClockTest.h"
#ifdef _WIN32
int TestClientGuardOwned()
{
    return TestClientSupervisorOwnership();
}
#endif