#include "NetDiscoveryDeadlineTest.h"
#include "NetGatewayTestPlatform.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "../../NetPeer/NetPeer/src/NetGatewayDiscovery.h"
#include "NetDiscoveryDeadlineFixture.h"
#include "NetDiscoveryDeadlineClockTest.h"

NET_DISCOVERY_DEADLINE_ACCESS(NetGatewayDiscovery)

void NetDiscoveryDeadlineTest::run()
{
    const uint64_t deadline = NetDiscoveryDeadlineNow() + 20000;
    const std::string name = "node.0123456789abcdef0123456789abcdef";
    std::string key, request, certificate;
    // 未命名指针仅为作用域占位、不读取或释放；无返回值，在私钥作用域结束时擦除 key。
    const auto wipe = [&key](void*)
    { NetInterface::wipe(key.empty() ? nullptr : reinterpret_cast<uint8_t*>(&key[0]), static_cast<uint32_t>(key.size())); };
    std::unique_ptr<void, decltype(wipe)> keyLifetime(reinterpret_cast<void*>(1), wipe);
    NetDiscoveryDeadlineRequire(NetInterfaceCertificate::createRequest(name, NetInterfaceTlsTestPair::strongRandom, nullptr, key, request) == NI_OK &&
        NetGatewayAuthority::issueLocalIdentity(name, request, NetInterfaceTlsTestPair::strongRandom, nullptr, certificate) == NI_OK,
        "discovery deadline fixture identity issuance");
    NetInterfaceLinkOptions node = {};
    node.m_version = 3; node.m_role = NI_LINK_NODE; node.m_name = name.c_str(); node.m_peerRoles = 1U << NI_LINK_CLIENT;
    node.m_tls.server = 1; node.m_tls.entropy = NetInterfaceTlsTestPair::strongRandom;
    node.m_tls.privateKey = reinterpret_cast<const uint8_t*>(key.c_str()); node.m_tls.privateKeySize = static_cast<uint32_t>(key.size() + 1);
    node.m_tls.certificate = reinterpret_cast<const uint8_t*>(certificate.c_str()); node.m_tls.certificateSize = static_cast<uint32_t>(certificate.size() + 1);
    // 此调用直接使用SDK中的NetGatewayDiscovery；旧SDK必须先在这里失败。
    NetDiscoveryDeadlineScenario<NetGatewayDiscovery>(node, 1, nullptr, deadline);
    netDiscoveryDeadlineClockCases(node, deadline);
    NetDiscoveryDeadlineRequire(NetDiscoveryDeadlineNow() < deadline, "discovery deadline suite exceeded twenty seconds");
    std::printf("Discovery deadline: current SDK late reply and source before/equal/after PASS\n");
}
#endif