#include "NetGatewayTestPlatform.h"
#include "NetCompactTest.h"
#include "NetRequestPoolTest.h"
#include "NetSubmissionPoolTest.h"
#include "NetObjectPoolTest.h"
#if NET_GATEWAY_TEST_DESKTOP
#include "NetGatewayPerformanceTest.h"
#include "NetHostExecutionTest.h"
#include "NetTlsIsolationTest.h"
#include "NetGatewayOneWayTest.h"
#include "NetRelayBatchTest.h"
#include "NetGatewayReceiveTest.h"
#include "NetSubmissionSignalTest.h"
#include "NetGatewayChannelStateTest.h"
#include "NetInterfaceCombinedTest.h"
#include "NetConnectionQueueTest.h"
#include "NetDirectoryFormatTest.h"
#include "NetTlsEntropyTest.h"
#include "NetDiscoveryTableTest.h"
#include "NetDiscoveryDeadlineTest.h"
#include "NetTransportDeadlineTest.h"
#include "NetSenderHubStopTest.h"
#include "NetEndpointDeadlineTest.h"
#include "NetGatewayDeadlineTest.h"
#include "NetProxyDeadlineTest.h"
#include "NetLocalDrainTest.h"
#include "NetCloseDeadlineTest.h"
#include "NetDispatchDeadlineTest.h"
#include "NetTlsAllocationTest.h"
#include "NetGatewayTaskTest.h"
#include "NetClientManagerTest.h"
#include "NetGatewayClientStackTest.h"
#include "NetServerManagerTest.h"
#include "NetGatewayNodeLoadTest.h"
#include "NetWorkHostBridgeTest.h"
#include "NetSenderFacadePoolTest.h"
#include "NetFileFacadeTest.h"
#include "NetConnectionBufferTest.h"
#include "NetDirectoryCacheTest.h"
#include "NetLegacyBoundaryTest.h"
#include "NetGatewayLaunchTest.h"
#endif
#include "NetCertificateBufferTest.h"
#include "NetDirectoryValueTest.h"
#include "NetTransportContractTest.h"
#include "NetGatewayHistoryTest.h"
#include "NetIpcAdapterTest.h"
#include "NetGatewayTest.h"
#include "NetRunnerSelfTest.h"
#include "NetTestBatch.h"
#include "NetTestBuild.h"
#if NET_GATEWAY_TEST_DESKTOP
#include "NetGatewayProcessSuite.h"
#endif
#include "NetSenderTestClient.h"
#include "NetGatewayProcessProbe.h"
#if NET_GATEWAY_TEST_DESKTOP
#include "NetSubmissionConcurrentTest.h"
#endif
#include "NetSubmissionTestCases.h"
#include "NetNativeFileTestCases.h"
#include "NetGatewayTestRunner.h"
#include "NetGatewaySuiteCases.h"
#if NET_GATEWAY_TEST_DESKTOP
#include "NetGatewayTestAccess.h"
#include "NetGatewayProcessSystem.h"
#include "../../NetSenderTest/NetSenderTest/NetSenderLinkOrderCase.h"
#include "../../NetSenderTest/NetSenderTest/NetSenderPreparedLinkCase.h"
#include "LibuvTcp/LibuvTcpAPI.h"
// 原生文件后端由NetWork正式宿主入口配置。
#endif
#include "NetIdentityTestCases.h"
#include "NetTunnelTestCases.h"
#include "NetLinkTestCases.h"
#include "NetInterfaceTlsTestCases.h"
#include "NetInterfaceProtoTestCases.h"
#include "NetInterfaceConnectionTestCases.h"
#include "NetInterfaceHandshakeTestCases.h"
#include "NetInterfaceRequestsTestCases.h"
#include "NetInterfaceRpcTestCases.h"
#if NET_GATEWAY_TEST_DESKTOP
#include "NetInterfaceNativeTestCases.h"
#include "NetRelayTransportProbe.h"
#include "NetInterfaceTransportProbe.h"
#include "NetInterfaceIpcTestCases.h"
#include "NetGatewayTestCases.h"
#include "NetLocalTestCases.h"
#include "NetRawLocalTestCases.h"
#include "NetLinkLocalTestCases.h"
#include "NetGatewayClientTestProbe.h"
#include "NetEndpointRouterTestCases.h"
#include "NetWorkInProcessTestCases.h"
#include "NetCppBoundaryProbe.h"
#include "NetSenderFacadeConcurrency.h"
#include "NetSenderFacadeNetPeerCppTest.h"
#include "NetSenderFacadeNetPeerCTest.h"
#include "NetSenderFacadeNetSenderCppTest.h"
#include "NetSenderFacadeNetWorkCppTest.h"
#include "NetSenderFacadeNetWorkCTest.h"
#include "NetWorkConcurrencyTestCases.h"
#include "NetServiceTestCases.h"
#include "NetAccountGatewayProbe.h"
#include "NetFileGatewayProbe.h"
#include "NetSenderTestAccess.h"
#endif
#ifndef __EMSCRIPTEN__
#include "CSystem/CSystemAPI.h"
#endif
#include "CStringManager/CStringManagerAPI.h"
#include <algorithm>
#include <csignal>
#include <cstdlib>
#ifdef __EMSCRIPTEN__
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

// 信号处理器只置位；主执行器在检查点观察并协作取消当前用例
static volatile sig_atomic_t g_cancelRequested = 0;
// 当前用例的单调毫秒截止时间，避免系统校时影响测试超时。
static uint64_t g_deadline = 0;

// 当前版本统一用例目录；平台宏只控制该平台可实际执行的入口。
static const NetGatewayTestEntry g_tests[] = {
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#if defined(_WIN32) && defined(_DEBUG)
    {257, "默认RPC记录池初始化失败不接纳会话", false, &NetDispatchDeadlineTest::sessionPool, 20},
#endif
    {261, "服务代理正文准备不能延长根请求期限", false, &NetProxyDeadlineTest::run, 20},
    {263, "服务出站关闭零起点固定期限", false, &NetCloseDeadlineTest::run, 20},
    {264, "NetWork门面独立物理容量及配置失败回滚", false, &NetSenderFacadeNetWorkPoolTest::run, 25},
    {265, "NetPeer门面独立物理容量及配置失败回滚", false, &NetSenderFacadeNetPeerPoolTest::run, 25},
    {262, "本机透明与TLS运输总排空截止", false, &NetLocalDrainTest::run, 20},
    {259, "共享接收器停止受阻后的管理与外管恢复", false, &NetSenderHubStopTest::run, 45},
    {256, "同步SEND和DATA同轮再次推进前的固定期限", false, &NetDispatchDeadlineTest::run, 20},
    {255, "内层TLS尾帧交付回调跨越固定排空期限", false, &NetGatewayDeadlineTest::run, 20},
    {254, "路由器握手应答回调与后继端点的固定期限", false, &NetEndpointDeadlineTest::run, 20},
    {252, "运输建连和背压期限、后继队首及零时钟起点", false, &NetTransportDeadlineTest::run, 25},
    {250, "发现应答期限、迟到目录与缓存保护", false, &NetDiscoveryDeadlineTest::run, 20},
#endif
#if NET_GATEWAY_TEST_DESKTOP && defined(_WIN32)
    {249, "文件测试在途I/O取消、错误排空及重复收尾", false, &NetFileGatewayProbe::cleanupRegression, 20},
#endif
#if NET_GATEWAY_TEST_DESKTOP
    {260, "性能测试多执行者宿主观察器归属", false, &NetGatewayPerformanceTest::observerConcurrency, 20},
    {251, "客户端恢复与服务观察者的结果和关闭合同", false, &NetGatewayClientTestProbe::observerContract},
    {247, "\xe7\xb4\xa7\xe5\x87\x91\x54\x4c\x53\xe5\x8d\x8f\xe5\x95\x86\xe3\x80\x81\xe6\xb7\xb7\xe5\x90\x88\xe5\xb8\xa7\xe4\xb8\x8e\xe7\x89\xa9\xe7\x90\x86\xe6\xb1\xa0\xe5\xa4\x8d\xe7\x94\xa8", false, &NetCompactTest::tls},
    {248, "\xe5\x86\x85\xe8\x81\x94\x44\x41\x54\x41\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83\xe3\x80\x81\xe7\x89\xa9\xe7\x90\x86\xe9\x98\x9f\xe5\x88\x97\xe5\xae\xb9\xe9\x87\x8f\xe4\xb8\x8e\xe5\xb9\xb6\xe5\x8f\x91\x46\x49\x46\x4f", true, &NetCompactTest::submission, 185},
    {246, "\xe7\xb4\xa7\xe5\x87\x91\xe5\xb8\xa7\xe5\x9b\xba\xe5\xae\x9a\xe5\xad\x97\xe8\x8a\x82\xe3\x80\x81\xe5\x88\x87\xe5\x88\x86\xe4\xb8\x8e\xe9\x9d\x9e\xe6\xb3\x95\xe8\xbe\x93\xe5\x85\xa5", false, &NetCompactTest::run},
    {245, "\x54\x4c\x53\xe8\xbf\xbd\xe5\x8a\xa0\xe8\x81\x9a\xe5\x90\x88\xe3\x80\x81\xe9\x83\xa8\xe5\x88\x86\xe6\x8e\xa5\xe7\xba\xb3\xe4\xb8\x8e\xe5\x86\xbb\xe7\xbb\x93\xe9\x87\x8d\xe8\xaf\x95", false, &NetInterfaceTlsTestCases::appendRecords},
    {244, "\xe5\x85\xb1\xe4\xba\xab\xe6\x89\xa7\xe8\xa1\x8c\xe8\x80\x85\xe5\x85\xab\xe4\xb8\xaa\x54\x4c\x53\xe4\xbc\x9a\xe8\xaf\x9d\xe3\x80\x81\xe5\xb9\xb6\xe8\xa1\x8c\x73\x65\x6e\x64\xe4\xb8\x8e\xe4\xb8\xb2\xe8\xa1\x8c\x70\x6f\x73\x74", true, &NetWorkConcurrencyTestCases::sharedWorkers},
    {243, "\xe5\x8d\x8f\xe8\xae\xae\xe8\xaf\xb7\xe6\xb1\x82\xe6\xb1\xa0\xe3\x80\x81\xe5\x8a\xa8\xe6\x80\x81\xe6\x9c\x9f\xe9\x99\x90\xe5\xa0\x86\xe4\xb8\x8e\xe7\xbc\x96\xe5\x8f\xb7\xe6\x98\xa0\xe5\xb0\x84", false, &NetRequestPoolTest::run},
    {242, "\xe6\x8f\x90\xe4\xba\xa4\xe5\xb1\x82\xe7\x89\xa9\xe7\x90\x86\xe6\xb1\xa0\xe4\xb8\x8e\xe5\x80\x9f\xe7\x94\xa8\xe5\x9b\x9e\xe6\x94\xb6", false, &NetSubmissionPoolTest::run},
    {241, "\xe5\xaf\xb9\xe8\xb1\xa1\xe6\xb1\xa0\xe5\xae\xb9\xe9\x87\x8f\xe4\xb8\x8e\xe5\xb9\xb6\xe5\x8f\x91\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83", false, &NetObjectPoolTest::run},
    {240, "\xe5\x8d\x95\xe5\x90\x91\xe8\xa7\xa3\xe5\xaf\x86\xe5\x90\x8e\xe8\xae\xa1\xe6\x95\xb0\xe3\x80\x81\xe7\x94\x9f\xe4\xba\xa7\xe8\x80\x85\xe9\xa1\xba\xe5\xba\x8f\xe5\x8f\x8a\xe9\x94\x99\xe8\xaf\xaf\xe6\xad\xa3\xe6\x96\x87\xe6\x8b\x92\xe7\xbb\x9d", false, &NetGatewayOneWayTest::run},
    {234, "\xe5\x90\x8c\xe6\xad\xa5\xe5\x9b\x9e\xe6\x89\xa7\xe6\x8c\x81\xe4\xb9\x85\xe9\x80\x9a\xe7\x9f\xa5\xe7\xab\x9e\xe4\xba\x89\xe4\xb8\x8e\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f", false, &NetSubmissionSignalTest::run},
    {235, "\xe5\x85\xb1\xe4\xba\xab\xe5\xae\xbf\xe4\xb8\xbb\xe5\xbe\xaa\xe7\x8e\xaf\xe7\xad\x89\xe5\xbe\x85\xe3\x80\x81\xe5\x94\xa4\xe9\x86\x92\xe3\x80\x81\xe9\x80\x9a\xe9\x81\x93\xe4\xb8\x8e\xe5\x85\xb3\xe9\x97\xad", false, &NetHostExecutionTest::check},
    {268, "共享执行者等待与唤醒故障收敛", false, &NetHostExecutionTest::workerFaults, 35},
    {267, "业务与管理TLS密文跨通道隔离", false, &NetTlsIsolationTest::run, 25},
    {236, "\xe5\x8e\x9f\xe5\xa7\x8b\x54\x43\x50\xe5\x86\x99\xe5\x85\xa5\xe9\xa1\xba\xe5\xba\x8f\xe3\x80\x81\xe8\x83\x8c\xe5\x8e\x8b\xe4\xb8\x8e\xe5\xae\x8c\xe6\x88\x90\xe5\x90\x8e\xe5\x85\xb3\xe9\x97\xad", false, &NetInterfaceNativeTestCases::rawWriteOrdering},
    {237, "\xe9\x80\x8f\xe6\x98\x8e\xe8\xbf\x90\xe8\xbe\x93\xe6\x89\xb9\xe9\x87\x8f\xe5\x86\x99\xe5\x85\xa5\xef\xbc\x9a\xe9\xa1\xba\xe5\xba\x8f\xe3\x80\x81\xe8\x83\x8c\xe5\x8e\x8b\xe3\x80\x81\xe4\xb8\x8a\xe9\x99\x90\xe4\xb8\x8e\xe5\xa4\xb1\xe8\xb4\xa5\xe5\x8e\x9f\xe5\xad\x90\xe6\x80\xa7", false, &NetRelayBatchTest::run},
    {238, "\xe4\xb8\x9a\xe5\x8a\xa1\xe8\xbf\x9e\xe7\xbb\xad\xe6\x8f\x90\xe4\xba\xa4\xe4\xb8\x8e\xe6\x8e\xa7\xe5\x88\xb6\xe5\xb1\x8f\xe9\x9a\x9c\xe3\x80\x81\xe5\x90\x8c\xe6\xad\xa5\xe4\xba\xa4\xe4\xbb\x98\xe8\xbe\xb9\xe7\x95\x8c", false, &NetSubmissionTestCases::orderedBatch},
    {239, "\xe4\xb8\x9a\xe5\x8a\xa1TLS\xe6\x89\xb9\xe9\x87\x8f\xe6\x8e\xa5\xe6\x94\xb6\xe3\x80\x81\xe5\x85\xac\xe5\xb9\xb3\xe9\xa2\x84\xe7\xae\x97\xe3\x80\x81\xe8\x83\x8c\xe5\x8e\x8b\xe5\x8f\x8a\xe5\x9b\x9e\xe8\xb0\x83\xe5\x85\xb3\xe9\x97\xad", false, &NetGatewayReceiveTest::run},
    {222, "\xe7\xbd\x91\xe5\x85\xb3\xe9\x80\x9a\xe9\x81\x93\x4f\x50\x45\x4e\xe8\x83\x8c\xe5\x8e\x8b\xe4\xb8\x8e\xe5\x9b\x9e\xe8\xb0\x83\xe9\x94\x80\xe6\xaf\x81", false, &NetGatewayChannelStateTest::run},
    {217, "\x4e\x49\x46\x32\xe5\x9b\xba\xe5\xae\x9a\xe5\x90\x91\xe9\x87\x8f\xe3\x80\x81\xe7\x9b\xae\xe5\xbd\x95\xe3\x80\x81\xe5\x8e\x8b\xe7\xbc\xa9\xe4\xb8\x8e\xe6\x8c\x81\xe4\xb9\x85\xe6\x96\x87\xe4\xbb\xb6\xe7\xbb\x84\xe5\x90\x88", false, &NetInterfaceCombinedTest::run},
    {218, "\x54\x4c\x53\xe5\xb8\xa7\xe9\x98\x9f\xe5\x88\x97\xe5\xa4\x8d\xe7\x94\xa8\xe3\x80\x81\xe5\x88\x86\xe9\x85\x8d\xe5\xa4\xb1\xe8\xb4\xa5\xe4\xb8\x8e\xe6\xb8\x85\xe7\x90\x86", false, &NetConnectionQueueTest::run},
    {219, "\xe7\x9b\xae\xe5\xbd\x95\xe6\x95\xb0\xe5\x80\xbc\xe5\x9c\xb0\xe5\x9d\x80\xe3\x80\x81\xe5\x88\xab\xe5\x90\x8d\xe4\xb8\x8e\xe7\xbc\x93\xe5\xad\x98\xe8\xbe\xb9\xe7\x95\x8c", false, &NetDirectoryFormatTest::run},
    {220, "\x54\x4c\x53\xe7\x86\xb5\xe6\xba\x90\xe5\xa4\xb1\xe8\xb4\xa5\xe4\xb8\x8e\xe6\x9e\x84\xe9\x80\xa0\xe5\xa4\xb1\xe8\xb4\xa5\xe8\xb5\x84\xe6\xba\x90", false, &NetTlsEntropyTest::run},
    {221, "\xe6\x9c\x8d\xe5\x8a\xa1\xe5\x8f\x91\xe7\x8e\xb0\xe6\x9c\x89\xe7\x95\x8c\xe8\xbd\xae\xe6\x8d\xa2\xe3\x80\x81\xe5\x9c\xb0\xe5\x9d\x80\xe8\xa7\x84\xe8\x8c\x83\xe5\x8c\x96\xe5\xa4\xb1\xe8\xb4\xa5\xe4\xb8\x8e\xe9\x87\x8d\xe5\x90\xaf", false, &NetDiscoveryTableTest::run},
    {223, "\x4e\x49\x46\x32\xe6\xa8\xa1\xe5\x9d\x97\x31\x30\x32\x34\xe5\xad\x97\xe8\x8a\x82\xe6\xad\xa3\xe6\x96\x87\xe5\xae\x8c\xe6\x95\xb4\xe6\xa0\xa1\xe9\xaa\x8c\xe5\x9f\xba\xe5\x87\x86", true, &NetInterfaceCombinedTest::benchmark, 30},
    {227, "\x54\x4c\x53\xe5\x88\x86\xe9\x85\x8d\xe5\xa4\xb1\xe8\xb4\xa5\xe5\x90\x8e\xe6\x89\x80\xe6\x9c\x89\xe6\x9f\xa5\xe8\xaf\xa2\xe4\xbf\x9d\xe6\x8c\x81\xe5\xae\x89\xe5\x85\xa8", false, &NetTlsAllocationTest::run},
    {226, "\xe7\xbd\x91\xe5\x85\xb3\xe4\xbb\xbb\xe5\x8a\xa1\xe5\xae\xbf\xe4\xb8\xbb\xe5\xa4\xb1\xe8\xb4\xa5\xe3\x80\x81\xe5\xae\x8c\xe6\x88\x90\xe4\xb8\x8e\xe5\x81\x9c\xe6\xad\xa2", false, &NetGatewayTaskTest::run, 35},
    {224, "\x4e\x65\x74\x43\x6c\x69\x65\x6e\x74\x4d\x61\x6e\x61\x67\x65\x72\x54\x65\x73\x74\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f\xe3\x80\x81\xe4\xbf\xa1\xe5\x8f\xb7\xe6\x81\xa2\xe5\xa4\x8d\xe4\xb8\x8e\xe5\x88\x86\xe9\x85\x8d\xe5\xa4\xb1\xe8\xb4\xa5", true, &NetClientManagerTest::run, 65},
    {225, "\x4e\x65\x74\x53\x65\x72\x76\x65\x72\x4d\x61\x6e\x61\x67\x65\x72\x54\x65\x73\x74\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f\xe3\x80\x81\xe4\xbf\xa1\xe5\x8f\xb7\xe6\x81\xa2\xe5\xa4\x8d\xe4\xb8\x8e\xe5\x88\x86\xe9\x85\x8d\xe5\xa4\xb1\xe8\xb4\xa5", true, &NetServerManagerTest::run, 65},
    {216, "\xe8\x8a\x82\xe7\x82\xb9\xe8\xb4\x9f\xe8\xbd\xbd\xe9\x80\x89\xe6\x8b\xa9\xe3\x80\x81\xe5\xae\xb9\xe9\x87\x8f\xe9\xa2\x84\xe7\x95\x99\xe4\xb8\x8e\xe5\x88\x86\xe9\x85\x8d\xe5\xa4\xb1\xe8\xb4\xa5", true, &NetGatewayNodeLoadTest::run, 30},
    {215, "\xe6\x96\x87\xe4\xbb\xb6\xe5\x90\x8e\xe7\xab\xaf\xe9\xaa\x8c\xe8\xaf\x81\xe3\x80\x81\xe5\x9b\x9e\xe8\xb0\x83\xe5\xbc\x82\xe5\xb8\xb8\xe4\xb8\x8e\xe9\x87\x8d\xe5\x85\xa5", false, &NetFileFacadeTest::run},
    {211, "\xe8\xbf\x9e\xe6\x8e\xa5\x54\x4c\x53\xe7\xbc\x93\xe5\x86\xb2\xe3\x80\x81\xe5\x88\xab\xe5\x90\x8d\xe4\xb8\x8e\xe7\x95\xb8\xe5\xbd\xa2\xe5\xb8\xa7", false, &NetConnectionBufferTest::run},
    {212, "\xe7\x9b\xae\xe5\xbd\x95\xe7\xbc\x93\xe5\xad\x98\xe5\x8f\x97\xe6\x8e\xa7\xe5\xae\x8c\xe6\x88\x90\xe3\x80\x81\xe9\x87\x8d\xe8\xaf\x95\xe4\xb8\x8e\xe9\x94\x80\xe6\xaf\x81", false, &NetDirectoryCacheTest::run},
    {213, "\xe5\x85\xbc\xe5\xae\xb9\xe5\x9b\x9e\xe8\xb0\x83\xe6\x8b\x92\xe7\xbb\x9d\xe7\x9f\xad\xe8\xbe\x93\xe5\x85\xa5\xe3\x80\x81\xe6\x9c\xaa\xe5\xaf\xb9\xe9\xbd\x90\xe5\x8f\x8a\xe9\x94\x99\xe8\xaf\xaf\xe7\xb1\xbb\xe5\x9e\x8b", false, &NetLegacyBoundaryTest::run},
    {214, "\xe7\xbd\x91\xe5\x85\xb3\xe5\x90\xaf\xe5\x8a\xa8\xe5\xa4\x8d\xe7\x94\xa8\xe5\xb0\xb1\xe7\xbb\xaa\xe6\x8b\xa5\xe6\x9c\x89\xe8\x80\x85\xe5\xb9\xb6\xe4\xbf\x9d\xe7\x95\x99\xe5\xae\x88\xe6\x8a\xa4\xe9\x85\x8d\xe7\xbd\xae", false, &NetGatewayLaunchTest::run},
#endif
    {207, "\xe8\xaf\x81\xe4\xb9\xa6\xe5\x9b\xba\xe5\xae\x9a\xe7\xbc\x93\xe5\x86\xb2\xe4\xb8\x8e\xe7\x86\xb5\xe6\xba\x90\xe5\xa4\xb1\xe8\xb4\xa5", false, &NetCertificateBufferTest::run},
    {208, "\xe7\x9b\xae\xe5\xbd\x95\xe5\x80\xbc\x41\x42\x49\xe3\x80\x81\xe9\xaa\x8c\xe8\xaf\x81\xe4\xb8\x8e\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83", false, &NetDirectoryValueTest::run},
    {209, "\xe8\xbf\x90\xe8\xbe\x93\xe5\xb7\xa5\xe5\x8e\x82\xe3\x80\x81\xe9\x80\x89\xe9\xa1\xb9\xe4\xb8\x8e\xe5\x90\x8c\xe6\xa8\xa1\xe5\x9d\x97\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83", false, &NetTransportContractTest::run},
    {210, "\xe7\xbd\x91\xe5\x85\xb3\xe9\x80\x9a\xe9\x81\x93\xe5\x9b\x9b\xe4\xb8\xaa\xe7\xbc\x96\xe5\x8f\xb7\xe5\x9f\x9f\xe7\x9a\x84\xe9\xab\x98\xe6\xb0\xb4\xe4\xbd\x8d", false, &NetGatewayHistoryTest::run},
    {266, "文件重新授权持久前缀及旧令牌隔离", false, &NetGatewaySuiteCases::fileReauthorized},
    {110, "\xe6\x96\x87\xe4\xbb\xb6\xe5\xbf\xab\xe7\x85\xa7\xe5\x9c\xa8\xe8\xbf\x9b\xe5\xba\xa6\xe6\x8e\xa8\xe8\xbf\x9b\xe4\xb8\x8e\xe6\x81\xa2\xe5\xa4\x8d\xe5\x93\x88\xe5\xb8\x8c\xe5\x90\x8e\xe4\xbf\x9d\xe7\x95\x99\xe6\xb4\xbb\xe5\x8a\xa8\xe6\xb5\x81", false, &NetGatewaySuiteCases::fileFlowSnapshot},
    {63, "\xe6\x96\x87\xe4\xbb\xb6\xe5\x8d\x8f\xe8\xae\xae\xe6\x8c\x81\xe4\xb9\x85\xe7\xa1\xae\xe8\xae\xa4\xe5\x9f\xba\xe7\xa1\x80\xe9\x97\xad\xe7\x8e\xaf", false, &NetGatewaySuiteCases::fileFlowBasic},
    {62, "\xe5\xa4\xa7\xe6\x96\x87\xe4\xbb\xb6\xe6\xb5\x81\xe5\xbc\x8f\xe6\x91\x98\xe8\xa6\x81\xe5\x9f\xba\xe7\xa1\x80\xe5\x90\x91\xe9\x87\x8f", false, &NetGatewaySuiteCases::streamingHash},
    {118, "NIF2\xe7\xbc\x96\xe7\xa0\x81\xe8\xbe\x93\xe5\x85\xa5\xe8\xbe\x93\xe5\x87\xba\xe5\x88\xab\xe5\x90\x8d\xe8\xbe\xb9\xe7\x95\x8c", false, &NetGatewaySuiteCases::encodingAliases},
    {1, "\xe5\x9b\xba\xe5\xae\x9a\xe7\xba\xbf\xe6\xa0\xbc\xe5\xbc\x8f", false, &NetGatewaySuiteCases::wireVector},
    {2, "\xe6\x89\x80\xe6\x9c\x89\xe5\x88\x87\xe5\x88\x86", false, &NetGatewaySuiteCases::fragmentation},
    {3, "\xe7\xb2\x98\xe5\x8c\x85\xe4\xb8\x8e\xe8\x83\x8c\xe5\x8e\x8b", false, &NetGatewaySuiteCases::backpressure},
    {4, "\xe9\x9d\x9e\xe6\xb3\x95\xe5\xa4\xb4", false, &NetGatewaySuiteCases::invalidHeaders},
    {5, "\xe9\x95\xbf\xe5\xba\xa6\xe9\x99\x90\xe5\x88\xb6", false, &NetGatewaySuiteCases::sizeLimits},
    {6, "\xe7\xa9\xba\xe8\xbe\x93\xe5\x85\xa5\xe4\xb8\x8e\xe6\x88\xaa\xe6\x96\xad", false, &NetGatewaySuiteCases::endOfInput},
    {7, "\xe7\xbc\x96\xe7\xa0\x81\xe4\xb8\x8e\xe5\x8f\x82\xe6\x95\xb0", false, &NetGatewaySuiteCases::arguments},
    {8, "\x43\x2f\x43\x2b\x2b\xe5\x85\xac\xe5\xbc\x80\xe5\x85\xa5\xe5\x8f\xa3", false, &NetGatewaySuiteCases::cLanguage},
    {9, "\xe7\xa1\xae\xe5\xae\x9a\xe6\x80\xa7\xe7\xa2\x8e\xe7\x89\x87\xe5\x9b\x9e\xe5\xbd\x92", false, &NetGatewaySuiteCases::deterministic},
    {10, "\x54\x4c\x53\xe6\x8f\xa1\xe6\x89\x8b\xe4\xb8\x8e\xe5\x85\xb3\xe9\x97\xad", false, &NetInterfaceTlsTestCases::handshakeAndClose},
    {11, "\x54\x4c\x53\xe8\xaf\x81\xe4\xb9\xa6\xe6\x8b\x92\xe7\xbb\x9d", false, &NetInterfaceTlsTestCases::certificateRejection},
    {12, "\x54\x4c\x53\xe7\xaf\xa1\xe6\x94\xb9\xe6\x8b\x92\xe7\xbb\x9d", false, &NetInterfaceTlsTestCases::tamperRejection},
    {13, "\x54\x4c\x53\xe9\x87\x8d\xe6\x94\xbe\xe6\x8b\x92\xe7\xbb\x9d", false, &NetInterfaceTlsTestCases::replayRejection},
    {14, "\x54\x4c\x53\xe6\x96\xad\xe6\xb5\x81\xe4\xb8\x8e\xe6\x97\xb6\xe9\x99\x90", false, &NetInterfaceTlsTestCases::failures},
    {15, "\x54\x4c\x53\x20\x43\x2b\x2b\xe5\xb7\xa5\xe5\x8e\x82\xe4\xb8\x8e\xe7\x86\xb5\xe6\xba\x90", false, &NetInterfaceTlsTestCases::cApiAndEntropy},
    {16, "\x54\x4c\x53\xe6\x9c\x89\xe7\x95\x8c\xe4\xbc\xa0\xe8\xbe\x93", false, &NetInterfaceTlsTestCases::boundedTransfer},
    {17, "\x70\x72\x6f\x74\x6f\x62\x75\x66\x33\x2e\x33\x2e\x30\xe6\xa0\xbc\xe5\xbc\x8f\xe5\x85\xbc\xe5\xae\xb9", false, &NetInterfaceProtoTestCases::wireCompatibility},
    {18, "\x70\x72\x6f\x74\x6f\x62\x75\x66\xe9\x9d\x9e\xe6\xb3\x95\xe5\xad\x97\xe6\xae\xb5", false, &NetInterfaceProtoTestCases::invalidValues},
    {19, "\x70\x72\x6f\x74\x6f\x62\x75\x66\xe4\xb8\x8e\x56\x61\x72\x69\x61\x6e\x74\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83", false, &NetInterfaceProtoTestCases::ownership},
    {20, "\x70\x72\x6f\x74\x6f\x62\x75\x66\x20\x43\x2b\x2b\xe5\x85\xa5\xe5\x8f\xa3\xe8\xbe\xb9\xe7\x95\x8c", false, &NetInterfaceProtoTestCases::cBoundary},
    {21, "\x70\x72\x6f\x74\x6f\x62\x75\x66\xe5\xae\xb9\xe9\x87\x8f\xe4\xb8\x8e\xe6\xb7\xb1\xe5\xba\xa6", false, &NetInterfaceProtoTestCases::limits},
#if NET_GATEWAY_TEST_DESKTOP
    {66, "\xe5\x8e\x9f\xe7\x94\x9f\xe5\xbc\x82\xe6\xad\xa5\xe6\x96\x87\xe4\xbb\xb6\xe4\xbc\xa0\xe8\xbe\x93", false, &NetInterfaceNativeTestCases::asyncFileTransfer},
    {65, "\xe5\xae\x9e\xe9\x99\x85\xe6\x96\x87\xe4\xbb\xb6\xe6\x8c\x81\xe4\xb9\x85\xe8\xaf\xbb\xe5\x86\x99\xe4\xb8\x8e\xe5\x8f\x91\xe5\xb8\x83\xe5\x9f\xba\xe7\xa1\x80\xe9\xaa\x8c\xe8\xaf\x81", false, &NetInterfaceNativeTestCases::durableFile},
    {64, "\xe7\xbd\x91\xe5\x85\xb3\xe6\x96\x87\xe4\xbb\xb6\xe6\xb5\x81\xe6\x98\xa0\xe5\xb0\x84\xe4\xb8\x8e\xe6\x92\xa4\xe9\x94\x80\xe5\x9f\xba\xe7\xa1\x80\xe9\x97\xad\xe7\x8e\xaf", false, &NetGatewayTestCases::fileRouting},
    {60, "\xe5\x8e\x9f\xe7\x94\x9f\xe5\xae\xa2\xe6\x88\xb7\xe7\xab\xaf\xe4\xbc\x9a\xe8\xaf\x9d\xe5\x9f\xba\xe7\xa1\x80\xe9\x97\xad\xe7\x8e\xaf", false, &NetGatewayTestCases::clientSession},
    {50, "\xe7\x9c\x9f\xe5\xae\x9e\xe7\xbd\x91\xe5\x85\xb3\xe4\xb8\xa4\xe7\xba\xa7\xe5\xbc\x82\xe6\xad\xa5\xe8\xb7\xaf\xe7\x94\xb1", false, &NetGatewayTestCases::nestedRoute},
    {51, "\xe7\xbd\x91\xe5\x85\xb3\xe5\x8d\x8f\xe5\x95\x86\xe4\xb9\xb1\xe5\xba\x8f\xe5\x8f\x8a\xe6\x9c\x89\xe7\x95\x8c\xe8\xbd\xac\xe5\x8f\x91", false, &NetGatewayTestCases::budgetsAndHandshakeOrder},
    {52, "\xe7\xbd\x91\xe5\x85\xb3\xe6\x9c\x8d\xe5\x8a\xa1\xe4\xbb\xa3\xe6\xac\xa1\xe5\x8f\x8a\xe9\x94\x99\xe8\xaf\xaf\xe6\x9d\xa5\xe6\xba\x90", false, &NetGatewayTestCases::serviceGeneration},
    {53, "\xe6\x9c\xac\xe5\x9c\xb0\x54\x4c\x53\xe7\x89\x87\xe5\x8f\x8a\xe7\xa1\xae\xe8\xae\xa4\xe7\xaa\x97\xe5\x8f\xa3", false, &NetInterfaceIpcTestCases::localPackets},
    {22, "\xe7\x9c\x9f\xe5\xae\x9e\x54\x43\x50\xe6\x9c\x89\xe7\x95\x8c\xe6\x94\xb6\xe5\x8f\x91", false, &NetInterfaceNativeTestCases::boundedTcp},
    {23, "\x54\x43\x50\xe5\xae\xb9\xe9\x87\x8f\xe5\x8f\x8a\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f", false, &NetInterfaceNativeTestCases::tcpLifecycle},
    {27, "\x4e\x65\x74\x57\x6f\x72\x6b\xe7\x9c\x9f\xe5\xae\x9e\xe7\xbb\x84\xe5\x90\x88\xe4\xbc\xa0\xe8\xbe\x93", false, &NetInterfaceTransportTestCases::nativeTransport},
    {28, "\x4e\x65\x74\x57\x6f\x72\x6b\xe8\xaf\x81\xe4\xb9\xa6\xe8\xb6\x85\xe6\x97\xb6\xe6\x96\xad\xe6\xb5\x81", false, &NetInterfaceTransportTestCases::transportFailures},
    {29, "NetPeer运输回调及唯一终态回收", false, &NetInterfaceTransportTestCases::transportLifetime},
    {30, "\xe5\x85\xb1\xe4\xba\xab\xe5\x86\x85\xe5\xad\x98\xe5\xae\xb9\xe9\x87\x8f\xe5\x8f\x8a\xe6\x98\xa0\xe5\xb0\x84\xe5\x9b\x9e\xe6\x94\xb6", false, &NetInterfaceNativeTestCases::sharedMemoryCapacity},
    {31, "\xe8\xbf\x9b\xe7\xa8\x8b\xe9\x80\x9a\xe7\x9f\xa5\xe6\x9c\x89\xe7\x95\x8c\xe9\x87\x8d\xe8\xaf\x95", false, &NetInterfaceIpcTestCases::notifications},
    {32, "\xe6\x8e\xa5\xe6\x94\xb6\xe5\x81\x9c\xe6\xbb\x9e\xe5\x8f\x8a\xe5\xae\xb9\xe9\x87\x8f\xe6\x8b\x92\xe7\xbb\x9d", false, &NetInterfaceIpcTestCases::stalledReceiver},
    {33, "\xe6\xb6\x88\xe6\x81\xaf\xe5\x8f\x91\xe5\xb8\x83\xe5\x8f\x8a\xe9\x80\x9a\xe7\x9f\xa5\xe9\x87\x8d\xe8\xaf\x95", false, &NetInterfaceIpcTestCases::publication},
#ifdef _WIN32
    {58, "\xe4\xb8\xa4\xe4\xb8\xaa\xe6\x9c\x8d\xe5\x8a\xa1\xe8\xbf\x9b\xe7\xa8\x8b\xe5\xae\x8c\xe6\x88\x90\xe7\xbd\x91\xe5\x85\xb3\x52\x50\x43", false, &NetServiceTestCases::nestedProcesses},
    {59, "\xe9\x94\x99\xe8\xaf\xaf\xe5\x87\xad\xe6\x8d\xae\xe4\xb8\x8e\xe9\x87\x8d\xe5\xa4\x8d\xe6\x9c\x8d\xe5\x8a\xa1\xe6\x8b\x92\xe7\xbb\x9d", false, &NetServiceTestCases::rejectedServices},
    {74, "\x50\x72\x6f\x63\x65\x73\x73\x57\x6f\x72\x6b\xe9\x80\x8f\xe6\x98\x8e\xe8\xae\xb0\xe5\xbd\x95\xe4\xb8\x8e\xe7\xaa\x97\xe5\x8f\xa3\xe8\x83\x8c\xe5\x8e\x8b", false, &NetRawLocalTestCases::transfer},
    {116, "IPC\xe7\xbb\x93\xe6\x9d\x9f\xe5\x9b\x9e\xe8\xb0\x83\xe6\x99\x9a\xe4\xba\x8e\xe5\xaf\xb9\xe7\xab\xaf\xe9\x80\x80\xe5\x87\xba", false, &NetRawLocalTestCases::delayedEnd},
    {117, "IPC\xe7\xbc\xba\xe5\xa4\xb1\xe7\xbb\x93\xe6\x9d\x9f\xe5\x8c\x85\xe6\x9c\x89\xe7\x95\x8c\xe6\x94\xb6\xe6\x95\x9b", false, &NetRawLocalTestCases::missingEnd},
    {54, "\x50\x72\x6f\x63\x65\x73\x73\x57\x6f\x72\x6b\x20\x54\x4c\x53\xe4\xbc\xa0\xe8\xbe\x93\xe4\xb8\x8e\xe8\x83\x8c\xe5\x8e\x8b", false, &NetLocalTestCases::transfer},
    {55, "\x50\x72\x6f\x63\x65\x73\x73\x57\x6f\x72\x6b\x20\x54\x4c\x53\xe8\xaf\x81\xe4\xb9\xa6\xe6\x8b\x92\xe7\xbb\x9d", false, &NetLocalTestCases::certificateRejection},
    {56, "\x50\x72\x6f\x63\x65\x73\x73\x57\x6f\x72\x6b\x20\x54\x4c\x53\xe5\xaf\xb9\xe7\xab\xaf\xe9\x80\x80\xe5\x87\xba", false, &NetLocalTestCases::peerExit},
    {34, "\x50\x72\x6f\x63\x65\x73\x73\x57\x6f\x72\x6b\xe7\x9c\x9f\xe5\xae\x9e\xe8\xb7\xa8\xe8\xbf\x9b\xe7\xa8\x8b\xe6\x8e\xa5\xe6\x94\xb6", false, &NetInterfaceIpcTestCases::childTransfer},
#endif
#ifdef __APPLE__
    {35, "\x6d\x61\x63\x4f\x53\xe5\x85\xb1\xe4\xba\xab\xe5\x86\x85\xe5\xad\x98\xe5\x8f\x8a\xe5\x8e\x9f\xe5\xad\x90\xe6\x93\x8d\xe4\xbd\x9c", false, &NetInterfaceIpcTestCases::appleResources},
#endif
#endif
    {24, "\x54\x4c\x53\xe5\xae\x8c\xe6\x95\xb4\xe5\xb8\xa7\xe8\xbf\x9e\xe6\x8e\xa5", false, &NetInterfaceConnectionTestCases::framedTransfer},
    {25, "\xe6\x8e\xa7\xe5\x88\xb6\xe6\xb6\x88\xe6\x81\xaf\xe7\x8b\xac\xe7\xab\x8b\xe5\xae\xb9\xe9\x87\x8f", false, &NetInterfaceConnectionTestCases::controlPriority},
    {26, "\xe5\x8a\xa0\xe5\xaf\x86\xe9\x9d\x9e\xe6\xb3\x95\xe5\xb8\xa7\xe6\x8b\x92\xe7\xbb\x9d", false, &NetInterfaceConnectionTestCases::invalidPeerFrame},
    {36, "\xe5\xba\x94\xe7\x94\xa8\xe6\x8f\xa1\xe6\x89\x8b\xe5\x9b\xba\xe5\xae\x9a\xe5\x90\x91\xe9\x87\x8f", false, &NetInterfaceHandshakeTestCases::negotiation},
    {37, "\xe5\xba\x94\xe7\x94\xa8\xe6\x8f\xa1\xe6\x89\x8b\xe6\x8b\x92\xe7\xbb\x9d\xe5\xbc\x82\xe5\xb8\xb8", false, &NetInterfaceHandshakeTestCases::rejection},
    {38, "\xe5\xba\x94\xe7\x94\xa8\xe6\x8f\xa1\xe6\x89\x8b\xe6\x97\xb6\xe9\x99\x90\xe4\xb8\x8e\xe9\x9a\x8f\xe6\x9c\xba\xe6\x95\xb0", false, &NetInterfaceHandshakeTestCases::deadlines},
    {39, "\xe5\xba\x94\xe7\x94\xa8\xe6\x8f\xa1\xe6\x89\x8b\x43\x2b\x2b\xe5\x85\xa5\xe5\x8f\xa3", false, &NetInterfaceHandshakeTestCases::cBoundary},
    {40, "\x54\x4c\x53\xe5\xba\x94\xe7\x94\xa8\xe6\x8f\xa1\xe6\x89\x8b\xe5\xae\x8c\xe6\x95\xb4\xe5\xbe\x80\xe8\xbf\x94", false, &NetInterfaceHandshakeTestCases::tlsPipeline},
    {41, "\xe8\xb4\xa6\xe5\x8f\xb7\xe5\x86\x85\xe9\x83\xa8\xe8\xaf\xb7\xe6\xb1\x82\xe5\x85\xb3\xe8\x81\x94", false, &NetInterfaceRequestsTestCases::nestedRouting},
    {42, "\xe8\xaf\xb7\xe6\xb1\x82\xe9\x99\x90\xe9\xa2\x9d\xe5\x8f\x8a\xe9\x87\x8d\xe5\xa4\x8d\xe6\x8b\x92\xe7\xbb\x9d", false, &NetInterfaceRequestsTestCases::budgets},
    {43, "\xe7\x88\xb6\xe5\xad\x90\xe8\xaf\xb7\xe6\xb1\x82\xe6\x88\xaa\xe6\xad\xa2\xe6\x97\xb6\xe9\x97\xb4", false, &NetInterfaceRequestsTestCases::deadlines},
    {44, "\xe5\x8f\x96\xe6\xb6\x88\xe5\x85\x88\xe4\xba\x8e\xe8\xaf\xb7\xe6\xb1\x82\xe5\x88\xb0\xe8\xbe\xbe", false, &NetInterfaceRequestsTestCases::cancellationOrder},
    {45, "\xe7\xab\xaf\xe7\x82\xb9\xe4\xbb\xa3\xe6\xac\xa1\xe5\x8f\x8a\xe5\x85\xb3\xe8\x81\x94\xe5\x9b\x9e\xe6\x94\xb6", false, &NetInterfaceRequestsTestCases::endpointGeneration},
    {46, "\xe8\xaf\xb7\xe6\xb1\x82\xe5\x8f\x82\xe6\x95\xb0\xe5\x8f\x8a\xe5\xae\xb9\xe9\x87\x8f\xe8\xbe\xb9\xe7\x95\x8c", false, &NetInterfaceRequestsTestCases::argumentBounds},
    {47, "\xe8\xaf\xb7\xe6\xb1\x82\x43\x2b\x2b\xe5\x85\xa5\xe5\x8f\xa3\xe4\xb8\x8e\xe8\xba\xab\xe4\xbb\xbd", false, &NetInterfaceRequestsTestCases::cBoundary},
    {57, "\xe6\x9c\xac\xe5\x9c\xb0\xe6\x9c\x8d\xe5\x8a\xa1\xe5\x87\xad\xe6\x8d\xae\xe4\xb8\x8e\xe6\x9d\xa5\xe6\xba\x90\xe7\xbc\x96\xe7\xa0\x81", false, &NetInterfaceRpcTestCases::serviceWire},
    {48, "\x52\x50\x43\xe5\x9b\xba\xe5\xae\x9a\xe4\xbf\xa1\xe5\xb0\x81\xe5\x8f\x8a\xe5\xae\x8c\xe6\x95\xb4\xe7\xbc\x96\xe5\x8f\xb7", false, &NetInterfaceRpcTestCases::wireVectors},
    {49, "\x52\x50\x43\xe4\xbf\xa1\xe5\xb0\x81\xe6\x8b\x92\xe7\xbb\x9d\xe4\xb8\x8e\xe5\xae\xb9\xe9\x87\x8f", false, &NetInterfaceRpcTestCases::rejection},
    {73, "\xe5\x8f\xaf\xe7\xa7\xbb\xe6\xa4\x8d\xe8\xae\xa4\xe8\xaf\x81\xe9\x93\xbe\xe8\xb7\xaf\x41\x42\x49\xe4\xb8\x8e\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f", false, &NetLinkTestCases::portableLink},
    {77, "\xe5\x8d\x8f\xe5\x95\x86\xe4\xbf\xa1\xe7\x94\xa8\xe7\xaa\x97\xe5\x8f\xa3\xe8\xbe\xb9\xe7\x95\x8c\xe5\x8f\x8a\xe5\x85\xbc\xe5\xae\xb9\xe6\xa8\xa1\xe5\xbc\x8f", false, &NetLinkTestCases::negotiatedCredit},
    {75, "\xe5\x8f\xaf\xe7\xa7\xbb\xe6\xa4\x8d\xe9\x80\x90\xe9\x80\x9a\xe9\x81\x93\xe4\xbf\xa1\xe7\x94\xa8\xe5\x8f\x8a\xe4\xbc\xaa\xe9\x80\xa0\xe6\x8e\x88\xe6\x9d\x83\xe6\x8b\x92\xe7\xbb\x9d", false, &NetLinkTestCases::creditWindow},
    {70, "\xe5\x8f\xaf\xe7\xa7\xbb\xe6\xa4\x8d\xe9\x80\x8f\xe6\x98\x8e\xe8\xb7\xaf\xe7\x94\xb1\xe8\xae\xb0\xe5\xbd\x95\xe4\xb8\x8e\xe8\xbe\xb9\xe7\x95\x8c", false, &NetTunnelTestCases::portableRecords},
    {69, "\xe5\x8f\xaf\xe7\xa7\xbb\xe6\xa4\x8d\xe5\x9b\xba\xe5\xae\x9a\xe4\xbf\xa1\xe4\xbb\xbb\xe4\xb8\x8e\xe8\xba\xab\xe4\xbb\xbd\x43\x53\x52", false, &NetIdentityTestCases::portableIdentity},
#if NET_GATEWAY_TEST_DESKTOP
    {72, "\xe7\x9c\x9f\xe5\xae\x9e\xe7\xbd\x91\xe5\x85\xb3\xe7\xae\xa1\xe7\x90\x86\xe8\xa7\x92\xe8\x89\xb2\xe4\xb8\x8e\xe6\x9c\xac\xe5\x9c\xb0\xe6\x9c\x8d\xe5\x8a\xa1\xe7\x99\xbb\xe8\xae\xb0", false, &NetIdentityTestCases::managementAuthentication},
    {76, "\xe6\x8c\x82\xe6\x8e\xa5\xe7\xab\xaf\xe7\x82\xb9\x52\x50\x43\xe3\x80\x81\xe5\x85\xac\xe5\xbc\x80\xe6\x9d\xa5\xe6\xba\x90\xe3\x80\x81\xe5\xad\x90\xe8\xaf\xb7\xe6\xb1\x82\xe4\xb8\x8e\xe5\x8f\x96\xe6\xb6\x88", false, &NetEndpointRouterTestCases::attachedEndpoints},
    {83, "\xe5\x8e\x9f\xe7\x94\x9f\xe5\xae\xa2\xe6\x88\xb7\xe7\xab\xaf\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f\xe3\x80\x81\xe5\x9b\x9e\xe8\xb0\x83\xe6\x95\x85\xe9\x9a\x9c\xe4\xb8\x8e\xe8\xb5\x84\xe6\xba\x90", true, &NetWorkConcurrencyTestCases::lifecycleResources, NetWorkConcurrencyTestCases::RESOURCE_CYCLES_SECONDS},
    {88, "\xe9\x98\x9f\xe5\x88\x97\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f\xe6\x8b\x92\xe7\xbb\x9d\xe9\x9d\x9e\xe6\xb3\x95\xe5\x8f\x91\xe5\xb8\x83\xe4\xb8\x94\xe4\xb8\x8d\xe8\xa7\xa6\xe5\x8f\x91\xe6\x89\x8b\xe5\x8a\xa8\xe5\xb4\xa9\xe6\xba\x83", false, &NetInterfaceIpcTestCases::queueLifecycle},
    {85, "\x50\x72\x6f\x63\x65\x73\x73\x57\x6f\x72\x6b\xe5\x9b\x9e\xe8\xb0\x83\xe5\xbc\x82\xe5\xb8\xb8\xe9\x9a\x94\xe7\xa6\xbb", false, &NetInterfaceIpcTestCases::callbackIsolation},
#ifdef _WIN32
    {86, "\x50\x72\x6f\x63\x65\x73\x73\x57\x6f\x72\x6b\xe6\x9c\x89\xe5\xba\x8f\xe6\xa7\xbd\xe4\xbd\x8d\xe7\xad\x89\xe5\xbe\x85\xe4\xb8\x8e\xe6\xb8\xb8\xe6\xa0\x87\xe9\x9a\x94\xe7\xa6\xbb", false, &NetInterfaceIpcTestCases::readSlotIsolation},
#endif
    {87, "\x50\x72\x6f\x63\x65\x73\x73\x57\x6f\x72\x6b\xe5\x88\x9d\xe5\xa7\x8b\xe5\x8c\x96\xe8\xbe\xb9\xe7\x95\x8c\xe4\xb8\x8e\xe9\x87\x8d\xe5\xa4\x8d\xe5\xae\x9e\xe4\xbe\x8b\xe4\xbf\x9d\xe6\x8a\xa4", false, &NetInterfaceIpcTestCases::initializationBounds},
#ifdef _WIN32
    {89, "\x50\x72\x6f\x63\x65\x73\x73\x57\x6f\x72\x6b\xe9\x80\x9a\xe7\x9f\xa5\xe5\x88\x9b\xe5\xbb\xba\xe5\xa4\xb1\xe8\xb4\xa5\xe5\x9b\x9e\xe6\xbb\x9a", false, &NetInterfaceIpcTestCases::notificationCreationFailure},
#endif
    {84, "\x6c\x69\x62\x75\x76\xe4\xba\x8b\xe4\xbb\xb6\xe5\xbe\xaa\xe7\x8e\xaf\xe5\x88\x9d\xe5\xa7\x8b\xe5\x8c\x96\xe5\x88\x86\xe9\x85\x8d\xe5\xa4\xb1\xe8\xb4\xa5", false, &NetWorkConcurrencyTestCases::loopInitializationFailure},
    {81, "\xe5\x8e\x9f\xe7\x94\x9f\xe5\xae\xbf\xe4\xb8\xbb\xe9\x83\xa8\xe5\x88\x86\xe5\x88\x9b\xe5\xbb\xba\xe5\xa4\xb1\xe8\xb4\xa5\xe6\xb8\x85\xe7\x90\x86", false, &NetWorkConcurrencyTestCases::hostCreationFailures},
    {82, "\xe6\x9a\x82\xe5\x81\x9c\xe5\xae\xbf\xe4\xb8\xbb\xe7\x9a\x84\xe5\x85\xac\xe5\xb9\xb3\xe6\x80\xa7\xe4\xb8\x8e\xe6\x9c\x89\xe7\x95\x8c\xe6\x8e\x92\xe7\xa9\xba", false, &NetWorkConcurrencyTestCases::pausedHostFairness},
    {80, "\x4e\x65\x74\x57\x6f\x72\x6b\x20\x43\x54\x61\x73\x6b\xe5\xa4\x9a\xe7\x94\x9f\xe4\xba\xa7\xe8\x80\x85\xe7\x9c\x9f\xe5\xae\x9e\x54\x43\x50\x2f\x54\x4c\x53\xe9\x80\x9a\xe4\xbf\xa1", false, &NetWorkConcurrencyTestCases::threadedClients},
    {91, "\x4e\x65\x74\x53\x65\x6e\x64\x65\x72\xe6\x8c\x89\xe5\xae\x9e\xe9\x99\x85\xe6\x8f\x90\xe4\xba\xa4\xe9\xa1\xba\xe5\xba\x8f\xe5\x8f\x91\xe9\x80\x81\xe4\xb8\x94\xe4\xb8\x8d\xe5\x8f\x97\xe9\xa2\x84\xe7\x95\x99\xe9\xa1\xba\xe5\xba\x8f\xe5\xbd\xb1\xe5\x93\x8d", false, &NetGatewayTestCases::senderRequestOrder},
    {92, "\xe5\xba\x95\xe5\xb1\x82\xe4\xbc\x9a\xe8\xaf\x9d\xe5\x9b\x9e\xe8\xb0\x83\xe5\xbc\x82\xe5\xb8\xb8\xe9\x9a\x94\xe7\xa6\xbb\xe4\xb8\x8e\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f\xe5\xa4\x8d\xe7\x94\xa8", false, &NetGatewayTestCases::lowSessionCallbackFailures},
    {93, "\xe5\xae\xbf\xe4\xb8\xbb\xe9\x83\xa8\xe5\x88\x86\xe5\x88\x9b\xe5\xbb\xba\xe5\xa4\xb1\xe8\xb4\xa5\xe4\xbf\x9d\xe7\x95\x99\xe5\xbb\xb6\xe8\xbf\x9f\xe6\xb8\x85\xe7\x90\x86\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83", false, &NetWorkConcurrencyTestCases::deferredHostCleanup},
    {94, "\xe5\x8e\x9f\xe5\xa7\x8b\xe5\xa5\x97\xe6\x8e\xa5\xe5\xad\x97\xe5\x85\xb3\xe9\x97\xad\xe5\xb0\xbe\xe9\x83\xa8\xe4\xbf\x9d\xe6\x8c\x81\xe6\x95\xb0\xe6\x8d\xae\xe9\xa1\xba\xe5\xba\x8f\xe5\x8f\x8a\xe5\x81\xa5\xe5\xba\xb7\xe8\xbf\x9e\xe6\x8e\xa5", false, &NetWorkConcurrencyTestCases::closedHostTail},
    {95, "\xe5\xb7\xb2\xe8\xbf\x87\xe6\x9c\x9f\xe5\x90\x8c\xe6\xad\xa5\xe6\xb5\x81\xe5\xb8\xa7\xe4\xb8\x8d\xe5\xbe\x97\xe8\xbf\x9f\xe5\x88\xb0\xe5\x8f\x91\xe9\x80\x81", false, &NetWorkConcurrencyTestCases::synchronousFrameExpiry},
    {96, "\xe6\x9c\xac\xe5\x9c\xb0\xe5\x85\xb3\xe9\x97\xad\xe5\x8f\x96\xe6\xb6\x88\xe4\xb8\x8e\xe8\xbf\x9c\xe7\xab\xaf\xe4\xbc\xa0\xe8\xbe\x93\xe5\xa4\xb1\xe8\xb4\xa5\xe5\x8c\xba\xe5\x88\x86", false, &NetGatewayTestCases::lowSessionCloseStatus},
    {97, "\x4e\x65\x74\x53\x65\x6e\x64\x65\x72\xe4\xbf\x9d\xe6\x8c\x81\xe8\xaf\xb7\xe6\xb1\x82\xe4\xb8\x8e\xe6\xb5\x81\xe7\x9a\x84\xe5\xae\x9e\xe9\x99\x85\xe6\x8f\x90\xe4\xba\xa4\xe9\xa1\xba\xe5\xba\x8f", false, &NetWorkConcurrencyTestCases::submissionOrder},
    {119, "\x4e\x65\x74\x53\x65\x6e\x64\x65\x72\xe6\x8f\x90\xe4\xba\xa4\xe4\xbb\xa3\xe6\xac\xa1\xe4\xb8\x8e\xe5\x80\x9f\xe7\x94\xa8\xe6\xad\xa3\xe6\x96\x87\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f", false, &NetWorkConcurrencyTestCases::submissionLifetime},
    {120, "\xe8\xaf\xb7\xe6\xb1\x82\xe7\xb4\xa2\xe5\xbc\x95\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f\xe4\xb8\x8e\x34\x30\x39\x36\xe6\x9d\xa1\xe8\xae\xb0\xe5\xbd\x95\xe6\xb8\x85\xe7\x90\x86", false, &NetInterfaceRequestsTestCases::indexedLifetime},
    {121, "\x49\x50\x43\xe6\x94\xb6\xe4\xbb\xb6\xe7\xae\xb1\xe5\x85\xa8\xe7\xaa\x97\xe5\x8f\xa3\xe5\x85\xac\xe5\xb9\xb3\xe6\x80\xa7\xe4\xb8\x8e\xe5\xa4\xb1\xe8\xb4\xa5\xe9\x9a\x94\xe7\xa6\xbb", false, &NetInterfaceIpcTestCases::inboxIsolation},
    {122, "\x49\x50\x43\x20\x48\x75\x62\xe6\x8e\xa5\xe6\x94\xb6\xe5\x99\xa8\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83\xe4\xb8\x8e\xe5\x9b\x9e\xe8\xb0\x83\xe7\x99\xbb\xe8\xae\xb0", false, &NetInterfaceIpcTestCases::hubLifecycle},
    {123, "\x54\x4c\x53\xe7\x86\xb5\xe6\xba\x90\xe5\xbc\x82\xe5\xb8\xb8\xe4\xb8\x8e\xe6\x9e\x84\xe9\x80\xa0\xe5\xa4\xb1\xe8\xb4\xa5\xe6\xb8\x85\xe7\x90\x86", false, &NetInterfaceTlsTestCases::entropyExceptionBoundary},
    {124, "\x54\x4c\x53\xe5\xb8\xa7\xe6\xa7\xbd\xe4\xbd\x8d\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83\xe4\xb8\x8e\xe9\x98\x9f\xe5\x88\x97\xe5\x9b\x9e\xe6\x94\xb6", false, &NetInterfaceConnectionTestCases::recycledQueues},
    {125, "\xe7\x9b\xae\xe5\xbd\x95\xe5\x88\xab\xe5\x90\x8d\xe3\x80\x81\xe8\xa7\x84\xe8\x8c\x83\xe7\xab\xaf\xe7\x82\xb9\xe4\xb8\x8e\xe6\x9c\x89\xe7\x95\x8c\xe7\xbc\x93\xe5\xad\x98", false, &NetInterfaceConnectionTestCases::directoryBoundaries},
    {126, "\x50\x72\x6f\x74\x6f\x4d\x65\x73\x73\x61\x67\x65\xe5\x8e\x9f\xe5\xad\x90\xe5\xae\xb9\xe5\x99\xa8\xe4\xb8\x8e\xe7\x8b\xac\xe7\xab\x8b\xe7\xbc\x96\xe7\xa0\x81", false, &NetInterfaceProtoTestCases::atomicContainers},
    {127, "\xe6\x9c\x8d\xe5\x8a\xa1\xe5\x8f\x91\xe7\x8e\xb0\xe6\x9c\x89\xe7\x95\x8c\xe8\xbd\xae\xe6\x8d\xa2\xe3\x80\x81\xe5\x9c\xb0\xe5\x9d\x80\xe8\xa7\x84\xe8\x8c\x83\xe5\x8c\x96\xe5\xa4\xb1\xe8\xb4\xa5\xe4\xb8\x8e\xe9\x87\x8d\xe5\x90\xaf", false, &NetInterfaceConnectionTestCases::discoverySelection},
    {128, "\xe7\xbd\x91\xe5\x85\xb3\xe9\x80\x9a\xe9\x81\x93\xe5\x81\x9c\xe6\xad\xa2\xe5\xbc\x82\xe5\xb8\xb8\xe4\xb8\x8e\xe6\x9c\x89\xe7\x95\x8c\x4f\x50\x45\x4e\xe8\x83\x8c\xe5\x8e\x8b", false, &NetInterfaceConnectionTestCases::gatewayChannelLifecycle},
    {129, "\xe6\x81\xa2\xe5\xa4\x8d\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f\xe3\x80\x81\xe5\x8f\x91\xe7\x8e\xb0\xe6\x95\x85\xe9\x9a\x9c\xe4\xb8\x8e\xe5\x9b\x9e\xe8\xb0\x83\xe9\x87\x8d\xe5\x85\xa5", false, &NetInterfaceConnectionTestCases::recoveryLifecycle},
    {130, "\xe5\xbb\xb6\xe8\xbf\x9f\xe8\xbd\xae\xe8\xaf\xa2\xe5\x89\x8d\xe6\x81\xa2\xe5\xa4\x8d\xe6\xb5\x81\xe7\xa8\x8b\xe4\xbf\x9d\xe6\x8c\x81\xe5\x9b\xba\xe5\xae\x9a\xe6\x80\xbb\xe6\x9c\x9f\xe9\x99\x90", true, &NetInterfaceConnectionTestCases::recoveryDeadline, 35},
    {131, "\xe5\x8d\x8f\xe8\xae\xae\xe4\xbc\x9a\xe8\xaf\x9d\xe8\xaf\xb7\xe6\xb1\x82\xe7\x8b\xac\xe5\x8d\xa0\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83\xe3\x80\x81\xe5\xbc\x82\xe5\xb8\xb8\xe4\xb8\x8e\xe7\xbb\x88\xe6\x80\x81\xe8\xbe\xb9\xe7\x95\x8c", false, &NetInterfaceConnectionTestCases::protocolSessionLifecycle},
    {132, "\xe7\xab\xaf\xe7\x82\xb9\xe8\xb7\xaf\xe7\x94\xb1\xe5\x99\xa8\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f\xe3\x80\x81\xe6\x96\x87\xe4\xbb\xb6\xe9\xa2\x9d\xe5\xba\xa6\xe4\xb8\x8e\xe4\xba\x8b\xe5\x8a\xa1\xe6\x81\xa2\xe5\xa4\x8d", false, &NetEndpointRouterTestCases::routerLifecycle},
    {133, "\xe5\xad\x97\xe8\x8a\x82\xe5\xae\xbf\xe4\xb8\xbb\x45\x4f\x46\xe9\xa1\xba\xe5\xba\x8f\xe3\x80\x81\xe6\x9c\x89\xe7\x95\x8c\xe4\xba\x8b\xe4\xbb\xb6\xe4\xb8\x8e\xe5\xa4\xb1\xe8\xb4\xa5\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f", false, &NetWorkConcurrencyTestCases::hostLifecycle},
    {134, "\x50\x65\x65\x72\xe9\x97\xa8\xe9\x9d\xa2\xe4\xbb\xa3\xe6\xac\xa1\xe3\x80\x81\xe9\x9d\x9e\xe6\xb3\x95\xe9\x87\x8d\xe5\x85\xa5\xe4\xb8\x8e\xe5\x9b\x9e\xe8\xb0\x83\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f", false, &NetWorkConcurrencyTestCases::peerFacadeLifecycle},
    {135, "\xe5\x88\x86\xe6\xb4\xbe\xe6\x9c\x89\xe7\x95\x8c\xe5\x8f\x8c\xe5\x90\x91\xe6\x98\xa0\xe5\xb0\x84\xe3\x80\x81\xe4\xbb\xa3\xe6\xac\xa1\xe9\x9a\x94\xe7\xa6\xbb\xe4\xb8\x8e\xe8\x83\x8c\xe5\x8e\x8b", false, &NetWorkConcurrencyTestCases::dispatchMappingLifecycle},
    {136, "\xe6\x96\x87\xe4\xbb\xb6\xe9\x97\xa8\xe9\x9d\xa2\xe5\xa4\xb1\xe8\xb4\xa5\xe7\xbb\x93\xe6\x9e\x9c\xe3\x80\x81\xe5\x81\x9c\xe6\xad\xa2\xe6\x8e\xa5\xe7\xba\xb3\xe4\xb8\x8e\xe5\x8e\x9f\xe7\x94\x9f\xe6\xb8\x85\xe7\x90\x86", false, &NetWorkConcurrencyTestCases::fileFacadeLifecycle},
    {137, "\xe6\x96\x87\xe4\xbb\xb6\xe5\x8d\x8f\xe8\xae\xae\xe7\xbc\x96\xe8\xa7\xa3\xe7\xa0\x81\xe3\x80\x81\xe6\x81\xa2\xe5\xa4\x8d\xe3\x80\x81\xe9\x87\x8d\xe5\xa4\x8d\xe5\x9d\x97\xe4\xb8\x8e\xe6\x8c\x81\xe4\xb9\x85\xe6\x8f\x90\xe4\xba\xa4", false, &NetWorkConcurrencyTestCases::fileProtocolLifecycle},
    {138, "\xe6\x96\x87\xe4\xbb\xb6\xe4\xbc\xa0\xe8\xbe\x93\xe5\xae\x8c\xe6\x88\x90\xe8\xba\xab\xe4\xbb\xbd\xe4\xb8\x8e\xe5\x8e\x9f\xe7\x94\x9f\xe6\x96\x87\xe4\xbb\xb6\xe6\xb8\x85\xe7\x90\x86", false, &NetInterfaceNativeTestCases::fileTransferIdentity},
    {258, "文件读写完成未分派时异常退出的资源收尾", false, &NetInterfaceNativeTestCases::fileTransferCleanup, 20},
    {139, "\xe7\x9c\x9f\xe5\xae\x9e\x54\x43\x50\xe8\xbd\xac\xe5\x8f\x91\xe9\x98\x9f\xe5\x88\x97\xe5\xae\xb9\xe9\x87\x8f\xe3\x80\x81\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83\xe4\xb8\x8e\x46\x49\x46\x4f", false, &netRelayQueueTcpTest},
    {140, "\xe6\x9c\x8d\xe5\x8a\xa1\xe9\x98\x9f\xe5\x88\x97\xe5\x80\x9f\xe7\x94\xa8\xe5\xae\xb9\xe9\x87\x8f\xe3\x80\x81\xe5\x8f\x96\xe6\xb6\x88\xe3\x80\x81\xe6\x9c\x9f\xe9\x99\x90\xe4\xb8\x8e\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83", false, &NetWorkConcurrencyTestCases::serviceQueueOwnership},
    {141, "\xe6\x9c\x8d\xe5\x8a\xa1\xe5\x9b\x9e\xe8\xb0\x83\xe9\x87\x8d\xe5\x85\xa5\xe9\x99\x90\xe5\x88\xb6\xe3\x80\x81\xe5\x85\xb3\xe9\x97\xad\xe4\xb8\x8e\xe5\xbc\x82\xe5\xb8\xb8\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f", false, &NetSenderServiceQueueTest::reentrant},
    {142, "\xe6\x9c\x8d\xe5\x8a\xa1\xe7\x99\xbb\xe8\xae\xb0\xe5\x8e\x9f\xe5\xad\x90\xe6\x80\xa7\xe3\x80\x81\xe8\xba\xab\xe4\xbb\xbd\xe7\xbb\x91\xe5\xae\x9a\xe4\xb8\x8e\xe6\x97\xa0\xe5\x88\x86\xe9\x85\x8d\xe6\xb8\x85\xe7\x90\x86", false, &NetSenderServiceQueueTest::registration},
    {143, "\xe6\x9c\x8d\xe5\x8a\xa1\xe7\xbd\x91\xe5\x85\xb3\xe9\x98\xb6\xe6\xae\xb5\xe3\x80\x81\xe5\xa4\xb1\xe8\xb4\xa5\xe6\xb8\x85\xe7\x90\x86\xe4\xb8\x8e\xe5\x9b\x9e\xe8\xb0\x83\xe9\x87\x8d\xe5\x85\xa5", false, &NetWorkConcurrencyTestCases::serviceGatewayLifecycle},
    {144, "\x50\x72\x6f\x74\x6f\x62\x75\x66\xe5\x88\x9d\xe5\xa7\x8b\xe5\x8c\x96\xe5\xa4\xb1\xe8\xb4\xa5\xe9\x87\x8d\xe8\xaf\x95\xe4\xb8\x94\xe6\x97\xa0\xe5\x8d\x8a\xe5\x8f\x91\xe5\xb8\x83", false, &NetInterfaceProtoTestCases::initializationRecovery},
    {145, "\xe6\x9c\x8d\xe5\x8a\xa1\xe5\x87\xba\xe7\xab\x99\xe6\x98\xa0\xe5\xb0\x84\xe3\x80\x81\xe5\xbc\x82\xe5\xb8\xb8\xe8\xbe\xb9\xe7\x95\x8c\xe4\xb8\x8e\xe5\x8d\x95\xe6\xac\xa1\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f", false, &NetWorkConcurrencyTestCases::serviceOutgoingLifecycle},
    {146, "\xe6\x9c\x8d\xe5\x8a\xa1\xe4\xbb\xa3\xe7\x90\x86\xe6\x9c\x89\xe7\x95\x8c\x46\x49\x46\x4f\xe3\x80\x81\xe5\x8f\x96\xe6\xb6\x88\xe4\xb8\x8e\xe4\xba\x8b\xe5\x8a\xa1\xe6\x8e\xa5\xe7\xba\xb3", false, &NetWorkConcurrencyTestCases::serviceProxyLifecycle},
    {147, "\xe6\x9c\x8d\xe5\x8a\xa1\xe5\x9b\x9e\xe8\xb0\x83\xe6\x9c\xaa\xe6\x9d\xa5\xe6\x97\xb6\xe9\x97\xb4\xe6\x88\xb3\xe4\xb8\x8e\xe7\xa9\xba\xe9\x97\xb2\xe6\x9c\x9f\xe9\x99\x90", false, &NetWorkConcurrencyTestCases::serviceCallbackClock},
    {148, "\xe5\x8e\x9f\xe7\x94\x9f\xe5\xae\xbf\xe4\xb8\xbb\xe6\xa1\xa5\xe6\x9c\x89\xe7\x95\x8c\x46\x49\x46\x4f\xe3\x80\x81\xe7\x8b\xac\xe7\xab\x8b\x45\x4f\x46\xe4\xb8\x8e\xe8\xbf\x87\xe8\xbd\xbd\xe9\x9a\x94\xe7\xa6\xbb", false, &NetWorkConcurrencyTestCases::hostBridgeLifecycle},
    {149, "\xe5\x8e\x9f\xe7\x94\x9f\xe4\xb8\xb4\xe6\x97\xb6\xe6\x96\x87\xe4\xbb\xb6\xe6\x97\xa0\xe5\x88\x86\xe9\x85\x8d\xe6\xb8\x85\xe7\x90\x86\xe4\xb8\x8e\xe5\xb7\xa5\xe4\xbd\x9c\xe7\xba\xbf\xe7\xa8\x8b\xe5\x81\x9c\xe6\xad\xa2", false, &NetWorkConcurrencyTestCases::nativeFileCleanup},
    {150, "\xe5\xad\x97\xe7\xac\xa6\xe4\xb8\xb2\xe8\xbd\xac\xe6\x8d\xa2\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83\xe3\x80\x81\x55\x6e\x69\x63\x6f\x64\x65\xe4\xb8\x8e\xe5\x86\x85\xe5\xb5\x8c\xe9\x9b\xb6", false, &NetWorkConcurrencyTestCases::stringConversion},
    {151, "\x4c\x69\x62\x75\x76\xe6\x8e\xa5\xe5\x85\xa5\xe6\x81\xa2\xe5\xa4\x8d\xe3\x80\x81\xe8\xbf\x9e\xe6\x8e\xa5\xe4\xb8\x8a\xe9\x99\x90\xe4\xb8\x8e\xe5\x81\xa5\xe5\xba\xb7\xe8\xbf\x9e\xe6\x8e\xa5\xe9\x9a\x94\xe7\xa6\xbb", false, &NetWorkConcurrencyTestCases::libuvAcceptRecovery},
    {152, "\x4c\x69\x62\x75\x76\xe5\x85\xbc\xe5\xae\xb9\xe6\xa8\xa1\xe5\xbc\x8f\xe5\x86\xb7\xe5\x81\x9c\xe6\xad\xa2\xe4\xb8\x8e\xe5\x88\x9d\xe5\xa7\x8b\xe5\x8c\x96\xe5\x90\x8e\xe9\x94\x80\xe6\xaf\x81", false, &NetWorkConcurrencyTestCases::libuvLifecycle},
    {153, "\x4e\x65\x74\x57\x6f\x72\x6b\xe5\x86\xb7\xe5\x85\xb3\xe9\x97\xad\xe3\x80\x81\xe7\x8a\xb6\xe6\x80\x81\xe4\xb8\x8e\xe8\xb5\x84\xe6\xba\x90\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f", false, &NetWorkConcurrencyTestCases::workLifecycle},
    {154, "\x43\x53\x74\x72\x69\x6e\x67\xe6\xa0\xbc\xe5\xbc\x8f\xe5\x8c\x96\xe5\x88\xab\xe5\x90\x8d\xe3\x80\x81\xe5\xae\xbd\xe5\xad\x97\xe7\xac\xa6\xe4\xb8\x8e\xe5\xa2\x9e\xe9\x95\xbf\xe8\xbe\xb9\xe7\x95\x8c", false, &NetWorkConcurrencyTestCases::stringFormat},
    {155, "\x54\x4c\x53\xe9\x83\xa8\xe5\x88\x86\xe5\xb8\xa7\xe5\x9c\xa8\xe5\xae\x8c\xe6\x95\xb4\xe5\xb8\xa7\xe8\xbe\xb9\xe7\x95\x8c\xe4\xbf\x9d\xe6\x8c\x81\xe6\x8e\xa7\xe5\x88\xb6\xe4\xbc\x98\xe5\x85\x88", false, &NetInterfaceConnectionTestCases::partialFrameControl},
#ifdef _WIN32
    {156, "\xe8\xbf\x9b\xe7\xa8\x8b\xe7\xa7\x9f\xe7\xba\xa6\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83\xe3\x80\x81\xe5\xb0\xb1\xe7\xbb\xaa\xe7\x8a\xb6\xe6\x80\x81\xe4\xb8\x8e\xe8\xb5\x84\xe6\xba\x90\xe5\x9b\x9e\xe6\xbb\x9a", false, &NetWorkConcurrencyTestCases::processLeaseResources},
#endif
    {98, "\x4e\x65\x74\x50\x65\x65\x72\xe6\xb7\xb7\xe5\x90\x88\x52\x50\x43\xe4\xb8\x8e\xe6\x8e\x88\xe6\x9d\x83\x44\x41\x54\x41\xe6\x8c\x89\xe6\x8f\x90\xe4\xba\xa4\xe9\xa1\xba\xe5\xba\x8f\xe5\x88\xb0\xe8\xbe\xbe", false, &NetGatewayTestCases::senderMixedOrder},
    {102, "\xe5\x8e\x9f\xe7\x94\x9f\xe6\x96\x87\xe4\xbb\xb6\xe4\xbb\xbb\xe5\x8a\xa1\xe5\x81\x9c\xe6\xad\xa2\xe9\x80\x9a\xe7\x9f\xa5\xe4\xb8\x8d\xe5\xbe\x97\xe4\xb8\xa2\xe5\xa4\xb1", false, &NetWorkConcurrencyTestCases::fileStopWakeup},
    {103, "\xe5\x8e\x9f\xe7\x94\x9f\xe6\x96\x87\xe4\xbb\xb6\xe4\xbb\xbb\xe5\x8a\xa1\xe5\x90\xaf\xe5\x8a\xa8\xe4\xb8\x8e\xe7\xa9\xba\xe9\x97\xb2\xe5\x81\x9c\xe6\xad\xa2\xe8\xb5\x84\xe6\xba\x90\xe5\x8e\x8b\xe5\x8a\x9b", true, &NetWorkConcurrencyTestCases::fileStopCycles},
    {104, "\x50\x72\x6f\x63\x65\x73\x73\x57\x6f\x72\x6b\xe5\x8e\x9f\xe5\xa7\x8b\x73\x65\x6e\x64\x2f\x70\x6f\x73\x74\xe9\x9d\x9e\xe6\xb3\x95\xe9\x95\xbf\xe5\xba\xa6\xe6\x8b\x92\xe7\xbb\x9d\xe5\x8f\x8a\xe6\x81\xa2\xe5\xa4\x8d", false, &NetInterfaceIpcTestCases::invalidSendBounds},
    {105, "\xe8\x87\xaa\xe6\x9c\x89\xe4\xb8\xb4\xe6\x97\xb6\xe6\x96\x87\xe4\xbb\xb6\xe6\x8c\x81\xe4\xb9\x85\xe4\xbc\xa0\xe8\xbe\x93\xe4\xb8\x8e\xe5\x8e\x9f\xe5\xad\x90\xe5\x8f\x91\xe5\xb8\x83", false, &NetInterfaceNativeTestCases::ownedTemporaryTransfer},
    {106, "\x49\x50\x43\xe5\xaf\x86\xe6\x96\x87\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83\xe5\x8f\x8a\x32\x30\x30\x30\x30\xe6\x9d\xa1\xe5\xae\x8c\xe6\x95\xb4\xe6\x8a\xa5\xe6\x96\x87\xe6\x9c\x89\xe5\xba\x8f\xe5\x8e\x8b\xe5\x8a\x9b", true, &NetWorkConcurrencyTestCases::ipcInputOwnership},
    {107, "\xe6\x9c\x8d\xe5\x8a\xa1\xe8\x83\x8c\xe5\x8e\x8b\xe8\xb7\xa8\xe8\xbd\xae\xe8\xaf\xa2\xe9\xa2\x84\xe7\xae\x97\xe4\xbf\x9d\xe6\x8c\x81\x46\x49\x46\x4f\xe4\xb8\x8e\xe5\x81\xa5\xe5\xba\xb7\xe6\x9d\xa5\xe6\xba\x90\xe8\xbf\x9b\xe5\xb1\x95", false, &NetSenderServiceQueueTest::run},
    {108, "\xe6\x97\xa2\xe6\x9c\x89\xe5\x8f\xaf\xe5\x86\x99\xe4\xb8\xb4\xe6\x97\xb6\xe6\x96\x87\xe4\xbb\xb6\xe6\x81\xa2\xe5\xa4\x8d\xe5\x93\x88\xe5\xb8\x8c\xe4\xb8\x8e\xe5\x8e\x9f\xe5\xad\x90\xe5\x8f\x91\xe5\xb8\x83", false, &NetInterfaceNativeTestCases::resumedFileTransfer},
    {109, "\xe5\x8f\x96\xe6\xb6\x88\xe5\x85\xb3\xe9\x97\xad\xe5\x92\x8c\xe5\x8f\x91\xe5\xb8\x83\xe5\x9c\xa8\xe5\x90\x8e\xe7\xab\xaf\xe5\x81\x9c\xe6\xad\xa2\xe5\x89\x8d\xe9\x87\x8a\xe6\x94\xbe\xe5\x8e\x9f\xe7\x94\x9f\xe5\x8f\xa5\xe6\x9f\x84", false, &NetWorkConcurrencyTestCases::fileCancelledRelease},
    {111, "\x49\x50\x43\xe5\xa3\xb0\xe6\x98\x8e\xe5\xae\xb9\xe9\x87\x8f\xe4\xb8\x8e\xe6\x89\x93\xe5\xbc\x80\xe6\x8b\x92\xe7\xbb\x9d", false, &NetInterfaceIpcTestCases::ipcCapacity},
    {112, "\xe6\x97\xa2\xe6\x9c\x89\xe6\x8e\xa5\xe6\x94\xb6\xe5\x99\xa8\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83\xe4\xbf\x9d\xe6\x8a\xa4", false, &NetInterfaceIpcTestCases::receiverOwnership},
    {113, "\xe5\xa4\x96\xe9\x83\xa8\xe6\x8e\xa5\xe6\x94\xb6\xe5\x99\xa8\xe6\x9c\x80\xe5\xb0\x8f\xe5\xae\xb9\xe9\x87\x8f\xe5\x8f\x8a\xe5\xa4\xb1\xe8\xb4\xa5\xe9\x87\x8d\xe8\xaf\x95", false, &NetInterfaceIpcTestCases::externalReceiverCapacity},
    {114, "\xe6\x9c\xac\xe5\x9c\xb0\x54\x4c\x53\xe5\x8f\x8a\xe9\x80\x8f\xe6\x98\x8e\xe6\x8e\xa5\xe5\x85\xa5\xe6\x9c\x80\xe5\xb0\x8f\xe5\xae\xb9\xe9\x87\x8f", false, &NetInterfaceIpcTestCases::localReceiverCapacity},
#ifdef _WIN32
    {115, "\xe6\x8e\xa5\xe6\x94\xb6\xe5\x88\x9d\xe5\xa7\x8b\xe5\x8c\x96\xe5\xa4\xb1\xe8\xb4\xa5\xe4\xbf\x9d\xe7\x95\x99\x50\x6f\x73\x74\xe5\x8f\x8a\xe9\x87\x8d\xe8\xaf\x95\xe5\x9b\x9e\xe8\xb0\x83", false, &NetInterfaceIpcTestCases::managedReceiverRollback},
#endif
    {101, "\x4e\x65\x74\x57\x6f\x72\x6b\xe6\x8b\xa5\xe6\x9c\x89\xe8\x80\x85\xe7\xad\x89\xe5\xbe\x85\xe5\x89\x8d\xe9\x80\x9a\xe7\x9f\xa5\xe4\xb8\x8d\xe5\xbe\x97\xe4\xb8\xa2\xe5\xa4\xb1", false, &NetWorkConcurrencyTestCases::ownerWakeup},
    {99, "\x4e\x65\x74\x57\x6f\x72\x6b\xe5\xb9\xb6\xe5\x8f\x91\x73\x65\x6e\x64\x2f\x70\x6f\x73\x74\xe4\xbf\x9d\xe6\x8c\x81\xe5\x90\x84\xe7\x94\x9f\xe4\xba\xa7\xe8\x80\x85\xe5\x88\xb0\xe8\xbe\xbe\xe9\xa1\xba\xe5\xba\x8f", false, &NetWorkConcurrencyTestCases::threadedOrder},
    {90, "\x4e\x65\x74\x50\x65\x65\x72\xe7\x9c\x9f\xe5\xae\x9e\x54\x4c\x53\xe8\xaf\xb7\xe6\xb1\x82\xe5\x8f\x91\xe9\x80\x81\xe4\xb8\x8e\xe6\xb5\x81\xe4\xba\xa4\xe6\x8e\xa5", false, &NetGatewayTestCases::senderDelivery},
    {187, "\xe4\xb8\xbb\xe5\xb7\xa5\xe5\x8e\x82\xe4\xbf\x9d\xe6\x8c\x81\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83\xe4\xb8\x8e\xe7\x8b\xac\xe7\xab\x8b\xe5\x8f\x91\xe9\x80\x81\xe5\x99\xa8\xe7\x8a\xb6\xe6\x80\x81", false, &NetWorkInProcessTestCases::mainFactories},
    {188, "\x64\x65\x73\x6b\x74\x6f\x70\x43\x70\x70\xe5\x8d\x95\xe4\xbe\x8b\xe9\x97\xa8\xe9\x9d\xa2\xe7\x8b\xac\xe7\xab\x8b\xe5\xae\xa2\xe6\x88\xb7\xe7\xab\xaf\xe4\xb8\x8e\xe8\xbe\xb9\xe7\x95\x8c", false, &NetSenderFacadeNetSenderCppTest::desktopCpp},
    {189, "\x43\x2b\x2b\xe5\x85\xa5\xe5\x8f\xa3\xe9\x9a\x94\xe7\xa6\xbb\xe4\xb8\x8e\xe5\xae\xbf\xe4\xb8\xbb\xe8\xbe\xb9\xe7\x95\x8c\xe5\xa5\x91\xe7\xba\xa6", false, &NetCppBoundaryProbe::cppBoundary},
    {190, "\x70\x65\x65\x72\x43\x70\x70\xe5\x8d\x95\xe4\xbe\x8b\xe9\x97\xa8\xe9\x9d\xa2\xe7\x8b\xac\xe7\xab\x8b\xe5\xae\xa2\xe6\x88\xb7\xe7\xab\xaf\xe4\xb8\x8e\xe8\xbe\xb9\xe7\x95\x8c", false, &NetSenderFacadeNetPeerCppTest::peerCpp},
    {191, "\x70\x65\x65\x72\x43\xe5\x8d\x95\xe4\xbe\x8b\xe9\x97\xa8\xe9\x9d\xa2\xe7\x8b\xac\xe7\xab\x8b\xe5\xae\xa2\xe6\x88\xb7\xe7\xab\xaf\xe4\xb8\x8e\xe8\xbe\xb9\xe7\x95\x8c", false, &NetSenderFacadeNetPeerCTest::peerC},
    {192, "\x77\x6f\x72\x6b\x43\x70\x70\xe5\x8d\x95\xe4\xbe\x8b\xe9\x97\xa8\xe9\x9d\xa2\xe7\x8b\xac\xe7\xab\x8b\xe5\xae\xa2\xe6\x88\xb7\xe7\xab\xaf\xe4\xb8\x8e\xe8\xbe\xb9\xe7\x95\x8c", false, &NetSenderFacadeNetWorkCppTest::workCpp},
    {193, "\x77\x6f\x72\x6b\x43\xe5\x8d\x95\xe4\xbe\x8b\xe9\x97\xa8\xe9\x9d\xa2\xe7\x8b\xac\xe7\xab\x8b\xe5\xae\xa2\xe6\x88\xb7\xe7\xab\xaf\xe4\xb8\x8e\xe8\xbe\xb9\xe7\x95\x8c", false, &NetSenderFacadeNetWorkCTest::workC},
    {194, "\xe5\x85\xb1\xe4\xba\xab\x43\xe9\x97\xa8\xe9\x9d\xa2\xe5\xa4\x9a\xe7\x94\x9f\xe4\xba\xa7\xe8\x80\x85\x54\x43\x50\x2f\x54\x4c\x53\xe4\xb8\x8e\xe9\x80\x90\xe7\xba\xbf\xe7\xa8\x8b\x46\x49\x46\x4f", false, &NetSenderFacadeConcurrency::workConcurrency},
    {197, "\xe6\x8f\x90\xe4\xba\xa4\xe4\xba\x89\xe7\x94\xa8\xe3\x80\x81\xe7\x94\x9f\xe4\xba\xa7\xe8\x80\x85\x46\x49\x46\x4f\xe4\xb8\x8e\xe5\x9b\x9e\xe6\x89\xa7\xe5\x9b\x9e\xe6\x94\xb6", true, &NetSubmissionConcurrentTest::run, 65},
    {198, "\xe6\x8f\x90\xe4\xba\xa4\xe9\x99\x90\xe5\x88\xb6\xe3\x80\x81\xe5\x8f\x96\xe6\xb6\x88\xe3\x80\x81\xe5\x80\x9f\xe7\x94\xa8\xe7\x94\x9f\xe5\x91\xbd\xe5\x91\xa8\xe6\x9c\x9f\xe4\xb8\x8e\xe9\x94\x80\xe6\xaf\x81", false, &NetSubmissionTestCases::boundary, 65},
    {199, "\xe6\x8f\x90\xe4\xba\xa4\xe5\xb1\x82\x52\x50\x43\xe4\xb8\x8e\x44\x41\x54\x41\xe5\xae\x8c\xe6\x95\xb4\xe6\xa0\xa1\xe9\xaa\x8c\xe5\x90\x9e\xe5\x90\x90", true, &NetSubmissionTestCases::benchmark, 65},
    {200, "\xe5\x8e\x9f\xe7\x94\x9f\xe6\x96\x87\xe4\xbb\xb6\xe4\xb8\xb4\xe6\x97\xb6\xe8\xb5\x84\xe6\xba\x90\xe6\x89\x80\xe6\x9c\x89\xe6\x9d\x83\xe4\xb8\x8e\xe5\x8f\x91\xe5\xb8\x83", false, &NetNativeFileTestCases::temporary, 65},
    {201, "\xe5\x8e\x9f\xe7\x94\x9f\xe6\x96\x87\xe4\xbb\xb6\xe6\xb8\x85\xe7\x90\x86\xe3\x80\x81\xe4\xbd\x8e\xe5\x86\x85\xe5\xad\x98\xe4\xb8\x8e\xe6\x9c\x89\xe7\x95\x8c\xe5\xae\xb9\xe9\x87\x8f", false, &NetNativeFileTestCases::cleanup, 65},
    {202, "\x49\x50\x43\xe6\x9c\x89\xe7\x95\x8c\xe5\xae\xb9\xe9\x87\x8f\xe7\x8a\xb6\xe6\x80\x81\xe4\xb8\x8e\xe6\x81\xa2\xe5\xa4\x8d", false, &NetIpcAdapterTest::capacity},
    {203, "\xe5\x8f\x91\xe9\x80\x81\xe5\x99\xa8\xe5\x85\xb3\xe9\x97\xad\xe5\x90\x8e\x49\x50\x43\xe5\xb7\xb2\xe5\x8f\x91\xe5\xb8\x83\xe8\xae\xb0\xe5\xbd\x95\xe4\xbb\x8d\xe6\x9c\x89\xe6\x95\x88", false, &NetIpcAdapterTest::publication},
    {204, "\x49\x50\x43\xe6\x9c\xac\xe5\x9c\xb0\xe5\x85\xb3\xe9\x97\xad\xe9\x98\xb6\xe6\xae\xb5\xe5\x8d\x95\xe8\xb0\x83\xe6\x8e\xa8\xe8\xbf\x9b", false, &NetIpcAdapterTest::phase},
    {205, "\x49\x50\x43\xe5\x8d\x81\xe5\x85\xad\xe7\x94\x9f\xe4\xba\xa7\xe8\x80\x85\x46\x49\x46\x4f\xe3\x80\x81\xe8\xbf\x9b\xe5\xb1\x95\xe4\xb8\x8e\xe5\x9b\x9e\xe8\xb0\x83\xe5\x9b\x9e\xe6\x94\xb6", true, &NetIpcAdapterTest::concurrentInbox, 20},
    {206, "\x49\x50\x43\xe6\xb4\xbb\xe8\xb7\x83\xe7\x94\x9f\xe4\xba\xa7\xe8\x80\x85\xe6\x9c\x9f\xe9\x97\xb4\xe5\x81\x9c\xe6\xad\xa2\xe4\xb8\x8e\xe7\xa9\xba\xe5\xae\x9e\xe4\xbe\x8b\xe9\x87\x8d\xe5\x90\xaf", true, &NetIpcAdapterTest::concurrentStop, 20},
    {79, "\xe6\xa1\x8c\xe9\x9d\xa2\xe3\x80\x81\xe7\xa7\xbb\xe5\x8a\xa8\xe7\xab\xaf\xe5\x8f\x8a\xe5\xb0\x8f\xe7\xa8\x8b\xe5\xba\x8f\xe5\xb9\xb3\xe5\x8f\xb0\xe7\x9a\x84\xe8\xbf\x9b\xe7\xa8\x8b\xe5\x86\x85\x43\x2b\x2b\x20\x4e\x65\x74\x53\x65\x6e\x64\x65\x72\x20\x54\x43\x50\xe9\x80\x9a\xe4\xbf\xa1", false, &NetWorkInProcessTestCases::clientPlatforms},
    {78, "\xe8\xb6\x85\xe6\x97\xb6\xe5\x9b\x9e\xe8\xb0\x83\xe6\x8f\x90\xe4\xba\xa4\xe6\x96\xb0\xe8\xaf\xb7\xe6\xb1\x82\xe4\xb8\x8e\xe5\x8d\x95\xe8\xb0\x83\xe6\x97\xb6\xe9\x92\x9f", false, &NetGatewayTestCases::sessionCallbackDeadline},
    {71, "\xe7\xab\xaf\xe7\x82\xb9\x54\x4c\x53\xe8\xb7\xa8\xe8\xb6\x8a\xe4\xb8\xa4\xe6\xae\xb5\xe7\x9c\x9f\xe5\xae\x9e\xe9\x80\x8f\xe6\x98\x8e\x54\x43\x50", false, &netRelayTlsTcpTest},
    {68, "\xe8\xba\xab\xe4\xbb\xbd\xe6\x8e\x88\xe6\x9d\x83\xe7\xad\xbe\xe5\x8f\x91\xe4\xb8\x8e\xe5\x8f\xb6\xe8\xaf\x81\xe4\xb9\xa6\x54\x4c\x53\xe8\xbd\xae\xe6\x8d\xa2", false, &NetIdentityTestCases::authorityAndTls},
#endif
    {100, "\xe6\x9c\x89\xe7\x95\x8c\xe5\x8e\x8b\xe5\x8a\x9b", true, &NetGatewaySuiteCases::stress}
};

/** 信号处理器只写标准信号标志，不执行I/O或清理
@param [in] signalNumber 系统中断信号
*/
static void requestCancel(int signalNumber)
{
    (void)signalNumber;
    g_cancelRequested = 1;
}

void netTestCheckpoint()
{
    if (g_cancelRequested != 0)
    {
        throw std::runtime_error("CANCELLED");
    }
    if (NetInterface::monotonicMilliseconds() >= g_deadline)
    {
        throw std::runtime_error("TIMEOUT");
    }
}

/** 解析严格正整数，不接受尾随垃圾或溢出
@param [in] text ASCII数字
@param [in] maximum 此入口接受的最大正整数
@return 合法编号；不合法抛出参数异常
*/
static int parseId(const std::string& text, unsigned long maximum = 10000)
{
    if (text.empty() || text.find_first_not_of("0123456789") != std::string::npos)
    {
        throw std::runtime_error("invalid case ID");
    }
    unsigned long value = std::strtoul(text.c_str(), nullptr, 10);
    if (value == 0 || value > maximum)
    {
        throw std::runtime_error("case ID out of range");
    }
    return static_cast<int>(value);
}

/** 解析逗号和范围选项，非法输入不退回全量
@param [in] text 例如1,3-5
@param [out] ids 去重编号集合
*/
static void parseSelection(const std::string& text, std::set<int>& ids)
{
    if (text.empty() || text[text.size() - 1] == ',')
    {
        throw std::runtime_error("empty selection");
    }
    std::istringstream input(text);
    std::string part;
    while (std::getline(input, part, ','))
    {
        size_t dash = part.find('-');
        int first = parseId(part.substr(0, dash));
        int last = dash == std::string::npos ? first : parseId(part.substr(dash + 1));
        if (last < first)
        {
            throw std::runtime_error("reversed range");
        }
        for (int id = first; id <= last; ++id)
        {
            ids.insert(id);
        }
    }
}

/** 为CSV引用文本并转义双引号
@param [in] value 待写UTF-8文本
@return 一个完整CSV字段
*/
static std::string csv(const std::string& value)
{
    std::string result = "\"";
    for (size_t index = 0; index < value.size(); ++index)
    {
        if (value[index] == '"')
        {
            result += '"';
        }
        result += value[index];
    }
    return result + "\"";
}

void NetGatewaySortTestEntries(std::vector<const NetGatewayTestEntry*>& entries, bool all)
{
    // 输入均为有效登记项；全量比较类型优先级，随后比较稳定ID。
    /** 按本次执行模式比较两个有效用例
    @param [in] left 左侧登记项，不可为空
    @param [in] right 右侧登记项，不可为空
    @return 全量时瞬时项优先，同类型及其他模式按稳定 ID 升序
    */
    std::sort(entries.begin(), entries.end(), [all](const NetGatewayTestEntry* left, const NetGatewayTestEntry* right) {
        if (all && left->m_stress != right->m_stress)
        {
            return !left->m_stress;
        }
        return left->m_id < right->m_id;
    });
}

NetGatewayTestReport::NetGatewayTestReport() :
m_handle(-1),
m_offset(0)
{

}

NetGatewayTestReport::~NetGatewayTestReport()
{
    close();
}

bool NetGatewayTestReport::open(const std::string& path)
{
    if (m_handle != -1 || path.empty() || path.find('\0') != std::string::npos)
    {
        return false;
    }
#ifdef __EMSCRIPTEN__
    m_handle = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
#else
    m_handle = CSystem::createObservedOutputFile(path.c_str());
#endif
    m_offset = 0;
    return m_handle != -1;
}

bool NetGatewayTestReport::write(const std::string& text)
{
    if (m_handle == -1 || text.size() > 16U * 1024U * 1024U ||
        m_offset > static_cast<uint64_t>(INT64_MAX) - text.size())
    {
        return false;
    }
#ifdef __EMSCRIPTEN__
    size_t written = 0;
    while (written < text.size())
    {
        const ssize_t result = ::write(static_cast<int>(m_handle), text.data() + written, text.size() - written);
        if (result < 0 && errno == EINTR)
        {
            continue;
        }
        if (result <= 0)
        {
            return false;
        }
        written += static_cast<size_t>(result);
    }
#else
    if (!CSystem::writeFileHandle(m_handle, m_offset, reinterpret_cast<const uint8_t*>(text.data()),
        static_cast<uint32_t>(text.size())))
    {
        return false;
    }
#endif
    m_offset += text.size();
    return true;
}

bool NetGatewayTestReport::isOpen() const
{
    return m_handle != -1;
}

bool NetGatewayTestReport::close()
{
    if (m_handle == -1)
    {
        return true;
    }
#ifdef __EMSCRIPTEN__
    const int handle = static_cast<int>(m_handle);
    m_handle = -1;
    return ::close(handle) == 0;
#else
    return CSystem::closeFileHandle(&m_handle);
#endif
}

/** 显式故障探针只验证runner，不登记为产品通过
@param [in] probe fail、timeout或cancel
*/
static void runnerProbe(const std::string& probe)
{
    if (probe == "timeout")
    {
        g_deadline = NetInterface::monotonicMilliseconds();
    }
    else if (probe == "cancel")
    {
        g_cancelRequested = 1;
    }
    netTestCheckpoint();
    throw std::runtime_error("INJECTED_FAILURE");
}

#if NET_GATEWAY_TEST_DESKTOP
/** 本程序入口将LibuvTcp接入通用宿主表；NetWork不选择具体实现
@return NI_OK或错误码
*/
static int32_t ConfigureGatewayHost()
{
    NetHostFunctions functions = {};
    functions.structSize = sizeof(functions);
    functions.version = 1;
    functions.create = NetSenderFacadePoolHost::create;
    functions.listen = LibuvTcp::hostListen;
    functions.connect = NetSenderFacadePoolHost::connect;
    functions.poll = LibuvTcp::hostPoll;
    functions.write = LibuvTcp::post;
    functions.pauseRead = LibuvTcp::hostPauseRead;
    functions.close = LibuvTcp::hostClose;
    functions.shutdown = LibuvTcp::hostShutdown;
    functions.destroy = LibuvTcp::hostDestroy;
    functions.localPort = LibuvTcp::hostLocalPort;
    functions.peerCount = LibuvTcp::hostPeerCount;
    functions.entropy = NetSenderFacadePoolHost::entropy;
    functions.execution.create = NetSenderFacadePoolHost::createLoop;
    functions.execution.exchange = LibuvTcp::hostLoopExchange;
    functions.execution.begin = LibuvTcp::hostLoopBegin;
    functions.execution.wait = LibuvTcp::hostLoopWait;
    functions.execution.wake = LibuvTcp::hostLoopWake;
    functions.execution.destroy = LibuvTcp::hostLoopDestroy;
    return NetWork::configureHost(functions);
}

#endif

/** 运行指定测试并落盘；没有选择时仅列用法
@param [in] argc 命令行项数
@param [in] argv 参数，包括--cases=<编号>/--instant/--stress/--all及--report=<路径>
@return 0通过，1测试失败/取消，2参数错误，3报告失败
*/
int main(int argc, char** argv)
{
#if NET_GATEWAY_TEST_DESKTOP
    if (argc == 2)
    {
        const char* options[] = {"--worker-wake=1", "--worker-wake=2", "--worker-wake=3", "--worker-wake=4"};
        for (uint32_t mode = 0; mode < 4; ++mode)
        {
            if (std::strcmp(argv[1], options[mode]) == 0)
            {
                return NetHostExecutionTest::workerWake(mode + 1);
            }
        }
    }
    // 必须先于默认宿主登记；每种故障均在本轮拥有的全新进程内注入。
    if (argc == 2)
    {
        for (uint32_t mode = 1; mode <= 3; ++mode)
        {
            const char* options[] = {"--worker-execution-fault=1", "--worker-execution-fault=2", "--worker-execution-fault=3"};
            if (std::strcmp(argv[1], options[mode - 1]) == 0)
            {
                return NetHostExecutionTest::workerFault(mode);
            }
        }
    }
#if defined(STATIC_LIB)
    if (argc == 3 && std::strcmp(argv[1], "--hub-stop-fixture") == 0)
    {
        const bool partial = std::strcmp(argv[2], "partial") == 0;
        if (!partial && std::strcmp(argv[2], "managed") != 0 && std::strcmp(argv[2], "external") != 0) { return 2; }
        try { return NetSenderHubStopTest::child(std::strcmp(argv[2], "external") == 0, partial); }
        catch (...) { return 1; }
    }
#endif
    if (argc == 2 && std::strcmp(argv[1], "--fixture-authority") == 0)
    {
        if (NetGatewayProcessSystem::scope().empty())
        {
            return 2;
        }
        uint32_t size = 0;
        const uint8_t* authority = NetInterface::trustAuthority(&size);
        return authority != nullptr && size > 1 && authority[size - 1] == 0 &&
            std::fwrite(authority, 1, size - 1, stdout) == size - 1 ? 0 : 1;
    }
    if (argc == 2 && std::strcmp(argv[1], "--fixture-selfcheck") == 0)
    {
        if (NetGatewayProcessSystem::scope().empty())
        {
            return 2;
        }
        std::puts("NET_GATEWAY_ISOLATED_FIXTURE Test");
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "--cleanup-fixture-scope") == 0)
    {
        // 仅测试父进程在所属子树退出后调用；拒绝无作用域和仍被占用的租约。
        return NetGatewayProcessSystem::cleanupScope(NetGatewayProcessSystem::scope()) ? 0 : 1;
    }
    if (argc == 5 && std::strcmp(argv[1], "--sender-prepared-child") == 0)
    {
        try
        {
            std::vector<std::string> args;
            if (!CSystem::commandArguments(argc, argv, args) || args.size() != 4) { return 2; }
            return SenderPreparedLinkCase::child(parseId(args[1], INT32_MAX), args[2], parseId(args[3], 6) - 1);
        }
        catch (const std::exception& error) { std::fprintf(stderr, "Prepared link child: %s\n", error.what()); return 1; }
    }
    if (argc == 3 && std::strcmp(argv[1], "--sender-prepared-audit") == 0)
    {
        try
        {
            std::vector<std::string> args;
            if (!CSystem::commandArguments(argc, argv, args) || args.size() != 2) { return 2; }
            NetInterfaceLinkTestIdentity identity;
            if (!identity.loadUtf8(args[1].c_str())) { return 2; }
            SenderPreparedLinkCase::run(identity, args[1]);
            return 0;
        }
        catch (const std::exception& error) { std::fprintf(stderr, "Prepared link: %s\n", error.what()); return 1; }
    }
    if (argc == 4 && std::strcmp(argv[1], "--sender-order-child") == 0)
    {
        try
        {
            std::vector<std::string> args;
            if (!CSystem::commandArguments(argc, argv, args) || args.size() != 3) { return 2; }
            return NetSenderLinkOrderCase::child(parseId(args[1], INT32_MAX), args[2]);
        }
        catch (const std::exception& error) { std::fprintf(stderr, "Sender order child: %s\n", error.what()); return 1; }
    }
    if (argc > 1 && std::strcmp(argv[1], "--build-tests") == 0)
    {
        try { return NetTestBuild::run(argc, argv); }
        catch (const std::exception& error) { std::fprintf(stderr, "Test build failed: %s\n", error.what()); return 1; }
        catch (...) { std::fputs("Test build failed with an unexpected exception\n", stderr); return 1; }
    }
    if (argc > 1 && std::strcmp(argv[1], "--batch") == 0)
    {
        try { return NetTestBatch::run(argc, argv); }
        catch (const std::exception& error) { std::fprintf(stderr, "Batch failed: %s\n", error.what()); return 1; }
        catch (...) { std::fputs("Batch failed with an unexpected exception\n", stderr); return 1; }
    }
    if (argc > 1 && std::strncmp(argv[1], "--process-fixture=", 18) == 0)
    {
        return NetGatewayProcessSuite::run(argc, argv);
    }
    if (argc > 1 && std::strcmp(argv[1], "--test-process-probe") == 0)
    {
        return NetRunnerSelfTest::processProbe(argc, argv);
    }
    if (argc > 1 && std::strcmp(argv[1], "--runner-selfcheck") == 0)
    {
        try
        {
            return NetRunnerSelfTest::run(argc, argv);
        }
        catch (const std::exception& error)
        {
            std::fprintf(stderr, "Runner self-check failed: %s\n", error.what());
            return 1;
        }
        catch (...)
        {
            std::fputs("Runner self-check failed with an unexpected exception\n", stderr);
            return 1;
        }
    }
    if (argc == 2 && std::strcmp(argv[1], "--host-execution-test") == 0)
    {
        return NetHostExecutionTest::run();
    }
    if ((argc == 7 || argc == 8) && std::strcmp(argv[1], "--gateway-performance") == 0)
    {
        return NetGatewayPerformanceTest::run(argc - 1, argv + 1);
    }
    const std::string executable = CSystem::currentExecutablePathUtf8();
    if (argc > 1 && std::strcmp(argv[1], "--client-host") == 0)
    {
        // 隔离租约和守护仅在测试翻译单元生效，不复用用户正在运行的网关。
        return NetClientManagerTest::host(argc, argv);
    }
    if (argc > 1 && std::strcmp(argv[1], "--node-host") == 0)
    {
        return NetServerManagerTest::host(argc, argv);
    }
    const std::string name = executable.substr(executable.find_last_of("/\\") + 1);
    if (name == "NetGatewayTestClient.exe" || name == "NetGatewayTestClient")
    {
        return NetClientManagerTest::host(argc, argv);
    }
    if (name == "NetGatewayTestNode.exe" || name == "NetGatewayTestNode")
    {
        return NetServerManagerTest::host(argc, argv);
    }
    if (argc > 1 && std::strcmp(argv[1], "--client-stack-host") == 0)
    {
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments))
        {
            return 2;
        }
        arguments.erase(arguments.begin());
        return NetGatewayClientStackTest::run(arguments);
    }
    if (argc > 3 && std::strcmp(argv[1], "--manager-unit-child") == 0)
    {
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments))
        {
            return 2;
        }
        return NetClientManagerTest::child(arguments);
    }
    if (argc == 2 && std::string(argv[1]).compare(0, 19, "--isolated-manager=") == 0)
    {
        const std::string kind = std::string(argv[1]).substr(19);
        if (kind.compare(0, 5, "task-") == 0)
        {
            return NetGatewayTaskTest::check(kind.substr(5));
        }
        const std::string root = CSystem::joinPath(CSystem::GetName(CSystem::currentExecutablePathUtf8(), 4),
            "manager-test-" + kind + "-" + std::to_string(CSystem::currentProcessPid()));
        if (kind == "tls-allocation") { return NetTlsAllocationTest::check(); }
        return kind == "client" ? NetClientManagerTest::check(root) : kind == "server" ? NetServerManagerTest::check(root) : 98;
    }
    if (argc == 2 && std::string(argv[1]).compare(0, 21, "--isolated-file-case=") == 0)
    {
        try
        {
            const std::string kind = std::string(argv[1]).substr(21);
            return kind == "facade" ? NetFileFacadeTest::check() : kind == "cache" ? NetDirectoryCacheTest::check() : 98;
        }
        catch (...)
        {
            return 99;
        }
    }
    if (ConfigureGatewayHost() != NI_OK || NetWork::configureNativeFileIo() != NI_OK)
    {
        return 4;
    }
    if (argc == 2 && (std::strcmp(argv[1], "--isolated-host-bridge") == 0 ||
        std::strcmp(argv[1], "--isolated-node-load") == 0 ||
        std::strcmp(argv[1], "--isolated-native-cleanup") == 0))
    {
        g_deadline = NetInterface::monotonicMilliseconds() + UINT64_C(20000);
        try
        {
            if (std::strcmp(argv[1], "--isolated-native-cleanup") == 0)
            {
                return NetNativeFileTestCases::cleanupAudit() ? 0 : 1;
            }
            return std::strcmp(argv[1], "--isolated-host-bridge") == 0 ?
                NetWorkHostBridgeTest::audit() : NetGatewayNodeLoadTest::check();
        }
        catch (const std::exception& error)
        {
            std::fprintf(stderr, "Isolated allocation audit failed: %s\n", error.what());
            return 1;
        }
        catch (...)
        {
            return 1;
        }
    }
    if (argc == 2 && std::strncmp(argv[1], "--isolated-allocation=", 22) == 0)
    {
        g_deadline = NetInterface::monotonicMilliseconds() + UINT64_C(20000);
        try
        {
            return NetWorkConcurrencyTestCases::allocationAudit(argv[1] + 22);
        }
        catch (...)
        {
            return 1;
        }
    }
    if (argc == 2 && std::strcmp(argv[1], "--isolated-resource-cycles") == 0)
    {
        g_deadline = NetInterface::monotonicMilliseconds() + UINT64_C(1000) * (NetWorkConcurrencyTestCases::RESOURCE_CYCLES_SECONDS - 5);
        try
        {
            NetWorkConcurrencyTestCases::lifecycleCycles();
            return 0;
        }
        catch (const std::exception& error)
        {
            std::fprintf(stderr, "Resource cycles failed: %s\n", error.what());
            return 1;
        }
        catch (...)
        {
            std::fputs("Resource cycles failed with an unexpected exception\n", stderr);
            return 1;
        }
    }
    if (argc == 4 && std::string(argv[1]).compare(0, 12, "--self-test-") == 0)
    {
        return NetGatewayProcessProbe::run(argc, argv);
    }

    if (argc == 2 && std::string(argv[1]).compare(0, 12, "--ipc-audit=") == 0)
    {
        g_deadline = NetInterface::monotonicMilliseconds() + UINT64_C(10000);
        try { return NetInterfaceIpcTestCases::auditChild(std::string(argv[1]).substr(12)); }
        catch (...) { return 97; }
    }
#endif
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    if (argc > 1 && std::string(argv[1]) == "--service-proxy-audit")
    {
        return NetSenderServiceProxyTest::audit();
    }
    if (argc > 1 && std::string(argv[1]) == "--service-queue-audit")
    {
        return NetWorkConcurrencyTestCases::serviceQueueMemoryAudit();
    }
    if (argc == 3 && std::strcmp(argv[1], "--sender-link-audit") == 0)
    {
        try
        {
            std::vector<std::string> args;
            if (!CSystem::commandArguments(argc, argv, args) || args.size() != 2) { return 2; }
            return NetLinkTestCases::senderDrainAudit(args[1].c_str());
        }
        catch (const std::exception& error) { std::fprintf(stderr, "Sender link audit: %s\n", error.what()); return 98; }
        catch (...) { return 98; }
    }
    if (argc == 3 && (std::string(argv[1]) == "--link-input-audit" ||
        std::string(argv[1]) == "--link-output-audit" || std::string(argv[1]) == "--link-auth-audit"))
    {
        try
        {
            if (std::string(argv[1]) == "--link-auth-audit")
            {
                return NetLinkTestCases::authenticationAudit(argc - 1, argv + 1);
            }
            if (std::string(argv[1]) == "--link-output-audit")
            {
                return NetLinkTestCases::outputQueueAudit(argc - 1, argv + 1);
            }
            return NetLinkTestCases::inputDrainAudit(argc - 1, argv + 1);
        }
        catch (...)
        {
            return 98;
        }
    }
    if (argc == 2 && std::string(argv[1]) == "--client-launch-probe")
    {
        try
        {
            uint32_t pid = 0;
            const int32_t result = NetSenderGatewayLaunch::ensure(pid);
            std::printf("CLIENT_LAUNCH result=%d pid=%u\n", result, pid);
            if (result == NI_NOT_FOUND)
            {
                return 0;
            }
            NetSenderGatewaySupervisor observer;
            NetSenderGatewayRuntime runtime = {};
            const uint32_t self = CSystem::currentProcessPid();
            uint64_t birth = 0, ticket = 0;
            if (result != NI_OK || !CSystem::processIdentity(self, birth) ||
                observer.open(false) != NI_OK || observer.query(runtime) != NI_OK ||
                observer.ticket(self, birth, ticket) != NI_OK)
            {
                return 1;
            }
            const uint64_t epoch = runtime.m_epoch;
            const uint64_t begin = CSystem::monotonicMilliseconds();
            while (CSystem::monotonicMilliseconds() - begin < 10000)
            {
                if (NetSenderGatewayLaunch::poll() < NI_OK ||
                    observer.queryBound(self, birth, epoch, ticket, runtime) != NI_OK)
                {
                    return 1;
                }
                if (runtime.m_phase == 2 && (runtime.m_flags & 4U) != 0 &&
                    NetSenderGatewaySupervisor::alive(runtime.m_guardPid, runtime.m_guardBirth) == 1 &&
                    NetSenderGatewaySupervisor::alive(runtime.m_managerPid, runtime.m_managerBirth) == 1)
                {
                    std::printf("CLIENT_LAUNCH_READY pid=%u birth=%llu guard=%u guardBirth=%llu launch=%llu epoch=%llu\n",
                        runtime.m_managerPid, static_cast<unsigned long long>(runtime.m_managerBirth),
                        runtime.m_guardPid, static_cast<unsigned long long>(runtime.m_guardBirth),
                        static_cast<unsigned long long>(runtime.m_launch), static_cast<unsigned long long>(runtime.m_epoch));
                    return NetSenderGatewayLaunch::control(NET_SENDER_GATEWAY_DETACH) == NI_OK &&
                        NetSenderGatewayLaunch::poll() == NI_OK ? 0 : 1;
                }
                CSystem::Sleep(1);
            }
            return 1;
        }
        catch (...) { return 1; }
    }
    if (argc == 2 && std::string(argv[1]).compare(0, 22, "--unavailable-service=") == 0)
    {
        try { return NetGatewayClientTestProbe::unavailableMain(std::string(argv[1]).substr(22)); }
        catch (...) { return 67; }
    }
    if (argc == 2 && std::string(argv[1]).compare(0, 25, "--recovery-native-return=") == 0)
    {
        try { return NetGatewayClientTestProbe::recoveryMain(std::string(argv[1]).substr(25), false, 3); }
        catch (...) { return 66; }
    }
    if (argc == 2 && std::string(argv[1]).compare(0, 26, "--recovery-desktop-return=") == 0)
    {
        try { return NetGatewayClientTestProbe::recoveryMain(std::string(argv[1]).substr(26), true, 3); }
        catch (...) { return 66; }
    }
    if (argc == 2 && std::string(argv[1]).compare(0, 18, "--recovery-native=") == 0)
    {
        try { return NetGatewayClientTestProbe::recoveryMain(std::string(argv[1]).substr(18), false); }
        catch (...) { return 66; }
    }
    if (argc == 2 && std::string(argv[1]).compare(0, 19, "--recovery-desktop=") == 0)
    {
        try { return NetGatewayClientTestProbe::recoveryMain(std::string(argv[1]).substr(19), true); }
        catch (...) { return 66; }
    }
    if (argc == 2 && (std::string(argv[1]).compare(0, 15, "--file-service=") == 0 ||
        std::string(argv[1]).compare(0, 14, "--file-client=") == 0))
    {
        try
        {
            const bool server = std::string(argv[1]).compare(0, 15, "--file-service=") == 0;
            return NetFileGatewayProbe::run(server, parseId(std::string(argv[1]).substr(server ? 15 : 14), 2147483647UL));
        }
        catch (const std::exception& error) { std::fprintf(stderr, "file gateway probe: %s\n", error.what()); return 84; }
        catch (...) { return 84; }
    }
    if (argc == 2 && std::string(argv[1]).compare(0, 17, "--account-client=") == 0)
    {
#ifdef NET_GATEWAY_TEST_ACCOUNT
        try { return NetAccountGatewayProbe::run(parseId(std::string(argv[1]).substr(17), 2147483647UL)); }
        catch (const std::exception& error) { std::fprintf(stderr, "account client: %s\n", error.what()); return 73; }
        catch (...) { return 73; }
#else
        std::fprintf(stderr, "Account integration requires an Account SDK rebuilt for this NetSender API and NET_GATEWAY_TEST_ACCOUNT.\n");
        return 73;
#endif
    }
    if (argc == 2 && std::string(argv[1]).compare(0, 17, "--desktop-client=") == 0)
    {
        try { return NetServiceTestCases::desktopClientMain(parseId(std::string(argv[1]).substr(17), 2147483647UL)); }
        catch (...) { return 55; }
    }
    if (argc == 3 && std::string(argv[1]).compare(0, 21, "--standalone-service=") == 0 &&
        std::string(argv[2]).compare(0, 18, "--service-product=") == 0)
    {
        try
        {
            const std::string product = std::string(argv[2]).substr(18);
            if (product != "0" && product != "4") return 56;
            return NetServiceTestCases::standaloneMain(parseId(std::string(argv[1]).substr(21), 2147483647UL),
                product == "0" ? 0 : 4);
        }
        catch (const std::exception& error) { std::fprintf(stderr, "standalone service: %s\n", error.what()); return 57; }
        catch (...) { return 57; }
    }
    if (argc == 4 && std::string(argv[1]).compare(0, 16, "--service-child=") == 0 &&
        std::string(argv[2]).compare(0, 18, "--service-product=") == 0 &&
        std::string(argv[3]).compare(0, 15, "--service-mode=") == 0)
    {
        try
        {
            const std::string product = std::string(argv[2]).substr(18);
            return NetServiceTestCases::childMain(parseId(std::string(argv[1]).substr(16), 2147483647UL),
                product == "0" ? 0 : parseId(product, 4), parseId(std::string(argv[3]).substr(15), 3));
        }
        catch (...)
        {
            return 46;
        }
    }
    if (argc == 2 && std::string(argv[1]).compare(0, 18, "--raw-local-child=") == 0)
    {
        try { return NetRawLocalTestCases::childMain(parseId(std::string(argv[1]).substr(18), 2147483647UL)); }
        catch (const std::exception& error) { std::fprintf(stderr, "raw local child: %s\n", error.what()); return 1; }
        catch (...) { return 1; }
    }
    if (argc == 2 && std::string(argv[1]).compare(0, 21, "--service-grant-test=") == 0)
    {
        try { return NetLinkLocalTestProbe::serviceGrantChildMain(parseId(std::string(argv[1]).substr(21), 2147483647UL)); }
        catch (...) { return 1; }
    }
    if (argc == 2 && std::string(argv[1]).compare(0, 21, "--managed-local-test=") == 0)
    {
        try { return NetLinkLocalTestProbe::childMain(parseId(std::string(argv[1]).substr(21), 2147483647UL)); }
        catch (...) { return 1; }
    }
    if (argc == 2 && std::string(argv[1]).compare(0, 22, "--service-client-test=") == 0)
    {
        try { return NetGatewayClientTestProbe::childMain(parseId(std::string(argv[1]).substr(22), 2147483647UL)); }
        catch (...) { return 1; }
    }
    if (argc == 2 && std::strcmp(argv[1], "--sender-wait-performance") == 0)
    {
        try { return NetSenderSmallPerformanceTest::run(true); }
        catch (const std::exception& error) { std::fprintf(stderr, "Wait CPU benchmark: %s\n", error.what()); return 1; }
    }
    if (argc == 2 && std::strcmp(argv[1], "--sender-small-performance") == 0)
    {
        try { return NetSenderSmallPerformanceTest::run(); }
        catch (const std::exception& error) { std::fprintf(stderr, "Small benchmark: %s\n", error.what()); return 1; }
    }
    if (argc == 2 && std::string(argv[1]).compare(0, 24, "--facade-service-client=") == 0)
    {
        try
        {
            const std::string pid = std::string(argv[1]).substr(24);
            return NetGatewayClientTestProbe::facadeMain(pid == "0" ? 0 : parseId(pid, 2147483647UL));
        }
        catch (...) { return 1; }
    }
    if (argc == 3 && std::string(argv[1]).compare(0, 14, "--local-child=") == 0 &&
        std::string(argv[2]).compare(0, 13, "--local-mode=") == 0)
    {
        try
        {
            return NetLocalTestCases::childMain(parseId(std::string(argv[1]).substr(14), 2147483647UL),
                parseId(std::string(argv[2]).substr(13), 3));
        }
        catch (...)
        {
            return 25;
        }
    }
    if (argc == 2 && std::string(argv[1]).compare(0, 12, "--ipc-child=") == 0)
    {
        try
        {
            return NetInterfaceIpcTestCases::childMain(parseId(std::string(argv[1]).substr(12), 2147483647UL));
        }
        catch (...)
        {
            return 12;
        }
    }
#endif
    std::signal(SIGINT, requestCancel);
    std::signal(SIGTERM, requestCancel);
    std::set<int> ids;
    std::string mode;
    std::string reportPath;
    std::string probe;
    bool list = false;
    try
    {
#if defined(_WIN32) && NET_GATEWAY_TEST_DESKTOP
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments)) { return 2; }
#else
        const std::vector<std::string> arguments(argv + 1, argv + argc);
#endif
        for (const std::string& arg : arguments)
        {
            if (arg == "--list")
            {
                if (list) throw std::runtime_error("duplicate list option");
                list = true;
            }
            else if (arg.compare(0, 9, "--report=") == 0)
            {
                if (!reportPath.empty() || arg.size() == 9)
                    throw std::runtime_error("empty or duplicate report option");
                reportPath = arg.substr(9);
            }
            else if (arg.compare(0, 15, "--runner-probe=") == 0)
            {
                if (!probe.empty()) throw std::runtime_error("duplicate runner probe");
                probe = arg.substr(15);
                if (probe != "fail" && probe != "timeout" && probe != "cancel")
                {
                    throw std::runtime_error("unknown runner probe");
                }
            }
            else if (arg.compare(0, 8, "--cases=") == 0)
            {
                if (!mode.empty())
                {
                    throw std::runtime_error("choose one selection mode");
                }
                mode = "cases";
                parseSelection(arg.substr(8), ids);
            }
            else if (arg == "--instant" || arg == "--stress" || arg == "--all")
            {
                if (!mode.empty())
                {
                    throw std::runtime_error("choose one selection mode");
                }
                mode = arg;
            }
            else
            {
                throw std::runtime_error("unknown argument: " + arg);
            }
        }
        if (list && !mode.empty()) throw std::runtime_error("list must be isolated");
        if (!probe.empty() && (!mode.empty() || list))
        {
            throw std::runtime_error("runner probe must be isolated");
        }
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << std::endl;
        return 2;
    }
    std::vector<const NetGatewayTestEntry*> selected;
    for (size_t index = 0; index < sizeof(g_tests) / sizeof(g_tests[0]); ++index)
    {
        const NetGatewayTestEntry& entry = g_tests[index];
        if (list || (mode == "cases" && ids.count(entry.m_id) != 0) || mode == "--all" ||
            (mode == "--instant" && !entry.m_stress) || (mode == "--stress" && entry.m_stress))
        {
            selected.push_back(&entry);
        }
    }
    NetGatewaySortTestEntries(selected, mode == "--all");
    if (list)
    {
        for (size_t index = 0; index < selected.size(); ++index)
            std::cout << selected[index]->m_id << " " << selected[index]->m_name << " "
                << (selected[index]->m_stress ? "stress" : "instant") << std::endl;
        return 0;
    }
    if ((mode == "cases" && selected.size() != ids.size()) ||
        (selected.empty() && probe.empty()))
    {
        std::cerr << "Use --list, --cases=1,3-5, --instant, --stress or --all." << std::endl;
        return 2;
    }
    NetGatewayTestReport report;
    if (!reportPath.empty() && (!report.open(reportPath) ||
        !report.write("id,name,state,duration_ms,detail\n")))
    {
        std::cerr << "Cannot create or write new report." << std::endl;
        return 3;
    }
    size_t passed = 0;
    size_t failed = 0;
    size_t cancelled = 0;
    size_t skipped = 0;
    size_t total = probe.empty() ? selected.size() : 1;
    for (size_t index = 0; index < total; ++index)
    {
        int id = probe.empty() ? selected[index]->m_id : 9001;
        const char* name = probe.empty() ? selected[index]->m_name : "runner probe";
        bool stress = probe.empty() && selected[index]->m_stress;
        const uint64_t start = NetInterface::monotonicMilliseconds();
        const uint32_t timeoutSeconds = probe.empty() && selected[index]->m_timeoutSeconds != 0 ?
            selected[index]->m_timeoutSeconds : (stress ? 30U : 10U);
        g_deadline = start + UINT64_C(1000) * timeoutSeconds;
        std::string state = "PASS";
        std::string detail;
        if (g_cancelRequested != 0)
        {
            state = "NOT_RUN";
            detail = "cancelled before start";
            ++skipped;
        }
        else
        {
            try
            {
                if (probe.empty())
                {
                    selected[index]->m_run();
                }
                else
                {
                    runnerProbe(probe);
                }
                netTestCheckpoint();
                ++passed;
            }
            catch (const std::exception& error)
            {
                detail = error.what();
                if (g_cancelRequested != 0 && detail == "CANCELLED")
                {
                    state = "CANCELLED";
                    ++cancelled;
                }
                else
                {
                    state = "FAIL";
                    ++failed;
                }
            }
            catch (...)
            {
                state = "FAIL";
                detail = "unknown exception";
                ++failed;
            }
        }
        const uint64_t elapsed = NetInterface::monotonicMilliseconds() - start;
        std::cout << id << " " << name << " " << state << " " << elapsed << "ms " << detail << std::endl;
        if (report.isOpen())
        {
            const std::string row = CStringManager::Format("%d,%s,%s,%llu,%s\n", id,
                csv(name).c_str(), state.c_str(), static_cast<unsigned long long>(elapsed), csv(detail).c_str());
            if (!report.write(row))
            {
                return 3;
            }
        }
    }
    std::cout << "TOTAL=" << total << " PASS=" << passed << " FAIL=" << failed
        << " CANCELLED=" << cancelled << " NOT_RUN=" << skipped << std::endl;
    if (report.isOpen())
    {
        const std::string summary = CStringManager::Format(
            "TOTAL,%llu,PASS,%llu,FAIL,%llu,CANCELLED,%llu,NOT_RUN,%llu\n",
            static_cast<unsigned long long>(total), static_cast<unsigned long long>(passed),
            static_cast<unsigned long long>(failed), static_cast<unsigned long long>(cancelled),
            static_cast<unsigned long long>(skipped));
        const bool written = report.write(summary);
        const bool closed = report.close();
        if (!written || !closed)
        {
            return 3;
        }
    }
    return failed == 0 && cancelled == 0 && skipped == 0 ? 0 : 1;
}