#include "NetServerConfigurationTest.h"
#include "NetServerTestLeaseFiles.h"
#include "../../NetServerManager/NetServerManager/NetGatewayNode.h"
#include "../../NetServerManager/NetServerManager/NetGatewayLocalServer.h"
#include "../../NetServerManager/NetServerManager/NetServerManager.h"
#include "../../NetServerManager/NetServerManager/NetGatewayTask.h"
#include "CSystem/CSystemAPI.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#include <new>
#endif

#include "../../NetGatewayTest/NetGatewayTest/NetTestTlsCertificateData.h"
#include "PlatformTest/PlatformTestAPI.h"

template struct NetServerLocalTestMember<NetServerLocalSendAccess, &NetGatewayLocalServer::send>;
template struct NetServerLocalTestMember<NetServerLocalRoutesAccess, &NetGatewayLocalServer::m_routes>;
template struct NetServerLocalTestMember<NetServerAuthPeersAccess, &NetGatewayLocalServer::m_peers>;
template struct NetServerLocalTestMember<NetServerLocalBufferAccess, &NetGatewayLocalServer::m_wrapBuffer>;

// 连续提交三帧后才由对端收取，覆盖大变小和空正文。
static const uint32_t g_forwardSizes[] = {4096, 3, 0};
static const uint32_t g_forwardCount = sizeof(g_forwardSizes) / sizeof(g_forwardSizes[0]);
static const uint32_t g_allForwardEvents = (1U << g_forwardCount) - 1;
static const char g_authTestLease[] = "NetServerAuthWindowTest";

/** 构造认证时限用例两端约定的测试产品凭据
@return 产品号为 9 的独立凭据副本，供本次登记和证明生成使用
*/
static NetGatewayServiceCredential AuthTestCredential()
{
    NetGatewayServiceCredential credential = {};
    credential.m_product = 9;
    for (uint32_t index = 0; index < sizeof(credential.m_secret); ++index)
    {
        credential.m_secret[index] = static_cast<uint8_t>(index + 1);
    }
    return credential;
}

NetServerAuthObserver::NetServerAuthObserver()
: m_ready(false), m_accepted(false), m_eventMask(0), m_closed(false), m_closeReason(NI_OK), m_bad(false)
{

}

void NetServerAuthObserver::onLocalReady(uint64_t peer, int32_t pid)
{
    m_bad = m_bad || m_ready || peer == 0 || pid <= 0;
    m_ready = true;
}

bool NetServerAuthObserver::onLocalFrame(uint64_t, const NetInterfaceFrame& frame)
{
    if (m_accepted && frame.m_kind == NI_EVENT && frame.m_messageType >= 100 && frame.m_messageType < 100 + g_forwardCount)
    {
        NetInterfaceOrigin origin = {};
        NetInterfaceFrame business = {};
        const uint32_t event = frame.m_messageType - 100;
        const uint32_t bit = 1U << event;
        const int32_t decoded = NetInterfaceService::unwrap(frame, origin, business);
        if (decoded != NI_OK || frame.m_productId != 9 ||
            (m_eventMask & bit) != 0 || origin.m_platform != 1 || origin.m_endpoint != 71 ||
            origin.m_device[0] != 17 || business.m_payloadSize != g_forwardSizes[event])
        {
            std::fprintf(stderr, "Forwarded event %u kind=%u product=%u type=%u bytes=%u decoded=%d origin=%u device=%u business=%u\n",
                event, frame.m_kind, frame.m_productId, frame.m_messageType, frame.m_payloadSize, decoded, origin.m_platform, origin.m_device[0], business.m_payloadSize);
            m_bad = true;
            return true;
        }
        for (uint32_t index = 0; index < business.m_payloadSize; ++index)
        {
            if (business.m_payload[index] != static_cast<uint8_t>(index + event))
            {
                std::fprintf(stderr, "Forwarded event %u byte %u mismatch\n", event, index);
                m_bad = true;
                return true;
            }
        }
        m_eventMask |= bit;
        return true;
    }
    if (!m_ready || m_accepted || frame.m_kind != NI_HELLO_REPLY || frame.m_productId != 9 ||
        frame.m_messageType != 3 || frame.m_requestId == 0)
    {
        m_bad = true;
    }
    else
    {
        m_accepted = true;
    }
    return true;
}

void NetServerAuthObserver::onLocalClosed(uint64_t peer, int32_t reason)
{
    m_bad = m_bad || m_closed || peer == 0;
    m_closed = true;
    m_closeReason = reason;
}

int NetServerConfigurationTest::authClient(const char* pidText, bool expectAccepted)
{
    unsigned pid = 0;
    if (!PlatformTest::caseNumber(pidText, INT32_MAX, pid) || *pidText || !CSystem::isProcessLeaseReady(g_authTestLease, pid))
    {
        return 2;
    }

    NetSenderLocalInbox inbox;
    ProcessWork& ipc = NetSenderDesktopBackend::processWork();
    if (!ipc.setReceiveName("NetServerAuthClient-" + std::to_string(CSystem::currentProcessPid())) ||
        !ipc.addProcessReceiveCallback(&inbox))
    {
        return 1;
    }
    const auto stop = [](ProcessWork* work) { work->uninitReceive(); };
    const std::unique_ptr<ProcessWork, decltype(stop)> receiver(&ipc, stop);
    if (!ipc.initReceive(16452, 8))
    {
        return 1;
    }
    static const uint8_t authority[] = TEST_CA_CRT_RSA_SHA256_PEM;
    NetInterfaceTlsOptions tls = {};
    tls.hostname = "localhost";
    tls.authority = authority;
    tls.authoritySize = sizeof(authority);
    tls.entropy = CSystem::secureRandomBytesCallback;
    NetServerAuthObserver observer;
    NetSenderLocal transport(inbox);
    uint64_t peer = 0;
    const NetGatewayServiceCredential credential = AuthTestCredential();
    uint8_t proof[48] = {};
    if (NetInterfaceService::hello(credential.m_secret, 32, proof, sizeof(proof)) != NI_OK ||
        transport.connect(static_cast<int32_t>(pid), tls, &observer, peer) != NI_OK)
    {
        return 1;
    }
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_HELLO;
    frame.m_messageType = 3;
    frame.m_productId = credential.m_product;
    frame.m_payload = proof;
    frame.m_payloadSize = sizeof(proof);
    const auto deadline = NetInterface::monotonicMilliseconds() + 6000;
    uint64_t submitAt = UINT64_MAX;
    bool attempted = false;
    bool submitted = false;
    while (NetInterface::monotonicMilliseconds() < deadline && !observer.m_closed && !observer.m_bad && observer.m_eventMask != g_allForwardEvents)
    {
        transport.poll();
        if (observer.m_ready && submitAt == UINT64_MAX)
        {
            submitAt = NetInterface::monotonicMilliseconds() + 400;
        }
        if (!attempted && !observer.m_closed && NetInterface::monotonicMilliseconds() >= submitAt)
        {
            const int32_t result = transport.send(peer, frame);
            if (result != NI_OK && (expectAccepted || result != NI_INVALID_STATE))
            {
                return 1;
            }
            submitted = result == NI_OK;
            attempted = true;
        }
        CSystem::Sleep(1);
    }
    std::printf("AUTH_CLIENT tls=%d proof=%d accepted=%d closed=%d reason=%d eventMask=%u bad=%d\n", observer.m_ready, submitted,
        observer.m_accepted, observer.m_closed, observer.m_closeReason, observer.m_eventMask, observer.m_bad);
    return NetInterface::monotonicMilliseconds() < deadline && observer.m_ready && !observer.m_bad && (expectAccepted ? submitted && observer.m_accepted && observer.m_eventMask == g_allForwardEvents :
        observer.m_closed && observer.m_closeReason == NET_INTERFACE_TLS_TRUNCATED && !observer.m_accepted && observer.m_eventMask == 0) ? 0 : 1;
}

NetServerAuthChildTask::NetServerAuthChildTask(bool expectAccepted) :
m_result(-1),
m_expectAccepted(expectAccepted)
{

}

void NetServerAuthChildTask::doTask()
{
    try
    {
        const std::vector<std::string> command = {CSystem::currentExecutablePathUtf8(), "--local-auth-child",
            std::to_string(CSystem::currentProcessPid()), m_expectAccepted ? "accept" : "expire"};
        m_result.store(PlatformTest::runDesktopProcess(command, 9, m_output));
    }
    catch (...)
    {
        m_result.store(1);
    }
}

/** 用独有的本机 IPC 监听和受信的测试 TLS 对端核对一种认证时限
@param [in] window 毫秒
@param [in] expectAccepted 本代是否应接纳就绪后延迟 400 毫秒的同一产品证明
@return 路由器登记及对端观察均符合预期
*/
static bool AuthTestWindow(uint32_t window, bool expectAccepted)
{
    NetGatewayLegacyConfig config;
    config.m_serviceAuthMs = window;
    NetGatewayReceiveConfig blocks;
    blocks.m_blocks = 8;
    NetGatewayLocalServer server(config, blocks);
    static const uint8_t certificate[] = TEST_SRV_CRT_RSA_SHA256_PEM;
    static const uint8_t key[] = TEST_SRV_KEY_RSA_PEM;
    NetInterfaceTlsOptions tls = {};
    tls.server = 1;
    tls.certificate = certificate;
    tls.certificateSize = sizeof(certificate);
    tls.privateKey = key;
    tls.privateKeySize = sizeof(key);
    tls.entropy = CSystem::secureRandomBytesCallback;
    const std::vector<NetGatewayServiceCredential> credentials(1, AuthTestCredential());
    if (!NetSenderDesktopBackend::processWork().setReceiveName("NetServerAuthHost-" + std::to_string(CSystem::currentProcessPid())) ||
        server.startLocal(tls, credentials) != NI_OK || server.gateway().listen("127.0.0.1", 0, tls) != NI_OK)
    {
        return false;
    }
    CTaskThreadManager& manager = CTaskThreadManager::instance();
    auto task = std::make_shared<NetServerAuthChildTask>(expectAccepted);
    const uint32_t worker = manager.init();
    if (!worker)
    {
        return false;
    }
    const auto executor = manager.getThreadInterface(worker);
    bool active = executor && executor->tryPostTask(task, 1, true, false);
    bool registered = false;
    bool validWindow = false;
    bool expired = false;
    uint64_t serverDeadline = 0;
    const auto& peers = server.*ServerLocalMember(NetServerAuthPeersAccess());
    const auto deadline = NetInterface::monotonicMilliseconds() + 10000;
    while (active && (task->m_result.load() == -1 || (!expectAccepted && serverDeadline != 0 && !expired)) &&
        NetInterface::monotonicMilliseconds() < deadline)
    {
        const uint64_t before = NetInterface::monotonicMilliseconds();
        active = server.poll();
        const uint64_t after = NetInterface::monotonicMilliseconds();
        if (serverDeadline == 0 && peers.size() == 1)
        {
            serverDeadline = peers.begin()->second.m_deadline;
            validWindow = serverDeadline >= before + window && serverDeadline <= after + window;
        }
        if (!expectAccepted && peers.empty() && serverDeadline != 0)
        {
            expired = after >= serverDeadline;
            if (!expired) { active = false; }
        }
        if (!registered && server.serviceCount() == 1)
        {
            registered = true;
            const auto& routes = server.*ServerLocalMember(NetServerLocalRoutesAccess());
            NetGatewayOrigin origin = {};
            origin.m_platform = 1;
            origin.m_endpoint = 71;
            origin.m_device[0] = 17;
            for (uint32_t event = 0; event < g_forwardCount; ++event)
            {
                std::vector<uint8_t> body(g_forwardSizes[event]);
                for (uint32_t index = 0; index < body.size(); ++index)
                {
                    body[index] = static_cast<uint8_t>(index + event);
                }
                NetInterfaceFrame frame = {};
                frame.m_kind = NI_EVENT;
                frame.m_productId = 9;
                frame.m_messageType = 100 + event;
                frame.m_payload = body.empty() ? nullptr : body.data();
                frame.m_payloadSize = g_forwardSizes[event];
                if ((server.*ServerLocalMember(NetServerLocalSendAccess()))(routes.begin()->first, frame, origin) != NI_OK)
                {
                    active = false;
                    break;
                }
            }
        }
        CSystem::Sleep(1);
    }
    const bool completed = task->m_result.load() == 0 && NetInterface::monotonicMilliseconds() < deadline;
    const bool joined = manager.waitForEnd(worker).m_status == CTaskThreadOk;
    std::printf("AUTH_WINDOW ms=%u registered=%d child=%d\n%s", window, registered, task->m_result.load(), task->m_output.c_str());
    return active && completed && joined && validWindow && (expectAccepted || expired) && task->m_result.load() == 0 && registered == expectAccepted;
}

/** 短、长两代共用相同回环客户端，子进程在连接前检查测试角色及实际 PID。 */
bool NetServerConfigurationTest::authWindow()
{
    if (!registerTestHost())
    {
        return false;
    }
    std::vector<uint64_t> lease;
    if (CSystem::acquireProcessLease(g_authTestLease, false, 0, lease, std::to_string(CSystem::currentProcessPid())) != 1)
    {
        return false;
    }
    bool cleaned = false;
    const auto release = [&cleaned](std::vector<uint64_t>* state) { cleaned = ReleaseServerTestLease(g_authTestLease, *state); };
    std::unique_ptr<std::vector<uint64_t>, decltype(release)> owner(&lease, release);
    const bool passed = CSystem::setProcessLeaseReady(lease, true) && AuthTestWindow(100, false) && AuthTestWindow(3000, true);
    owner.reset();
    return passed && cleaned;
}

int NetServerConfigurationTest::resourceBounds()
{
    NetServerResourceConfig resources;
    const NetServerResourceConfig independent;
    if (resources.m_node.m_localHandshakeMs != -1 || resources.m_legacy.m_localHandshakeMs != -1)
    {
        return 1;
    }
    for (int32_t value : {-2, -1, 0, 1, 99, 100, 60000, 60001, INT32_MAX})
    {
        const bool accepted = value == -1 || value == 0 || (value >= 100 && value <= 60000);
        resources.m_node.m_localHandshakeMs = value;
        if (resources.valid() != accepted)
        {
            return 1;
        }
        resources.m_node.m_localHandshakeMs = -1;
        resources.m_legacy.m_localHandshakeMs = value;
        if (resources.valid() != accepted)
        {
            return 1;
        }
        resources.m_legacy.m_localHandshakeMs = -1;
    }
    if (!resources.valid() || resources.m_node.m_routes.initialCapacity != 32 ||
        resources.m_node.m_controls.initialCapacity != 32 || resources.m_node.m_records.initialCapacity != 32 ||
        resources.m_receive.m_blockBytes != 16452 || resources.m_receive.m_blocks != 16 ||
        resources.m_receive.m_expandThreshold != 0 || resources.m_receive.m_expandCount != 16 ||
        resources.m_receive.m_idleSeconds != 60 || resources.m_receive.m_maxExpansions != 31)
    {
        std::fputs("Server receiver defaults differ\n", stderr);
        return 1;
    }
    // 每个调度字段都有明确默认值，独立拒绝零间隔，租约上限沿用 CSystem。
    uint32_t NetServerResourceConfig::* intervals[] = { &NetServerResourceConfig::m_lifecyclePollMs,
        &NetServerResourceConfig::m_executionWaitMs, &NetServerResourceConfig::m_idlePollMs,
        &NetServerResourceConfig::m_shutdownPollMs };
    const uint32_t defaults[] = { 10, 100, 2, 1 };
    for (size_t index = 0; index < sizeof(intervals) / sizeof(intervals[0]); ++index)
    {
        uint32_t& value = resources.*intervals[index];
        if (value != defaults[index])
        {
            return 1;
        }
        value = 0;
        if (resources.valid())
        {
            return 1;
        }
        value = defaults[index] + 1;
        if (!resources.valid())
        {
            return 1;
        }
    }
    if (resources.m_leaseWaitMs != 10000 || resources.m_legacy.m_serviceAuthMs != 5000)
    {
        return 1;
    }
    resources.m_leaseWaitMs = 30001;
    if (resources.valid())
    {
        return 1;
    }
    resources.m_leaseWaitMs = 30000;
    resources.m_legacy.m_serviceAuthMs = 0;
    if (resources.valid())
    {
        return 1;
    }
    resources.m_legacy.m_serviceAuthMs = 1;
    if (!resources.valid())
    {
        return 1;
    }
    resources.m_node.m_dialHandshakeMs = 99;
    if (resources.valid())
    {
        return 1;
    }
    resources.m_node.m_dialHandshakeMs = 0;
    if (!resources.valid())
    {
        return 1;
    }
    resources.m_receive.m_maxExpansions = -2;
    if (resources.valid())
    {
        return 1;
    }
    resources.m_receive.m_maxExpansions = 0;
    resources.m_receive.m_expandCount = 0;
    if (!resources.valid())
    {
        return 1;
    }
    resources.m_node.m_outbound.m_stepBudget = 0;
    if (resources.valid())
    {
        return 1;
    }
    resources.m_node.m_outbound.m_stepBudget = 7;
    resources.m_receive.m_blockBytes = 32768;
    resources.m_receive.m_blocks = 3;
    resources.m_receive.m_expandThreshold = 1;
    resources.m_receive.m_idleSeconds = 30;
    if (!resources.valid() || resources.m_node.m_listener.m_stepBudget != 64)
    {
        return 1;
    }
    // 已配置对象和独立对象同时存活；此处全部预期值来自公开默认配置。
    const NetGatewayReceiveConfig& receive = independent.m_receive;
    if (!independent.valid() || independent.m_node.m_outbound.m_stepBudget != 64 ||
        independent.m_node.m_listener.m_stepBudget != 64 || independent.m_node.m_dialHandshakeMs != 5000 ||
        independent.m_legacy.m_serviceAuthMs != 5000 || independent.m_leaseWaitMs != 10000 ||
        receive.m_blockBytes != 16452 || receive.m_blocks != 16 || receive.m_expandThreshold != 0 ||
        receive.m_expandCount != 16 || receive.m_idleSeconds != 60 || receive.m_maxExpansions != 31)
    {
        return 1;
    }
    for (size_t index = 0; index < sizeof(intervals) / sizeof(intervals[0]); ++index)
    {
        if (independent.*intervals[index] != defaults[index])
        {
            return 1;
        }
    }
    return 0;
}

int NetServerConfigurationTest::nodePools()
{
    NetServerResourceConfig resources;
    // 每次仅使一个必需池失效。标记回调必须未执行，即节点尚未进入本地链路配置。
    const std::string nodeName = "node.0123456789abcdef0123456789abcdef";
    LockFreeHashMapPoolConfig NetGatewayNodeConfig::* pools[] = { &NetGatewayNodeConfig::m_routes,
        &NetGatewayNodeConfig::m_candidates, &NetGatewayNodeConfig::m_members, &NetGatewayNodeConfig::m_retiredBoots, &NetGatewayNodeConfig::m_outboundRecords,
        &NetGatewayNodeConfig::m_controls, &NetGatewayNodeConfig::m_records };
    for (auto pool : pools)
    {
        NetGatewayNodeConfig invalid;
        (invalid.*pool).maximumCapacity = 0;
        bool reachedLocal = false;
        invalid.m_configureLocal = [&reachedLocal](NetSenderLocalInbox&, NetSenderLink&) -> int32_t
        {
            reachedLocal = true;
            return NI_CANCELLED;
        };
        NetGatewayNode rejected(nodeName, "", "", invalid, resources.m_receive);
        if (rejected.listen("127.0.0.1", 0, "127.0.0.1", 1) == NI_OK || reachedLocal || rejected.localPort() != 0 ||
            rejected.configureRoutePool(resources.m_node.m_routes) != NI_OK)
        {
            return 1;
        }
    }

    return 0;
}

int NetServerConfigurationTest::nodeLocal()
{
    NetServerResourceConfig resources;
    const std::string nodeName = "node.0123456789abcdef0123456789abcdef";
    bool called = false;
    NetGatewayNodeConfig good;
    good.m_routes.maximumCapacity = -1;
    good.m_configureLocal = [&called](NetSenderLocalInbox&, NetSenderLink& link) -> int32_t
    {
        called = true;
        return link.configurePoll(0, 10);
    };
    NetGatewayNode node(nodeName, "", "", good, resources.m_receive);
    if (node.listen("127.0.0.1", 0, "127.0.0.1", 1) != NI_INVALID_ARGUMENT || !called ||
        NetSenderDesktopBackend::processWork().receiveBufferCount() != 0)
    {
        return 1;
    }
    NetSenderLocalInbox standby;
    ProcessWork& ipc = NetSenderDesktopBackend::processWork();
    if (!ipc.canStartExclusiveReceive() || !ipc.addProcessReceiveCallback(&standby))
    {
        return 1;
    }
    called = false;
    const int32_t occupied = node.listen("127.0.0.1", 0, "127.0.0.1", 1);
    const bool preserved = !ipc.canStartExclusiveReceive();
    const bool removed = ipc.uninitReceiveCallback(&standby);
    return occupied == NI_INVALID_STATE && !called && preserved && removed && ipc.canStartExclusiveReceive() ? 0 : 1;
}

int NetServerConfigurationTest::legacyRouter()
{
    NetServerResourceConfig resources;
    resources.m_legacy.m_configureRouter = [](NetGatewayServer& router) -> int32_t
    {
        return router.configureFileLeaseLimit(0);
    };
    NetGatewayLocalServer local(resources.m_legacy, resources.m_receive);
    if (local.status() != NI_INVALID_ARGUMENT || local.gateway().localPort() != 0)
    {
        return 1;
    }
    // 本实例从未启动运输。合法帧应走到运输层；校验失败的帧则保留包装层原错误。
    NetGatewayLocalServer sender;
    const auto submit = ServerLocalMember(NetServerLocalSendAccess());
    const auto& buffer = sender.*ServerLocalMember(NetServerLocalBufferAccess());
    (sender.*ServerLocalMember(NetServerLocalRoutesAccess()))[1] = 99;
    NetGatewayOrigin origin = {};
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_EVENT;
    frame.m_payloadSize = NET_INTERFACE_DEFAULT_PAYLOAD_LIMIT + 1;
    if (buffer || (sender.*submit)(1, frame, origin) != NI_NOT_FOUND || buffer)
    {
        return 1;
    }
    std::vector<uint8_t> body(NET_INTERFACE_DEFAULT_PAYLOAD_LIMIT, 0x5a);
    frame.m_payloadSize = static_cast<uint32_t>(body.size());
    frame.m_payload = body.data();
    if ((sender.*submit)(1, frame, origin) != NI_INVALID_STATE || !buffer ||
        std::any_of(buffer.get(), buffer.get() + 32 + body.size(), [](uint8_t byte) { return byte != 0; }))
    {
        return 1;
    }
    const uint8_t* saved = buffer.get();
    frame.m_payload = nullptr;
    if ((sender.*submit)(1, frame, origin) != NI_INVALID_ARGUMENT || saved != buffer.get())
    {
        return 1;
    }
    frame.m_payloadSize = 0;
    if ((sender.*submit)(1, frame, origin) != NI_INVALID_STATE || saved != buffer.get() ||
        std::any_of(buffer.get(), buffer.get() + 32, [](uint8_t byte) { return byte != 0; }) || (local.*ServerLocalMember(NetServerLocalBufferAccess())))
    {
        return 1;
    }
    return 0;
}

int NetServerConfigurationTest::legacyLocal()
{
    NetServerResourceConfig resources;
    // 只有本机注册开启时才应用兼容IPC配置，拒绝后不能遗留回调或接收区。
    int legacyCalls = 0;
    NetGatewayLegacyConfig legacy;
    legacy.m_configureLocal = [&legacyCalls](NetSenderLocalInbox&, NetSenderLocal& transport) -> int32_t
    {
        ++legacyCalls;
        NetSenderLocalPolicy policy;
        policy.m_backpressureMs = 0;
        return transport.configurePolicy(policy);
    };
    NetGatewayLocalServer service(legacy, resources.m_receive);
    NetGatewayServiceCredential credential = {};
    credential.m_product = 9;
    for (uint32_t index = 0; index < sizeof(credential.m_secret); ++index)
    {
        credential.m_secret[index] = static_cast<uint8_t>(index + 1);
    }
    NetInterfaceTlsOptions tls = {};
    std::vector<NetGatewayServiceCredential> credentials(1, credential);
    if (service.startLocal(tls, credentials) != NI_INVALID_ARGUMENT || legacyCalls != 1 ||
        NetSenderDesktopBackend::processWork().receiveBufferCount() != 0)
    {
        return 1;
    }

    NetSenderLocalInbox standby;
    ProcessWork& ipc = NetSenderDesktopBackend::processWork();
    if (!ipc.canStartExclusiveReceive() || !ipc.addProcessReceiveCallback(&standby))
    {
        return 1;
    }
    const int32_t occupied = service.startLocal(tls, credentials);
    const bool preserved = !ipc.canStartExclusiveReceive();
    const bool removed = ipc.uninitReceiveCallback(&standby);
    return occupied == NI_INVALID_STATE && legacyCalls == 1 && preserved && removed && ipc.canStartExclusiveReceive() ? 0 : 1;
}

int NetServerConfigurationTest::receiver()
{
    NetServerResourceConfig resources;
    // 真实启动两块共享区，关闭后回调线程和物理块须收回。只使用测试进程的独有名称。
    ProcessWork& ipc = NetSenderDesktopBackend::processWork();
    const int32_t threads = CTaskThreadManager::instance().count();
    if (ipc.receiveBufferCount() != 0 ||
        !ipc.setReceiveName("NetServerConfigurationTest-" + std::to_string(CSystem::currentProcessPid())))
    {
        return 1;
    }
    const bool defaultShape = resources.m_receive.start() && ipc.receiveBufferCount() == 16 &&
        ipc.receivePayloadCapacity() == 16440;
    ipc.uninitReceive();
    if (!defaultShape || ipc.receiveBufferCount() != 0 || CTaskThreadManager::instance().count() != threads)
    {
        return 1;
    }
    resources.m_receive.m_blocks = 2;
    resources.m_receive.m_blockBytes = 16451;
    if (resources.valid() || resources.m_receive.start() || ipc.receiveBufferCount() != 0)
    {
        return 1;
    }
    resources.m_receive.m_blockBytes = 16453;
    const int32_t configuredLimit = ipc.configuredReceivePayloadLimit(resources.m_receive.m_blockBytes);
    const bool receiving = resources.m_receive.start();
    const bool actual = receiving && ipc.receiveBufferCount() == 2 && ipc.receivePayloadCapacity() == 16441 &&
        configuredLimit == 16441 && ipc.receivePayloadLimit() == configuredLimit;
    ipc.uninitReceive();
    if (!actual || ipc.receiveBufferCount() != 0 || CTaskThreadManager::instance().count() != threads)
    {
        return 1;
    }

    return 0;
}

int NetServerConfigurationTest::configFreeze()
{
    NetServerResourceConfig resources;
    // 帮助命令进入真实管理器的已初始化状态，无需文件、套接字或签发机构。
    NetServerManager& manager = NetServerManager::instance();
    resources.m_listenHostPools.m_enabled = true;
    resources.m_listenHostPools.m_pools.m_inputBudget = 0;
    if (manager.configure(resources) != NI_INVALID_ARGUMENT)
    {
        return 1;
    }
    resources.m_listenHostPools.m_enabled = false;
    resources.m_dialHostPools.m_enabled = true;
    resources.m_dialHostPools.m_pools.m_deliveryBudget = 0;
    if (manager.configure(resources) != NI_INVALID_ARGUMENT)
    {
        return 1;
    }
    resources.m_dialHostPools.m_enabled = false;
    if (manager.configure(resources) != NI_OK)
    {
        return 1;
    }
    resources.m_receive.m_blocks = 0;
    if (manager.configure(resources) != NI_INVALID_ARGUMENT || manager.init({"--help"}) != 0)
    {
        return 1;
    }
    const bool frozen = manager.configure(NetServerResourceConfig()) == NI_INVALID_STATE && manager.run() == 0;
    if (!manager.uninit() || !frozen || manager.configure(NetServerResourceConfig()) != NI_OK)
    {
        return 1;
    }

    return 0;
}

#if defined(_MSC_VER) && defined(_DEBUG)
// 构造与钩子在同一线程同步运行；其他线程的申请全部交给原钩子。
static __declspec(thread) NetServerCopyAllocations* g_copyAllocations = nullptr;
static std::atomic<_CRT_ALLOC_HOOK> g_previousCopyHook(nullptr);

/** 按尺寸和次序观察普通 CRT 分配，仅拒绝本轮选定的资源和标准库的等价重试
@param [in] operation,data,size,block,request,file,line 调试 CRT 的原始分配事件
@return 选定分配返回 0，其余交给原钩子
*/
static int __cdecl GatewayCopyAllocation(int operation, void* data, size_t size, int block, long request,
    const unsigned char* file, int line)
{
    NetServerCopyAllocations* probe = g_copyAllocations;
    if (probe && operation == _HOOK_ALLOC && block == _NORMAL_BLOCK)
    {
        if (size == probe->m_markerBytes)
        {
            ++probe->m_markerCalls;
        }
        if (size == probe->m_targetBytes && ++probe->m_targetCalls == probe->m_rejectAt)
        {
            probe->m_rejected = true;
        }
        if (probe->m_rejected && (size == probe->m_targetBytes || size == probe->m_retryBytes))
        {
            return 0;
        }
    }
    const _CRT_ALLOC_HOOK previous = g_previousCopyHook.load();
    return previous ? previous(operation, data, size, block, request, file, line) : 1;
}

/** 用人工长字符串观察构造失败前是否已经申请私钥副本的缓冲
@param [in] node true 检查节点的末尾游标预留，false 检查配置副本的身份目录
@return 成功构造时观察到一次标记申请，受控分配抛出时没有标记申请
*/
static bool GatewayTestCopyFailure(bool node)
{
    NetGatewayConfiguration source;
    source.m_identityDirectory.assign(6143, 'd');
    const std::string marker(12031, 'M');
    const std::string empty;
    std::string cursor;
    cursor.reserve(39);
    NetServerCopyAllocations probe = {};
    probe.m_markerBytes = marker.capacity() + 1;
    probe.m_targetBytes = (node ? cursor.capacity() : source.m_identityDirectory.capacity()) + 1;
    probe.m_retryBytes = node ? 40 : source.m_identityDirectory.size() + 1;
    for (uint32_t pass = 0; pass < 3; ++pass)
    {
        if (pass == 1)
        {
            source.m_privateKey = marker;
        }
        // 前两轮分别用空字段与人工标记校验尺寸。末轮拒绝成功构造中最后一次目标申请。
        if (pass == 2)
        {
            probe.m_rejectAt = probe.m_targetCalls;
        }
        probe.m_targetCalls = 0;
        probe.m_markerCalls = 0;
        bool exhausted = false;
        bool unexpected = false;
        const _CRT_ALLOC_HOOK previous = _CrtGetAllocHook();
        g_previousCopyHook.store(previous);
        _CrtSetAllocHook(GatewayCopyAllocation);
        g_copyAllocations = &probe;
        try
        {
            if (node)
            {
                NetGatewayNode value(empty, empty, source.m_privateKey, source.m_resources.m_node, source.m_resources.m_receive);
                g_copyAllocations = nullptr;
            }
            else
            {
                NetGatewayConfiguration value(source);
                g_copyAllocations = nullptr;
            }
        }
        catch (const std::bad_alloc&)
        {
            exhausted = true;
        }
        catch (...)
        {
            unexpected = true;
        }
        g_copyAllocations = nullptr;
        _CrtSetAllocHook(previous);
        if (unexpected || probe.m_targetCalls == 0 || probe.m_rejected != (pass == 2) || exhausted != (pass == 2) ||
            probe.m_markerCalls != (pass == 1 ? 1U : 0U))
        {
            std::fprintf(stderr, "COPY_ORDER %s pass=%u marker=%u target=%u rejected=%d exhausted=%d\n",
                node ? "node" : "configuration", pass, probe.m_markerCalls, probe.m_targetCalls, probe.m_rejected, exhausted);
            return false;
        }
    }
    return true;
}
#endif

int NetServerConfigurationTest::taskCopy()
{
#if defined(_MSC_VER) && defined(_DEBUG)
    if (!GatewayTestCopyFailure(false) || !GatewayTestCopyFailure(true))
    {
        return 1;
    }
#endif
    // 完整运行模式2任务，路由器配置回调先于任何TLS或监听调用执行。任务须保留自己的配置快照。
    bool taskConfigured = false;
    NetGatewayConfiguration configuration;
    configuration.m_protocol = 2;
    configuration.m_resources.m_legacy.m_configureRouter = [&taskConfigured](NetGatewayServer&) -> int32_t
    {
        taskConfigured = true;
        return NI_CANCELLED;
    };
    NetGatewayTask task(configuration);
    configuration.m_resources.m_legacy.m_configureRouter = nullptr;
    task.doTask();
    if (!task.done() || task.error() != NI_CANCELLED || task.port() != 0 || !taskConfigured)
    {
        return 1;
    }
    return 0;
}