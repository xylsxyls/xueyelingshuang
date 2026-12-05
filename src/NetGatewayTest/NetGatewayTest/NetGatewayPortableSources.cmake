# Desktop-independent protocol cases shared by Android, iOS and Wasm.
set(gateway_portable_sources
        NetGatewayTest.cpp NetGatewaySuiteCases.cpp NetInterfaceCppProbe.cpp NetSenderProviderCProbe.c
        NetInterfaceTlsTestCases.cpp NetCertificateBufferTest.cpp NetDirectoryValueTest.cpp
        NetTransportContractTest.cpp NetInterfaceTransportTest.cpp NetGatewayHistoryTest.cpp
        ../../NetServerManager/NetServerManager/NetGatewayPeerHistory.cpp
        NetInterfaceProtoTestCases.cpp NetInterfaceConnectionTestCases.cpp NetInterfaceConnectionTestCasesHelper.cpp
        NetInterfaceHandshakeTestCases.cpp NetInterfaceRequestsTestCases.cpp NetInterfaceRpcTestCases.cpp
        NetIdentityTestCases.cpp NetTunnelTestCases.cpp NetLinkTestCases.cpp NetTestTlsCertificates.c)