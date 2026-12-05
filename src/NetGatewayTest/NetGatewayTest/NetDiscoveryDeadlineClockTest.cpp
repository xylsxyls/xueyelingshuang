#include "NetGatewayTestPlatform.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
// 此TU只重命名发现类，直接编译当前生产实现。其他运输/TLS/缓存仍来自当前SDK。
#define NetGatewayDiscovery NetDiscoveryDeadlineSubject
#include "../../NetPeer/NetPeer/src/NetGatewayDiscovery.h"
#undef NetGatewayDiscovery
#include "NetDiscoveryDeadlineFixture.h"
#include "NetDiscoveryDeadlineClockTest.h"
#include "../../NetPeer/NetPeer/src/NetTransportEntropy.h"
#include "CStringManager/CStringManagerAPI.h"

// 仅本测试翻译单元的三个顺序场景使用，不影响真实SDK单调时钟。
static uint64_t s_discoveryDeadlineClock = 100000;

uint64_t NetDiscoveryDeadlineInterface::monotonicMilliseconds()
{
    return s_discoveryDeadlineClock;
}

// 预先包含依赖头后，只替换该生产翻译单元中的发现时钟；不提供生产测试钩子。
#define NetGatewayDiscovery NetDiscoveryDeadlineSubject
#define NetInterface NetDiscoveryDeadlineInterface
#include "../../NetPeer/NetPeer/src/NetGatewayDiscovery.cpp"
#undef NetInterface
#undef NetGatewayDiscovery

NET_DISCOVERY_DEADLINE_ACCESS(NetDiscoveryDeadlineSubject)

void netDiscoveryDeadlineClockCases(const NetInterfaceLinkOptions& node, uint64_t deadline)
{
    for (int boundary : {-1, 0, 1})
    {
        s_discoveryDeadlineClock = 100000;
        NetDiscoveryDeadlineScenario<NetDiscoveryDeadlineSubject>(node, boundary, &s_discoveryDeadlineClock, deadline);
    }
}
#endif