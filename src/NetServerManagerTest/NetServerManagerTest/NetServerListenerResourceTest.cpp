#include "NetServerListenerResourceTest.h"
#include "NetServerLifetimeHost.h"
#include "../../NetServerManager/NetServerManager/NetServerManager.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "../../NetServerManager/NetServerManager/NetGatewayIdentity.h"
#include "../../NetServerManager/NetServerManager/NetGatewayTask.h"
#include "NetGatewayNodeTestAccess.h"
#include "NetPeer/NetLinkTransportState.h"
#include "NetPeer/NetGatewayDirectoryStoreState.h"
#include "NetPeer/NetTransportState.h"
#include "NetSender/NetSenderLinkState.h"
#include "NetSender/NetSenderLocalState.h"
#include "LibuvTcp/LibuvHostState.h"
#include "NetPeer/NetHostSocketState.h"
#include "NetWork/NetWorkHostBridge.h"

template struct NetNodeTestMember<NetServerTaskWaitAccess, &NetGatewayTask::waitForWork>;
template struct NetNodeTestMember<NetServerHandshakeField<NetGatewayDirectoryStore, NetGatewayDirectoryStoreState*>, &NetGatewayDirectoryStore::m_state>;
template struct NetNodeTestMember<NetServerHandshakeField<NetGatewayNode, NetGatewayDirectoryStore>, &NetGatewayNode::m_cache>;
template struct NetNodeTestMember<NetServerHandshakeField<NetGatewayNode, NetSenderLink>, &NetGatewayNode::m_local>;
template struct NetNodeTestMember<NetServerHandshakeField<NetGatewayNode, NetLinkTransport>, &NetGatewayNode::m_transport>;
template struct NetNodeTestMember<NetServerHandshakeField<NetGatewayLocalServer, NetSenderLocal>, &NetGatewayLocalServer::m_local>;
template struct NetNodeTestMember<NetServerHandshakeField<NetPeerEndpointRouter, NetTransport>, &NetPeerEndpointRouter::m_transport>;
template struct NetNodeTestMember<NetServerHandshakeField<NetSenderLink, NetSenderLinkState*>, &NetSenderLink::m_state>;
template struct NetNodeTestMember<NetServerHandshakeField<NetLinkTransport, NetLinkTransportState*>, &NetLinkTransport::m_state>;
template struct NetNodeTestMember<NetServerHandshakeField<NetSenderLocal, NetSenderLocalState*>, &NetSenderLocal::m_state>;
template struct NetNodeTestMember<NetServerHandshakeField<NetTransport, NetTransportState*>, &NetTransport::m_state>;
template struct NetNodeTestMember<NetServerHandshakeField<NetWorkHostBridge, const uint32_t>, &NetWorkHostBridge::m_inputBudget>;
template struct NetNodeTestMember<NetServerHandshakeField<NetHostSocket, NetHostSocketState*>, &NetHostSocket::m_state>;

uint32_t NetServerListenerResourceTest::bridgeBudget(void* host)
{
    LibuvHostState* native = static_cast<LibuvHostState*>(host);
    NetWorkHostBridge* bridge = static_cast<NetWorkHostBridge*>(native->m_context);
    return handshakeField<const uint32_t>(*bridge);
}

uint32_t NetServerListenerResourceTest::bridgeBudget(NetHostSocket& socket)
{
    NetWorkHostBridge* bridge = static_cast<NetWorkHostBridge*>(handshakeField<NetHostSocketState*>(socket)->m_instance);
    return handshakeField<const uint32_t>(*bridge);
}

bool NetServerListenerResourceTest::waits(const NetServerResourceConfig& resources)
{
    const NetGatewayConfiguration config(resources);
    const NetServerTaskWaitAccess::Type wait = netNodeTestMember(NetServerTaskWaitAccess());
    {
        NetGatewayTask task(config);
        NetServerLifetimeTcp::m_lastEventWaitMs.store(UINT32_MAX);
        if ((task.*wait)() != NI_OK || NetServerLifetimeTcp::m_lastEventWaitMs.load() != resources.m_executionWaitMs)
        {
            return false;
        }
    }
    // 两个执行者均在管理器完成收尾后创建；本用例的独有子进程随后直接退出。
    NetHostExecutionFunctions none = {};
    if (NetExecution::configure(none) != NI_OK)
    {
        return false;
    }
    NetGatewayTask task(config);
    NetServerLifetimeSystem::m_lastPreciseWaitMs.store(UINT32_MAX);
    return (task.*wait)() == NI_OK && NetServerLifetimeSystem::m_lastPreciseWaitMs.load() == resources.m_idlePollMs;
}

bool NetServerListenerResourceTest::run(const std::string& directory)
{
    // 失败阶段随真实参数读取一起报告，避免只看到外层生命周期用例失败。
    const auto fail = [](int line) -> bool
    {
        std::fprintf(stderr, "LISTENER_RESOURCE_CHECK_FAILED line=%d\n", line);
        return false;
    };
    NetGatewayIdentity identity;
    if (!CSystem::plainFileUtf8(NetGatewayIdentity::dataPath(directory, "identity.dat")) ||
        identity.loadOrCreate(directory) != NI_OK) { return fail(__LINE__); }
    const NetServerListenerHandshakeCase settings[] = {
        {7300, 8100, -1, -1, 7300, 8100, 147, 203, 19},
        {1800, 2600, 60000, 100, 60000, 100, 203, 147, 0},
        {4100, 3900, 0, 0, 0, 0, 131, 139, 2000}
    };
    NetGatewayServiceCredential service = {};
    service.m_product = 7;
    if (!CSystem::secureRandomBytes(service.m_secret, sizeof(service.m_secret)))
    {
        return fail(__LINE__);
    }
    const std::vector<NetGatewayServiceCredential> services(1, service);
    for (const NetServerListenerHandshakeCase& test : settings)
    {
        NetServerResourceConfig resources;
        resources.m_node.m_localPeers = test.m_nodePeers;
        resources.m_legacy.m_localPeers = test.m_legacyPeers;
        resources.m_node.m_cacheWriteMs = test.m_cacheWriteMs;
        resources.m_node.m_listenHandshakeMs = test.m_nodePublicMs;
        resources.m_node.m_localHandshakeMs = test.m_nodeLocalMs;
        resources.m_legacy.m_handshakeTimeoutMs = test.m_legacyPublicMs;
        resources.m_legacy.m_localHandshakeMs = test.m_legacyLocalMs;
        if (!resources.valid())
        {
            return fail(__LINE__);
        }
        {
            NetGatewayNode node(identity.m_name, identity.m_certificate, identity.m_privateKey, resources);
            if (node.listen("127.0.0.1", 0, "127.0.0.1", 2) != NI_OK || node.localPort() == 0)
            {
                return fail(__LINE__);
            }
            NetSenderLink& local = handshakeField<NetSenderLink>(node);
            NetLinkTransport& tcp = handshakeField<NetLinkTransport>(node);
            NetSenderLinkState* link = handshakeField<NetSenderLinkState*>(local);
            NetSenderLocalState* ipc = handshakeField<NetSenderLocalState*>(link->m_raw);
            NetGatewayDirectoryStore& cache = handshakeField<NetGatewayDirectoryStore>(node);
            if (!ipc->m_peerPool || ipc->m_peerPool->statistics().capacity != test.m_nodePeers ||
                handshakeField<NetGatewayDirectoryStoreState*>(cache)->m_writeIntervalMs != test.m_cacheWriteMs ||
                link->m_options.m_tls.handshakeTimeoutMs != test.m_expectedNodeLocalMs ||
                handshakeField<NetLinkTransportState*>(tcp)->m_options.m_tls.handshakeTimeoutMs != test.m_nodePublicMs)
            {
                return fail(__LINE__);
            }
        }
        NetSenderLocal* configuredLocal = nullptr;
        resources.m_legacy.m_configureLocal = [&](NetSenderLocalInbox&, NetSenderLocal& local) -> int32_t
        {
            configuredLocal = &local;
            return NI_OK;
        };
        NetGatewayConfiguration config(resources);
        config.m_certificate = identity.m_certificate;
        config.m_privateKey = identity.m_privateKey;
        const NetInterfaceTlsOptions tls = config.serverTls();
        NetGatewayLocalServer legacy(resources.m_legacy, resources.m_receive);
        if (legacy.startLocal(tls, services) != NI_OK || legacy.gateway().listen("127.0.0.1", 0, tls, 2) != NI_OK ||
            legacy.gateway().localPort() == 0) { return fail(__LINE__); }
        NetSenderLocal& local = handshakeField<NetSenderLocal>(legacy);
        if (&local != configuredLocal)
        {
            std::fprintf(stderr, "LEGACY_OBSERVER_OFFSET observed=%lld configured=%lld\n",
                static_cast<long long>(reinterpret_cast<const char*>(&local) - reinterpret_cast<const char*>(&legacy)),
                static_cast<long long>(reinterpret_cast<const char*>(configuredLocal) - reinterpret_cast<const char*>(&legacy)));
            return fail(__LINE__);
        }
        NetTransport& tcp = handshakeField<NetTransport>(legacy.gateway());
        NetSenderLocalState* ipc = handshakeField<NetSenderLocalState*>(local);
        if (!ipc->m_peerPool || ipc->m_peerPool->statistics().capacity != test.m_legacyPeers ||
            ipc->m_options.handshakeTimeoutMs != test.m_expectedLegacyLocalMs ||
            handshakeField<NetTransportState*>(tcp)->m_options.handshakeTimeoutMs != test.m_legacyPublicMs)
        {
            std::fprintf(stderr, "LEGACY_LISTENER peers=%llu/%u local=%u/%u public=%u/%u\n",
                static_cast<unsigned long long>(ipc->m_peerPool ? ipc->m_peerPool->statistics().capacity : 0),
                test.m_legacyPeers, ipc->m_options.handshakeTimeoutMs, test.m_expectedLegacyLocalMs,
                handshakeField<NetTransportState*>(tcp)->m_options.handshakeTimeoutMs, test.m_legacyPublicMs);
            return fail(__LINE__);
        }
    }
    // 协议 2 的正式任务入口创建公网桥，分别检查两方向共用模板和仅监听覆盖。
    for (bool overrideListener : {false, true})
    {
        NetGatewayConfiguration config;
        config.m_certificate = identity.m_certificate;
        config.m_privateKey = identity.m_privateKey;
        config.m_protocol = 2;
        config.m_address = "127.0.0.1";
        config.m_port = 0;
        config.m_resources.m_hostPools.m_inputBudget = 31;
        config.m_resources.m_listenHostPools.m_enabled = overrideListener;
        config.m_resources.m_listenHostPools.m_pools.m_inputBudget = 47;
        bool observed = false;
        config.m_resources.m_configureListenHost = [&](void* host) -> int32_t
        {
            observed = bridgeBudget(host) == (overrideListener ? 47U : 31U);
            return observed ? NI_OK : NI_INVALID_STATE;
        };
        auto task = std::make_shared<NetGatewayTask>(config);
        CTaskThreadManager& manager = CTaskThreadManager::instance();
        const uint32_t worker = manager.init();
        if (!worker)
        {
            return fail(__LINE__);
        }
        const auto executor = manager.getThreadInterface(worker);
        const bool posted = executor && executor->tryPostTask(task, 1, true, false);
        const uint64_t until = NetInterface::monotonicMilliseconds() + 5000;
        uint32_t readyPort = 0;
        while (posted && !task->done() && NetInterface::monotonicMilliseconds() < until)
        {
            readyPort = task->port();
            if (readyPort != 0)
            {
                break;
            }
            CSystem::Sleep(1);
        }
        const bool readyInTime = readyPort != 0 && NetInterface::monotonicMilliseconds() < until;
        task->stopTask();
        const bool withdrawn = task->port() == 0;
        task->stopTask();
        const bool joined = manager.waitForEnd(worker).m_status == CTaskThreadOk;
        if (!joined || !observed || !readyInTime || !withdrawn || !task->done() || task->port() != 0 ||
            task->error() != NI_OK) { return fail(__LINE__); }
    }
    return true;
}
/** 通过管理器的公开生命周期执行一组配置，核对启动或替换的结果并收尾
@param [in] resources,args 本轮资源及回环命令行
@param [in] expected 预期的准备返回值，成功时还需运行至正常停止
@return 完成指定生命周期及资源回收时返回 true
*/
static bool FixtureResourceCommand(const NetServerResourceConfig& resources, const std::vector<std::string>& args, int expected)
{
    NetServerManager& manager = NetServerManager::instance();
    if (manager.configure(resources) != NI_OK)
    {
        return false;
    }
    const int status = manager.init(args);
    const bool passed = status == expected && (status != 0 || manager.run() == 0);
    return manager.uninit() && passed;
}

/** 在每次命令中只破坏一个实际存储模板；有效配置会继续检查身份目录并在普通文件哨兵处返回 2
@param [in] owner 本轮已就绪的隔离系统租约
@return 实际协议拒绝无效参数，另一协议保留自身配置，旧租约持续可用时返回 true
*/
static bool FixturePoolShapes(NetServerLifetimeLease& owner)
{
    NetServerResourceConfig config;
    config.m_leaseWaitMs = 0;
    const std::vector<std::string> node = {"--protocol=3", "--replace", "--listen=127.0.0.1",
        "--identity-directory=" + CSystem::currentExecutablePathUtf8()};
    std::vector<std::string> direct(node);
    direct[0] = "--protocol=2";
    const auto check = [&](const std::vector<std::string>& command, int expected) -> bool
    {
        return FixtureResourceCommand(config, command, expected) && owner.stopState() == 0;
    };
    // 所有槽按实际类型分别检查，含监听/主动管理链路内部的独立池。
    std::vector<LockFreeHashMapPoolConfig*> slots = { &config.m_node.m_routes, &config.m_node.m_controls,
        &config.m_node.m_records, &config.m_node.m_candidates, &config.m_node.m_members,
        &config.m_node.m_outboundRecords, &config.m_node.m_retiredBoots };
    std::vector<NetBufferPoolConfig*> bodies = { &config.m_node.m_controlBytes, &config.m_node.m_recordBytes };
    for (NetLinkTransportConfig* link : { &config.m_node.m_listener, &config.m_node.m_outbound })
    {
        NetConnectionPoolConfig& control = link->m_link.m_controlConnection;
        slots.insert(slots.end(), { &link->m_host.m_peers, &link->m_peers, &link->m_relay.m_dataRecords,
            &link->m_relay.m_controlRecords, &link->m_link.m_outputRecords, &control.m_dataRecords, &control.m_controlRecords });
        bodies.insert(bodies.end(), { &link->m_host.m_input, &link->m_relay.m_dataBytes, &link->m_relay.m_controlBytes,
            &link->m_link.m_outputBodies, &control.m_dataBytes, &control.m_controlBytes });
    }
    for (NetBufferPoolConfig* body : bodies)
    {
        for (auto& level : body->m_classes)
        {
            slots.push_back(&level);
        }
    }
    const auto rejectEach = [&](const std::vector<std::string>& command) -> bool
    {
        for (LockFreeHashMapPoolConfig* pool : slots)
        {
            const size_t saved = pool->directoryCapacity;
            pool->directoryCapacity = 0;
            if (!check(command, 1))
            {
                return false;
            }
            pool->directoryCapacity = saved;
        }
        return true;
    };
    if (!rejectEach(node))
    {
        return false;
    }
    NetDirectTransportConfig& transport = config.m_legacy.m_direct;
    slots = { &transport.m_host.m_peers, &transport.m_peers, &transport.m_connection.m_dataRecords,
        &transport.m_connection.m_controlRecords };
    for (NetBufferPoolConfig* body : { &transport.m_host.m_input, &transport.m_connection.m_dataBytes, &transport.m_connection.m_controlBytes })
    {
        for (auto& level : body->m_classes)
        {
            slots.push_back(&level);
        }
    }
    if (!rejectEach(direct))
    {
        return false;
    }
    // 路由池初始 32、硬上限 0 必被拒绝；零初始配零上限是可构建的空池，维护启动不能误拒。
    config.m_node.m_routes.maximumCapacity = 0;
    if (!check(node, 1) || !check(direct, 2))
    {
        return false;
    }
    config.m_node.m_routes.initialCapacity = 0;
    transport.m_host.m_peers.directoryCapacity = 0;
    if (!check(node, 2) || !check(direct, 1))
    {
        return false;
    }
    config.m_node.m_routes.initialCapacity = config.m_node.m_routes.maximumCapacity = 1;
    return check(node, 2);
}

/** 在独有的旧租约就绪时检查种子去重后的真实槽数；以普通文件作身份哨兵，配置通过后返回 2
@param [in] owner 已就绪的测试租约
@return 不足、恰好、未指定种子和复用等路径都保持旧持有者运行时返回 true
*/
static bool FixtureSeedCapacity(NetServerLifetimeLease& owner)
{
    NetServerResourceConfig config;
    config.m_leaseWaitMs = 0;
    auto& candidates = config.m_node.m_candidates;
    const std::vector<std::string> args = {"--protocol=3", "--listen=127.0.0.1",
        "--identity-directory=" + CSystem::currentExecutablePathUtf8()};
    const auto check = [&](const std::string& seeds, int expected, bool replace) -> bool
    {
        auto command = args;
        if (!seeds.empty())
        {
            command.push_back("--seeds=" + seeds);
        }
        if (replace)
        {
            command.push_back("--replace");
        }
        return FixtureResourceCommand(config, command, expected) && owner.stopState() == 0;
    };
    candidates.initialCapacity = 1;
    candidates.maximumCapacity = 1;
    const std::string two = "127.0.0.1:1,127.0.0.1:2";
    if (!check(two, 1, true) || !check(two, 0, false) ||
        !check("127.0.0.1:1,127.0.0.1:1,[::ffff:7f00:0001]:1", 2, true) ||
        !check("[2001:db8::1]:1,[2001:0DB8:0:0:0:0:0:1]:1", 2, true)) { return false; }
    candidates.maximumCapacity = -1;
    candidates.directoryCapacity = 1;
    if (!check(two, 1, true))
    {
        return false;
    }
    // 第二个目录项允许默认首次增长 64 槽。策略未指定且无其他目录项时，第 66 项必然不能登记。
    candidates.directoryCapacity = 2;
    std::string ports = "127.0.0.1:1";
    for (int port = 2; port <= 65; ++port)
    {
        ports += ",127.0.0.1:" + std::to_string(port);
    }
    if (!check(ports, 2, true))
    {
        return false;
    }
    ports += ",127.0.0.1:66";
    if (!check(ports, 1, true))
    {
        return false;
    }
    const auto calls = std::make_shared<unsigned>(0);
    candidates.growPolicy = [calls](const LockFreeHashMapGrowContext&) -> size_t { ++*calls; return 100; };
    if (!check(ports, 2, true) || !config.m_node.validPools(65536) ||
        config.m_node.validPools(65537) || *calls != 0) { return false; }
    candidates.initialCapacity = 0;
    candidates.maximumCapacity = 0;
    return check("", 2, true) && check("127.0.0.1:1", 1, true) && *calls == 0;
}

bool NetServerListenerResourceTest::poolReplacement()
{
    NetServerLifetimeLease owner;
    if (owner.acquire(false, 0) != 1)
    {
        return false;
    }
    bool passed = false;
    try { passed = owner.setReady(true) && FixtureSeedCapacity(owner) && FixturePoolShapes(owner); }
    catch (...) { passed = false; }
    const bool revoked = owner.setReady(false);
    passed = owner.release() && passed;
    return passed && revoked && owner.isClosed();
}

/** 逐项把同一不可用模板交给活动线程，每次核对已就绪旧租约的停止位
@param [in] invalid 不能执行启动任务的线程模板
@param [in] owner 当前隔离租约状态
@param [in] legacy,local,node 协议2公网、协议2带服务和协议3命令
@return 各次替换均在发出停止请求前返回 1 时返回 true
*/
static bool FixtureInvalidThreads(const std::shared_ptr<const CTaskThreadConfig>& invalid,
    NetServerLifetimeLease& owner, const std::vector<std::string>& legacy,
    const std::vector<std::string>& local, const std::vector<std::string>& node)
{
    NetServerResourceConfig resources;
    resources.m_leaseWaitMs = 0;
    const auto rejected = [&](const std::vector<std::string>& args) -> bool
    {
        return FixtureResourceCommand(resources, args, 1) && owner.stopState() == 0;
    };
    resources.m_executor = invalid;
    if (!rejected(legacy))
    {
        return false;
    }
    resources.m_executor.reset();
    resources.m_filePools.m_thread = invalid;
    if (!rejected(node))
    {
        return false;
    }
    resources.m_filePools.m_thread.reset();
    resources.m_process.m_readThread = *invalid;
    if (!rejected(local))
    {
        return false;
    }
    resources.m_process.m_readThread = CTaskThreadConfig();
    resources.m_process.m_receiveThread = *invalid;
    if (!rejected(node))
    {
        return false;
    }
    resources.m_process.m_receiveThread = CTaskThreadConfig();
    resources.m_process.m_configureManager = true;
    resources.m_process.m_manager.m_defaultThread = *invalid;
    if (!rejected(local))
    {
        return false;
    }
    resources.m_executor = std::make_shared<CTaskThreadConfig>();
    return rejected(node);
}

/** 核对任务槽、首个优先级的索引和队列，以及这代所需线程同时登记的容量
@param [in] owner 旧的隔离租约
@param [in] local,node 协议 2 带本机服务和协议 3 命令
@return 每个不足的模板均在请求替换前被拒绝时返回 true
*/
static bool FixtureStartupCapacity(NetServerLifetimeLease& owner, const std::vector<std::string>& local,
    const std::vector<std::string>& node)
{
    NetServerResourceConfig resources;
    resources.m_leaseWaitMs = 0;
    const auto rejected = [&](const std::vector<std::string>& args) -> bool
    {
        return FixtureResourceCommand(resources, args, 1) && owner.stopState() == 0;
    };
    // 有限积压须同时容纳正文和队列记账。批次池硬上限也可能独立限制正文。
    resources.m_process.m_receiveMemory.m_localQueueBytes = 16716;
    if (!rejected(local) || !rejected(node))
    {
        return false;
    }
    resources.m_process.m_receiveMemory.m_localQueueBytes = -1;
    resources.m_process.m_receiveMemory.m_receiveBatchReserve = 0;
    if (!resources.m_process.m_receiveMemory.setReceiveBatchPool(17, 4096, 0) ||
        !rejected(local) || !rejected(node)) { return false; }
    resources.m_process.m_receiveMemory = ProcessWorkMemoryConfig();
    auto& memory = resources.m_process.m_receiveMemory;
    uint64_t total = 0, available = 0, virtualBytes = 0;
    const uint64_t eightMiB = UINT64_C(8) * 1024 * 1024;
    if (!CSystem::queryMemoryAvailability(total, available, virtualBytes) || total < eightMiB)
    {
        return false;
    }
    // 即使旧实例释放全部内存，保留全部物理内存或仅留一字节都装不下初始接收区。
    memory.m_reserveBytes = total;
    if (!rejected(local))
    {
        return false;
    }
    memory.m_reserveBytes = total - 1;
    if (!rejected(node))
    {
        return false;
    }
    // 默认 16 个块及元数据的启动预算小于 8 MiB，只按物理总量时仍可通过。无需实际申请。
    memory.m_reserveBytes = total - eightMiB;
    memory.m_reservePercent = 0;
    ProcessWork& process = NetSenderDesktopBackend::processWork();
    if (!process.configure(resources.m_process) ||
        process.configuredReceivePayloadLimit(resources.m_receive.m_blockBytes, resources.m_receive.m_blocks) != 16440) { return false; }
    // 共享区能容纳，128 个标准批次的队列启动预算独立超过 8 MiB。
    memory.m_receiveBatchReserve = 128;
    if (!rejected(local) || !rejected(node))
    {
        return false;
    }
    memory = ProcessWorkMemoryConfig();
    memory.m_queuePool.maximumProducers = 0;
    if (!rejected(node))
    {
        return false;
    }
    memory = ProcessWorkMemoryConfig();
    memory.m_freeQueueOptions.m_capacitySleepMilliseconds = 0;
    if (!rejected(local))
    {
        return false;
    }
    memory = ProcessWorkMemoryConfig();
    memory.m_receiveBatchReserve = 64;
    memory.m_freeQueuePool.maximumCapacity = 64;
    if (!rejected(node))
    {
        return false;
    }
    memory = ProcessWorkMemoryConfig();
    memory.m_localQueueInitialCapacity = 128;
    memory.m_queuePool.initialCapacity = 127;
    if (!rejected(local))
    {
        return false;
    }
    memory = ProcessWorkMemoryConfig();
    memory.m_queuePool.initialCapacity = 1;
    memory.m_queuePool.maximumCapacity = 1;
    if (!rejected(node))
    {
        return false;
    }
    memory = ProcessWorkMemoryConfig();
    for (SemaphoreConfig* semaphore : { &memory.m_notification, &resources.m_process.m_receiveDataReady,
        &resources.m_process.m_receiveSpaceReady })
    {
        semaphore->configureEventPool().m_maintenanceBudget = 65;
        if (!rejected(local))
        {
            return false;
        }
        *semaphore = SemaphoreConfig();
    }
    const auto thread = std::make_shared<CTaskThreadConfig>();
    resources.m_executor = thread;
    thread->m_taskMap.directoryCapacity = 0;
    if (!rejected(local))
    {
        return false;
    }
    thread->m_taskMap.directoryCapacity = 1;
    thread->m_taskMap.initialCapacity = 65536;
    if (!rejected(local))
    {
        return false;
    }
    thread->m_taskMap.initialCapacity = 2;
    thread->m_taskMap.maximumCapacity = 1;
    if (!rejected(local))
    {
        return false;
    }
    thread->m_taskMap = LockFreeHashMapPoolConfig();
    thread->m_priorityMap.maintenanceInterval = 0;
    if (!rejected(local))
    {
        return false;
    }
    thread->m_priorityMap = LockFreeMapConfig();
    thread->m_priorityMap.values.initialCapacity = 2;
    thread->m_priorityMap.values.maximumCapacity = 1;
    if (!rejected(local))
    {
        return false;
    }
    thread->m_priorityMap = LockFreeMapConfig();
    thread->m_taskMap.initialCapacity = 0;
    thread->m_taskMap.maximumCapacity = 0;
    if (!rejected(local))
    {
        return false;
    }
    thread->m_taskMap.maximumCapacity = -1;
    thread->m_priorityMap.nodes.setCapacity(0, 0);
    if (!rejected(local))
    {
        return false;
    }
    thread->m_priorityMap.nodes = LockFreeMapPoolConfig();
    thread->m_priorityMap.values.setCapacity(0, -1);
    thread->m_priorityMap.values.grow = nullptr;
    if (!rejected(local))
    {
        return false;
    }
    thread->m_priorityMap.values = LockFreeMapPoolConfig();
    thread->m_wakeupSemaphore.configureEventPool().m_maintenanceBudget = 65;
    if (!rejected(local))
    {
        return false;
    }
    thread->m_wakeupSemaphore = SemaphoreConfig();
    thread->m_completionSemaphore.configureCountPool().maxCapacity = 1;
    if (!rejected(local))
    {
        return false;
    }
    thread->m_completionSemaphore = SemaphoreConfig();
    thread->m_queue.initialCapacity = 1;
    thread->m_queue.maximumCapacity = 1;
    if (!rejected(local))
    {
        return false;
    }
    thread->m_queue = LockFreeQueuePoolConfig();
    thread->m_queue.maximumProducers = 0;
    if (!rejected(local))
    {
        return false;
    }
    // 一级覆盖合法时，线程启动仍须检查默认 FIFO 的节点池和调度参数。
    if (thread->setPriorityQueueConfig(1, CTaskQueueConfig()).m_status != CTaskThreadOk || !rejected(local))
    {
        return false;
    }
    thread->m_queue.maximumProducers = 1;
    thread->m_capacitySleepMilliseconds = 0;
    if (!rejected(local))
    {
        return false;
    }
    resources.m_executor.reset();
    resources.m_process.m_configureManager = true;
    auto& map = resources.m_process.m_manager.m_threadMap;
    map.nodes.setCapacity(2, 2);
    if (!rejected(local))
    {
        return false;
    }
    map.nodes = LockFreeMapPoolConfig();
    map.values.setCapacity(3, 3);
    return rejected(node);
}

/** 管理器沿用进程配置时，宿主占用的接收器应在请求替换前被识别
@param [in] local,node 需要启动本机运输的两种回环命令
@return 旧租约和宿主的两个接收块均保留且用例完成回收时返回 true
*/
static bool FixtureOccupiedReceiver(const std::vector<std::string>& local, const std::vector<std::string>& node)
{
    ProcessWork& work = NetSenderDesktopBackend::processWork();
    NetGatewayReceiveConfig receive;
    receive.m_blocks = 2;
    if (!receive.start())
    {
        return false;
    }
    NetServerLifetimeLease owner;
    bool passed = false;
    if (owner.acquire(false, 0) == 1)
    {
        NetServerManager& manager = NetServerManager::instance();
        passed = owner.setReady(true);
        for (const std::vector<std::string>* args : { &local, &node })
        {
            if (!passed)
            {
                break;
            }
            const int status = manager.init(*args);
            passed = manager.uninit() && status == 1 && owner.stopState() == 0 &&
                work.receiveBufferCount() == 2;
        }
        passed = owner.setReady(false) && passed;
        passed = owner.release() && passed;
    }
    work.uninitReceive();
    return passed && owner.isClosed() && work.receiveBufferCount() == 0;
}

/** 在首次配置网关之前，直接给宿主登记线程模板，核对两种协议实际继承的来源
@param [in] legacy,local,node 三种使用不同线程组合的隔离回环命令
@return 不可用配置未触发替换，覆盖默认线程的有效配置实际启动并回收
*/
static bool FixtureInheritedThreads(const std::vector<std::string>& legacy, const std::vector<std::string>& local,
    const std::vector<std::string>& node)
{
    NetServerManager& manager = NetServerManager::instance();
    CTaskThreadManager& threads = CTaskThreadManager::instance();
    ProcessWork& work = NetSenderDesktopBackend::processWork();
    const auto unavailable = std::make_shared<CTaskThreadConfig>();
    unavailable->m_maximumTasks = 0;
    CTaskThreadManagerConfig inherited;
    inherited.m_defaultThread = *unavailable;
    NetWorkFilePools files;
    files.m_thread = unavailable;
    ProcessWorkConfig ipc;
    NetServerLifetimeLease owner;
    if (owner.acquire(false, 0) != 1)
    {
        return false;
    }
    const auto rejected = [&](const std::vector<std::string>& args) -> bool
    {
        const int status = manager.init(args);
        return manager.uninit() && status == 1 && owner.stopState() == 0;
    };
    bool passed = false;
    uint32_t occupied = 0;
    try
    {
        passed = owner.setReady(true) &&
            threads.configure(inherited).m_status == CTaskThreadOk && rejected(legacy) &&
            threads.configure(CTaskThreadManagerConfig()).m_status == CTaskThreadOk &&
            NetWork::configureFilePools(files) == NI_OK && rejected(node) &&
            NetWork::configureFilePools(NetWorkFilePools()) == NI_OK;
        ipc.m_readThread = *unavailable;
        passed = passed && work.configure(ipc) && rejected(local);
        ipc.m_readThread = CTaskThreadConfig();
        ipc.m_receiveThread = *unavailable;
        passed = passed && work.configure(ipc) && rejected(node) && work.configure(ProcessWorkConfig());
        CTaskThreadManagerConfig limited;
        // 第一个宿主线程已占一项登记。目录只有一块，自定义首次增长只提供四项。
        limited.m_threadMap.nodes.setCapacity(0, -1);
        limited.m_threadMap.nodes.blockRecordLimit = 1;
        limited.m_threadMap.nodes.grow = [](const LockFreeMapGrowContext&) -> size_t { return 4; };
        passed = passed && threads.configure(limited).m_status == CTaskThreadOk;
        if (passed)
        {
            occupied = threads.init();
        }
        passed = passed && occupied != 0 && rejected(node) && threads.count() == 1;
    }
    catch (...) { passed = false; }
    if (occupied != 0)
    {
        passed = threads.uninit(occupied).m_status == CTaskThreadOk && passed;
    }
    NetServerResourceConfig mixed;
    mixed.m_leaseWaitMs = 0;
    mixed.m_executor = std::make_shared<CTaskThreadConfig>();
    try
    {
        // 网关执行线程显式可用，只有原生缓存工作者继承宿主不可用的默认线程。
        passed = passed && threads.configure(inherited).m_status == CTaskThreadOk &&
            manager.configure(mixed) == NI_OK && rejected(node);
    }
    catch (...) { passed = false; }
    passed = owner.setReady(false) && passed;
    passed = owner.release() && passed;
    // 公网协议 2 只用显式执行线程；协议 3 再把文件线程显式覆盖，两者均应正常运行。
    passed = passed && owner.isClosed() && FixtureResourceCommand(mixed, legacy, 0) && NetServerLifetimeSystem::m_readyThreads == 1;
    mixed.m_filePools.m_thread = mixed.m_executor;
    passed = passed && FixtureResourceCommand(mixed, node, 0) && NetServerLifetimeSystem::m_readyThreads == 4;
    return threads.configure(CTaskThreadManagerConfig()).m_status == CTaskThreadOk && passed;
}

/** 观察真实进程模板保留的函数对象，再核查未发送停止的隔离旧租约
@param [in] directory,services 本轮 QA 身份目录和临时服务配置文件
@return 两种协议正常运行且基于错误资源的替换未发出停止请求时返回 true
*/
static bool FixtureResourceProfiles(const std::string& directory, const std::string& services)
{
    const std::vector<std::string> legacy = {"--replace", "--protocol=2", "--listen=127.0.0.1", "--port=0",
        "--identity-directory=" + directory, "--run-for-ms=1"};
    std::vector<std::string> local(legacy);
    local.push_back("--services=" + services);
    std::vector<std::string> node(legacy);
    node[1] = "--protocol=3";
    node.push_back("--advertise=127.0.0.1");
    node.push_back("--seeds=127.0.0.1:1,[::ffff:7f00:0001]:1,127.0.0.1:1");
    // 前两组必须在管理器首次收到显式模板前观察宿主继承；池形状用例会调用 configure。
    if (!FixtureOccupiedReceiver(local, node) || !FixtureInheritedThreads(legacy, local, node) ||
        !NetServerListenerResourceTest::poolReplacement()) { return false; }
    const auto noSlots = std::make_shared<CTaskThreadConfig>();
    noSlots->m_maximumTasks = 0;
    const auto noBuckets = std::make_shared<CTaskThreadConfig>();
    noBuckets->m_taskBuckets = 0;
    std::weak_ptr<int> savedFile, savedProcess;
    {
        const auto file = std::make_shared<int>(0);
        const auto process = std::make_shared<int>(0);
        savedFile = file;
        savedProcess = process;
        NetServerResourceConfig marked;
        marked.m_filePools.m_queue.m_onGrowth = [file](size_t, uint64_t) { (void)file; };
        marked.m_process.m_producers.nodes.m_onGrowth = [process](size_t, uint64_t) { (void)process; };
        const auto oneTask = std::make_shared<CTaskThreadConfig>();
        oneTask->m_maximumTasks = 1;
        oneTask->m_taskMap.initialCapacity = 1;
        oneTask->m_taskMap.maximumCapacity = 1;
        oneTask->m_queue.initialCapacity = 2;
        oneTask->m_queue.maximumCapacity = 2;
        oneTask->m_priorityMap.nodes.setCapacity(1, 1);
        oneTask->m_priorityMap.values.setCapacity(1, 1);
        marked.m_process.m_configureManager = true;
        marked.m_process.m_manager.m_threadMap.nodes.setCapacity(0, 4);
        marked.m_process.m_manager.m_threadMap.values.setCapacity(0, 4);
        marked.m_process.m_receiveMemory.m_localQueueBytes = 16717;
        marked.m_executor = oneTask;
        marked.m_filePools.m_thread = oneTask;
        marked.m_process.m_readThread = *oneTask;
        marked.m_process.m_receiveThread = *oneTask;
        marked.m_process.m_postThread = *noSlots;
        marked.m_process.m_postThread.m_taskBuckets = 0;
        marked.m_configureDialHost = [](void*) -> int32_t { return NI_CANCELLED; };
        marked.m_node.m_routes.initialCapacity = 0;
        marked.m_node.m_routes.maximumCapacity = 0;
        marked.m_node.m_candidates.initialCapacity = 1;
        marked.m_node.m_candidates.maximumCapacity = 1;
        if (!FixtureResourceCommand(marked, node, 0) || !NetWork::nativeFileIoConfigured() ||
            NetServerLifetimeSystem::m_readyThreads != 4) { return false; }
    }
    NetServerResourceConfig ignored;
    const auto unusedThread = std::make_shared<CTaskThreadConfig>(*noSlots);
    unusedThread->m_taskBuckets = 0;
    ignored.m_filePools.m_thread = unusedThread;
    ignored.m_process.m_readThread = *unusedThread;
    ignored.m_process.m_receiveThread = *unusedThread;
    ignored.m_leaseWaitMs = 0;
    ignored.m_filePools.m_hashChunkBytes = 0;
    ignored.m_process.m_receiveMemory.m_localQueueBytes = 1;
    ignored.m_process.m_sendMappingReservePercent = 91;
    ignored.m_node.m_routes.directoryCapacity = 0;
    if (!FixtureResourceCommand(ignored, legacy, 0) || savedFile.expired() || savedProcess.expired())
    {
        return false;
    }
    NetServerResourceConfig badFile;
    badFile.m_leaseWaitMs = 0;
    badFile.m_filePools.m_hashChunkBytes = 0;
    badFile.m_filePools.m_thread = noBuckets;
    badFile.m_process.m_configureManager = true;
    badFile.m_process.m_manager.m_threadMap.nodes.setCapacity(3, 3);
    badFile.m_process.m_manager.m_threadMap.values.setCapacity(3, 3);
    if (!FixtureResourceCommand(badFile, local, 0) || NetServerLifetimeSystem::m_readyThreads != 3 ||
        savedFile.expired() || !savedProcess.expired()) { return false; }
    NetServerResourceConfig badProcess;
    badProcess.m_leaseWaitMs = 0;
    badProcess.m_process.m_sendMappingReservePercent = 91;
    NetServerLifetimeLease owner;
    if (owner.acquire(false, 0) != 1)
    {
        return false;
    }
    bool passed = false;
    try
    {
        NetServerResourceConfig oneCandidate;
        oneCandidate.m_leaseWaitMs = 0;
        oneCandidate.m_node.m_candidates.initialCapacity = 1;
        oneCandidate.m_node.m_candidates.maximumCapacity = 1;
        auto twoSeeds = node;
        twoSeeds.back() = "--seeds=127.0.0.1:1,127.0.0.1:2";
        passed = owner.setReady(true) &&
            FixtureResourceCommand(oneCandidate, twoSeeds, 1) && owner.stopState() == 0 &&
            FixtureResourceCommand(badProcess, local, 1) && owner.stopState() == 0 &&
            FixtureResourceCommand(badFile, node, 1) && owner.stopState() == 0 &&
            FixtureResourceCommand(badProcess, node, 1) && owner.stopState() == 0 &&
            FixtureInvalidThreads(noBuckets, owner, legacy, local, node) &&
            FixtureInvalidThreads(noSlots, owner, legacy, local, node) &&
            FixtureStartupCapacity(owner, local, node);
        // 所有拒绝替换的预检完成后，提交一次有效配置，请求独占租约的持有者退出。
        NetServerResourceConfig waiting;
        waiting.m_leaseWaitMs = 7;
        passed = passed && FixtureResourceCommand(waiting, legacy, 1) &&
            owner.stopState() == 1 &&
            NetServerLifetimeSystem::m_lastReplacementWaitMs == waiting.m_leaseWaitMs;
    }
    catch (...) { passed = false; }
    const bool revoked = owner.setReady(false);
    passed = owner.release() && passed;
    return passed && revoked && owner.isClosed() && NetWork::configureFilePools(NetWorkFilePools()) == NI_OK && savedFile.expired();
}

bool NetServerListenerResourceTest::replacement(const std::string& directory)
{
    const std::string path = CSystem::joinPath(directory, "preflight-services.txt");
    const std::wstring wide = CStringManager::Utf8ToUnicode(path);
    std::string bytes(32, '\0');
    if (!CSystem::secureRandomBytes(reinterpret_cast<uint8_t*>(&bytes[0]), static_cast<uint32_t>(bytes.size())))
    {
        return false;
    }
    std::string service = "7=" + CStringManager::StrToHex(bytes);
    NetInterface::wipe(reinterpret_cast<uint8_t*>(&bytes[0]), static_cast<uint32_t>(bytes.size()));
    FILE* file = CSystem::openPrivateBinaryOutputFile(wide);
    if (!file)
    {
        return false;
    }
    const bool written = CSystem::writeBinaryOutputFile(file, service.data(), service.size());
    const bool closed = CSystem::closeBinaryOutputFile(file);
    NetInterface::wipe(reinterpret_cast<uint8_t*>(&service[0]), static_cast<uint32_t>(service.size()));
    bool passed = false;
    try { passed = written && closed && FixtureResourceProfiles(directory, path); }
    catch (...) { passed = false; }
    return CSystem::deleteFile(wide) && passed;
}