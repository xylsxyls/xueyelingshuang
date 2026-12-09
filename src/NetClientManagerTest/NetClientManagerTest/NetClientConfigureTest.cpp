#include "NetClientManagerTest.h"
#include "NetClientConfigureTest.h"
#include "CSystem/CSystemAPI.h"
#include <cstdio>

// 核对配置的独立预期，失败输出位置并返回用例错误，不主动终止进程。
#define CHECK_CONFIG(expr)                                                  \
    do                                                                      \
    {                                                                       \
        if (!(expr))                                                        \
        {                                                                   \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
            return 1;                                                       \
        }                                                                   \
    } while (false)

// 只观察配置提交后的不可变快照，用于核对失败是否更换了当前代。
ClientSnapshotMember g_clientSnapshot = nullptr;
template struct ClientRegisterSnapshot<&NetClientManager::m_resources>;

std::shared_ptr<const NetClientResourceConfig> ClientTestConfiguredResources(const NetClientResourceConfig& source)
{
    NetClientManager& manager = NetClientManager::instance();
    if (!g_clientSnapshot || manager.configure(source) != NI_OK)
    {
        return nullptr;
    }
    const auto snapshot = manager.*g_clientSnapshot;
    return manager.configure(NetClientResourceConfig()) == NI_OK ? snapshot : nullptr;
}

/** 验证本位置的 IPC 接收器出厂形状
@param [in] local 仅在调用期间借用的独立本机配置
@return 全部出厂参数符合约定时 true
*/
static bool ClientReceiverDefaults(const NetClientLocalConfig& local)
{
    const NetSenderReceiverConfig& r = local.m_receiver;
    return local.m_reserve == 32 && !local.m_configure && r.m_bytes == 16452 && r.m_initial == 16 &&
        r.m_threshold == 0 && r.m_increment == 16 && r.m_idleSeconds == 60 && r.m_rounds == 31;
}

int TestClientConfigure()
{
    // 省略缓存参数时跟随程序目录；绝对路径覆盖默认值，不接触实际节点缓存。
    const std::string executableDirectory = CSystem::parentDirectoryUtf8(CSystem::currentExecutablePathUtf8());
    const std::string expectedCache = CSystem::joinPath(executableDirectory, "gatewaycache/nodes.cache");
    NetClientGatewayConfiguration defaults;
    std::vector<std::string> arguments;
    std::string stopFile;
    CHECK_CONFIG(!executableDirectory.empty() && NetClientGatewayConfiguration::parseArguments(arguments, defaults, stopFile) &&
        defaults.m_cachePath == expectedCache);
    NetClientGatewayConfiguration custom;
    const std::string customCache = CSystem::joinPath(executableDirectory, "explicit-nodes.cache");
    arguments.push_back("--cache-file=" + customCache);
    CHECK_CONFIG(NetClientGatewayConfiguration::parseArguments(arguments, custom, stopFile) &&
        custom.m_cachePath == customCache);

    NetClientManager& manager = NetClientManager::instance();
    NetClientResourceConfig source;
    const NetClientSessionConfig& s = source.m_session;
    const NetClientRelayConfig& r = source.m_relay;
    CHECK_CONFIG(g_clientSnapshot != nullptr && source.valid() && manager.configure(source) == NI_OK);
    CHECK_CONFIG(source.m_leaseWaitMs == 10000 && source.m_pollMs == 10 && source.m_waitMs == 100 && source.m_idleMs == 2 &&
        source.m_shutdownMs == 1 && !source.m_executor && ClientReceiverDefaults(s.m_local) && ClientReceiverDefaults(r.m_local));
    CHECK_CONFIG(!r.m_discoveryHostPools.m_enabled && !r.m_dialHostPools.m_enabled && !s.m_dialHostPools.m_enabled &&
        !r.m_configureDiscoveryHost && !r.m_configureDialHost && !s.m_configureDialHost && !s.m_configureSession);
    CHECK_CONFIG(r.m_host.m_peers.initialCapacity == 2 && r.m_transport.m_controlRecords.initialCapacity == 16 &&
        r.m_transport.m_dataRecords.initialCapacity == 16);
    CHECK_CONFIG(r.m_peers.initialCapacity == 2 && r.m_drainMs == 5000 && r.m_discoveryTlsMs == 0 &&
        s.m_localTlsMs == 10000 && s.m_remoteTlsMs == 10000 && s.m_localHandshakeMs == 5000 && s.m_remoteHandshakeMs == 5000 &&
        s.m_capabilities == 7 && s.m_requestsPerPeer == 32 && s.m_chunkBytes == 65536 && s.m_localCapabilities == 0 &&
        s.m_localRequestsPerPeer == 0 && s.m_localChunkBytes == 0 && s.m_reconnectMs == 1000 && s.m_drainMs == 5000 && s.m_cancelBudget == 16 && s.m_requestBudget == 64);

    std::shared_ptr<CTaskThreadConfig> thread(new CTaskThreadConfig());
    source.m_executor = thread;
    source.m_filePools.m_thread = thread;
    source.m_pollMs = 7;
    source.m_leaseWaitMs = 0;
    source.m_waitMs = 51;
    source.m_idleMs = 3;
    source.m_shutdownMs = 4;
    source.m_relay.m_drainMs = 89;
    source.m_relay.m_discoveryTlsMs = 101;
    source.m_session.m_localTlsMs = 102;
    source.m_session.m_remoteTlsMs = 103;
    source.m_session.m_localHandshakeMs = 104;
    source.m_session.m_remoteHandshakeMs = 105;
    source.m_session.m_reconnectMs = 111;
    source.m_session.m_drainMs = 47;
    source.m_session.m_cancelBudget = 1;
    source.m_session.m_requestBudget = 2;
    source.m_relay.m_discoveryHostPools.m_enabled = true;
    source.m_relay.m_dialHostPools.m_enabled = true;
    source.m_session.m_dialHostPools.m_enabled = true;
    source.m_relay.m_discoveryHostPools.m_pools.m_inputBudget = 21;
    source.m_relay.m_dialHostPools.m_pools.m_inputBudget = 22;
    source.m_session.m_dialHostPools.m_pools.m_inputBudget = 23;
    CHECK_CONFIG(manager.configure(source) == NI_OK);
    const auto previous = manager.*g_clientSnapshot;
    thread->m_taskBuckets = 0;
    source.m_pollMs = 3;
    source.m_relay.m_discoveryHostPools.m_pools.m_inputBudget = 0;
    CHECK_CONFIG(previous->m_executor->acceptsStartupTask() && previous->m_filePools.m_thread->acceptsStartupTask() &&
        previous->m_pollMs == 7 && previous->m_relay.m_discoveryHostPools.m_pools.m_inputBudget == 21 &&
        previous->m_relay.m_dialHostPools.m_pools.m_inputBudget == 22 && previous->m_session.m_dialHostPools.m_pools.m_inputBudget == 23);
    NetClientGatewayConfiguration generation(*previous);
    CHECK_CONFIG(generation.tlsOptions(true).handshakeTimeoutMs == 102 && generation.tlsOptions(false).handshakeTimeoutMs == 103 &&
        previous->m_leaseWaitMs == 0 && previous->m_waitMs == 51 && previous->m_idleMs == 3 && previous->m_shutdownMs == 4 &&
        previous->m_relay.m_drainMs == 89 && previous->m_relay.m_discoveryTlsMs == 101 &&
        previous->m_session.m_localHandshakeMs == 104 && previous->m_session.m_remoteHandshakeMs == 105 &&
        previous->m_session.m_reconnectMs == 111 && previous->m_session.m_drainMs == 47 && previous->m_session.m_cancelBudget == 1 && previous->m_session.m_requestBudget == 2);

    // 各项以独立的默认配置开始，拒绝之后核对同一份已提交快照。
/** 为非法配置表生成只修改当前字段的同步回调
@param [in,out] item 本次独立的默认配置；只将指定字段赋为表中非法值
*/
#define INVALID_FIELD(field, invalid) { #field, [](NetClientResourceConfig& item) { item.field = invalid; } }

    const ClientInvalidSetting invalid[] = {
        INVALID_FIELD(m_leaseWaitMs, 30001),
        INVALID_FIELD(m_pollMs, 0),
        INVALID_FIELD(m_waitMs, 0),
        INVALID_FIELD(m_idleMs, 0),
        INVALID_FIELD(m_shutdownMs, 0),
        INVALID_FIELD(m_relay.m_local.m_reserve, 0),
        INVALID_FIELD(m_session.m_local.m_reserve, 0),
        INVALID_FIELD(m_relay.m_local.m_receiver.m_bytes, 16451),
        INVALID_FIELD(m_relay.m_local.m_receiver.m_initial, 0),
        INVALID_FIELD(m_relay.m_local.m_receiver.m_threshold, -1),
        INVALID_FIELD(m_relay.m_local.m_receiver.m_increment, -1),
        INVALID_FIELD(m_relay.m_local.m_receiver.m_idleSeconds, -1),
        INVALID_FIELD(m_relay.m_local.m_receiver.m_rounds, -2),
        INVALID_FIELD(m_session.m_local.m_receiver.m_bytes, 16451),
        INVALID_FIELD(m_session.m_local.m_receiver.m_initial, 0),
        INVALID_FIELD(m_session.m_local.m_receiver.m_threshold, -1),
        INVALID_FIELD(m_session.m_local.m_receiver.m_increment, -1),
        INVALID_FIELD(m_session.m_local.m_receiver.m_idleSeconds, -1),
        INVALID_FIELD(m_session.m_local.m_receiver.m_rounds, -2),
        INVALID_FIELD(m_relay.m_drainMs, 0),
        INVALID_FIELD(m_relay.m_discoveryTlsMs, 99),
        INVALID_FIELD(m_relay.m_discovery.m_retryMs, 0),
        INVALID_FIELD(m_relay.m_discovery.m_refreshMs, 0),
        INVALID_FIELD(m_relay.m_discovery.m_responseMs, 0),
        INVALID_FIELD(m_relay.m_discovery.m_transport.m_host.m_eventBudget, 0),
        INVALID_FIELD(m_relay.m_discovery.m_transport.m_peers.directoryCapacity, 0),
        INVALID_FIELD(m_relay.m_host.m_eventBudget, 0),
        INVALID_FIELD(m_relay.m_host.m_input.m_classes[4].directoryCapacity, 0),
        INVALID_FIELD(m_relay.m_transport.m_dataRecords.directoryCapacity, 0),
        INVALID_FIELD(m_relay.m_transport.m_controlRecords.directoryCapacity, 0),
        INVALID_FIELD(m_relay.m_transport.m_stepBudget, 0),
        INVALID_FIELD(m_relay.m_transport.m_backpressureMs, 0),
        INVALID_FIELD(m_relay.m_transport.m_startupMs, 0),
        INVALID_FIELD(m_relay.m_peers.directoryCapacity, 0),
        INVALID_FIELD(m_session.m_peers.directoryCapacity, 0),
        INVALID_FIELD(m_session.m_requests.directoryCapacity, 0),
        INVALID_FIELD(m_session.m_files.directoryCapacity, 0),
        INVALID_FIELD(m_session.m_cancels.directoryCapacity, 0),
        INVALID_FIELD(m_session.m_products.directoryCapacity, 0),
        INVALID_FIELD(m_session.m_fileCancels.directoryCapacity, 0),
        INVALID_FIELD(m_session.m_bodies.m_classes[0].directoryCapacity, 0),
        INVALID_FIELD(m_session.m_transport.m_peers.directoryCapacity, 0),
        INVALID_FIELD(m_session.m_reconnectMs, 0),
        INVALID_FIELD(m_session.m_drainMs, 0),
        INVALID_FIELD(m_session.m_cancelBudget, 0),
        INVALID_FIELD(m_session.m_requestBudget, 0),
        INVALID_FIELD(m_session.m_capabilities, 0),
        INVALID_FIELD(m_session.m_requestsPerPeer, 0),
        INVALID_FIELD(m_session.m_localHandshakeMs, 0),
        INVALID_FIELD(m_session.m_remoteHandshakeMs, 0),
        INVALID_FIELD(m_session.m_transport.m_outputBudget, 0),
        INVALID_FIELD(m_session.m_transport.m_frameBudget, 0),
        INVALID_FIELD(m_session.m_localTlsMs, 99),
        INVALID_FIELD(m_session.m_remoteTlsMs, 60001),
        INVALID_FIELD(m_session.m_chunkBytes, 65537),
        INVALID_FIELD(m_session.m_localChunkBytes, 65537),
        INVALID_FIELD(m_session.m_localCapabilities, 8),
        INVALID_FIELD(m_process.m_sendMappingReservePercent, 91),
        INVALID_FIELD(m_process.m_receiveMemory.m_growthBytes, 0),
        INVALID_FIELD(m_process.m_postMemory.m_localQueueBytes, 0),
        INVALID_FIELD(m_process.m_postMemory.m_queueOptions.m_distributedCounters, -2),
        INVALID_FIELD(m_process.m_postMemory.m_queueOptions.m_distributedCounters, 2),
        INVALID_FIELD(m_process.m_postMemory.m_queueOptions.m_maintenanceInterval, 0),
        INVALID_FIELD(m_process.m_postMemory.m_queueOptions.m_maintenanceBudget, 0),
        INVALID_FIELD(m_process.m_postMemory.m_queueOptions.m_capacitySleepMilliseconds, 0),
        INVALID_FIELD(m_process.m_postMemory.m_queueOptions.m_consumerYieldInterval, 0),
        INVALID_FIELD(m_process.m_postMemory.m_queueOptions.m_consumerYieldInterval, 65537),
        INVALID_FIELD(m_process.m_postMemory.m_queuePool.initialCapacity, 0),
        INVALID_FIELD(m_process.m_postMemory.m_queuePool.maximumCapacity, -2),
        INVALID_FIELD(m_process.m_postMemory.m_queuePool.maximumCapacity, 63),
        INVALID_FIELD(m_process.m_postMemory.m_queuePool.maximumProducers, 0),
        INVALID_FIELD(m_process.m_postMemory.m_queuePool.maximumProducers, static_cast<size_t>(-1)),
        INVALID_FIELD(m_process.m_postMemory.m_queuePool.producerYieldInterval, 0),
        INVALID_FIELD(m_process.m_postMemory.m_queuePool.producerYieldInterval, 65536),
        INVALID_FIELD(m_process.m_receiveMemory.m_localQueueBytes, 100),
        INVALID_FIELD(m_process.m_readThread.m_taskBuckets, 0),
        INVALID_FIELD(m_process.m_receiveThread.m_taskBuckets, 0),
        INVALID_FIELD(m_process.m_postThread.m_taskBuckets, 0),
        INVALID_FIELD(m_process.m_sendChannels.operationRecordLimit, 0),
        INVALID_FIELD(m_process.m_sendNames.operationRecordLimit, 0),
        INVALID_FIELD(m_process.m_producers.operationRecordLimit, 0),
        INVALID_FIELD(m_filePools.m_files.directoryCapacity, 0),
        INVALID_FIELD(m_filePools.m_entries.directoryCapacity, 0),
        INVALID_FIELD(m_filePools.m_queue.m_maintenanceBudget, 0),
        INVALID_FIELD(m_filePools.m_queue.m_consumerYield, 0),
        INVALID_FIELD(m_filePools.m_bodies.m_classes[3].directoryCapacity, 0),
        INVALID_FIELD(m_filePools.m_idleWaitMs, 0),
        INVALID_FIELD(m_filePools.m_maintenanceBudget, 0),
        INVALID_FIELD(m_filePools.m_hashChunkBytes, 65537),
        INVALID_FIELD(m_hostPools.m_inputBudget, 0),
        INVALID_FIELD(m_relay.m_discoveryHostPools.m_pools.m_mail.directoryCapacity, 0),
        INVALID_FIELD(m_relay.m_dialHostPools.m_pools.m_mail.directoryCapacity, 0),
        INVALID_FIELD(m_session.m_dialHostPools.m_pools.m_mail.directoryCapacity, 0),
    };
#undef INVALID_FIELD
    for (const ClientInvalidSetting& setting : invalid)
    {
        NetClientResourceConfig item;
        // 公共模板必须至少有一个继承者才能影响本代；其他三项均启用原生覆盖。
        const std::string name(setting.m_name);
        item.m_relay.m_discoveryHostPools.m_enabled = name.find("m_relay.m_discoveryHostPools.") == 0;
        item.m_relay.m_dialHostPools.m_enabled = name.find("m_relay.m_dialHostPools.") == 0;
        item.m_session.m_dialHostPools.m_enabled = name.find("m_session.m_dialHostPools.") == 0;
        setting.m_apply(item);
        const bool postQueue = name.find("m_process.m_postMemory.") == 0;
        if ((postQueue && item.valid()) || manager.configure(item) >= 0 || manager.*g_clientSnapshot != previous)
        {
            std::fprintf(stderr, "accepted or published invalid %s\n", setting.m_name);
            return 1;
        }
    }
    NetClientResourceConfig conflict;
    conflict.m_process.m_postMemory.m_localQueueInitialCapacity = 65;
    conflict.m_process.m_postMemory.m_queuePool.initialCapacity = 66;
    CHECK_CONFIG(!conflict.valid() && manager.configure(conflict) < 0 && manager.*g_clientSnapshot == previous);
    // Post 不使用空闲批次队列，其配置不应误伤可运行的 Post 队列。
    NetClientResourceConfig unusedFreeQueue;
    unusedFreeQueue.m_process.m_postMemory.m_freeQueueOptions.m_maintenanceInterval = 0;
    unusedFreeQueue.m_process.m_postMemory.m_freeQueuePool.initialCapacity = 0;
    CHECK_CONFIG(unusedFreeQueue.valid());
    NetClientResourceConfig badThread;
    badThread.m_executor = thread;
    CHECK_CONFIG(manager.configure(badThread) < 0 && manager.*g_clientSnapshot == previous);
    badThread.m_executor.reset();
    badThread.m_filePools.m_thread = thread;
    CHECK_CONFIG(manager.configure(badThread) < 0 && manager.*g_clientSnapshot == previous);
    CHECK_CONFIG(manager.init(std::vector<std::string>(1, "--help")) == 0);
    CHECK_CONFIG(manager.configure(source) == NI_INVALID_STATE && manager.uninit());
    return manager.configure(NetClientResourceConfig()) == NI_OK ? 0 : 1;
}

int TestClientConfigureHooks()
{
    NetClientResourceConfig config;
    NetClientManager& manager = NetClientManager::instance();
    unsigned sessionCalls = 0, sessionLocal = 0, relayLocal = 0;
    /** 记录实际会话配置回调，并设置真实过期扫描预算
    @param [in,out] session 同步借用的会话，只在本次回调中配置
    @return 真实配置接口的返回码
    */
    config.m_session.m_configureSession = [&](NetSession& session) -> int32_t
    {
        ++sessionCalls;
        return session.configureExpiryBudget(3);
    };
    /** 分别配置协议 2 的实际收件箱及本机运输，并返回可识别的受控失败
    @param [in,out] inbox 同步借用的本机收件箱，设置导入预算
    @param [in,out] local 同步借用的本机运输，关闭监听心跳
    @return 两项真实配置成功时 NI_TIMEOUT，否则 NI_INVALID_STATE
    */
    config.m_session.m_local.m_configure = [&](NetSenderLocalInbox& inbox, NetSenderLocal& local) -> int32_t
    {
        ++sessionLocal;
        NetSenderLocalInboxPools pools;
        pools.m_importBudget = 7;
        return inbox.configurePools(pools) == NI_OK && local.configureListenerHeartbeat(false) == NI_OK ? NI_TIMEOUT : NI_INVALID_STATE;
    };
    /** 分别配置协议 3 的实际收件箱及本机运输，并返回可识别的受控失败
    @param [in,out] inbox 同步借用的本机收件箱，设置独立导入预算
    @param [in,out] local 同步借用的本机运输，启用监听心跳
    @return 两项真实配置成功时 NI_NOT_SUPPORTED，否则 NI_INVALID_STATE
    */
    config.m_relay.m_local.m_configure = [&](NetSenderLocalInbox& inbox, NetSenderLocal& local) -> int32_t
    {
        ++relayLocal;
        NetSenderLocalInboxPools pools;
        pools.m_importBudget = 17;
        return inbox.configurePools(pools) == NI_OK && local.configureListenerHeartbeat(true) == NI_OK ? NI_NOT_SUPPORTED : NI_INVALID_STATE;
    };
    CHECK_CONFIG(manager.configure(config) == NI_OK && g_clientSnapshot != nullptr);
    const auto snapshot = manager.*g_clientSnapshot;
    config.m_session.m_configureSession = nullptr;
    config.m_session.m_local.m_configure = nullptr;
    config.m_relay.m_local.m_configure = nullptr;
    // 先恢复管理器的默认值；下面的独立任务只借用测试栈，明确在接收器、TCP 及文件启动之前返回。
    CHECK_CONFIG(manager.configure(NetClientResourceConfig()) == NI_OK);
    NetClientGatewayConfiguration run(*snapshot);
    run.m_protocol = 2;
    run.m_address = "127.0.0.1";
    run.m_hostname = "fixture.test";
    run.m_authority = "fixture";
    {
        NetClientGatewayTask occupiedSession(run);
        run.m_protocol = 3;
        NetClientGatewayTask occupiedRelay(run);
        NetSenderLocalInbox external;
        ProcessWork& work = NetSenderDesktopBackend::processWork();
        CHECK_CONFIG(work.canStartExclusiveReceive() && work.addProcessReceiveCallback(&external));
        occupiedSession.doTask();
        const bool sessionPreserved = !work.canStartExclusiveReceive() && work.receiveBufferCount() == 0;
        occupiedRelay.doTask();
        const bool relayPreserved = !work.canStartExclusiveReceive() && work.receiveBufferCount() == 0;
        // 先解除外部借用，再判定任务结果，断言失败也能安全释放收件箱。
        CHECK_CONFIG(work.uninitReceiveCallback(&external) && work.canStartExclusiveReceive());
        CHECK_CONFIG(occupiedSession.done() && occupiedSession.error() == NI_INVALID_STATE && sessionPreserved);
        CHECK_CONFIG(occupiedRelay.done() && occupiedRelay.error() == NI_INVALID_STATE && relayPreserved);
        CHECK_CONFIG(sessionCalls == 0 && sessionLocal == 0 && relayLocal == 0);
    }
    run.m_protocol = 2;
    NetClientGatewayTask session(run);
    session.doTask();
    CHECK_CONFIG(session.done() && session.error() == NI_TIMEOUT && sessionCalls == 1 && sessionLocal == 1 && relayLocal == 0);
    run.m_protocol = 3;
    NetClientGatewayTask relay(run);
    relay.doTask();
    CHECK_CONFIG(relay.done() && relay.error() == NI_NOT_SUPPORTED && sessionCalls == 1 && sessionLocal == 1 && relayLocal == 1);
    return 0;
}