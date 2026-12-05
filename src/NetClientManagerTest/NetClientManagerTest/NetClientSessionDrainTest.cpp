#include "NetClientSessionDrainTest.h"
#include "NetClientBridgeTest.h"
#include "../../NetClientManager/NetClientManager/NetClientResourceConfig.h"
#include "NetClientSessionDrainCertificates.inl"
#include "NetSender/NetSenderAPI.h"
#include "NetWork/NetWorkAPI.h"
#include "LibuvTcp/LibuvTcpAPI.h"
#include "CSystem/CSystemAPI.h"
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#ifndef _WIN32
#include <cerrno>
#include <sys/wait.h>
#endif

// 独立预期：正文超过客户端固定 IPC 接收区与 64 KiB 搬运积压，暂停回调时不能发布完毕。
static const uint32_t kDrainBodySize = 786432;
// 完整 64 位原请求号，响应不得被上游内部编号覆盖。
static const uint64_t kDrainRequest = UINT64_C(0x100000019);
// 用例的产品编号，用于端到端关联检查。
static const uint32_t kDrainProduct = 77;
// 普通业务类型，避开文件控制保留编号。
static const uint32_t kDrainType = 701;

/** 将首个失败条件变成普通测试异常，保留栈上资源收尾
@param [in] valid 条件结果
@param [in] message 固定诊断文本，调用期间借用
*/
static void DrainRequire(bool valid, const char* message)
{
    if (!valid)
    {
        throw std::runtime_error(message);
    }
}

/** 提供测试 TLS 的系统强随机，不改变生产信任根
@param [in] context 未使用
@param [out] output 独占输出缓冲
@param [in] size 请求的随机字节数
@return 0 成功，负数表示系统随机失败
*/
static int32_t DrainEntropy(void* context, uint8_t* output, uint32_t size)
{
    (void)context;
    return CSystem::secureRandomBytesCallback(nullptr, output, size);
}

/** 为直接构造网关的测试宿主登记生产同款网络函数表及系统强随机
没有创建宿主、拨号或监听；已有可用宿主表时沿用该表。
@return 公共宿主初始化结果
*/
static int32_t DrainConfigureHost()
{
    uint8_t probe = 0;
    if (NetTransport::randomBytes(&probe, 1) == NI_OK)
    {
        return NI_OK;
    }
    NetHostFunctions functions = {};
    functions.structSize = sizeof(functions);
    functions.version = 1;
    functions.create = LibuvTcp::hostCreate;
    functions.listen = LibuvTcp::hostListen;
    functions.connect = LibuvTcp::hostConnect;
    functions.poll = LibuvTcp::hostPoll;
    functions.write = LibuvTcp::post;
    functions.pauseRead = LibuvTcp::hostPauseRead;
    functions.close = LibuvTcp::hostClose;
    functions.shutdown = LibuvTcp::hostShutdown;
    functions.destroy = LibuvTcp::hostDestroy;
    functions.localPort = LibuvTcp::hostLocalPort;
    functions.peerCount = LibuvTcp::hostPeerCount;
    functions.entropy = CSystem::secureRandomBytesCallback;
    functions.execution.create = LibuvTcp::hostLoopCreate;
    functions.execution.exchange = LibuvTcp::hostLoopExchange;
    functions.execution.begin = LibuvTcp::hostLoopBegin;
    functions.execution.wait = LibuvTcp::hostLoopWait;
    functions.execution.wake = LibuvTcp::hostLoopWake;
    functions.execution.destroy = LibuvTcp::hostLoopDestroy;
    return NetWork::configureHost(functions, LibuvTcp::hostDialOutputPending, 16U * 1024U * 1024U);
}

/** 构造只引用本翻译单元公开测试证书的 TLS 配置
@param [in] server true 为本机网关，false 为客户端
@return 持续有效的测试证书借用及真实随机函数
*/
static NetInterfaceTlsOptions DrainTls(bool server)
{
    NetInterfaceTlsOptions options = {};
    options.server = server ? 1 : 0;
    options.hostname = server ? nullptr : "localhost";
    options.authority = kDrainAuthority;
    options.authoritySize = sizeof(kDrainAuthority);
    options.certificate = kDrainCertificate;
    options.certificateSize = sizeof(kDrainCertificate);
    options.privateKey = kDrainPrivateKey;
    options.privateKeySize = sizeof(kDrainPrivateKey);
    options.entropy = DrainEntropy;
    options.handshakeTimeoutMs = 5000;
    return options;
}

ClientDrainSession::ClientDrainSession() :
m_listener(nullptr),
m_request(0),
m_product(0),
m_type(0),
m_ready(false),
m_pending(false),
m_delivered(false)
{

}

int32_t ClientDrainSession::connect(const char* address, uint32_t port, const NetInterfaceTlsOptions& tls,
    const NetInterfaceHandshakeOptions& options, NetSessionListener* listener)
{
    (void)address;
    (void)port;
    (void)tls;
    if (m_delivered)
    {
        return NI_INVALID_STATE;
    }
    m_listener = listener;
    m_ready = true;
    listener->onSessionReady(1, options.m_maxRequests, options.m_maxChunk);
    return NI_OK;
}

bool ClientDrainSession::poll()
{
    if (m_pending)
    {
        m_pending = false;
        std::vector<uint8_t> body(kDrainBodySize);
        for (size_t offset = 0; offset < body.size(); ++offset)
        {
            body[offset] = static_cast<uint8_t>(offset * 17 + 29);
        }
        m_listener->onSessionResult(1, m_request, m_product, m_type, NI_RPC_SUCCESS,
            body.data(), static_cast<uint32_t>(body.size()));
        m_ready = false;
        m_delivered = true;
        m_listener->onSessionClosed(1, NI_TRUNCATED, 0);
    }
    return m_ready;
}

bool ClientDrainSession::ready() const
{
    return m_ready;
}

uint64_t ClientDrainSession::generation() const
{
    return 1;
}

uint32_t ClientDrainSession::negotiatedCapabilities() const
{
    return 1;
}

int32_t ClientDrainSession::beginForwardedRequest(uint32_t product, uint32_t type, uint64_t startedMs, uint32_t timeoutMs, uint64_t& id)
{
    id = 0;
    const uint64_t now = NetInterface::monotonicMilliseconds();
    if (now >= startedMs && now - startedMs >= timeoutMs) { return NI_TIMEOUT; }
    if (!m_ready || m_request != 0 || timeoutMs == 0)
    {
        return NI_INVALID_STATE;
    }
    m_product = product;
    m_type = type;
    m_request = UINT64_C(0x200000031);
    id = m_request;
    return NI_OK;
}

int32_t ClientDrainSession::sendRequest(uint64_t id, const uint8_t* body, uint32_t size)
{
    if (id != m_request || m_product != kDrainProduct || m_type != kDrainType ||
        size != 3 || body == nullptr || body[0] != 0x31 || body[1] != 0 || body[2] != 0xf7)
    {
        return NI_PROTOCOL_ERROR;
    }
    m_pending = true;
    return NI_OK;
}

int32_t ClientDrainSession::cancel(uint64_t id)
{
    (void)id;
    return NI_OK;
}

int32_t ClientDrainSession::sendData(const NetInterfaceFrame& frame)
{
    (void)frame;
    return NI_NOT_SUPPORTED;
}

void ClientDrainSession::close(int32_t reason)
{
    if (m_ready)
    {
        m_ready = false;
        m_listener->onSessionClosed(1, reason, 0);
    }
}

void ClientDrainSession::shutdown()
{
    m_ready = false;
    m_pending = false;
    m_listener = nullptr;
}

// 宏仅覆盖本测试翻译单元的生产源码副本，不改变已编译的生产类型或库。
#define NetSession ClientDrainSession
#define NetClientGatewayPeer ClientDrainGatewayPeer
#define NetClientGatewayRequest ClientDrainGatewayRequest
#define NetClientGatewayFile ClientDrainGatewayFile
#define NetClientGateway ClientDrainGateway
#define private public
#include "../../NetClientManager/NetClientManager/NetClientGateway.h"
#undef private
#include "../../NetClientManager/NetClientManager/NetClientGateway.cpp"
#undef NetClientGateway
#undef NetClientGatewayFile
#undef NetClientGatewayRequest
#undef NetClientGatewayPeer
#undef NetSession

ClientDrainInbox::ClientDrainInbox() :
m_hold(false),
m_waiting(false)
{

}

void ClientDrainInbox::receive(int32_t pid, const char* buffer, int32_t length, MessageType type)
{
    if (static_cast<int32_t>(type) == NET_SENDER_LOCAL_MESSAGE && m_hold.load())
    {
        m_waiting.store(true);
        while (m_hold.load())
        {
            CSystem::Sleep(1);
        }
    }
    NetSenderLocalInbox::receive(pid, buffer, length, type);
}

ClientDrainReceiver::ClientDrainReceiver() :
m_local(m_inbox),
m_peer(0),
m_responses(0),
m_closes(0),
m_responsesAtClose(0),
m_reason(NI_OK),
m_receiving(false),
m_ready(false),
m_bad(false)
{

}

ClientDrainReceiver::~ClientDrainReceiver()
{
    m_inbox.m_hold.store(false);
    m_local.shutdown();
    if (m_receiving)
    {
        NetSenderDesktopBackend::processWork().uninitReceiveCallback(&m_inbox);
    }
}

void ClientDrainReceiver::start(uint32_t parent)
{
    ProcessWork& work = NetSenderDesktopBackend::processWork();
    DrainRequire(work.canStartExclusiveReceive(), "session drain child receiver already owned");
    const std::string name = "NetClientSessionDrainChild-" + CSystem::uuid(0);
    DrainRequire(work.setReceiveName(name), "session drain child isolated receiver name");
    DrainRequire(work.addProcessReceiveCallback(&m_inbox), "session drain child callback registration");
    m_receiving = true;
    // 同时固定共享区及读线程搬运积压，避免默认自动扩容掩盖真实 IPC 输出背压。
    ProcessWorkMemoryConfig memory;
    memory.m_localQueueBytes = 65536;
    DrainRequire(work.initReceive(16452, 16, 0, 0, 0, 0, memory), "session drain child receiver initialization");
    uint64_t peer = 0;
    DrainRequire(m_local.connect(static_cast<int32_t>(parent), DrainTls(false), this, peer) == NI_OK,
        "session drain child TLS connect");
}

void ClientDrainReceiver::onLocalReady(uint64_t peer, int32_t pid)
{
    m_bad = m_bad || m_peer != 0 || pid <= 0;
    m_peer = peer;
    NetInterfaceHandshakeOptions options = {};
    options.m_platform = 1;
    options.m_capabilities = 1;
    options.m_maxRequests = 2;
    options.m_maxChunk = 65536;
    options.m_timeoutMs = 5000;
    options.m_device[0] = 1;
    if (DrainEntropy(nullptr, options.m_nonce, sizeof(options.m_nonce)) != 0)
    {
        m_bad = true;
        return;
    }
    m_handshake.reset(new NetInterfaceHandshake(options, NetInterface::monotonicMilliseconds()));
    NetInterfaceFrame hello = {};
    if (m_handshake->peekOutput(hello) != NI_READY || m_local.send(peer, hello) != NI_OK)
    {
        m_bad = true;
        return;
    }
    m_handshake->consumeOutput();
}

bool ClientDrainReceiver::onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (!m_ready)
    {
        m_bad = m_bad || peer != m_peer || !m_handshake ||
            m_handshake->accept(frame, NetInterface::monotonicMilliseconds()) != NI_READY;
        m_ready = !m_bad;
        return true;
    }
    NetInterfaceRpcView body = {};
    m_bad = m_bad || m_closes != 0 || m_responses != 0 || peer != m_peer ||
        frame.m_kind != NI_RESPONSE || frame.m_productId != kDrainProduct ||
        frame.m_messageType != kDrainType || frame.m_requestId != kDrainRequest ||
        NetInterfaceRpc::parse(frame, body) != NI_OK || body.m_value != NI_RPC_SUCCESS ||
        body.m_parent != 0 || body.m_size != kDrainBodySize;
    for (uint32_t offset = 0; !m_bad && offset < body.m_size; ++offset)
    {
        m_bad = body.m_data[offset] != static_cast<uint8_t>(offset * 17 + 29);
    }
    ++m_responses;
    return true;
}

void ClientDrainReceiver::onLocalClosed(uint64_t peer, int32_t reason)
{
    m_bad = m_bad || peer != m_peer;
    ++m_closes;
    m_responsesAtClose = m_responses;
    m_reason = reason;
}

/** 配置小的真实输出量子；积压仍由生产 TLS 和 IPC 队列承担
@param [in,out] inbox 不修改，接收预算由真实接收器负责
@param [in,out] local 尚未启动的真实本机运输
@return 真实策略配置结果
*/
static int32_t DrainConfigureLocal(NetSenderLocalInbox& inbox, NetSenderLocal& local)
{
    (void)inbox;
    NetSenderLocalPolicy policy;
    policy.m_outputBytes = 16384;
    const std::string name = "NetClientSessionDrainParent-" + CSystem::uuid(0);
    if (!NetSenderDesktopBackend::processWork().setReceiveName(name))
    {
        return NI_INVALID_STATE;
    }
    return local.configurePolicy(policy);
}

/** 启动本 EXE 的隐藏客户端；POSIX 保留可回收的直接子进程关系
@param [out] monitor Windows 进程监视句柄或 POSIX 子进程 PID
@return 启动成功时 true
*/
static bool DrainStartChild(uint64_t& monitor)
{
    uint32_t pid = 0;
    return NetClientBridgeTest::startManager(CSystem::currentExecutablePathUtf8(),
        {"--client-session-drain-child", std::to_string(CSystem::currentProcessPid())}, pid, monitor);
}

/** 检查并回收本次自有客户端，绝不访问业务 Guard 或其他 PID
@param [in,out] monitor 自有句柄或直接子 PID；确认退出并回收后清零，其他错误保留清理所有权
@param [out] code 子进程正常退出码，异常为 -1
@return 0 仍运行、1 已退出、-1 系统错误
*/
static int DrainPollChild(uint64_t& monitor, int32_t& code)
{
#ifdef _WIN32
    const int status = CSystem::pollProcessMonitor(monitor, code);
    if (status == 1)
    {
        CSystem::closeProcessMonitor(monitor);
    }
    return status;
#else
    int status = 0;
    const pid_t child = static_cast<pid_t>(monitor);
    const pid_t result = waitpid(child, &status, WNOHANG);
    if (result == 0 || (result < 0 && errno == EINTR))
    {
        return 0;
    }
    if (result != child)
    {
        if (result < 0 && errno == ECHILD)
        {
            monitor = 0;
        }
        return -1;
    }
    monitor = 0;
    code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return 1;
#endif
}

/** 等待自有子进程退出；超时或观察失败仍保持失败，并强制回收尚持有的进程
@param [in,out] monitor 本用例持有的监视句柄或未回收的直接子进程 PID
@param [in] timeoutMs 正常退出等待上限，单位毫秒
@return 在期限内确认退出并回收为 true；强制回收即使成功仍为 false
*/
static bool DrainFinishChild(uint64_t& monitor, uint32_t timeoutMs)
{
    if (monitor == 0)
    {
        return true;
    }
    const uint64_t deadline = NetInterface::monotonicMilliseconds() + timeoutMs;
    int32_t code = -1;
    while (NetInterface::monotonicMilliseconds() < deadline)
    {
        const int status = DrainPollChild(monitor, code);
        if (status != 0)
        {
            if (status == 1 && NetInterface::monotonicMilliseconds() < deadline)
            {
                return true;
            }
            break;
        }
        CSystem::Sleep(1);
    }
    std::fprintf(stderr, "session drain owned child cleanup did not complete before deadline\n");
    if (!NetClientBridgeTest::stopOwnedProcess(monitor))
    {
        std::fprintf(stderr, "session drain owned child could not be terminated and collected\n");
    }
    return false;
}

int NetClientSessionDrainTest::cleanupContract()
{
    uint64_t monitor = 0;
    uint32_t pid = 0;
    if (!NetClientBridgeTest::startManager(CSystem::currentExecutablePathUtf8(),
        {"--bridge-cleanup-child"}, pid, monitor))
    {
        return 1;
    }
#ifdef _WIN32
    HANDLE observation = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), reinterpret_cast<HANDLE>(static_cast<uintptr_t>(monitor)),
        GetCurrentProcess(), &observation, SYNCHRONIZE, FALSE, 0))
    {
        NetClientBridgeTest::stopOwnedProcess(monitor);
        return 1;
    }
#endif
    const bool result = DrainFinishChild(monitor, 20);
#ifdef _WIN32
    const bool exited = WaitForSingleObject(observation, 0) == WAIT_OBJECT_0;
    CloseHandle(observation);
#else
    int status = 0;
    const bool exited = waitpid(static_cast<pid_t>(pid), &status, WNOHANG) < 0 && errno == ECHILD;
#endif
    const bool released = monitor == 0;
    // 失败也只清理本用例直接创建、仍持有身份的子进程。
    NetClientBridgeTest::stopOwnedProcess(monitor);
    return !result && exited && released && DrainFinishChild(monitor, 20) ? 0 : 1;
}

int NetClientSessionDrainTest::childMain(uint32_t parent)
try
{
    DrainRequire(parent > 0 && parent <= INT32_MAX, "session drain invalid parent PID");
    ClientDrainReceiver client;
    client.start(parent);
    const uint64_t deadline = NetInterface::monotonicMilliseconds() + 10000;
    bool sent = false;
    while (NetInterface::monotonicMilliseconds() < deadline && client.m_closes == 0 && !client.m_bad)
    {
        client.m_local.poll();
        if (client.m_ready && !sent)
        {
            const uint8_t request[] = {0x31, 0, 0xf7};
            uint8_t encoded[32] = {};
            uint32_t size = 0;
            DrainRequire(NetInterfaceRpc::encode(NI_REQUEST, 5000, 0, request, sizeof(request),
                encoded, sizeof(encoded), size) == NI_OK, "session drain request envelope");
            NetInterfaceFrame frame = {};
            frame.m_kind = NI_REQUEST;
            frame.m_productId = kDrainProduct;
            frame.m_messageType = kDrainType;
            frame.m_requestId = kDrainRequest;
            frame.m_payload = encoded;
            frame.m_payloadSize = size;
            client.m_inbox.m_hold.store(true);
            DrainRequire(client.m_local.send(client.m_peer, frame) == NI_OK, "session drain request queue");
            sent = true;
            // 先真实发布请求；到达回调门后暂停 IPC 消费，超过 16 块容量的尾响应须保持积压。
            client.m_local.poll();
            const uint64_t waiting = NetInterface::monotonicMilliseconds() + 2000;
            while (!client.m_inbox.m_waiting.load() && NetInterface::monotonicMilliseconds() < waiting)
            {
                CSystem::Sleep(1);
            }
            DrainRequire(client.m_inbox.m_waiting.load(), "session drain real IPC callback did not wait");
            CSystem::Sleep(350);
            client.m_inbox.m_hold.store(false);
        }
        CSystem::Sleep(1);
    }
    // 必须在截止前完成；尾部只观察额外事件，不能补齐已超时的业务结果。
    const bool completedBeforeTail = NetInterface::monotonicMilliseconds() < deadline && sent && !client.m_bad &&
        client.m_responses == 1 && client.m_closes == 1 && client.m_responsesAtClose == 1 &&
        client.m_reason == NET_INTERFACE_TLS_TRUNCATED && client.m_inbox.m_waiting.load();
    // 关闭后继续推进，检查没有迟到响应或重复终态。
    for (uint32_t step = 0; step < 32; ++step)
    {
        client.m_local.poll();
        CSystem::Sleep(1);
    }
    std::fprintf(stdout, "SESSION_DRAIN_CHILD responses=%u closes=%u before_close=%u reason=%d bad=%u ipc_waited=%u\n",
        client.m_responses, client.m_closes, client.m_responsesAtClose, client.m_reason, client.m_bad ? 1U : 0U,
        client.m_inbox.m_waiting.load() ? 1U : 0U);
    // IPC END 不携带上游错误码或 TLS close_notify；接收侧报告真实 TLS EOF。
    return completedBeforeTail && sent && !client.m_bad && client.m_responses == 1 && client.m_closes == 1 &&
        client.m_responsesAtClose == 1 && client.m_reason == NET_INTERFACE_TLS_TRUNCATED &&
        client.m_inbox.m_waiting.load() ? 0 : 1;
}
catch (const std::exception& error)
{
    std::fprintf(stderr, "session drain child: %s\n", error.what());
    return 1;
}

int NetClientSessionDrainTest::run()
{
    uint64_t monitor = 0;
    int32_t code = -1;
    bool passed = false;
    try
    {
        DrainRequire(DrainConfigureHost() == NI_OK, "session drain native host configuration");
        NetClientSessionConfig config;
        config.m_reconnectMs = 60000;
        config.m_local.m_configure = DrainConfigureLocal;
        ClientDrainGateway gateway(config);
        NetWorkClientOptions options = {};
        options.structSize = sizeof(options);
        options.version = 1;
        options.address = "127.0.0.1";
        options.port = 1;
        options.tls = DrainTls(false);
        options.platform = 1;
        options.capabilities = 1;
        options.maxRequests = 2;
        options.maxChunk = 65536;
        options.handshakeTimeoutMs = 5000;
        options.device[0] = 1;
        const int32_t initialized = gateway.init(DrainTls(true), options);
        if (initialized != NI_OK)
        {
            std::fprintf(stderr, "session drain gateway init result=%d\n", initialized);
        }
        DrainRequire(initialized == NI_OK, "session drain gateway init");
        DrainRequire(DrainStartChild(monitor), "session drain child start");
        const uint64_t deadline = NetInterface::monotonicMilliseconds() + 13000;
        bool pending = false;
        uint64_t pendingSince = 0;
        uint64_t pendingUntil = 0;
        int status = 0;
        while (NetInterface::monotonicMilliseconds() < deadline &&
            (status = DrainPollChild(monitor, code)) == 0)
        {
            DrainRequire(gateway.poll(), "session drain gateway stopped");
            if (gateway.m_remote.m_delivered && !gateway.m_peers.empty() &&
                gateway.m_local.outputState(gateway.m_peers.begin()->first) == NI_READY)
            {
                pending = true;
                pendingUntil = NetInterface::monotonicMilliseconds();
                if (pendingSince == 0)
                {
                    pendingSince = pendingUntil;
                }
            }
            CSystem::Sleep(1);
        }
        passed = NetInterface::monotonicMilliseconds() < deadline && status == 1 && code == 0 &&
            gateway.m_remote.m_delivered && pending &&
            pendingUntil - pendingSince >= 100;
        std::fprintf(stdout, "SESSION_DRAIN_PARENT child=%d delivered=%u output_pending=%u pending_ms=%llu\n",
            code, gateway.m_remote.m_delivered ? 1U : 0U, pending ? 1U : 0U,
            static_cast<unsigned long long>(pendingUntil - pendingSince));
        gateway.shutdown();
        while (gateway.poll())
        {
            CSystem::Sleep(1);
        }
    }
    catch (const std::exception& error)
    {
        passed = false;
        std::fprintf(stderr, "session drain parent: %s\n", error.what());
    }
    // 关闭网关后给予客户端正常退出期限；卡住时强制回收且仍报告失败。
    if (!DrainFinishChild(monitor, 11000))
    {
        passed = false;
    }
    return passed ? 0 : 1;
}