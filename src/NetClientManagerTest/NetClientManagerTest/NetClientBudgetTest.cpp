#include "NetClientManagerTest.h"
#include "NetClientBudgetTest.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <vector>
#include "libuv/uv.h"

// 只由本测试执行线程访问，各场景开始时重置。
static ClientBudgetObservation g_clientBudgetObserved = {};

ClientBudgetFileOutput::ClientBudgetFileOutput() :
m_product(0), m_stream(0), m_data(), m_ack(), m_contents()
{

}

ClientBudgetObservation::ClientBudgetObservation() :
m_localReserve(0), m_rawReserve(0), m_localTls(0), m_remoteTls(0), m_remoteHandshake(0), m_discoveryTls(0),
m_capabilities(0), m_requests(0), m_chunk(0), m_dialError(UV_ETIMEDOUT), m_localListening(false), m_localShutdowns(0), m_connects(0), m_cancels(0), m_sends(0), m_clock(0), m_deadline(0),
m_requestBudget(0), m_randomAdvance(0), m_sendAdvance(0), m_remoteRequest(0), m_localPeer(0), m_closedPeer(0), m_cancelledStream(0), m_blockedRequest(0), m_generation(0),
m_localFrames(0), m_fileSendResult(NI_OK), m_remoteFrames(0), m_localKind(0), m_remoteKind(0), m_replyStatus(0), m_cancelledProduct(0), m_cancelledType(0),
m_localCloses(0), m_localClose(0), m_remoteClose(0), m_outputState(NI_READY), m_available(false), m_pollDirection(-1), m_pollPeer(0), m_pollAdvance(0), m_pollWrites(0), m_pollRepeats(1), m_localFile(), m_remoteFile(), m_sendAttempts()
{

}

ClientBudgetProcessWork::ClientBudgetProcessWork() :
m_callback(nullptr)
{

}

int32_t ClientBudgetFileOutput::receive(const NetInterfaceFrame& frame)
{
    m_product = frame.m_productId;
    m_stream = frame.m_requestId;
    if (frame.m_kind == NI_DATA_ACK)
    {
        return NetInterfaceFile::parseAck(frame, m_ack);
    }
    if (frame.m_kind == NI_DATA)
    {
        const int32_t result = NetInterfaceFile::parseData(frame, m_data);
        if (result != NI_OK)
        {
            return result;
        }
        m_contents.clear();
        if (m_data.size != 0)
        {
            m_contents.assign(m_data.bytes, m_data.bytes + m_data.size);
        }
        m_data.bytes = nullptr;
    }
    return NI_OK;
}

void ClientBudgetExecution::deadline(uint64_t end, uint64_t current)
{
    g_clientBudgetObserved.m_deadline = end - current;
}

uint64_t ClientBudgetInterface::monotonicMilliseconds()
{
    return g_clientBudgetObserved.m_clock;
}

bool ClientBudgetSession::poll()
{
    return g_clientBudgetObserved.m_available;
}

bool ClientBudgetSession::ready() const
{
    return g_clientBudgetObserved.m_available;
}

uint64_t ClientBudgetSession::generation() const
{
    return g_clientBudgetObserved.m_generation;
}

uint32_t ClientBudgetSession::negotiatedCapabilities() const
{
    return g_clientBudgetObserved.m_capabilities;
}

int32_t ClientBudgetSession::beginForwardedRequest(uint32_t product, uint32_t type, uint64_t startedMs, uint32_t timeoutMs, uint64_t& id)
{
    (void)product;
    (void)type;
    id = 0;
    const uint64_t elapsed = g_clientBudgetObserved.m_clock - startedMs;
    if (elapsed >= timeoutMs) { return NI_TIMEOUT; }
    g_clientBudgetObserved.m_requestBudget = timeoutMs - static_cast<uint32_t>(elapsed);
    id = ++g_clientBudgetObserved.m_remoteRequest;
    return NI_OK;
}

/** 通过真实错误域包装为可控会话生成一次 Libuv 失败
@param [in] host,address,port 保持宿主形状，不启动系统网络
@param [out] peer 失败清零
@return 当前场景指定的 Libuv 错误
*/
static int32_t ClientBudgetRawDial(void* host, const char* address, uint32_t port, uint64_t* peer)
{
    (void)host; (void)address; (void)port;
    *peer = 0;
    return g_clientBudgetObserved.m_dialError;
}

int32_t ClientBudgetSession::connect(const char* address, uint32_t port, const NetInterfaceTlsOptions& tls, const NetInterfaceHandshakeOptions& limits, NetSessionListener* listener)
{
    ++g_clientBudgetObserved.m_connects;
    g_clientBudgetObserved.m_remoteTls = tls.handshakeTimeoutMs;
    g_clientBudgetObserved.m_remoteHandshake = limits.m_timeoutMs;
    g_clientBudgetObserved.m_capabilities = limits.m_capabilities;
    g_clientBudgetObserved.m_requests = limits.m_maxRequests;
    g_clientBudgetObserved.m_chunk = limits.m_maxChunk;
    if (g_clientBudgetObserved.m_available) { return NI_OK; }
    uint64_t peer = 0;
    const int32_t raw = NetClientDialOperation::connectHost(ClientBudgetRawDial, this, address, port, &peer);
    return raw == 0 ? NI_OK : NI_INVALID_STATE;
}

int32_t ClientBudgetSession::sendData(const NetInterfaceFrame& frame)
{
    if (g_clientBudgetObserved.m_fileSendResult != NI_OK) { return g_clientBudgetObserved.m_fileSendResult; }
    g_clientBudgetObserved.m_remoteKind = frame.m_kind;
    ++g_clientBudgetObserved.m_remoteFrames;
    if (frame.m_kind == NI_CANCEL)
    {
        ++g_clientBudgetObserved.m_cancels;
        g_clientBudgetObserved.m_cancelledStream = frame.m_requestId;
        g_clientBudgetObserved.m_cancelledProduct = frame.m_productId;
        g_clientBudgetObserved.m_cancelledType = frame.m_messageType;
    }
    return g_clientBudgetObserved.m_remoteFile.receive(frame);
}

void ClientBudgetSession::close(int32_t reason)
{
    g_clientBudgetObserved.m_remoteClose = reason; g_clientBudgetObserved.m_available = false;
}

int32_t ClientBudgetSession::sendRequest(uint64_t id, const uint8_t* body, uint32_t size)
{
    g_clientBudgetObserved.m_sendAttempts.push_back(id);
    if (id == g_clientBudgetObserved.m_blockedRequest)
    {
        return NI_LIMIT_EXCEEDED;
    }
    ++g_clientBudgetObserved.m_sends;
    return NI_OK;
}

ClientBudgetLocal::ClientBudgetLocal(NetSenderLocalInbox& inbox) :
::NetSenderLocal(inbox), m_closedPeers(), m_outputDeadlines()
{

}

int32_t ClientBudgetLocal::listen(const NetInterfaceTlsOptions& tls, NetSenderLocalListener* listener, uint32_t reserve)
{
    g_clientBudgetObserved.m_localListening = true;
    g_clientBudgetObserved.m_localTls = tls.handshakeTimeoutMs;
    g_clientBudgetObserved.m_localReserve = reserve;
    return NI_OK;
}

void ClientBudgetLocal::shutdown()
{
    if (g_clientBudgetObserved.m_localListening)
    {
        ++g_clientBudgetObserved.m_localShutdowns;
        g_clientBudgetObserved.m_localListening = false;
    }
    ::NetSenderLocal::shutdown();
}

int32_t ClientBudgetLocal::listenRaw(NetInterfaceEntropyFunction entropy, void* context, NetSenderLocalRawListener* listener, uint32_t reserve)
{
    g_clientBudgetObserved.m_rawReserve = reserve;
    return NI_OK;
}

/** 在一次推进内逐条尝试，首条耗时后必须在第二条之前再次核对原截止
@param [in] direction 0 为 TCP，1 为 IPC
@param [in] closed 下层已收到关闭时不能接纳排队写
@param [in] deadline 生产网关传下来的绝对毫秒，零表示未限制
*/
static void ClientBudgetPollOutput(int32_t direction, bool closed, uint64_t deadline)
{
    if (!closed && g_clientBudgetObserved.m_pollDirection == direction &&
        g_clientBudgetObserved.m_outputState == NI_READY)
    {
        for (uint32_t index = 0; index < g_clientBudgetObserved.m_pollRepeats; ++index)
        {
            if (deadline != 0 && g_clientBudgetObserved.m_clock >= deadline) { return; }
            ++g_clientBudgetObserved.m_pollWrites;
            g_clientBudgetObserved.m_clock += g_clientBudgetObserved.m_pollAdvance;
            g_clientBudgetObserved.m_pollAdvance = 0;
        }
        g_clientBudgetObserved.m_outputState = NI_OK;
    }
}

int32_t ClientBudgetLocal::limitOutput(uint64_t peer, uint64_t deadline)
{
    if (deadline == 0) { return NI_INVALID_ARGUMENT; }
    uint64_t& previous = m_outputDeadlines[peer];
    if (previous == 0 || deadline < previous) { previous = deadline; }
    return NI_OK;
}

bool ClientBudgetLocal::poll()
{
    const auto found = m_outputDeadlines.find(g_clientBudgetObserved.m_pollPeer);
    ClientBudgetPollOutput(1, m_closedPeers.count(g_clientBudgetObserved.m_pollPeer) != 0,
        found == m_outputDeadlines.end() ? 0 : found->second);
    return true;
}

int32_t ClientBudgetLocal::outputState(uint64_t peer) const
{
    return g_clientBudgetObserved.m_outputState;
}

int32_t ClientBudgetLocal::send(uint64_t peer, const NetInterfaceFrame& frame)
{
    g_clientBudgetObserved.m_localPeer = peer;
    g_clientBudgetObserved.m_localKind = frame.m_kind;
    ++g_clientBudgetObserved.m_localFrames;
    if (frame.m_kind == NI_HELLO_REPLY && g_clientBudgetObserved.m_sendAdvance != 0)
    {
        g_clientBudgetObserved.m_clock = g_clientBudgetObserved.m_sendAdvance;
        g_clientBudgetObserved.m_sendAdvance = 0;
    }
    if (frame.m_kind == NI_RESPONSE)
    {
        NetInterfaceRpcView rpc = {};
        if (::NetInterfaceRpc::parse(frame, rpc) != NI_OK)
        {
            return NI_PROTOCOL_ERROR;
        }
        g_clientBudgetObserved.m_replyStatus = rpc.m_value;
    }
    return g_clientBudgetObserved.m_localFile.receive(frame);
}

void ClientBudgetLocal::close(uint64_t peer, int32_t reason)
{
    if (!m_closedPeers.insert(peer).second)
    {
        return;
    }
    ++g_clientBudgetObserved.m_localCloses;
    g_clientBudgetObserved.m_closedPeer = peer;
    g_clientBudgetObserved.m_localClose = reason;
}

ClientBudgetTransport::ClientBudgetTransport(const NetDirectTransportConfig& config) :
::NetTransport(config)
{

}

int32_t ClientBudgetTransport::randomBytes(uint8_t* output, uint32_t size)
{
    // 只为内存中实际应用握手提供非零 nonce。
    std::memset(output, 1, size);
    if (g_clientBudgetObserved.m_randomAdvance != 0)
    {
        g_clientBudgetObserved.m_clock = g_clientBudgetObserved.m_randomAdvance;
        g_clientBudgetObserved.m_randomAdvance = 0;
    }
    return NI_OK;
}

ClientBudgetRelayTransport::ClientBudgetRelayTransport(const NetHostPoolConfig& host, const NetRelayPoolConfig& pools) :
::NetRelayTransport(host, pools), m_closed(false), m_outputDeadline(0)
{

}

bool ClientBudgetRelayTransport::poll()
{
    ClientBudgetPollOutput(0, m_closed, m_outputDeadline);
    return true;
}

int32_t ClientBudgetRelayTransport::limitOutput(uint64_t peer, uint64_t deadline)
{
    (void)peer;
    if (deadline == 0) { return NI_INVALID_ARGUMENT; }
    if (m_outputDeadline == 0 || deadline < m_outputDeadline) { m_outputDeadline = deadline; }
    return NI_OK;
}

int32_t ClientBudgetRelayTransport::dialOutputState(uint64_t peer) const
{
    return g_clientBudgetObserved.m_outputState;
}

void ClientBudgetRelayTransport::close(uint64_t peer, int32_t reason)
{
    if (m_closed)
    {
        return;
    }
    m_closed = true;
    g_clientBudgetObserved.m_remoteClose = reason;
}

ClientBudgetDiscovery::ClientBudgetDiscovery(const NetGatewayDiscoveryConfig& config) :
::NetGatewayDiscovery(config)
{

}

int32_t ClientBudgetDiscovery::start(const std::vector<NetGatewayAddress>& addresses, const std::string& cachePath, const NetInterfaceTlsOptions& tls)
{
    g_clientBudgetObserved.m_discoveryTls = tls.handshakeTimeoutMs;
    return NI_OK;
}

bool ClientBudgetProcessWork::canStartExclusiveReceive() const
{
    return m_callback == nullptr;
}

bool ClientBudgetProcessWork::addProcessReceiveCallback(ProcessReceiveCallback* callback)
{
    if (callback == nullptr || m_callback != nullptr)
    {
        return false;
    }
    m_callback = callback;
    return true;
}

bool ClientBudgetProcessWork::uninitReceiveCallback(ProcessReceiveCallback* callback)
{
    if (callback == nullptr)
    {
        return false;
    }
    if (callback == m_callback)
    {
        m_callback = nullptr;
    }
    return true;
}

ClientBudgetProcessWork& ClientBudgetDesktopBackend::processWork()
{
    static ClientBudgetProcessWork s_work;
    return s_work;
}

ClientBudgetLocalConfig::ClientBudgetLocalConfig(const ::NetClientLocalConfig& source) :
::NetClientLocalConfig(source)
{

}

bool ClientBudgetLocalConfig::startReceiver() const
{
    return true;
}

ClientBudgetSessionConfig::ClientBudgetSessionConfig(const ::NetClientSessionConfig& source) :
::NetClientSessionConfig(source), m_local(source.m_local)
{

}

NetInterfaceHandshakeOptions ClientBudgetSessionConfig::localHandshake(uint32_t capabilities, uint32_t requests, uint32_t chunk) const
{
    return ::NetClientSessionConfig::localHandshake(capabilities, requests, chunk);
}

ClientBudgetRelayConfig::ClientBudgetRelayConfig() :
::NetClientRelayConfig(), m_local(::NetClientLocalConfig())
{

}

ClientBudgetRelayConfig::ClientBudgetRelayConfig(const ::NetClientRelayConfig& source) :
::NetClientRelayConfig(source), m_local(source.m_local)
{

}

/** 清空本用例观察，所有实例在测试执行线程串行使用
*/
static void ClientResetBudgetObservation()
{
    static const ClientBudgetObservation s_empty = {};
    g_clientBudgetObserved = s_empty;
}

// 类型宏仅覆盖生产源码的测试副本，保留全部真实池和状态机。
#define NetExecution ClientBudgetExecution
#define NetInterface ClientBudgetInterface
#define NetSession ClientBudgetSession
#define NetSenderLocal ClientBudgetLocal
#define NetTransport ClientBudgetTransport
#define NetRelayTransport ClientBudgetRelayTransport
#define NetGatewayDiscovery ClientBudgetDiscovery
#define ProcessWork ClientBudgetProcessWork
#define NetSenderDesktopBackend ClientBudgetDesktopBackend
#define NetClientLocalConfig ClientBudgetLocalConfig
#define NetClientSessionConfig ClientBudgetSessionConfig
#define NetClientRelayConfig ClientBudgetRelayConfig
#define NetClientGatewayPeer ClientBudgetGatewayPeer
#define NetClientGatewayRequest ClientBudgetGatewayRequest
#define NetClientGatewayFile ClientBudgetGatewayFile
#define NetClientGateway ClientBudgetGateway
#define NetClientOpaqueGatewayPeer ClientBudgetOpaqueGatewayPeer
#define NetClientOpaqueGateway ClientBudgetOpaqueGateway
#define NetClientGatewayAddress ClientBudgetGatewayAddress
#define NetClientOpaquePhase ClientBudgetOpaquePhase
#define NET_CLIENT_OPAQUE_ACTIVE CLIENT_BUDGET_OPAQUE_ACTIVE
#define NET_CLIENT_OPAQUE_DRAIN_TCP CLIENT_BUDGET_OPAQUE_DRAIN_TCP
#define NET_CLIENT_OPAQUE_DRAIN_IPC CLIENT_BUDGET_OPAQUE_DRAIN_IPC
#define NET_CLIENT_OPAQUE_CLOSED CLIENT_BUDGET_OPAQUE_CLOSED
#define private public
#include "../../NetClientManager/NetClientManager/NetClientGateway.h"
#include "../../NetClientManager/NetClientManager/NetClientOpaqueGateway.h"
#include "../../NetClientManager/NetClientManager/NetClientOpaqueGatewayPeer.h"
#undef private
#include "../../NetClientManager/NetClientManager/NetClientGateway.cpp"
#include "../../NetClientManager/NetClientManager/NetClientOpaqueGateway.cpp"
#include "../../NetClientManager/NetClientManager/NetClientOpaqueGatewayPeer.cpp"
#undef NET_CLIENT_OPAQUE_CLOSED
#undef NET_CLIENT_OPAQUE_DRAIN_IPC
#undef NET_CLIENT_OPAQUE_DRAIN_TCP
#undef NET_CLIENT_OPAQUE_ACTIVE
#undef NetClientOpaquePhase
#undef NetClientGatewayAddress
#undef NetClientOpaqueGateway
#undef NetClientOpaqueGatewayPeer
#undef NetClientGateway
#undef NetClientGatewayFile
#undef NetClientGatewayRequest
#undef NetClientGatewayPeer
#undef NetClientRelayConfig
#undef NetClientSessionConfig
#undef NetClientLocalConfig
#undef NetSenderDesktopBackend
#undef ProcessWork
#undef NetGatewayDiscovery
#undef NetRelayTransport
#undef NetTransport
#undef NetSenderLocal
#undef NetSession
#undef NetInterface
#undef NetExecution

// 核对预算及独立预期，失败输出位置并返回用例错误，不主动终止进程。
#define CHECK_BUDGET(expr)                                                  \
    do                                                                      \
    {                                                                       \
        if (!(expr))                                                        \
        {                                                                   \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
            return 1;                                                       \
        }                                                                   \
    } while (false)

/** 通过真实 HELLO 完成本机链路的独立能力协商
@param [in,out] gateway 当前测试的真实网关状态机副本
@param [in] peer 非零本机代次
@param [in] capabilities 本机声明的能力位
@return HELLO 及回复身份符合预期时 0，否则 1
*/
static int OpenLocalPeer(ClientBudgetGateway& gateway, uint64_t peer, uint32_t capabilities);

/** 从本机输入端提交一个无正文业务 RPC
@param [in,out] gateway 当前网关状态机副本
@param [in] peer,id 非零本机代次及严格递增请求号
@return 编码成功且网关接纳时 true
*/
static bool RequestBusiness(ClientBudgetGateway& gateway, uint64_t peer, uint64_t id)
{
    uint8_t payload[16] = {};
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_REQUEST;
    frame.m_productId = 23;
    frame.m_messageType = 31;
    frame.m_requestId = id;
    frame.m_payload = payload;
    return NetInterfaceRpc::encode(NI_REQUEST, 5000, 0, nullptr, 0, payload, sizeof(payload), frame.m_payloadSize) == NI_OK &&
        gateway.onLocalFrame(peer, frame);
}

int NetClientBudgetTest::session(const NetClientGatewayConfiguration& run)
{
    ClientBudgetSessionConfig resource(run.m_resources.m_session);
    ClientBudgetGateway gateway(resource);
    NetWorkClientOptions remote = {};
    remote.structSize = sizeof(remote);
    remote.version = 1;
    remote.address = run.m_address.c_str();
    remote.port = run.m_port;
    remote.platform = 1;
    remote.tls = run.tlsOptions(false);
    remote.capabilities = resource.m_capabilities;
    remote.maxRequests = resource.m_requestsPerPeer;
    remote.maxChunk = resource.m_chunkBytes;
    remote.handshakeTimeoutMs = resource.m_remoteHandshakeMs;
    g_clientBudgetObserved.m_available = true;
    CHECK_BUDGET(gateway.init(run.tlsOptions(true), remote) == NI_OK);
    CHECK_BUDGET(g_clientBudgetObserved.m_localReserve == 13 && g_clientBudgetObserved.m_localTls == 130 && g_clientBudgetObserved.m_remoteTls == 180 &&
        g_clientBudgetObserved.m_remoteHandshake == 420 && g_clientBudgetObserved.m_capabilities == 5 && g_clientBudgetObserved.m_requests == 11 && g_clientBudgetObserved.m_chunk == 4096);
    gateway.onSessionReady(0, 11, 4096);
    CHECK_BUDGET(OpenLocalPeer(gateway, 9, 1) == 0);
    for (uint64_t id = 1; id <= 7; ++id)
    {
        NetObjectReference<std::pair<uint32_t, uint64_t>> cancel;
        CHECK_BUDGET(gateway.m_fileCancelPool.create(cancel, 1u, id) == NI_OK && RequestBusiness(gateway, 9, id));
        gateway.m_fileCancels.push_back(cancel);
    }
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_cancels == 2 && g_clientBudgetObserved.m_sends == 3 && gateway.m_submittedThrough == 3);
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_cancels == 4 && g_clientBudgetObserved.m_sends == 6 && gateway.m_submittedThrough == 6);
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_cancels == 6 && g_clientBudgetObserved.m_sends == 7 && gateway.m_submittedThrough == 7);
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_cancels == 7 && g_clientBudgetObserved.m_sends == 7 && gateway.m_submittedThrough == 7);
    g_clientBudgetObserved.m_available = false;
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_connects == 2 && g_clientBudgetObserved.m_deadline == 841);
    gateway.onSessionClosed(0, NI_TRUNCATED, 0);
    CHECK_BUDGET(g_clientBudgetObserved.m_localCloses == 0);
    g_clientBudgetObserved.m_clock += resource.m_drainMs - 1;
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_localCloses == 0 && g_clientBudgetObserved.m_deadline == 1);
    ++g_clientBudgetObserved.m_clock;
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_closedPeer == 9 && g_clientBudgetObserved.m_localClose == NI_TIMEOUT);
    gateway.onLocalClosed(9, NI_TIMEOUT);
    CHECK_BUDGET(gateway.m_requests.empty());

    // 新会话从 1 重新分号。第二项受背压后，下一轮须从该项继续。
    g_clientBudgetObserved.m_generation = 1;
    g_clientBudgetObserved.m_remoteRequest = 0;
    g_clientBudgetObserved.m_available = true;
    gateway.onSessionReady(1, 11, 4096);
    CHECK_BUDGET(OpenLocalPeer(gateway, 10, 1) == 0);
    for (uint64_t id = 1; id <= 4; ++id)
    {
        CHECK_BUDGET(RequestBusiness(gateway, 10, id));
    }
    g_clientBudgetObserved.m_blockedRequest = 2;
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_sends == 8 && gateway.m_submittedThrough == 1);
    g_clientBudgetObserved.m_blockedRequest = 0;
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_sends == 11 && gateway.m_submittedThrough == 4);
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_sends == 11);
    const uint64_t expected[] = {1, 2, 3, 4, 5, 6, 7, 1, 2, 2, 3, 4};
    CHECK_BUDGET(g_clientBudgetObserved.m_sendAttempts.size() == sizeof(expected) / sizeof(expected[0]) &&
        std::equal(g_clientBudgetObserved.m_sendAttempts.begin(), g_clientBudgetObserved.m_sendAttempts.end(), expected));
    return 0;
}

int NetClientBudgetTest::relay(const NetClientGatewayConfiguration& run)
{
    for (unsigned direction = 0; direction < 2; ++direction)
    {
        ClientResetBudgetObservation();
        ClientBudgetRelayConfig resource(run.m_resources.m_relay);
        ClientBudgetOpaqueGateway gateway(resource);
        NetGatewayAddress address;
        address.m_address = run.m_address;
        address.m_port = run.m_port;
        CHECK_BUDGET(gateway.init(std::vector<NetGatewayAddress>(1, address)) == NI_OK);
        CHECK_BUDGET(g_clientBudgetObserved.m_rawReserve == 23 && g_clientBudgetObserved.m_discoveryTls == 213);
        NetObjectReference<ClientBudgetOpaqueGatewayPeer> peer;
        CHECK_BUDGET(gateway.m_peerPool->create(peer, gateway, UINT64_C(1), resource) == NI_OK);
        gateway.m_peers.insert(std::make_pair(UINT64_C(1), peer));
        g_clientBudgetObserved.m_clock = 1000;
        if (direction == 0)
        {
            gateway.onRawLocalClosed(1, NI_TRUNCATED);
        }
        else
        {
            gateway.remoteClosed(1, NI_TRUNCATED);
        }
        g_clientBudgetObserved.m_clock += 36;
        g_clientBudgetObserved.m_deadline = 0;
        gateway.drain(*peer);
        CHECK_BUDGET(g_clientBudgetObserved.m_deadline == 1 && peer->m_phase != CLIENT_BUDGET_OPAQUE_CLOSED);
        ++g_clientBudgetObserved.m_clock;
        gateway.drain(*peer);
        CHECK_BUDGET(peer->m_phase == CLIENT_BUDGET_OPAQUE_CLOSED &&
            (direction == 0 ? g_clientBudgetObserved.m_remoteClose : g_clientBudgetObserved.m_localClose) == NI_TIMEOUT);
    }
    return 0;
}

/** 从完整 poll 入口核对两方向的截止优先级和下层推进顺序
@return 全部边界符合预期时 0，否则 1
*/
static int CheckOpaqueDrainDeadline()
{
    for (uint32_t origin = 0; origin < 2; ++origin)
    {
        for (int32_t direction = 0; direction < 2; ++direction)
        {
            for (uint32_t scenario = 0; scenario < 8; ++scenario)
            {
                ClientResetBudgetObservation();
                ClientBudgetRelayConfig resource;
                resource.m_drainMs = 37;
                ClientBudgetOpaqueGateway gateway(resource);
                gateway.m_started = true;
                NetObjectReference<ClientBudgetOpaqueGatewayPeer> peer;
                CHECK_BUDGET(gateway.m_peerPool->create(peer, gateway, UINT64_C(1), resource) == NI_OK);
                peer->m_remote = 2;
                gateway.m_peers.insert(std::make_pair(UINT64_C(1), peer));
                const uint64_t since = origin == 0 ? 0 : 1000;
                g_clientBudgetObserved.m_clock = since;
                if (direction == 0) { gateway.onRawLocalClosed(1, NI_TRUNCATED); }
                else { gateway.remoteClosed(1, NI_TRUNCATED); }
                g_clientBudgetObserved.m_clock = since + ((scenario == 1 || scenario == 3 || scenario == 6) ? 37 : scenario == 2 ? 38 : 36);
                g_clientBudgetObserved.m_pollPeer = 1;
                if (scenario < 3) { g_clientBudgetObserved.m_outputState = NI_OK; }
                if (scenario == 3 || scenario == 4 || scenario == 5)
                {
                    g_clientBudgetObserved.m_pollDirection = direction;
                    g_clientBudgetObserved.m_pollAdvance = scenario == 4 ? 1 : 0;
                    g_clientBudgetObserved.m_pollRepeats = 2;
                }
                if (scenario == 7) { g_clientBudgetObserved.m_outputState = NI_INVALID_STATE; }
                const int32_t expected = scenario == 0 || scenario == 5 ? NI_TRUNCATED :
                    scenario == 7 ? NI_INVALID_STATE : NI_TIMEOUT;
                CHECK_BUDGET(gateway.poll() && gateway.m_peers.empty() &&
                    peer->m_phase == CLIENT_BUDGET_OPAQUE_CLOSED &&
                    (direction == 0 ? g_clientBudgetObserved.m_remoteClose : g_clientBudgetObserved.m_localClose) == expected);
                CHECK_BUDGET(g_clientBudgetObserved.m_pollWrites == (scenario == 4 ? 1U : scenario == 5 ? 2U : 0U));
            }
        }
    }
    return 0;
}

/** 通过真实 HELLO 完成本机链路的独立能力协商
@param [in,out] gateway 当前测试的真实网关状态机副本
@param [in] peer 非零本机代次
@param [in] capabilities 本机声明的能力位
@return HELLO 及回复身份符合预期时 0，否则 1
*/
static int OpenLocalPeer(ClientBudgetGateway& gateway, uint64_t peer, uint32_t capabilities)
{
    NetInterfaceHandshakeOptions offer = {};
    offer.m_platform = 1;
    offer.m_capabilities = capabilities;
    offer.m_maxRequests = 8;
    offer.m_maxChunk = 4096;
    offer.m_timeoutMs = 5000;
    offer.m_device[0] = 1;
    offer.m_nonce[0] = 2;
    NetInterfaceHandshake hello(offer, gateway.Now());
    NetInterfaceFrame frame = {};
    gateway.onLocalReady(peer, 1);
    CHECK_BUDGET(hello.peekOutput(frame) == NI_READY && gateway.onLocalFrame(peer, frame));
    CHECK_BUDGET(g_clientBudgetObserved.m_localKind == NI_HELLO_REPLY && g_clientBudgetObserved.m_localPeer == peer);
    return 0;
}

/** 向网关提交真实编码的文件控制 RPC
@param [in,out] gateway 当前网关状态机副本
@param [in] peer,product,type,id 本机代次、产品、文件控制类型及请求号
@param [in] info 上传时借用长度及摘要，调用结束后不保留
@return 文件控制及 RPC 编码成功且网关接纳时 true
*/
static bool RequestFile(ClientBudgetGateway& gateway, uint64_t peer, uint32_t product, uint32_t type, uint64_t id,
    const NetInterfaceFileInfo& info)
{
    NetInterfaceFileControl control = {};
    const uint8_t key = static_cast<uint8_t>(peer);
    control.operation = type;
    control.chunk = 4096;
    control.window = 1;
    control.transfer[0] = key;
    control.key = &key;
    control.keySize = 1;
    if (type == NI_FILE_OPEN_UPLOAD)
    {
        control.total = info.total;
        std::memcpy(control.hash, info.hash, sizeof(control.hash));
    }
    uint8_t body[NET_INTERFACE_FILE_CONTROL_HEADER_SIZE + 1] = {};
    uint8_t payload[sizeof(body) + 16] = {};
    uint32_t size = 0;
    NetInterfaceFrame request = {};
    request.m_kind = NI_REQUEST;
    request.m_productId = product;
    request.m_requestId = id;
    request.m_messageType = type;
    request.m_payload = payload;
    return NetInterfaceFile::encodeControl(control, body, sizeof(body), size) == NI_OK &&
        NetInterfaceRpc::encode(NI_REQUEST, 5000, 0, body, size, payload, sizeof(payload), request.m_payloadSize) == NI_OK &&
        gateway.onLocalFrame(peer, request);
}

/** 投递一帧并核对唯一接收端、产品、完整流号和帧种类
@param [in,out] gateway 当前网关状态机副本
@param [in] peer 对应本机代次
@param [in] fromLocal true 从本机输入，false 从远端会话输入
@param [in] frame 仅在调用期间借用的完整文件帧
@return 只向预期端点交付一次且未误关连接时 0，否则 1
*/
static int ForwardFileFrame(ClientBudgetGateway& gateway, uint64_t peer, bool fromLocal, const NetInterfaceFrame& frame)
{
    const uint32_t local = g_clientBudgetObserved.m_localFrames, remote = g_clientBudgetObserved.m_remoteFrames;
    const uint32_t product = frame.m_productId, kind = frame.m_kind;
    const uint64_t stream = frame.m_requestId;
    if (fromLocal)
    {
        CHECK_BUDGET(gateway.onLocalFrame(peer, frame) && g_clientBudgetObserved.m_localFrames == local && g_clientBudgetObserved.m_remoteFrames == remote + 1);
        CHECK_BUDGET(g_clientBudgetObserved.m_remoteKind == kind && g_clientBudgetObserved.m_remoteFile.m_product == product && g_clientBudgetObserved.m_remoteFile.m_stream == stream);
    }
    else
    {
        CHECK_BUDGET(gateway.onSessionFrame(0, frame) && g_clientBudgetObserved.m_localFrames == local + 1 && g_clientBudgetObserved.m_remoteFrames == remote);
        CHECK_BUDGET(g_clientBudgetObserved.m_localPeer == peer && g_clientBudgetObserved.m_localKind == kind && g_clientBudgetObserved.m_localFile.m_product == product &&
            g_clientBudgetObserved.m_localFile.m_stream == stream);
    }
    CHECK_BUDGET(g_clientBudgetObserved.m_localClose == 0 && g_clientBudgetObserved.m_remoteClose == 0);
    return 0;
}

/** 核对正文、累计 ACK、结束、终态 ACK 和终态后的重复确认
@param [in,out] gateway 当前网关状态机副本
@param [in] peer,product 文件所属的本机代次和产品
@param [in] info 本流真实授权元数据，调用期间借用
@param [in] contents,size 固定测试正文及字节数，非零长度时正文非空
@return 两端元数据、正文和唯一终态断言均通过时 0，否则 1
*/
static int CheckFileTransfer(ClientBudgetGateway& gateway, uint64_t peer, uint32_t product, const NetInterfaceFileInfo& info,
    const uint8_t* contents, uint32_t size)
{
    const bool upload = info.direction == 1;
    const ClientBudgetFileOutput& receivedData = upload ? g_clientBudgetObserved.m_remoteFile : g_clientBudgetObserved.m_localFile;
    const ClientBudgetFileOutput& receivedAck = upload ? g_clientBudgetObserved.m_localFile : g_clientBudgetObserved.m_remoteFile;
    NetInterfaceFrame frame = {};
    frame.m_messageType = NI_FILE_DATA_TYPE;
    frame.m_productId = product;
    frame.m_requestId = info.stream;
    std::vector<uint8_t> packet(NET_INTERFACE_FILE_DATA_HEADER_SIZE + size);
    uint8_t reply[NET_INTERFACE_FILE_ACK_SIZE] = {};
    for (uint32_t terminal = 0; terminal <= 1; ++terminal)
    {
        NetInterfaceFileData data = {};
        data.flags = terminal;
        std::memcpy(data.token, info.token, sizeof(data.token));
        if (terminal == 0)
        {
            data.bytes = contents;
            data.size = size;
        }
        else
        {
            data.offset = size;
            std::memcpy(data.hash, info.hash, sizeof(data.hash));
        }
        frame.m_kind = NI_DATA;
        frame.m_payload = packet.data();
        CHECK_BUDGET(NetInterfaceFile::encodeData(data, packet.data(), static_cast<uint32_t>(packet.size()), frame.m_payloadSize) == NI_OK);
        CHECK_BUDGET(ForwardFileFrame(gateway, peer, upload, frame) == 0);
        CHECK_BUDGET(receivedData.m_data.flags == terminal && receivedData.m_data.offset == (terminal ? size : 0) &&
            receivedData.m_contents.size() == (terminal ? 0 : size) &&
            (receivedData.m_contents.empty() || std::memcmp(receivedData.m_contents.data(), contents, receivedData.m_contents.size()) == 0) &&
            std::memcmp(receivedData.m_data.token, info.token, sizeof(info.token)) == 0 &&
            std::memcmp(receivedData.m_data.hash, data.hash, sizeof(data.hash)) == 0);
        CHECK_BUDGET(gateway.m_files.count(info.stream) == 1);

        NetInterfaceFileAck ack = {};
        ack.flags = terminal;
        ack.offset = size;
        std::memcpy(ack.token, info.token, sizeof(ack.token));
        if (terminal != 0)
        {
            std::memcpy(ack.hash, info.hash, sizeof(ack.hash));
        }
        frame.m_kind = NI_DATA_ACK;
        frame.m_payload = reply;
        frame.m_payloadSize = sizeof(reply);
        CHECK_BUDGET(NetInterfaceFile::encodeAck(ack, reply, sizeof(reply)) == NI_OK);
        CHECK_BUDGET(ForwardFileFrame(gateway, peer, !upload, frame) == 0);
        CHECK_BUDGET(receivedAck.m_ack.flags == terminal && receivedAck.m_ack.result == NI_OK && receivedAck.m_ack.offset == size &&
            std::memcmp(receivedAck.m_ack.token, info.token, sizeof(info.token)) == 0 &&
            std::memcmp(receivedAck.m_ack.hash, ack.hash, sizeof(ack.hash)) == 0);
        CHECK_BUDGET(gateway.m_files.count(info.stream) == (terminal ? 0 : 1));
    }
    const uint32_t local = g_clientBudgetObserved.m_localFrames, remote = g_clientBudgetObserved.m_remoteFrames;
    CHECK_BUDGET(upload ? gateway.onSessionFrame(0, frame) : gateway.onLocalFrame(peer, frame));
    CHECK_BUDGET(g_clientBudgetObserved.m_localFrames == local && g_clientBudgetObserved.m_remoteFrames == remote && g_clientBudgetObserved.m_localClose == 0 && gateway.ready());
    return 0;
}

/** 核对同一远端下两条本机链路的文件能力、所有权与满池隔离
@return 不支持链路被本地拒绝且支持链路传输完整时 0，否则 1
*/
int TestClientFileCapabilities()
{
    ClientResetBudgetObservation();
    g_clientBudgetObserved.m_available = true;
    g_clientBudgetObserved.m_capabilities = 3;
    const uint64_t restricted = 11, allowed = 22, overflowPeer = 33;
    const uint32_t uploadProduct = 7, downloadProduct = 29, overflowProduct = 19;
    const uint8_t uploadBytes[] = {0xd3, 0, 0x47, 0x98, 0xfe};
    const uint8_t downloadBytes[] = {0xa1, 0x0b, 0, 0x83, 0x14, 0xff, 0x5c, 0x12, 0x3f};
    ClientBudgetSessionConfig config;
    config.m_files.initialCapacity = 1;
    config.m_files.maximumCapacity = 1;
    ClientBudgetGateway gateway(config);
    gateway.onSessionReady(0, 8, 4096);
    CHECK_BUDGET(OpenLocalPeer(gateway, restricted, 1) == 0 && OpenLocalPeer(gateway, allowed, 3) == 0);
    NetInterfaceFileInfo info = {};
    info.direction = 1;
    info.state = NI_FILE_TRANSFERRING;
    info.stream = UINT64_C(0x10000007b);
    info.total = sizeof(uploadBytes);
    info.chunk = 4096;
    info.window = 1;
    info.expiresUtc = 1;
    info.token[0] = 1;
    info.token[31] = 0x79;
    info.transfer[0] = static_cast<uint8_t>(allowed);
    CHECK_BUDGET(ClientBudgetInterface::sha256(uploadBytes, sizeof(uploadBytes), info.hash, sizeof(info.hash)) == NI_OK);
    const uint32_t beforeRefusal = g_clientBudgetObserved.m_localFrames;
    CHECK_BUDGET(RequestFile(gateway, restricted, uploadProduct, NI_FILE_OPEN_UPLOAD, 1, info) && g_clientBudgetObserved.m_remoteRequest == 0 &&
        g_clientBudgetObserved.m_localFrames == beforeRefusal + 1 && g_clientBudgetObserved.m_localPeer == restricted && g_clientBudgetObserved.m_localKind == NI_RESPONSE &&
        g_clientBudgetObserved.m_replyStatus == NI_RPC_FAILED && g_clientBudgetObserved.m_localCloses == 0);
    CHECK_BUDGET(RequestFile(gateway, allowed, uploadProduct, NI_FILE_OPEN_UPLOAD, 1, info) && g_clientBudgetObserved.m_remoteRequest == 1);
    gateway.m_started = true;
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_sends == 1);
    uint8_t metadata[NET_INTERFACE_FILE_INFO_SIZE] = {};
    CHECK_BUDGET(NetInterfaceFile::encodeInfo(info, metadata, sizeof(metadata)) == NI_OK);
    gateway.onSessionResult(0, 1, uploadProduct, NI_FILE_OPEN_UPLOAD, NI_RPC_SUCCESS, metadata, sizeof(metadata));
    CHECK_BUDGET(g_clientBudgetObserved.m_localPeer == allowed && g_clientBudgetObserved.m_replyStatus == NI_RPC_SUCCESS && gateway.m_files.count(info.stream) == 1);
    NetInterfaceFrame frame = {};
    frame.m_productId = uploadProduct;
    frame.m_requestId = info.stream;
    frame.m_messageType = NI_FILE_DATA_TYPE;
    frame.m_kind = NI_DATA;
    NetInterfaceFileData block = {};
    block.bytes = uploadBytes;
    block.size = sizeof(uploadBytes);
    std::memcpy(block.token, info.token, sizeof(block.token));
    uint8_t data[NET_INTERFACE_FILE_DATA_HEADER_SIZE + sizeof(uploadBytes)] = {};
    frame.m_payload = data;
    CHECK_BUDGET(NetInterfaceFile::encodeData(block, data, sizeof(data), frame.m_payloadSize) == NI_OK);
    CHECK_BUDGET(gateway.onLocalFrame(restricted, frame) && g_clientBudgetObserved.m_remoteFrames == 0 && g_clientBudgetObserved.m_localCloses == 1 &&
        g_clientBudgetObserved.m_closedPeer == restricted && g_clientBudgetObserved.m_localClose == NI_NOT_SUPPORTED && g_clientBudgetObserved.m_remoteClose == 0);
    gateway.onLocalClosed(restricted, NI_NOT_SUPPORTED);
    g_clientBudgetObserved.m_localClose = 0;
    // 另一条本机链路收到上游建流成功的结果时，唯一的本机文件槽已由 allowed 持有。
    CHECK_BUDGET(OpenLocalPeer(gateway, overflowPeer, 3) == 0);
    CHECK_BUDGET(RequestFile(gateway, overflowPeer, overflowProduct, NI_FILE_OPEN_UPLOAD, 1, info) && g_clientBudgetObserved.m_remoteRequest == 2);
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_sends == 2);
    NetInterfaceFileInfo overflow = info;
    overflow.stream = 321;
    overflow.token[0] = 2;
    overflow.transfer[0] = static_cast<uint8_t>(overflowPeer);
    CHECK_BUDGET(NetInterfaceFile::encodeInfo(overflow, metadata, sizeof(metadata)) == NI_OK);
    gateway.onSessionResult(0, 2, overflowProduct, NI_FILE_OPEN_UPLOAD, NI_RPC_SUCCESS, metadata, sizeof(metadata));
    if (g_clientBudgetObserved.m_localClose != 0)
    {
        CHECK_BUDGET(g_clientBudgetObserved.m_localCloses == 2 && g_clientBudgetObserved.m_closedPeer == overflowPeer && g_clientBudgetObserved.m_localClose == NI_LIMIT_EXCEEDED);
        gateway.onLocalClosed(overflowPeer, g_clientBudgetObserved.m_localClose);
        g_clientBudgetObserved.m_localClose = 0;
    }
    else
    {
        CHECK_BUDGET(g_clientBudgetObserved.m_localPeer == overflowPeer && g_clientBudgetObserved.m_localKind == NI_RESPONSE && g_clientBudgetObserved.m_replyStatus != NI_RPC_SUCCESS);
    }
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_cancels == 1 && g_clientBudgetObserved.m_cancelledStream == overflow.stream &&
        g_clientBudgetObserved.m_cancelledProduct == overflowProduct && g_clientBudgetObserved.m_cancelledType == NI_FILE_DATA_TYPE && gateway.ready());
    CHECK_BUDGET(gateway.m_files.size() == 1 && gateway.m_files.count(info.stream) == 1);
    CHECK_BUDGET(CheckFileTransfer(gateway, allowed, uploadProduct, info, uploadBytes, sizeof(uploadBytes)) == 0);
    info.direction = 2;
    info.stream = UINT64_C(0x2000057ab);
    info.total = sizeof(downloadBytes);
    info.token[0] = 0xf1;
    info.token[31] = 0x32;
    CHECK_BUDGET(ClientBudgetInterface::sha256(downloadBytes, sizeof(downloadBytes), info.hash, sizeof(info.hash)) == NI_OK);
    CHECK_BUDGET(RequestFile(gateway, allowed, downloadProduct, NI_FILE_OPEN_DOWNLOAD, 2, info) && g_clientBudgetObserved.m_remoteRequest == 3);
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_sends == 3);
    CHECK_BUDGET(NetInterfaceFile::encodeInfo(info, metadata, sizeof(metadata)) == NI_OK);
    gateway.onSessionResult(0, 3, downloadProduct, NI_FILE_OPEN_DOWNLOAD, NI_RPC_SUCCESS, metadata, sizeof(metadata));
    CHECK_BUDGET(g_clientBudgetObserved.m_localPeer == allowed && g_clientBudgetObserved.m_replyStatus == NI_RPC_SUCCESS && gateway.m_files.count(info.stream) == 1);
    CHECK_BUDGET(CheckFileTransfer(gateway, allowed, downloadProduct, info, downloadBytes, sizeof(downloadBytes)) == 0);
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_cancels == 1 && gateway.ready());
    // 从同一个已协商的文件长度核对上传区间和下载累计确认的边界。
    for (uint32_t part = 0; part < 3; ++part)
    {
        const uint64_t peer = 200 + part;
        NetInterfaceFileInfo bounded = info;
        bounded.direction = part == 2 ? 2 : 1;
        bounded.stream += peer;
        CHECK_BUDGET(OpenLocalPeer(gateway, peer, 3) == 0 && gateway.rememberFile(peer, downloadProduct, bounded) == NI_OK);
        NetInterfaceFrame outgoing = {};
        outgoing.m_productId = downloadProduct;
        outgoing.m_requestId = bounded.stream;
        outgoing.m_messageType = NI_FILE_DATA_TYPE;
        uint8_t body[NET_INTERFACE_FILE_DATA_HEADER_SIZE + NET_INTERFACE_FILE_ACK_SIZE] = {};
        outgoing.m_payload = body;
        if (part == 2)
        {
            NetInterfaceFileAck ack = {};
            ack.offset = bounded.total + 1;
            std::memcpy(ack.token, bounded.token, sizeof(ack.token));
            outgoing.m_kind = NI_DATA_ACK;
            outgoing.m_payloadSize = NET_INTERFACE_FILE_ACK_SIZE;
            CHECK_BUDGET(NetInterfaceFile::encodeAck(ack, body, sizeof(body)) == NI_OK);
        }
        else
        {
            NetInterfaceFileData slice = {};
            slice.offset = bounded.total + part;
            slice.bytes = downloadBytes;
            slice.size = 1;
            std::memcpy(slice.token, bounded.token, sizeof(slice.token));
            outgoing.m_kind = NI_DATA;
            CHECK_BUDGET(NetInterfaceFile::encodeData(slice, body, sizeof(body), outgoing.m_payloadSize) == NI_OK);
        }
        const uint32_t before = g_clientBudgetObserved.m_remoteFrames;
        CHECK_BUDGET(gateway.onLocalFrame(peer, outgoing) && g_clientBudgetObserved.m_remoteFrames == before &&
            g_clientBudgetObserved.m_localClose == NI_PROTOCOL_ERROR && g_clientBudgetObserved.m_closedPeer == peer);
        gateway.onLocalClosed(peer, NI_PROTOCOL_ERROR);
        CHECK_BUDGET(gateway.poll() && gateway.ready() && gateway.m_peers.count(allowed) == 1);
        const uint32_t sentBefore = g_clientBudgetObserved.m_sends;
        const uint32_t repliesBefore = g_clientBudgetObserved.m_localFrames;
        CHECK_BUDGET(RequestBusiness(gateway, allowed, 10 + part) && gateway.poll() &&
            g_clientBudgetObserved.m_sends == sentBefore + 1);
        const uint64_t remoteId = g_clientBudgetObserved.m_remoteRequest;
        const auto pending = gateway.m_requests.find(remoteId);
        CHECK_BUDGET(pending != gateway.m_requests.end());
        const NetInterfaceFrame request = pending->second->m_local;
        gateway.onSessionResult(0, remoteId, request.m_productId, request.m_messageType, NI_RPC_SUCCESS, nullptr, 0);
        CHECK_BUDGET(g_clientBudgetObserved.m_localFrames == repliesBefore + 1 &&
            g_clientBudgetObserved.m_localPeer == allowed && g_clientBudgetObserved.m_replyStatus == NI_RPC_SUCCESS);
    }
    // 对已经打开的流先模拟背压，再模拟终态帧未入队但上游仍可用。
    for (uint32_t kind = 0; kind < 2; ++kind)
    {
        const uint64_t peer = 100 + kind;
        ++info.stream;
        CHECK_BUDGET(OpenLocalPeer(gateway, peer, 3) == 0 && gateway.rememberFile(peer, downloadProduct, info) == NI_OK);
        NetInterfaceFrame terminal = {};
        terminal.m_kind = kind == 0 ? NI_DATA_ACK : NI_CANCEL;
        terminal.m_productId = downloadProduct;
        terminal.m_requestId = info.stream;
        terminal.m_messageType = NI_FILE_DATA_TYPE;
        uint8_t payload[NET_INTERFACE_FILE_ACK_SIZE] = {};
        if (kind == 0)
        {
            NetInterfaceFileAck ack = {};
            ack.flags = 1;
            std::memcpy(ack.token, info.token, sizeof(ack.token));
            std::memcpy(ack.hash, info.hash, sizeof(ack.hash));
            CHECK_BUDGET(NetInterfaceFile::encodeAck(ack, payload, sizeof(payload)) == NI_OK);
            terminal.m_payload = payload;
            terminal.m_payloadSize = sizeof(payload);
        }
        const uint32_t cancels = g_clientBudgetObserved.m_cancels;
        g_clientBudgetObserved.m_fileSendResult = NI_LIMIT_EXCEEDED;
        CHECK_BUDGET(!gateway.onLocalFrame(peer, terminal) && gateway.m_files.count(info.stream) == 1);
        g_clientBudgetObserved.m_fileSendResult = NI_NO_MEMORY;
        CHECK_BUDGET(gateway.onLocalFrame(peer, terminal) && g_clientBudgetObserved.m_closedPeer == peer &&
            g_clientBudgetObserved.m_localClose == NI_NO_MEMORY && gateway.m_files.count(info.stream) == 1);
        gateway.onLocalClosed(peer, NI_NO_MEMORY);
        g_clientBudgetObserved.m_fileSendResult = NI_OK;
        CHECK_BUDGET(gateway.poll() && gateway.m_files.empty() && gateway.m_fileCancels.empty() && gateway.ready() &&
            g_clientBudgetObserved.m_cancels == cancels + 1 && g_clientBudgetObserved.m_cancelledStream == info.stream &&
            g_clientBudgetObserved.m_cancelledProduct == downloadProduct && g_clientBudgetObserved.m_cancelledType == NI_FILE_DATA_TYPE);
    }
    return 0;
}

int TestClientRuntimeBudgets()
{
    NetClientResourceConfig config;
    config.m_session.m_local.m_reserve = 13;
    config.m_session.m_localTlsMs = 130;
    config.m_session.m_remoteTlsMs = 180;
    config.m_session.m_remoteHandshakeMs = 420;
    config.m_session.m_capabilities = 5;
    config.m_session.m_requestsPerPeer = 11;
    config.m_session.m_chunkBytes = 4096;
    config.m_session.m_cancelBudget = 2;
    config.m_session.m_requestBudget = 3;
    config.m_session.m_reconnectMs = 841;
    config.m_session.m_drainMs = 47;
    config.m_relay.m_local.m_reserve = 23;
    config.m_relay.m_discoveryTlsMs = 213;
    config.m_relay.m_drainMs = 37;
    const auto saved = ClientTestConfiguredResources(config);
    CHECK_BUDGET(saved != nullptr);
    NetClientGatewayConfiguration run(*saved);
    run.m_address = "127.0.0.1";
    run.m_port = 1;
    run.m_hostname = "fixture.test";
    run.m_authority = "fixture";
    ClientResetBudgetObservation();
    CHECK_BUDGET(NetClientBudgetTest::session(run) == 0);
    CHECK_BUDGET(NetClientBudgetTest::relay(run) == 0);
    return CheckOpaqueDrainDeadline();
}

/** 核对未绑定上游的本机 HELLO 等待、原截止、恢复和主动关闭
@return 各场景通过时返回 0，否则返回 1
*/
static int CheckUpstreamWaitingPeer()
{
    for (uint32_t scenario = 0; scenario < 4; ++scenario)
    {
        ClientResetBudgetObservation();
        ClientBudgetSessionConfig resource;
        resource.m_localHandshakeMs = 117;
        resource.m_reconnectMs = 553;
        ClientBudgetGateway gateway(resource);
        gateway.m_started = true;
        gateway.m_retry = 10000;
        g_clientBudgetObserved.m_clock = 1000;
        gateway.onLocalReady(91, 1);
        CHECK_BUDGET(gateway.m_peers.count(91) == 1 && g_clientBudgetObserved.m_localCloses == 0);
        const auto peer = gateway.m_peers[91];
        CHECK_BUDGET(peer->m_deadline == 1117 && !peer->m_handshake && !peer->m_ready);
        NetInterfaceHandshakeOptions offer = {};
        offer.m_platform = 1;
        offer.m_capabilities = 1;
        offer.m_maxRequests = 8;
        offer.m_maxChunk = 4096;
        offer.m_timeoutMs = 5000;
        offer.m_device[0] = 1;
        offer.m_nonce[0] = 2;
        NetInterfaceHandshake hello(offer, 1000);
        NetInterfaceFrame frame = {};
        CHECK_BUDGET(hello.peekOutput(frame) == NI_READY && !gateway.onLocalFrame(91, frame));
        CHECK_BUDGET(!peer->m_handshake && !peer->m_ready && peer->m_deadline == 1117);
        gateway.onSessionClosed(1, NI_TRUNCATED, 0);
        g_clientBudgetObserved.m_clock = 1005;
        gateway.onSessionClosed(2, NI_TIMEOUT, 0);
        CHECK_BUDGET(!peer->m_closing && peer->m_deadline == 1117 && g_clientBudgetObserved.m_localCloses == 0);
        if (scenario == 0)
        {
            g_clientBudgetObserved.m_clock = 1116;
            CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_localCloses == 0 &&
                g_clientBudgetObserved.m_deadline == 1);
            g_clientBudgetObserved.m_clock = 1117;
            CHECK_BUDGET(gateway.onLocalFrame(91, frame) && g_clientBudgetObserved.m_localClose == NI_TIMEOUT &&
                g_clientBudgetObserved.m_localCloses == 1 && !peer->m_ready && !peer->m_handshake);
        }
        else
        {
            g_clientBudgetObserved.m_clock = scenario == 2 ? 1117 : 1116;
            if (scenario == 3) { gateway.shutdown(); }
            g_clientBudgetObserved.m_available = true;
            g_clientBudgetObserved.m_capabilities = 1;
            gateway.onSessionReady(3, 8, 4096);
            CHECK_BUDGET(gateway.onLocalFrame(91, frame));
            if (scenario == 1)
            {
                CHECK_BUDGET(peer->m_ready && peer->m_handshake && g_clientBudgetObserved.m_localCloses == 0 &&
                    g_clientBudgetObserved.m_localFrames == 1 && g_clientBudgetObserved.m_localKind == NI_HELLO_REPLY);
                CHECK_BUDGET(RequestBusiness(gateway, 91, 1) && g_clientBudgetObserved.m_remoteRequest == 1);
            }
            else
            {
                CHECK_BUDGET(!peer->m_ready && !peer->m_handshake && g_clientBudgetObserved.m_localFrames == 0 &&
                    g_clientBudgetObserved.m_localCloses == 1 &&
                    g_clientBudgetObserved.m_localClose == (scenario == 2 ? NI_TIMEOUT : NI_INVALID_STATE));
            }
        }
    }
    return 0;
}

/** 用受控的协议时间核对本机握手与远端重连，不读取或调整系统日历时钟
@return 所有边界断言通过时返回 0，否则返回非零
*/
int TestClientMonotonicClock()
{
    ClientResetBudgetObservation();
    ClientBudgetSessionConfig resource;
    resource.m_localHandshakeMs = 17;
    resource.m_reconnectMs = 53;
    ClientBudgetGateway gateway(resource);
    g_clientBudgetObserved.m_clock = 1000;
    CHECK_BUDGET(gateway.Now() == 1000);
    NetWorkClientOptions remote = {};
    remote.structSize = sizeof(remote);
    remote.version = 1;
    remote.platform = 1;
    remote.address = "127.0.0.1";
    remote.port = 1;
    remote.tls.hostname = "fixture.test";
    remote.tls.authority = reinterpret_cast<const uint8_t*>("fixture");
    remote.tls.authoritySize = 7;
    NetInterfaceTlsOptions local = {};
    local.server = 1;
    g_clientBudgetObserved.m_available = true;
    CHECK_BUDGET(gateway.init(local, remote) == NI_OK && g_clientBudgetObserved.m_connects == 1);
    gateway.onLocalReady(7, 1);
    CHECK_BUDGET(gateway.m_peers.count(7) == 1 && gateway.m_peers[7]->m_deadline == 1017);
    g_clientBudgetObserved.m_clock = 1016;
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_localCloses == 0 && g_clientBudgetObserved.m_deadline == 1);
    ++g_clientBudgetObserved.m_clock;
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_localCloses == 1 && g_clientBudgetObserved.m_closedPeer == 7 && g_clientBudgetObserved.m_localClose == NI_TIMEOUT);
    gateway.onLocalClosed(7, NI_TIMEOUT);
    gateway.onSessionClosed(0, NI_TRUNCATED, 0);
    CHECK_BUDGET(gateway.m_retry == 1070);
    g_clientBudgetObserved.m_available = false;
    g_clientBudgetObserved.m_clock = 1069;
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_connects == 1 && g_clientBudgetObserved.m_deadline == 1);
    ++g_clientBudgetObserved.m_clock;
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_connects == 2);
    gateway.shutdown();
    return CheckUpstreamWaitingPeer();
}

int TestClientSessionDrain()
{
    NetClientResourceConfig config;
    config.m_session.m_drainMs = 47;
    const auto saved = ClientTestConfiguredResources(config);
    CHECK_BUDGET(saved != nullptr);
    for (uint32_t scenario = 0; scenario < 8; ++scenario)
    {
        ClientResetBudgetObservation();
        ClientBudgetSessionConfig resource(saved->m_session);
        ClientBudgetGateway gateway(resource);
        gateway.m_started = true;
        g_clientBudgetObserved.m_clock = 1000;
        g_clientBudgetObserved.m_available = true;
        NetObjectReference<ClientBudgetGatewayPeer> peer;
        CHECK_BUDGET(gateway.m_peerPool.create(peer, UINT64_C(1017)) == NI_OK);
        peer->m_ready = true;
        gateway.m_peers.insert(std::make_pair(UINT64_C(7), peer));
        g_clientBudgetObserved.m_available = false;
        gateway.onSessionClosed(0, NI_TRUNCATED, 0);
        CHECK_BUDGET(g_clientBudgetObserved.m_localCloses == 0 && peer->m_closing &&
            peer->m_closeReason == NI_TRUNCATED && peer->m_deadline == 1047);

        // 尾输出仍在等待期间，新业务与重连后事件不能改变旧代次或插入新输出。
        NetInterfaceFrame input = {};
        input.m_kind = NI_REQUEST;
        CHECK_BUDGET(gateway.onLocalFrame(7, input) && g_clientBudgetObserved.m_localCloses == 0 &&
            g_clientBudgetObserved.m_remoteRequest == 0);
        g_clientBudgetObserved.m_available = true;
        input.m_kind = NI_EVENT;
        CHECK_BUDGET(gateway.onSessionFrame(0, input) && g_clientBudgetObserved.m_localFrames == 0);
        g_clientBudgetObserved.m_clock = 1010;
        gateway.onSessionClosed(1, NI_PROTOCOL_ERROR, 0);
        CHECK_BUDGET(peer->m_deadline == 1047 && peer->m_closeReason == NI_TRUNCATED);

        if (scenario != 0)
        {
            g_clientBudgetObserved.m_clock = 1046;
            CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_localCloses == 0 &&
                g_clientBudgetObserved.m_deadline == 1);
        }
        if (scenario == 0 || scenario == 1)
        {
            g_clientBudgetObserved.m_outputState = NI_OK;
        }
        else if (scenario == 2)
        {
            g_clientBudgetObserved.m_clock = 1047;
        }
        else if (scenario == 3)
        {
            g_clientBudgetObserved.m_outputState = NI_INVALID_STATE;
        }
        else if (scenario == 4)
        {
            g_clientBudgetObserved.m_clock = 1047;
            g_clientBudgetObserved.m_outputState = NI_OK;
        }
        else
        {
            g_clientBudgetObserved.m_pollDirection = 1;
            g_clientBudgetObserved.m_pollPeer = 7;
            g_clientBudgetObserved.m_pollRepeats = 2;
            if (scenario == 5) { g_clientBudgetObserved.m_clock = 1047; }
            if (scenario == 6) { g_clientBudgetObserved.m_pollAdvance = 1; }
        }
        const int32_t expected = scenario < 2 || scenario == 7 ? NI_TRUNCATED :
            scenario == 3 ? NI_INVALID_STATE : NI_TIMEOUT;
        CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_localCloses == 1 &&
            g_clientBudgetObserved.m_closedPeer == 7 && g_clientBudgetObserved.m_localClose == expected);
        CHECK_BUDGET(g_clientBudgetObserved.m_pollWrites == (scenario == 6 ? 1U : scenario == 7 ? 2U : 0U));
        gateway.onLocalClosed(7, expected);
        CHECK_BUDGET(gateway.poll() && gateway.m_peers.empty() && g_clientBudgetObserved.m_localCloses == 1);
    }
    return 0;
}

/** 产品和预取消池各一槽时，先交付取消再交付请求并验证下一笔仍可复用
@return 两笔都按本地原请求号取消且本机链路仍就绪时为零
*/
static int ClientEarlyCancelWithFullProductPool()
{
    ClientResetBudgetObservation();
    ClientBudgetSessionConfig config;
    config.m_products.initialCapacity = config.m_products.maximumCapacity = 1;
    config.m_cancels.initialCapacity = config.m_cancels.maximumCapacity = 1;
    ClientBudgetGateway gateway(config);
    gateway.m_started = true;
    gateway.m_remoteLimit = 8;
    gateway.m_remoteChunk = 4096;
    g_clientBudgetObserved.m_available = true;
    g_clientBudgetObserved.m_capabilities = 1;
    CHECK_BUDGET(OpenLocalPeer(gateway, 7, 1) == 0);
    uint8_t payload[16] = {};
    uint32_t written = 0;
    CHECK_BUDGET(NetInterfaceRpc::encode(NI_REQUEST, 5000, 0, nullptr, 0, payload, sizeof(payload), written) == NI_OK);
    NetInterfaceFrame request = {};
    request.m_kind = NI_REQUEST;
    request.m_productId = 101;
    request.m_messageType = 700;
    request.m_requestId = 1;
    request.m_payload = payload;
    request.m_payloadSize = written;
    CHECK_BUDGET(gateway.onLocalFrame(7, request) && g_clientBudgetObserved.m_remoteRequest == 1);
    request.m_productId = 102;
    for (uint64_t id = 2; id <= 3; ++id)
    {
        request.m_requestId = id;
        NetInterfaceFrame cancel = request;
        cancel.m_kind = NI_CANCEL;
        cancel.m_payload = nullptr;
        cancel.m_payloadSize = 0;
        CHECK_BUDGET(gateway.onLocalFrame(7, cancel) && g_clientBudgetObserved.m_localCloses == 0);
        CHECK_BUDGET(gateway.onLocalFrame(7, cancel) && g_clientBudgetObserved.m_localCloses == 0);
        CHECK_BUDGET(gateway.onLocalFrame(7, request) && g_clientBudgetObserved.m_replyStatus == NI_RPC_CANCELLED &&
            g_clientBudgetObserved.m_localCloses == 0 && g_clientBudgetObserved.m_remoteRequest == 1);
    }
    request.m_kind = NI_CANCEL;
    request.m_requestId = 4;
    request.m_payload = nullptr;
    request.m_payloadSize = 0;
    CHECK_BUDGET(gateway.onLocalFrame(7, request) && g_clientBudgetObserved.m_localCloses == 0);
    ++request.m_messageType;
    CHECK_BUDGET(gateway.onLocalFrame(7, request) && g_clientBudgetObserved.m_localCloses == 1 &&
        g_clientBudgetObserved.m_localClose == NI_PROTOCOL_ERROR);
    return 0;
}

int TestClientProcessingDeadlines()
{
    uint32_t failures = ClientEarlyCancelWithFullProductPool();
    for (uint32_t mode = 0; mode != 3; ++mode)
    {
        for (uint32_t start = 0; start != 2; ++start)
        {
            for (uint32_t elapsed = 99; elapsed <= 101; ++elapsed)
            {
                ClientResetBudgetObservation();
                const uint64_t origin = start == 0 ? 0 : 1000;
                uint32_t growth = 0;
                ClientBudgetSessionConfig resource;
                resource.m_localHandshakeMs = 100;
                resource.m_products.initialCapacity = 0;
                /** 在真实产品记录增长时推进准备耗时；仅请求分支调用
                @param [in] slots 本次实际槽数
                @param [in] bytes 本次实际字节数
                */
                resource.m_products.m_onGrowth = [&growth, origin, elapsed](size_t slots, uint64_t bytes)
                {
                    if (slots != 0 && bytes != 0)
                    {
                        ++growth;
                        g_clientBudgetObserved.m_clock = origin + elapsed;
                    }
                };
                ClientBudgetGateway gateway(resource);
                gateway.m_started = true;
                gateway.m_remoteLimit = 8;
                gateway.m_remoteChunk = 4096;
                g_clientBudgetObserved.m_clock = origin;
                g_clientBudgetObserved.m_available = true;
                g_clientBudgetObserved.m_capabilities = 1;
                bool passed = true;
                if (mode == 2)
                {
                    passed = OpenLocalPeer(gateway, 7, 1) == 0;
                    uint8_t body[4] = {1, 9, 2, 8};
                    uint8_t payload[20] = {};
                    uint32_t written = 0;
                    NetInterfaceFrame frame = {};
                    frame.m_kind = NI_REQUEST;
                    frame.m_productId = 101;
                    frame.m_messageType = 700;
                    frame.m_requestId = 1;
                    frame.m_payload = payload;
                    passed = NetInterfaceRpc::encode(NI_REQUEST, 100, 0, body, sizeof(body),
                        payload, sizeof(payload), written) == NI_OK && passed;
                    frame.m_payloadSize = written;
                    passed = gateway.onLocalFrame(7, frame) && passed;
                    passed = growth != 0 && g_clientBudgetObserved.m_localCloses == 0 && passed;
                    if (elapsed < 100)
                    {
                        passed = g_clientBudgetObserved.m_remoteRequest == 1 &&
                            g_clientBudgetObserved.m_requestBudget == 1 && gateway.m_requests.size() == 1 && passed;
                    }
                    else
                    {
                        passed = g_clientBudgetObserved.m_remoteRequest == 0 &&
                            g_clientBudgetObserved.m_requestBudget == 0 && gateway.m_requests.empty() &&
                            g_clientBudgetObserved.m_replyStatus == NI_RPC_TIMEOUT && passed;
                    }
                }
                else
                {
                    NetInterfaceHandshakeOptions offer = {};
                    offer.m_platform = 1;
                    offer.m_capabilities = 1;
                    offer.m_maxRequests = 8;
                    offer.m_maxChunk = 4096;
                    offer.m_timeoutMs = 5000;
                    offer.m_device[0] = 1;
                    offer.m_nonce[0] = 2;
                    NetInterfaceHandshake hello(offer, origin);
                    NetInterfaceFrame frame = {};
                    gateway.onLocalReady(7, 1);
                    if (mode == 0)
                    {
                        g_clientBudgetObserved.m_randomAdvance = origin + elapsed;
                    }
                    else
                    {
                        g_clientBudgetObserved.m_sendAdvance = origin + elapsed;
                    }
                    passed = hello.peekOutput(frame) == NI_READY && gateway.onLocalFrame(7, frame);
                    const auto found = gateway.m_peers.find(7);
                    passed = found != gateway.m_peers.end() && passed;
                    if (found != gateway.m_peers.end())
                    {
                        passed = found->second->m_ready == (elapsed < 100) && passed;
                    }
                    passed = g_clientBudgetObserved.m_localCloses == (elapsed < 100 ? 0U : 1U) && passed;
                    if (elapsed >= 100)
                    {
                        passed = g_clientBudgetObserved.m_localClose == NI_TIMEOUT && passed;
                    }
                    passed = g_clientBudgetObserved.m_localFrames ==
                        (elapsed >= 100 && mode == 0 ? 0U : 1U) && passed;
                }
                std::printf("CLIENT_PROCESSING_DEADLINE mode=%u origin=%llu elapsed=%u budget=%u closes=%u %s\n",
                    mode, static_cast<unsigned long long>(origin), elapsed,
                    g_clientBudgetObserved.m_requestBudget, g_clientBudgetObserved.m_localCloses, passed ? "PASS" : "FAIL");
                if (!passed)
                {
                    ++failures;
                }
            }
        }
    }
    return failures == 0 ? 0 : 1;
}

int TestClientDialFailureLifecycle()
{
    const int32_t failures[] = { UV_ECONNREFUSED, UV_ENOMEM, UV_EINVAL, UV_UNKNOWN };
    for (uint32_t scenario = 0; scenario < 4; ++scenario)
    {
        ClientResetBudgetObservation();
        ClientBudgetSessionConfig resource;
        resource.m_reconnectMs = 53;
        ClientBudgetGateway gateway(resource);
        NetWorkClientOptions remote = {};
        remote.structSize = sizeof(remote);
        remote.version = 1;
        remote.platform = 1;
        remote.address = "127.0.0.1";
        remote.port = 1;
        remote.tls.hostname = "fixture.test";
        remote.tls.authority = reinterpret_cast<const uint8_t*>("fixture");
        remote.tls.authoritySize = 7;
        NetInterfaceTlsOptions local = {};
        local.server = 1;
        g_clientBudgetObserved.m_clock = 1000;
        g_clientBudgetObserved.m_dialError = failures[scenario];
        const int32_t status = gateway.init(local, remote);
        CHECK_BUDGET(g_clientBudgetObserved.m_connects == 1 && !gateway.ready());
        if (scenario == 0)
        {
            CHECK_BUDGET(status == NI_OK && g_clientBudgetObserved.m_localListening &&
                g_clientBudgetObserved.m_localShutdowns == 0 && gateway.m_receiving);
            CHECK_BUDGET(gateway.m_retry == 1053);
            g_clientBudgetObserved.m_clock = 1052;
            CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_connects == 1);
            g_clientBudgetObserved.m_clock = 1053;
            CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_connects == 2 && gateway.m_retry == 1106);
            CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_connects == 2);
            g_clientBudgetObserved.m_dialError = UV_ENOMEM;
            g_clientBudgetObserved.m_clock = 1106;
            CHECK_BUDGET(!gateway.poll() && g_clientBudgetObserved.m_connects == 3 &&
                !g_clientBudgetObserved.m_localListening && g_clientBudgetObserved.m_localShutdowns == 1 &&
                !gateway.m_receiving);
        }
        else
        {
            CHECK_BUDGET(status == NI_INVALID_STATE && !g_clientBudgetObserved.m_localListening &&
                g_clientBudgetObserved.m_localShutdowns == 1 && !gateway.m_receiving);
        }
        const uint32_t calls = g_clientBudgetObserved.m_connects;
        g_clientBudgetObserved.m_clock = 20000;
        CHECK_BUDGET(!gateway.poll() && g_clientBudgetObserved.m_connects == calls);
        gateway.shutdown();
        CHECK_BUDGET(g_clientBudgetObserved.m_localShutdowns == 1);
    }
    // 重连配置永久失败也必须保留已经接纳的旧代尾输出。
    ClientResetBudgetObservation();
    ClientBudgetSessionConfig resource;
    resource.m_reconnectMs = 53;
    resource.m_drainMs = 147;
    ClientBudgetGateway gateway(resource);
    gateway.m_started = true;
    g_clientBudgetObserved.m_clock = 1000;
    g_clientBudgetObserved.m_localListening = true;
    NetObjectReference<ClientBudgetGatewayPeer> peer;
    CHECK_BUDGET(gateway.m_peerPool.create(peer, UINT64_C(1117)) == NI_OK);
    peer->m_ready = true;
    gateway.m_peers.insert(std::make_pair(UINT64_C(7), peer));
    gateway.onSessionClosed(0, NI_TRUNCATED, 0);
    g_clientBudgetObserved.m_clock = 1053;
    g_clientBudgetObserved.m_dialError = UV_ENOMEM;
    CHECK_BUDGET(gateway.poll() && peer->m_closing && peer->m_deadline == 1147 &&
        peer->m_closeReason == NI_TRUNCATED && g_clientBudgetObserved.m_localCloses == 0 &&
        g_clientBudgetObserved.m_localShutdowns == 0);
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_connects == 1);
    g_clientBudgetObserved.m_outputState = NI_OK;
    CHECK_BUDGET(gateway.poll() && g_clientBudgetObserved.m_localCloses == 1 &&
        g_clientBudgetObserved.m_localClose == NI_TRUNCATED);
    gateway.onLocalClosed(7, NI_TRUNCATED);
    CHECK_BUDGET(!gateway.poll() && g_clientBudgetObserved.m_localShutdowns == 1 &&
        g_clientBudgetObserved.m_connects == 1);
    return 0;
}