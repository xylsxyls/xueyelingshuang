#include "NetSenderServiceConfigCases.h"
#include "NetSenderTestReport.h"
#include "NetSender/NetSenderServiceGatewayState.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "NetSenderTlsCase.h"
#include "CEncodeDecode/CEncodeDecodeAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "PlatformTest/PlatformTestAPI.h"
#include <cstdio>
#include <new>


#define SENDER_CONFIG_CHECK SENDER_TEST_CHECK

// 访问登记截止的类型声明见本测试头，实例化仅属于这个测试源文件。
template struct SenderGatewayStateAccess<&NetSenderServiceGateway::m_state>;
/** 验证直接服务配置能修改本次本机运输的 TLS 队列。
@param [in,out] context 本次配置的计数器及期望错误
@param [in,out] local 准备启动的实际本机运输
@return 成功配置时返回计数器指定的错误，否则返回 NI_PROTOCOL_ERROR
*/
static int32_t ConfigureSenderLocal(void* context, NetSenderLocal& local)
{
    SenderConfigProbe& probe = *static_cast<SenderConfigProbe*>(context);
    ++probe.m_calls;
    CEncodeDecodeTlsQueueLimits limits;
    if (!limits.set(8192, -1) || local.configureTlsQueueLimits(limits) != NI_OK) { return NI_PROTOCOL_ERROR; }
    return probe.m_result;
}

/** 验证管理链路的轮询配置及上层错误传播。
@param [in,out] context 本次配置的计数器及异常或返回值选择
@param [in,out] link 业务网关实际借用的认证链路
@return 回传配置指定的结果；预算契约不符为 NI_PROTOCOL_ERROR
*/
static int32_t ConfigureSenderLink(void* context, NetSenderLink& link)
{
    SenderConfigProbe& probe = *static_cast<SenderConfigProbe*>(context);
    ++probe.m_calls;
    if (link.configurePoll(0, 20) != NI_INVALID_ARGUMENT || link.configurePoll(2, 20) != NI_OK) { return NI_PROTOCOL_ERROR; }
    if (probe.m_result == NI_NO_MEMORY) { throw std::bad_alloc(); }
    return probe.m_result;
}

/** 配置托管服务的路由池，并把本次观察者传入下一级网关配置。
@param [in,out] context 本轮配置回调的共享计数器
@param [in,out] router 本轮端点路由器
@param [in,out] gateway 本轮服务网关
@return 网关配置结果；路由器设置失败返回 NI_PROTOCOL_ERROR
*/
static int32_t ConfigureSenderManaged(void* context, NetEndpointRouter& router, NetSenderServiceGateway& gateway)
{
    SenderConfigProbe& probe = *static_cast<SenderConfigProbe*>(context);
    ++probe.m_calls;
    NetEndpointPools pools;
    if (router.configurePools(pools) != NI_OK) { return NI_PROTOCOL_ERROR; }
    NetSenderServiceGatewayConfig policy;
    policy.m_context = context;
    policy.m_configureLink = ConfigureSenderLink;
    return gateway.configure(policy);
}

/** 运行独立链接当前服务实现的白盒夹具；用例失败须保留子进程输出。
@return 子进程全部检查通过时返回 0
*/
static int SenderIdentityCleanup()
{
    std::string name = "NetSenderIdentityFixture";
#ifdef _WIN32
#ifdef _DEBUG
    name += "d";
#endif
    name += ".exe";
#endif
    const std::string executable = CSystem::joinPath(CSystem::GetName(CSystem::currentExecutablePathUtf8(), 4), name);
    std::string output;
    const int result = PlatformTest::runDesktopProcess({executable}, 15, output);
    if (result != 0)
    {
        throw SenderTestFailure(__FILE__, __LINE__, name + " returned " + std::to_string(result) + "\n" + output, result);
    }
    std::fputs(output.c_str(), stdout);
    return result;
}

/** 用例 13，验证服务策略字段、原子替换、组件配置和两种启动路径的错误传播。
@return 通过为 0，失败输出具体条件
*/
int SenderServiceConfiguration()
{
    SenderConfigProbe direct, managed;
    NetSenderLocalInbox directInbox, managedInbox;
    NetSenderService service(directInbox), other(managedInbox);
    NetSenderServiceConfig cfg;
    SENDER_CONFIG_CHECK(!cfg.m_context && !cfg.m_configureLocal && !cfg.m_configureManaged && !cfg.m_configureDependency &&
        cfg.m_registrationMs == 5000 && cfg.m_dependencyTlsMs == 5000 && cfg.m_dependencyHandshakeMs == 5000 &&
        cfg.m_dependencyCapabilities == 7 && cfg.m_dependencyChunk == 65536 && cfg.m_retryInitialMs == 250 &&
        cfg.m_retryMaximumMs == 5000 && cfg.m_heartbeatMs == 15000 && cfg.m_idleMs == 45000 &&
        cfg.m_backpressureMs == 5000 && cfg.m_queueBudget == 32);
    cfg.m_context = &direct;
    cfg.m_configureLocal = ConfigureSenderLocal;
    cfg.m_registrationMs = 1;
    cfg.m_dependencyTlsMs = 100;
    cfg.m_dependencyHandshakeMs = 60000;
    cfg.m_dependencyCapabilities = 1;
    cfg.m_dependencyChunk = 1024;
    cfg.m_retryInitialMs = cfg.m_retryMaximumMs = 1;
    cfg.m_heartbeatMs = cfg.m_backpressureMs = cfg.m_queueBudget = 1;
    cfg.m_idleMs = 2;
    SENDER_CONFIG_CHECK(service.configure(cfg) == NI_OK);
    uint32_t NetSenderServiceConfig::* fields[] = {&NetSenderServiceConfig::m_registrationMs,
        &NetSenderServiceConfig::m_dependencyTlsMs, &NetSenderServiceConfig::m_dependencyHandshakeMs,
        &NetSenderServiceConfig::m_dependencyCapabilities, &NetSenderServiceConfig::m_dependencyChunk,
        &NetSenderServiceConfig::m_retryInitialMs, &NetSenderServiceConfig::m_retryMaximumMs,
        &NetSenderServiceConfig::m_heartbeatMs, &NetSenderServiceConfig::m_idleMs,
        &NetSenderServiceConfig::m_backpressureMs, &NetSenderServiceConfig::m_queueBudget};
    for (auto field : fields)
    {
        NetSenderServiceConfig invalid(cfg);
        invalid.m_context = &managed;
        invalid.*field = 0;
        SENDER_CONFIG_CHECK(service.configure(invalid) == NI_INVALID_ARGUMENT);
    }
    const uint32_t publicType = 37, zero = 0;
    SENDER_CONFIG_CHECK(service.configureCompression(&publicType, 1) == NI_OK &&
        service.configureCompression(&zero, 1) == NI_INVALID_ARGUMENT &&
        service.configureCompression(nullptr, 1) == NI_INVALID_ARGUMENT && service.configureCompression(nullptr, 0) == NI_OK);
    SENDER_CONFIG_CHECK(service.configureDependencyCompression(&publicType, 1) == NI_OK &&
        service.configureDependencyCompression(&zero, 1) == NI_INVALID_ARGUMENT && service.configureDependencyCompression(nullptr, 0) == NI_OK);
    NetSenderServiceProxy proxy(service);
    SENDER_CONFIG_CHECK(proxy.configureCancelTimeout(0) == NI_INVALID_ARGUMENT && proxy.configureCancelTimeout(29) == NI_OK);
    NetBufferPoolConfig proxyBodies;
    LockFreeHashMapPoolConfig proxyRecords;
    proxyRecords.initialCapacity = 1;
    proxyRecords.maximumCapacity = 1;
    SENDER_CONFIG_CHECK(proxy.configurePools(proxyBodies, proxyRecords) == NI_OK);
    uint8_t rpcBytes[32] = {};
    uint32_t encoded = 0;
    SENDER_CONFIG_CHECK(NetInterfaceRpc::encode(NI_REQUEST, 5000, 0, nullptr, 0, rpcBytes, sizeof(rpcBytes), encoded) == NI_OK);
    NetInterfaceOrigin origin = {};
    origin.m_endpoint = 1;
    NetInterfaceFrame rpc = {};
    rpc.m_kind = NI_REQUEST;
    rpc.m_requestId = 1;
    rpc.m_messageType = 9;
    rpc.m_productId = 1;
    rpc.m_payload = rpcBytes;
    rpc.m_payloadSize = encoded;
    NetExecution execution;
    NetSenderExecutionScope scope(execution);
    execution.begin();
    proxy.poll();
    SENDER_CONFIG_CHECK(execution.remainingWaitMs(100) == 100);
    SENDER_CONFIG_CHECK(proxy.accept(rpc, origin) && proxy.valid() && proxy.configureCancelTimeout(17) == NI_INVALID_STATE);
    SENDER_CONFIG_CHECK(execution.remainingWaitMs(100) == 0);
    execution.begin();
    rpc.m_requestId = 2;
    SENDER_CONFIG_CHECK(!proxy.accept(rpc, origin) && proxy.valid() && execution.remainingWaitMs(100) == 100);
    proxy.reset();
    SENDER_CONFIG_CHECK(proxy.accept(rpc, origin) && proxy.valid());
    NetInterfaceTlsOptions tls = {};
    uint8_t secret[32] = {};
    SENDER_CONFIG_CHECK(service.connect(1, tls, 1, secret, &direct) == NI_NOT_FOUND);
    SENDER_CONFIG_CHECK(direct.m_calls == 1 && managed.m_calls == 0 && !service.poll() && service.endpoint() == 0);
    cfg.m_context = &managed;
    cfg.m_configureManaged = ConfigureSenderManaged;
    managed.m_result = NI_NO_MEMORY;
    NetBufferPoolConfig bodies;
    LockFreeHashMapPoolConfig records;
    SENDER_CONFIG_CHECK(other.configureQueuePools(bodies, records) == NI_OK && other.configure(cfg) == NI_OK);
    SENDER_CONFIG_CHECK(other.configureCompression(&publicType, 1) == NI_OK && other.configureDependencyCompression(&publicType, 1) == NI_OK);
    SENDER_CONFIG_CHECK(other.connectManaged(1, 27, SenderUnusedProof, nullptr, &direct, 0) == NI_INVALID_ARGUMENT &&
        managed.m_calls == 0 && !other.poll() && other.endpoint() == 0);
    SENDER_CONFIG_CHECK(other.connectManaged(1, 27, SenderUnusedProof, nullptr, &managed) == NI_NO_MEMORY);
    SENDER_CONFIG_CHECK(managed.m_calls == 2 && direct.m_calls == 1 && !other.poll() && other.endpoint() == 0);
    managed.m_result = NI_CANCELLED;
    SENDER_CONFIG_CHECK(other.connectManaged(1, 27, SenderUnusedProof, nullptr, &direct) == NI_CANCELLED &&
        managed.m_calls == 4 && !other.poll() && other.endpoint() == 0);
    SENDER_CONFIG_CHECK(other.configure(cfg) == NI_OK);
    other.shutdown();
    service.shutdown();
    SENDER_CONFIG_CHECK(service.configure(cfg) == NI_INVALID_STATE && service.configureCompression(nullptr, 0) == NI_INVALID_STATE);
    SENDER_CONFIG_CHECK(!direct.m_events && !managed.m_events);
    return 0;
}

/** 用例 14，验证网关默认值、所有预算边界及实际管理 Link 回调。
@return 通过为 0，失败输出具体条件
*/
int SenderGatewayConfiguration()
{
    SENDER_CONFIG_CHECK(SenderIdentityCleanup() == 0);
    SenderConfigProbe first, second;
    NetSenderLocalInbox a, b;
    NetSenderServiceGateway one(a), two(b);
    NetSenderServiceGatewayConfig cfg;
    SENDER_CONFIG_CHECK(!cfg.m_context && !cfg.m_configureLink && cfg.m_managementTlsMs == 5000 &&
        cfg.m_registrationMs == 5000 && cfg.m_clientTlsMs == 5000 && cfg.m_handshakeMs == 5000 && cfg.m_capabilities == 31 && cfg.m_chunk == 65536 &&
        cfg.m_backpressureMs == 5000 && cfg.m_closeMs == 2000 && cfg.m_idleMs == 45000 && cfg.m_readFrames == 576 &&
        cfg.m_readBytes == 2097152 && cfg.m_writeRecords == 32);
    cfg.m_context = &first;
    cfg.m_configureLink = ConfigureSenderLink;
    cfg.m_managementTlsMs = cfg.m_clientTlsMs = 100;
    cfg.m_registrationMs = 1;
    cfg.m_handshakeMs = 60000;
    cfg.m_capabilities = 1;
    cfg.m_chunk = 1024;
    cfg.m_backpressureMs = cfg.m_closeMs = cfg.m_idleMs = cfg.m_readFrames = cfg.m_readBytes = cfg.m_writeRecords = 1;
    SENDER_CONFIG_CHECK(one.configure(cfg) == NI_OK);
    uint32_t NetSenderServiceGatewayConfig::* fields[] = {&NetSenderServiceGatewayConfig::m_managementTlsMs,
        &NetSenderServiceGatewayConfig::m_registrationMs, &NetSenderServiceGatewayConfig::m_clientTlsMs, &NetSenderServiceGatewayConfig::m_handshakeMs,
        &NetSenderServiceGatewayConfig::m_capabilities, &NetSenderServiceGatewayConfig::m_chunk,
        &NetSenderServiceGatewayConfig::m_backpressureMs, &NetSenderServiceGatewayConfig::m_closeMs,
        &NetSenderServiceGatewayConfig::m_idleMs, &NetSenderServiceGatewayConfig::m_readFrames,
        &NetSenderServiceGatewayConfig::m_readBytes, &NetSenderServiceGatewayConfig::m_writeRecords};
    for (auto field : fields)
    {
        NetSenderServiceGatewayConfig invalid(cfg);
        invalid.m_context = &second;
        invalid.*field = 0;
        SENDER_CONFIG_CHECK(one.configure(invalid) == NI_INVALID_ARGUMENT);
    }
    cfg.m_context = &second;
    second.m_result = NI_READY;
    SENDER_CONFIG_CHECK(two.configure(cfg) == NI_OK &&
        two.connect(1, 5, SenderUnusedProof, nullptr, &second) == NI_INVALID_STATE);
    CEncodeDecodeTlsQueueLimits unlimited;
    NetConnectionPoolConfig pools;
    LockFreeHashMapPoolConfig records;
    records.initialCapacity = 2;
    records.maximumCapacity = -1;
    SENDER_CONFIG_CHECK(unlimited.set(-1, 8192) && one.configureTlsQueueLimits(unlimited) == NI_OK &&
        one.configureConnectionPools(pools) == NI_OK && one.configureClientPool(records) == NI_OK);
    const uint32_t allowed = 38, invalid = 0;
    SENDER_CONFIG_CHECK(one.configureReceiveWindow(131072) == NI_OK && one.configureCompression(&allowed, 1) == NI_OK &&
        one.configureCompression(&invalid, 1) == NI_INVALID_ARGUMENT && one.configureCompression(nullptr, 0) == NI_OK);
    records.maximumCapacity = 0;
    SENDER_CONFIG_CHECK(one.configureClientPool(records) == NI_INVALID_ARGUMENT && one.configureReceiveWindow(0) == NI_INVALID_ARGUMENT);
    SENDER_CONFIG_CHECK(one.connect(1, 5, SenderUnusedProof, nullptr, &first) == NI_NOT_FOUND);
    SENDER_CONFIG_CHECK(first.m_calls == 1 && second.m_calls == 1 && !first.m_events && !second.m_events && !one.ready());
    NetSenderServiceGatewayState* state = one.*SenderTestState(SenderGatewayStateMember());
    SENDER_CONFIG_CHECK(state->m_window == 131072 && state->m_channels == UINT32_MAX &&
        state->m_clientPoolConfig->initialCapacity == 2 && state->m_tlsLimits.inputBytes() == -1 &&
        state->m_tlsLimits.outputBytes() == 8192 && state->m_config.m_readFrames == 1 &&
        state->m_config.m_context == &first && state->m_config.m_registrationMs == 1);
    state->m_listener = &first;
    state->m_phase = NET_SERVICE_REGISTERING;
    const NetInterfaceTlsOptions fixture = SenderTlsServer::options();
    state->m_key.assign(reinterpret_cast<const char*>(fixture.privateKey), fixture.privateKeySize - 1);
    NetExecution execution;
    NetSenderExecutionScope scope(execution);
    execution.begin();
    state->m_registrationDeadline = NetInterface::monotonicMilliseconds() + 30000;
    {
        NetExecution nested;
        NetSenderExecutionScope inner(nested);
        nested.begin();
        SENDER_CONFIG_CHECK(one.poll() && !first.m_events);
        const uint32_t nestedWait = nested.remainingWaitMs(60000);
        SENDER_CONFIG_CHECK(nestedWait > 0 && nestedWait <= 30000 && execution.remainingWaitMs(60000) == 60000);
    }
    SENDER_CONFIG_CHECK(one.poll() && !one.ready() && !first.m_events && state->m_key.size() == fixture.privateKeySize - 1);
    const uint32_t wait = execution.remainingWaitMs(60000);
    SENDER_CONFIG_CHECK(wait > 0 && wait <= 30000);
    execution.begin();
    state->m_registrationDeadline = NetInterface::monotonicMilliseconds();
    SENDER_CONFIG_CHECK(!one.poll() && !one.ready() && first.m_events == 1 && state->m_reason == NI_TIMEOUT &&
        state->m_key.empty() && one.configure(cfg) == NI_INVALID_STATE && !one.poll() && first.m_events == 1);
    SENDER_CONFIG_CHECK(execution.remainingWaitMs(60000) == 60000);
    return 0;
}
#undef SENDER_CONFIG_CHECK