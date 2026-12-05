#include "NetWorkTest.h"
#include "NetWork/NetWorkAPI.h"
#include "NetWork/NetSenderAPI.h"
#include "../../NetGatewayTest/NetGatewayTest/NetSenderControlTest.h"
#include "PlatformTest/PlatformTestAPI.h"
#ifndef __EMSCRIPTEN__
#include "CSystem/CSystemAPI.h"
#endif
#ifdef _WIN32
#include "CStringManager/CStringManagerAPI.h"
#endif
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <memory>
#include <stdexcept>
#ifndef __EMSCRIPTEN__
#include <future>
#include <thread>
#ifndef _WIN32
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#endif

#define CHECK_TEST(expr) \
    do \
    { \
        if (!(expr)) \
        { \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
            return 1; \
        } \
    } while (false)

/** 核对未连接时的代次、准备、请求拒绝及所有权
@return 全部通过为0
*/
static int Lifecycle()
{
    NetWork& api = NetWork::instance();
    NetWorkSenderState* client = nullptr;
    CHECK_TEST(api.createClient(client) == NI_OK && client);
    // 作用域退出时释放本测试拥有的静止客户端 state。
    const auto release = [&](NetWorkSenderState* state) { api.destroyClient(state); };
    std::unique_ptr<NetWorkSenderState, decltype(release)> owner(client, release);
    NetWorkSenderState* original = client;
    CHECK_TEST(api.createClient(client) == NI_INVALID_ARGUMENT && client == original);
    uint64_t generation = 99, request = 99;
    bool ready = true;
    CHECK_TEST(api.gatewayState(client, generation, ready) == NI_OK && generation == 0 && !ready);
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_DATA;
    frame.m_productId = 7;
    frame.m_requestId = 1;
    frame.m_messageType = 1;
    CHECK_TEST(api.beginRequest(client, 7, 1, 1000, request) == NI_INVALID_STATE && request == 0 &&
        api.lastGatewayError(client) == NI_INVALID_STATE);
    CHECK_TEST(api.postRequest(client, 1, nullptr, 0) == NI_INVALID_STATE && api.lastGatewayError(client) == NI_INVALID_STATE);
    CHECK_TEST(api.sendRequest(client, 1, nullptr, 0) == NI_INVALID_STATE && api.lastGatewayError(client) == NI_INVALID_STATE);
    CHECK_TEST(api.postData(client, frame) == NI_INVALID_STATE && api.lastGatewayError(client) == NI_INVALID_STATE);
    CHECK_TEST(api.sendData(client, frame) == NI_INVALID_STATE && api.lastGatewayError(client) == NI_INVALID_STATE);
    CHECK_TEST(api.cancelRequest(client, 1) == NI_INVALID_STATE && api.lastGatewayError(client) == NI_INVALID_STATE);
    CHECK_TEST(api.prepareGateway(client) == NI_OK && api.prepareGateway(client) == NI_OK);
    CHECK_TEST(api.beginRequest(client, 7, 1, 1000, request) == NI_INVALID_STATE && request == 0);
    api.uninitGateway(client);
    CHECK_TEST(!api.gatewayReady(client) && api.gatewayGeneration(client) == 0 && api.pollGateway(client) == NI_OK);
    owner.release();
    CHECK_TEST(api.destroyClient(client) == NI_OK && !client && api.destroyClient(client) == NI_OK);
    return 0;
}

/** 观察静止客户端的线程安全读操作，核对文件执行者的宿主能力
@return 全部通过为0
*/
static int WorkerPolicy()
{
    CHECK_TEST(NetWork::configureWorkers(0) == NI_INVALID_ARGUMENT && NetWork::configureWorkers(UINT32_MAX) == NI_INVALID_ARGUMENT);
    CHECK_TEST(NetWork::configureWorkers(2) == NI_OK && NetWork::pointerBytes() == sizeof(void*));
#ifdef __EMSCRIPTEN__
    CHECK_TEST(NetWork::configureNativeFileIo() == NI_NOT_SUPPORTED);
#ifndef __EMSCRIPTEN_PTHREADS__
    NetWorkClientCallbacks callbacks = {};
    callbacks.structSize = sizeof(callbacks);
    callbacks.version = 1;
    // 静止用例提供完整 v1 表。这些通知无需保存数据，帧回调返回 1 表示接纳。
    callbacks.ready = [](void* context, uint64_t generation, uint32_t requests, uint32_t chunk) {};
    callbacks.result = [](void* context, uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* bytes, uint32_t size) {};
    callbacks.frame = [](void* context, uint64_t generation, const NetInterfaceFrame* frame) -> int32_t { return 1; };
    callbacks.closed = [](void* context, uint64_t generation, int32_t reason, int32_t detail) {};
    NetWorkClientHandle handle = nullptr;
    CHECK_TEST(NetWork::instance().clientCreate(&callbacks, &handle) == NI_OK && handle);
    NetWorkClientOptions options = {};
    options.structSize = sizeof(options);
    options.version = 1;
    options.address = "127.0.0.1";
    options.port = 5203;
    const int32_t result = NetWork::instance().clientConnect(handle, &options);
    CHECK_TEST(NetWork::instance().clientDestroy(handle) == NI_OK && result == NI_NOT_SUPPORTED);
#endif
#else
    CHECK_TEST(NetWork::configureNativeFileIo() == NI_OK);
#endif
    NetWork& api = NetWork::instance();
    NetWorkSenderState* client = nullptr;
    CHECK_TEST(api.createClient(client) == NI_OK && client);
    // 作用域退出时释放本测试拥有的静止客户端 state。
    const auto release = [&](NetWorkSenderState* state) { api.destroyClient(state); };
    std::unique_ptr<NetWorkSenderState, decltype(release)> owner(client, release);
    CHECK_TEST(api.prepareGateway(client) == NI_OK);
    // 重复读取同一静止客户端，所有代次及就绪标志均符合预期时返回 true。
    const auto stable = [&]() -> bool {
        for (int i = 0; i < 2000; ++i)
        {
            uint64_t generation = 7;
            bool ready = true;
            if (api.gatewayState(client, generation, ready) != NI_OK || generation != 0 || ready)
            {
                return false;
            }
        }
        return true;
    };
#ifndef __EMSCRIPTEN__
    bool other = false;
    std::thread reader([&]() { other = stable(); });
    const bool local = stable();
    reader.join();
    CHECK_TEST(local && other);
#else
    CHECK_TEST(stable());
#endif
    CHECK_TEST(NetWork::configureWorkers(4) == NI_OK);
    CHECK_TEST(api.destroyClient(client) == NI_OK);
    owner.release();
    CHECK_TEST(!client);
    return 0;
}

/** 构造无需网络的完整 v1 回调表
@return 已填充的回调表
*/
static NetWorkClientCallbacks Callbacks()
{
    NetWorkClientCallbacks callbacks = {};
    callbacks.structSize = sizeof(callbacks);
    callbacks.version = 1;
    // 静止用例提供完整 v1 表。前三类通知无需保存数据，帧回调返回 1 表示接纳。
    callbacks.ready = [](void* context, uint64_t generation, uint32_t requests, uint32_t chunk) {};
    callbacks.result = [](void* context, uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* bytes, uint32_t size) {};
    callbacks.frame = [](void* context, uint64_t generation, const NetInterfaceFrame* frame) -> int32_t { return 1; };
    callbacks.closed = [](void* context, uint64_t generation, int32_t reason, int32_t detail) {};
    return callbacks;
}

/** 验证三条配置路径、发布前回调的错误传播、重入与重试
@return 全部通过为零
*/
static int Preparation()
{
    NetWork& api = NetWork::instance();
    NetWorkClientCallbacks events = Callbacks();
    NetWorkClientHandle handle = nullptr;
    NetPeerConfig config;
    config.m_direct.m_outputBudget = 0;
    CHECK_TEST(api.clientCreate(&events, &handle, config) == NI_INVALID_ARGUMENT && !handle);
    config = NetPeerConfig();
    config.m_service.m_stepBudget = 0;
    CHECK_TEST(api.clientCreate(&events, &handle, config) == NI_INVALID_ARGUMENT && !handle);
    config = NetPeerConfig();
    config.m_discovery.m_responseMs = 0;
    CHECK_TEST(api.clientCreate(&events, &handle, config) == NI_INVALID_ARGUMENT && !handle);
    NetWorkPreparationProbe context = { nullptr, 0, NI_CANCELLED };
    CHECK_TEST(api.createClient(context.m_client) == NI_OK && context.m_client);
    // 配置失败或提前退出时收回用例拥有的客户端 value。
    const auto release = [&](NetWorkSenderState* value) { api.destroyClient(value); };
    std::unique_ptr<NetWorkSenderState, decltype(release)> owner(context.m_client, release);
    config = NetPeerConfig();
    config.m_context = &context;
    // input 指向本例观察值，配置实际会话和提交器，返回首次错误或预设的发布结果。
    config.m_configure = [](void* input, NetClientSession& session, NetSenderDispatch& dispatch) -> int32_t {
        NetWorkPreparationProbe& ctx = *static_cast<NetWorkPreparationProbe*>(input);
        NetWork& work = NetWork::instance();
        if (work.prepareGateway(ctx.m_client) != NI_INVALID_STATE || work.destroyClient(ctx.m_client) != NI_INVALID_STATE)
        {
            return NI_NOT_FOUND;
        }
        NetSenderSubmissionOptions options;
        options.m_inputBatchSize = 3;
        if (dispatch.submission().configurePools(NetSenderSubmissionPools(), options) != NI_OK ||
            dispatch.configurePollBudgets(2, 64) != NI_OK || session.configureRequestPool(LockFreeHashMapPoolConfig()) != NI_OK)
        {
            return NI_NOT_FOUND;
        }
        NetSenderSubmissionGate reserved = {};
        NetSenderSubmissionWait wait;
        wait.m_quiesceSleepMs = 3;
        if (dispatch.submission().configureGate(reserved) != NI_INVALID_STATE ||
            dispatch.submission().configureProducerWait(wait) != NI_OK ||
            dispatch.submission().producerWait().m_quiesceSleepMs != 3)
        {
            return NI_NOT_FOUND;
        }
        ++ctx.m_calls;
        return ctx.m_reply;
    };
    CHECK_TEST(api.backend().prepareGateway(context.m_client, config) == NI_CANCELLED && context.m_calls == 1);
    CHECK_TEST(api.lastGatewayError(context.m_client) == NI_CANCELLED);
    CHECK_TEST(api.configureRequestPool(context.m_client, LockFreeHashMapPoolConfig()) == NI_INVALID_STATE &&
        api.lastGatewayError(context.m_client) == NI_INVALID_STATE);
    context.m_reply = NI_READY;
    CHECK_TEST(api.prepareGateway(context.m_client, config) == NI_INVALID_STATE && context.m_calls == 2);
    context.m_reply = NI_OK;
    CHECK_TEST(api.prepareGateway(context.m_client, config) == NI_OK && context.m_calls == 3);
    CHECK_TEST(api.prepareGateway(context.m_client, config) == NI_INVALID_STATE && context.m_calls == 3);
    NetSenderSubmissionOptions options;
    options.m_inputBatchSize = 0;
    CHECK_TEST(api.configureSubmissionPools(context.m_client, NetSenderSubmissionPools(), options) == NI_INVALID_ARGUMENT);
    options.m_inputBatchSize = 1;
    CHECK_TEST(api.configureSubmissionPools(context.m_client, NetSenderSubmissionPools(), options) == NI_OK);
    CHECK_TEST(api.destroyClient(context.m_client) == NI_OK);
    owner.release();
    CHECK_TEST(!context.m_client);
    return 0;
}

/** C/C++ 门面遇到输入输出别名时保留输入，普通拒绝则清零票据
@return 全部通过为零
*/
static int Tickets()
{
    const int failedLine = NetWorkTestCTickets();
    if (failedLine)
    {
        std::fprintf(stderr, "NetWorkTestC.c:%d\n", failedLine);
        return 1;
    }
    NetSender& api = NetSender::instance();
    uint64_t ticket = 91;
    NetInterfaceFrame frame = {};
    frame.m_requestId = 37;
    frame.m_payload = reinterpret_cast<const uint8_t*>(&ticket);
    frame.m_payloadSize = sizeof(ticket);
    CHECK_TEST(api.beginSendData(nullptr, frame, ticket) == NI_INVALID_ARGUMENT && ticket == 91);
    NetSenderClient* client = nullptr;
    CHECK_TEST(api.createClient(client) == NI_OK && client);
    // 用统一门面释放本用例创建的客户端 target。
    const auto releaseClient = [&](NetSenderClient* target) { api.destroyClient(target); };
    std::unique_ptr<NetSenderClient, decltype(releaseClient)> sender(client, releaseClient);
    CHECK_TEST(api.prepareGateway(client) == NI_OK && api.lastGatewayError(client) == NI_OK);
    CHECK_TEST(api.beginSendRequest(client, 1, nullptr, 0, ticket) == NI_INVALID_STATE &&
        ticket == 0 && api.lastGatewayError(client) == NI_INVALID_STATE);
    ticket = 91;
    CHECK_TEST(api.beginSendData(client, frame, ticket) == NI_INVALID_ARGUMENT &&
        ticket == 91 && api.lastGatewayError(client) == NI_INVALID_ARGUMENT);
    frame.m_kind = NI_DATA;
    frame.m_productId = 1;
    frame.m_payload = nullptr;
    frame.m_payloadSize = 0;
    CHECK_TEST(api.beginSendData(client, frame, ticket) == NI_INVALID_STATE &&
        ticket == 0 && api.lastGatewayError(client) == NI_INVALID_STATE);
    CHECK_TEST(api.destroyClient(client) == NI_OK);
    sender.release();
    CHECK_TEST(!client);
    return 0;
}

#ifndef __EMSCRIPTEN__
/** 在真实工作线程创建期间分别应用串行、并行预算，验证失败后可以重新选派
@return 全部通过为零
*/
static int WorkerConfiguration()
{
    NetWorkWorkerConfig parallel, serial;
    const std::shared_ptr<CTaskThreadConfig> limited(new CTaskThreadConfig());
    limited->m_maximumTasks = 0;
    parallel.m_thread = limited;
    serial.m_commands.maximumCapacity = -1;
    serial.m_fallbackWaitMs = 1;
    parallel.m_commandBudget = 0;
    CHECK_TEST(NetWork::configureWorkers(1, parallel, serial) == NI_INVALID_ARGUMENT);
    parallel.m_commandBudget = 1;
    parallel.m_fallbackSignal.configureEventPool().maxCapacity = -2;
    CHECK_TEST(NetWork::configureWorkers(1, parallel, serial) == NI_INVALID_ARGUMENT);
    parallel.m_fallbackSignal = SemaphoreConfig();
    serial.m_fallbackSignal.configureCountPool().maxCapacity = -2;
    CHECK_TEST(NetWork::configureWorkers(1, parallel, serial) == NI_INVALID_ARGUMENT);
    serial.m_fallbackSignal = SemaphoreConfig();
    serial.m_commands.m_maintenanceBudget = 0;
    CHECK_TEST(NetWork::configureWorkers(1, parallel, serial) == NI_INVALID_ARGUMENT);
    serial.m_commands.m_maintenanceBudget = 1;
    CHECK_TEST(NetWork::configureWorkers(1, parallel, serial) == NI_OK);
    limited->m_maximumTasks = -1;
    NetWorkClientHandle handle = nullptr;
    NetWorkClientCallbacks events = Callbacks();
    NetWork& api = NetWork::instance();
    CHECK_TEST(api.clientCreate(&events, &handle) == NI_OK);
    // 作用域退出时释放与回调表配对的低层句柄 value。
    const auto release = [&](NetWorkClientHandle value) { api.clientDestroy(value); };
    std::unique_ptr<NetWorkClientOpaque, decltype(release)> owner(handle, release);
    CHECK_TEST(api.clientConfigureGateways(handle, "127.0.0.1:8000", nullptr) == NI_OK);
    CHECK_TEST(api.clientConfigureSubmissionPools(handle, NetSenderSubmissionPools()) == NI_OK);
    NetWorkClientOptions options = {};
    options.structSize = sizeof(options);
    options.version = 1;
    CHECK_TEST(api.clientConnect(handle, nullptr) == NI_INVALID_ARGUMENT);
    CHECK_TEST(api.clientConnect(handle, &options) == NI_LIMIT_EXCEEDED);
    CHECK_TEST(api.clientConfigureDispatch(handle, false) == NI_OK);
    CHECK_TEST(api.clientConnect(handle, &options) == NI_INVALID_ARGUMENT);
    CHECK_TEST(api.clientConfigureDispatch(handle, true) == NI_OK);
    parallel.m_thread.reset();
    parallel.m_commands.initialCapacity = 1;
    parallel.m_commands.maximumCapacity = 1;
    CHECK_TEST(NetWork::configureWorkers(1, parallel, serial) == NI_OK);
    CHECK_TEST(api.clientConnect(handle, &options) == NI_LIMIT_EXCEEDED);
    CHECK_TEST(api.clientConfigureDispatch(handle, false) == NI_OK);
    serial.m_fallbackWaitMs = 12000;
    CHECK_TEST(NetWork::configureWorkers(UINT32_MAX - 1, parallel, serial) == NI_OK);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    CHECK_TEST(api.clientConnect(handle, &options) == NI_INVALID_ARGUMENT);
    CHECK_TEST(std::chrono::steady_clock::now() < deadline);
    CHECK_TEST(api.clientConfigureDispatch(handle, true) == NI_OK);
    CHECK_TEST(api.clientConnect(handle, &options) == NI_LIMIT_EXCEEDED);
    CHECK_TEST(NetWork::configureWorkers(4, NetWorkWorkerConfig(), NetWorkWorkerConfig()) == NI_OK);
    CHECK_TEST(api.clientDestroy(handle) == NI_OK);
    owner.release();
    return 0;
}

NetWorkTestDiscovery::NetWorkTestDiscovery() :
m_release(false),
m_busy(false),
m_stopping(false),
m_correctOwner(true),
m_pollsAfterRelease(0),
m_starts(0),
m_transports(0),
m_callbacks(0)
{

}

int32_t NetWorkTestDiscovery::start(const std::vector<NetGatewayAddress>& seeds, const std::string& cache, const NetInterfaceTlsOptions& tls)
{
    m_owner = std::this_thread::get_id();
    m_busy = true;
    ++m_starts;
    return NI_CANCELLED;
}

bool NetWorkTestDiscovery::poll()
{
    m_correctOwner = m_correctOwner && m_owner == std::this_thread::get_id();
    if (m_stopping && m_release.load() && ++m_pollsAfterRelease >= 2)
    {
        m_busy = false;
    }
    return m_busy;
}

void NetWorkTestDiscovery::shutdown()
{
    m_stopping = true;
}

bool NetWorkTestDiscovery::stopped() const
{
    return !m_busy;
}

bool NetWorkTestDiscovery::choose(NetClientDiscoveryPoint& point)
{
    return false;
}

void NetWorkTestDiscovery::failed(const NetClientDiscoveryPoint& point)
{

}

NetGatewayTransport* NetWorkTestDiscovery::create()
{
    ++m_transports;
    return nullptr;
}

NetWorkTestChannel::NetWorkTestChannel() :
m_listener(nullptr),
m_reply(),
m_compression(0),
m_capabilities(9),
m_announced(false),
m_closing(false),
m_deferClose(false),
m_closeTurns(0),
m_closeDeadline(0),
m_reason(0),
m_applied(0)
{

}

int32_t NetWorkTestChannel::configureConnectionPools(const NetConnectionPoolConfig& config)
{
    m_applied = config.m_controlBurst;
    return NI_OK;
}

int32_t NetWorkTestChannel::configureCompression(uint64_t peer, const uint32_t* types, uint32_t count, bool negotiated)
{
    if (peer != 11 || !negotiated || !types || count != 1)
    {
        return NI_INVALID_ARGUMENT;
    }
    m_compression = types[0];
    return NI_OK;
}

int32_t NetWorkTestChannel::connect(const char* address, uint32_t port, const NetInterfaceTlsOptions& tls, NetTransportListener* target, uint64_t& peer)
{
    NetInterfaceHandshakeOptions options = {};
    options.m_server = 1;
    options.m_capabilities = m_capabilities;
    options.m_maxRequests = 4;
    options.m_maxChunk = 4096;
    options.m_timeoutMs = 10000;
    options.m_nonce[0] = 73;
    m_server.reset(new NetInterfaceHandshake(options, 1));
    m_worker = std::this_thread::get_id();
    m_listener = target;
    peer = 11;
    return NI_OK;
}

bool NetWorkTestChannel::poll()
{
    if (!m_listener)
    {
        return false;
    }
    if (m_closing)
    {
        if (m_deferClose)
        {
            if (m_closeTurns < 8)
            {
                ++m_closeTurns;
                NetExecution::progress();
                return true;
            }
            const uint64_t now = NetInterface::monotonicMilliseconds();
            if (!m_closeDeadline)
            {
                m_closeDeadline = now + 100;
            }
            if (now < m_closeDeadline)
            {
                NetExecution::deadline(m_closeDeadline, now);
                return true;
            }
        }
        NetTransportListener* target = m_listener;
        m_listener = nullptr;
        target->onClosed(11, m_reason, 0);
        return false;
    }
    if (!m_announced)
    {
        m_announced = true;
        m_listener->onReady(11);
    }
    NetInterfaceFrame frame = {};
    if (m_server->peekOutput(frame) == NI_READY && m_listener->onFrame(11, frame))
    {
        m_server->consumeOutput();
    }
    if (m_reply.m_kind == NI_RESPONSE && m_listener->onFrame(11, m_reply))
    {
        m_reply.m_kind = 0;
    }
    return true;
}

int32_t NetWorkTestChannel::send(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (peer != 11)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (frame.m_kind == NI_HELLO)
    {
        return m_server->accept(frame, 1) < 0 ? NI_PROTOCOL_ERROR : NI_OK;
    }
    if (frame.m_kind != NI_REQUEST)
    {
        return NI_OK;
    }
    const uint8_t body[] = {0, 0x8a, 0xff};
    NetInterfaceRpcView rpc = {};
    uint32_t size = 0;
    if (frame.m_productId != 7 || frame.m_messageType != 11 || NetInterfaceRpc::parse(frame, rpc) != NI_OK ||
        rpc.m_size != sizeof(body) || !rpc.m_data || std::memcmp(rpc.m_data, body, sizeof(body)) != 0 ||
        NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_SUCCESS, 0, body, sizeof(body), m_encoded, sizeof(m_encoded), size) != NI_OK)
    {
        return NI_PROTOCOL_ERROR;
    }
    m_reply = frame;
    m_reply.m_kind = NI_RESPONSE;
    m_reply.m_payload = m_encoded;
    m_reply.m_payloadSize = size;
    return NI_OK;
}

int32_t NetWorkTestChannel::outputState(uint64_t peer) const
{
    return peer == 11 ? NI_OK : NI_INVALID_ARGUMENT;
}

void NetWorkTestChannel::close(uint64_t peer, int32_t error)
{
    m_closing = true;
    m_reason = error;
}

void NetWorkTestChannel::shutdown()
{
    m_closing = true;
    poll();
}

NetWorkSessionProbe::NetWorkSessionProbe() :
m_handle(nullptr),
m_release(0),
m_closed(0),
m_closeReason(NI_OK),
m_resultId(0),
m_replies(0),
m_invalidReplies(0)
{

}

/** 构造仅供隔离通道或发现器使用的合法应用握手选项
@return 填好版本和独立熵回调的值对象
*/
static NetWorkClientOptions TestConnectionOptions()
{
    NetWorkClientOptions options = {};
    options.structSize = sizeof(options);
    options.version = 1;
    options.platform = 1;
    options.capabilities = 9;
    options.maxRequests = 4;
    options.maxChunk = 4096;
    options.address = "127.0.0.1";
    options.port = 9000;
    options.handshakeTimeoutMs = 10000;
    options.device[0] = 1;
    // 向 out 写入 size 个可复核的测试字节，返回零表示全部写入。
    options.tls.entropy = [](void* context, uint8_t* out, uint32_t size) -> int32_t {
        for (uint32_t index = 0; index < size; ++index)
        {
            out[index] = static_cast<uint8_t>(index + 1);
        }
        return 0;
    };
    return options;
}

NetWorkTestTicketChannel::NetWorkTestTicketChannel() :
m_admit(false),
m_requestRefused(false),
m_dataRefused(false),
m_sent(0),
m_delivered(0),
m_replies(0),
m_replyId(0),
m_cancelledId(0),
m_closeReason(NI_OK),
m_callbackClient(nullptr),
m_callbackRequest(0),
m_callbackOk(false),
m_readyGeneration(0),
m_frameCalls(0),
m_notificationsValid(true),
m_inboundConsumed(false)
{
    m_callbackTickets[0].store(0);
    m_callbackTickets[1].store(0);
}

bool NetWorkTestTicketChannel::poll()
{
    const bool active = NetWorkTestChannel::poll();
    if (active && !m_closing && (m_capabilities & 2) && m_readyGeneration && !m_inboundConsumed.load())
    {
        const uint8_t bytes[] = {0xbd, 0, 0x76};
        const NetInterfaceFrame frame = {23, 709, 29, NI_DATA, sizeof(bytes), bytes};
        if (m_listener->onFrame(11, frame))
        {
            m_inboundConsumed.store(true);
        }
    }
    return active;
}

int32_t NetWorkTestTicketChannel::send(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (frame.m_kind != NI_REQUEST && frame.m_kind != NI_DATA)
    {
        return NetWorkTestChannel::send(peer, frame);
    }
    if (!m_admit.load())
    {
        if (frame.m_kind == NI_REQUEST)
        {
            m_requestRefused.store(true);
        }
        else
        {
            m_dataRefused.store(true);
        }
        return NI_LIMIT_EXCEEDED;
    }
    if (frame.m_kind == NI_REQUEST)
    {
        const int32_t result = NetWorkTestChannel::send(peer, frame);
        if (result != NI_OK)
        {
            return result;
        }
    }
    else if (peer != 11 || frame.m_productId != 7 || frame.m_messageType != 13 || frame.m_requestId != 77 ||
        frame.m_payloadSize != 3 || !frame.m_payload || frame.m_payload[0] != 0xd3 ||
        frame.m_payload[1] != 0 || frame.m_payload[2] != 0x29)
    {
        return NI_PROTOCOL_ERROR;
    }
    ++m_sent;
    return NI_OK;
}

int32_t NetWorkTestTicketChannel::outputState(uint64_t peer) const
{
    if (peer != 11)
    {
        return NI_INVALID_ARGUMENT;
    }
    return m_sent.load() <= m_delivered.load() ? NI_OK : NI_READY;
}

void NetWorkTestTicketChannel::onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk)
{
    m_notificationsValid = m_notificationsValid && !m_readyGeneration && generation && requests == 4 && chunk == 4096;
    m_readyGeneration = generation;
}

void NetWorkTestTicketChannel::onSessionResult(uint64_t generation, uint64_t requestId, uint32_t product, uint32_t type,
    uint32_t status, const uint8_t* bytes, uint32_t size)
{
    m_notificationsValid = m_notificationsValid && generation == m_readyGeneration;
    if (generation && product == 7 && type == 11 && status == NI_RPC_SUCCESS && size == 3 && bytes &&
        bytes[0] == 0 && bytes[1] == 0x8a && bytes[2] == 0xff)
    {
        m_replyId = requestId;
        if (m_callbackClient && m_replies.load() == 0)
        {
            const uint8_t data[] = {0xd3, 0, 0x29};
            const NetInterfaceFrame frame = {7, 77, 13, NI_DATA, sizeof(data), data};
            NetSender& api = NetSender::instance();
            const uint64_t reserved = m_callbackRequest.load();
            if (reserved)
            {
                uint64_t requestTicket = UINT64_MAX;
                uint64_t dataTicket = UINT64_MAX;
                const int32_t beginRequest = api.beginSendRequest(m_callbackClient, reserved, bytes, size, requestTicket);
                const int32_t requestError = api.lastGatewayError(m_callbackClient);
                const int32_t beginData = api.beginSendData(m_callbackClient, frame, dataTicket);
                const int32_t dataError = api.lastGatewayError(m_callbackClient);
                if (beginRequest == NI_OK)
                {
                    m_callbackTickets[0].store(requestTicket);
                }
                if (beginData == NI_OK)
                {
                    m_callbackTickets[1].store(dataTicket);
                }
                const int32_t requestResult = api.sendRequest(m_callbackClient, reserved, bytes, size);
                const int32_t frameResult = api.sendData(m_callbackClient, frame);
                m_callbackOk.store(beginRequest == NI_INVALID_STATE && requestError == beginRequest && !requestTicket &&
                    beginData == NI_INVALID_STATE && dataError == beginData && !dataTicket &&
                    requestResult == NI_INVALID_STATE && frameResult == NI_INVALID_STATE);
            }
            else
            {
                m_callbackOk.store(api.postData(m_callbackClient, frame) == NI_OK);
            }
        }
    }
    else if (generation && product == 7 && type == 11 && status == NI_RPC_CANCELLED && size == 0)
    {
        m_cancelledId = requestId;
    }
    ++m_replies;
}

bool NetWorkTestTicketChannel::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    ++m_frameCalls;
    m_notificationsValid = m_notificationsValid && m_frameCalls <= 2 && generation == m_readyGeneration &&
        frame.m_productId == 23 && frame.m_requestId == 709 && frame.m_messageType == 29 && frame.m_kind == NI_DATA &&
        frame.m_payloadSize == 3 && frame.m_payload && frame.m_payload[0] == 0xbd && frame.m_payload[1] == 0 &&
        frame.m_payload[2] == 0x76;
    return m_frameCalls >= 2;
}

void NetWorkTestTicketChannel::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    m_notificationsValid = m_notificationsValid && generation == m_readyGeneration && detail == 0;
    m_closeReason.store(reason);
}

/** 有限等待可从当前线程观察的结果
@param [in] reached 检查本轮实际状态的谓词
@return 截止前观察到预期状态时为真
*/
template<class Predicate>
static bool WaitForTicketState(const Predicate& reached)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!reached())
    {
        if (std::chrono::steady_clock::now() >= end)
        {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

/** 在已就绪的连接中核对普通请求、DATA、主动取消和协议回调的调用权限
@param [in] client 当前用例持有的公开客户端
@param [in,out] channel 工作线程使用的协议通道和回调观察者
@param [in] parallel 并行连接使用 send，串行连接使用 post
@return 全部观察符合预期为零
*/
static int CheckPlainSubmissions(NetSenderClient* client, NetWorkTestTicketChannel& channel, bool parallel)
{
    NetSender& api = NetSender::instance();
    uint64_t request = 0, reserved = 0;
    CHECK_TEST(api.beginRequest(client, 7, 11, 10000, request) == NI_OK && request);
    CHECK_TEST(api.beginRequest(client, 7, 11, 10000, reserved) == NI_OK && reserved && request != reserved);
    if (parallel)
    {
        channel.m_callbackRequest.store(reserved);
    }
    uint8_t body[] = {0, 0x8a, 0xff};
    uint8_t data[] = {0xd3, 0, 0x29};
    NetInterfaceFrame frame = {7, 77, 13, NI_DATA, sizeof(data), data};
    CHECK_TEST((parallel ? api.sendRequest(client, request, nullptr, 1) : api.postRequest(client, request, nullptr, 1)) == NI_INVALID_ARGUMENT);
    CHECK_TEST((parallel ? api.sendRequest(client, request, body, sizeof(body)) : api.postRequest(client, request, body, sizeof(body))) == NI_OK);
    CHECK_TEST((parallel ? api.sendData(client, frame) : api.postData(client, frame)) == NI_OK);
    std::memset(body, 0x55, sizeof(body));
    std::memset(data, 0x55, sizeof(data));
    frame = NetInterfaceFrame();
    channel.m_delivered.store(UINT32_MAX);
    channel.m_admit.store(true);
    const unsigned expected = parallel ? 2 : 3;
    CHECK_TEST(WaitForTicketState([&]() { return channel.m_sent.load() == expected && channel.m_replies.load() == 1; }));
    CHECK_TEST(channel.m_callbackOk.load() && channel.m_replyId == request);
    CHECK_TEST(api.cancelRequest(client, reserved) == NI_OK);
    CHECK_TEST(api.cancelRequest(client, reserved) == NI_NOT_FOUND);
    CHECK_TEST(WaitForTicketState([&]() { return channel.m_replies.load() == 2; }));
    CHECK_TEST(channel.m_cancelledId == reserved);
    return 0;
}

/** 建立真实工作者上的测试连接，验收普通提交或交付票据并收回连接资源
@param [in] mode 本连接使用的执行者与提交方式
@param [in] controls 是否在真实握手后验证进程外网关控制不影响本会话
@return 建连、提交、观察和清理均成功为零
*/
static int RunSenderSession(NetWorkTestSubmissionCase mode, bool controls = false)
{
    const bool tickets = mode == NetWorkTestSubmissionCase::Tickets;
    const bool parallel = mode != NetWorkTestSubmissionCase::SerialPost;
    std::unique_ptr<NetWorkTestTicketChannel> channel(new NetWorkTestTicketChannel());
    channel->m_capabilities |= 2;
    channel->m_deferClose = true;
    NetSender& api = NetSender::instance();
    NetSenderClient* client = nullptr;
    CHECK_TEST(api.createClient(client) == NI_OK);
    // 票据先于清理器建立，断言提前返回时有效编号仍由本例负责领取。
    uint64_t first = 0, second = 0;
    // value 为本例的客户端，停止后逐张收取未领取的终态，再等待会话退出。
    // 若原断言已经消费某票据，复查会得到 NI_NOT_FOUND。
    const auto cleanup = [&](NetSenderClient* value) {
        channel->m_admit.store(true);
        channel->m_delivered.store(UINT32_MAX);
        api.closeGateway(value, NI_CANCELLED);
        const bool released = WaitForTicketState([&]() {
            if (first && api.sendResult(value, first) != NI_READY)
            {
                first = 0;
            }
            if (second && api.sendResult(value, second) != NI_READY)
            {
                second = 0;
            }
            for (size_t index = 0; index < 2; ++index)
            {
                const uint64_t ticket = channel->m_callbackTickets[index].load();
                if (ticket && api.sendResult(value, ticket) != NI_READY)
                {
                    channel->m_callbackTickets[index].store(0);
                }
            }
            return !first && !second && api.pollGateway(value) == NI_OK && api.destroyClient(value) == NI_OK;
        });
        if (!released)
        {
            std::fprintf(stderr, "ticket cleanup timed out before client release\n");
            channel.release();
        }
    };
    std::unique_ptr<NetSenderClient, decltype(cleanup)> owner(client, cleanup);
    NetPeerConfig config;
    config.m_context = channel.get();
    // target 是由用例持有的通道，将其绑定到 session 并返回绑定结果。
    config.m_configure = [](void* target, NetClientSession& session, NetSenderDispatch& dispatch) -> int32_t {
        return session.bindChannel(static_cast<NetWorkTestTicketChannel*>(target));
    };
    if (!tickets)
    {
        channel->m_callbackClient = client;
    }
    CHECK_TEST(api.backend().prepareGateway(client, config) == NI_OK && api.configureDispatch(client, parallel) == NI_OK);
    const uint32_t type = 11;
    CHECK_TEST(api.configureCompression(client, &type, 1) == NI_OK);
    NetSenderGatewayOptions options = {};
    options.m_network = TestConnectionOptions();
    options.m_network.capabilities |= 2;
    CHECK_TEST(api.connectServiceGateway(client, 0, options, channel.get()) == NI_INVALID_ARGUMENT &&
        api.lastGatewayError(client) == NI_INVALID_ARGUMENT);
    CHECK_TEST(api.connectGateway(client, options, channel.get()) == NI_OK);
    CHECK_TEST(WaitForTicketState([&]() { return api.gatewayReady(client); }));
    const uint64_t generation = api.gatewayGeneration(client);
    CHECK_TEST(generation && WaitForTicketState([&]() { return channel->m_inboundConsumed.load(); }));
    if (controls)
    {
        CHECK_TEST(NetSenderControlTest::invoke(api, -1, 0) == NI_INVALID_ARGUMENT &&
            NetSenderControlTest::invoke(api, 5, 0) == NI_INVALID_ARGUMENT);
        for (int32_t action = 0; action != 5; ++action)
        {
            CHECK_TEST(NetSenderControlTest::progress(api, 0) == NI_OK &&
                NetSenderControlTest::invoke(api, action, 0) == NI_OK &&
                api.gatewayReady(client) && api.gatewayGeneration(client) == generation &&
                channel->m_closeReason.load() == 0);
        }
    }
    if (!tickets)
    {
        CHECK_TEST(CheckPlainSubmissions(client, *channel, parallel) == 0);
        api.closeGateway(client, NI_CANCELLED);
        CHECK_TEST(WaitForTicketState([&]() { return api.pollGateway(client) == NI_OK; }));
        const NetSenderSubmissionPools pools;
        CHECK_TEST(api.configureSubmissionPools(client, pools) == NI_INVALID_STATE);
        CHECK_TEST(NetWork::instance().configureSubmissionPools(client, pools, NetSenderSubmissionOptions()) == NI_INVALID_STATE);
        CHECK_TEST(api.destroyClient(client) == NI_OK);
        owner.release();
        CHECK_TEST(channel->m_closeReason.load() == NI_CANCELLED && channel->m_replies.load() == 2 &&
            channel->m_sent.load() == (parallel ? 2u : 3u));
        CHECK_TEST(channel->m_notificationsValid && channel->m_frameCalls == 2 && channel->m_readyGeneration == generation);
        return 0;
    }
    // 先等实际通道拒收当前帧，再分别放行接纳与交付。
    const auto receive = [&](uint64_t ticket, unsigned count, const std::atomic<bool>& refused) -> bool {
        if (!WaitForTicketState([&]() { return refused.load(); }) || api.sendResult(client, ticket) != NI_READY)
        {
            return false;
        }
        channel->m_admit.store(true);
        if (!WaitForTicketState([&]() { return channel->m_sent.load() == count; }) ||
            api.sendResult(client, ticket) != NI_READY)
        {
            return false;
        }
        channel->m_delivered.store(count);
        int32_t result = NI_READY;
        const bool completed = WaitForTicketState([&]() {
            result = api.sendResult(client, ticket);
            return result != NI_READY;
        });
        return completed && result == NI_OK && api.sendResult(client, ticket) == NI_NOT_FOUND;
    };
    uint64_t request = 0;
    uint8_t body[] = {0, 0x8a, 0xff};
    CHECK_TEST(api.beginRequest(client, 7, type, 10000, request) == NI_OK && request);
    CHECK_TEST(api.beginSendRequest(client, request, body, sizeof(body), first) == NI_OK && first);
    std::memset(body, 0x55, sizeof(body));
    CHECK_TEST(receive(first, 1, channel->m_requestRefused));
    channel->m_admit.store(false);
    uint8_t data[] = {0xd3, 0, 0x29};
    NetInterfaceFrame frame = {7, 77, 13, NI_DATA, sizeof(data), data};
    CHECK_TEST(api.beginSendData(client, frame, second) == NI_OK && second && first != second);
    std::memset(data, 0x55, sizeof(data));
    frame = NetInterfaceFrame();
    CHECK_TEST(receive(second, 2, channel->m_dataRefused));
    CHECK_TEST(WaitForTicketState([&]() { return channel->m_replies.load() != 0; }));
    CHECK_TEST(channel->m_replies.load() == 1 && channel->m_replyId == request);
    // DATA 已交给通道但尚未交付，同一会话中随后接纳的请求仍持有另一张票据。
    const uint8_t pendingData[] = {0xd3, 0, 0x29};
    const NetInterfaceFrame pendingFrame = {7, 77, 13, NI_DATA, sizeof(pendingData), pendingData};
    const uint8_t pendingBody[] = {0, 0x8a, 0xff};
    uint64_t pendingRequest = 0;
    CHECK_TEST(api.beginSendData(client, pendingFrame, second) == NI_OK && second);
    CHECK_TEST(WaitForTicketState([&]() { return channel->m_sent.load() == 3; }));
    CHECK_TEST(api.beginRequest(client, 7, type, 10000, pendingRequest) == NI_OK && pendingRequest && pendingRequest != request);
    CHECK_TEST(api.beginSendRequest(client, pendingRequest, pendingBody, sizeof(pendingBody), first) == NI_OK &&
        first && first != second);
    CHECK_TEST(api.sendResult(client, first) == NI_READY && api.sendResult(client, second) == NI_READY);
    api.closeGateway(client, NI_CANCELLED);
    CHECK_TEST(WaitForTicketState([&]() { return channel->m_closeReason.load() == NI_CANCELLED; }));
    CHECK_TEST(api.sendResult(client, first) == NI_CANCELLED && api.sendResult(client, first) == NI_NOT_FOUND);
    // 关闭通知已到达，保留第二张票据；跨多轮观察，不能因为请求票据已读就提前收敛。
    const auto observeUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(40);
    do
    {
        CHECK_TEST(api.pollGateway(client) == NI_READY);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < observeUntil);
    CHECK_TEST(api.sendResult(client, second) == NI_CANCELLED && api.sendResult(client, second) == NI_NOT_FOUND);
    CHECK_TEST(WaitForTicketState([&]() { return api.pollGateway(client) == NI_OK; }));
    CHECK_TEST(api.destroyClient(client) == NI_OK);
    owner.release();
    CHECK_TEST(channel->m_sent.load() == 3 && channel->m_replies.load() == 2 && channel->m_cancelledId == pendingRequest &&
        channel->m_worker != std::this_thread::get_id());
    CHECK_TEST(channel->m_notificationsValid && channel->m_frameCalls == 2 && channel->m_readyGeneration == generation);
    return 0;
}

/** 在并行连接上核对交付票据
@return 所有票据和资源正确回收为零
*/
static int DeliveredTickets()
{
    return RunSenderSession(NetWorkTestSubmissionCase::Tickets);
}

/** 在独立连接上分别检查两种普通提交方式
@return 两个连接均满足线程与通知约定为零
*/
static int PlainSubmissions()
{
    CHECK_TEST(RunSenderSession(NetWorkTestSubmissionCase::ParallelSend) == 0);
    return RunSenderSession(NetWorkTestSubmissionCase::SerialPost);
}

/** 进程内提供方的统一控制调用不得关闭或重建已握手的业务会话
@return 所有控制、后续真实请求响应及正常关闭均符合预期时0
*/
static int GatewayControl()
{
    return RunSenderSession(NetWorkTestSubmissionCase::SerialPost, true);
}

/** 由真实工作线程运行测试通道，在主动关闭或宿主等待失败时检查所有权及终态
@param [in,out] failWait 非空时由本用例在收到应答后触发宿主等待失败，借用至函数返回
@return 全部通过为零
*/
static int RunWorkerLifecycle(std::atomic<bool>* failWait)
{
    std::unique_ptr<NetWorkTestChannel> channelOwner(new NetWorkTestChannel());
    std::unique_ptr<NetWorkSessionProbe> eventOwner(new NetWorkSessionProbe());
    NetWorkTestChannel& channel = *channelOwner;
    channel.m_deferClose = failWait != nullptr;
    NetWorkSessionProbe& events = *eventOwner;
    NetWorkClientCallbacks table = Callbacks();
    table.context = &events;
    // ptr 指向本例观察值，记录应答编号并独立核对正文及状态。
    table.result = [](void* ptr, uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* bytes, uint32_t size) {
        NetWorkSessionProbe& target = *static_cast<NetWorkSessionProbe*>(ptr);
        target.m_resultId = id;
        const bool correct = generation != 0 && product == 7 && type == 11 && status == NI_RPC_SUCCESS &&
            bytes && size == 3 && bytes[0] == 0 && bytes[1] == 0x8a && bytes[2] == 0xff;
        if (!correct)
        {
            ++target.m_invalidReplies;
        }
        ++target.m_replies;
    };
    // 从关闭回调尝试销毁 ptr 中的客户端，并记录线程、关闭原因及返回码。
    table.closed = [](void* ptr, uint64_t generation, int32_t reason, int32_t detail) {
        NetWorkSessionProbe& target = *static_cast<NetWorkSessionProbe*>(ptr);
        target.m_callback = std::this_thread::get_id();
        target.m_closeReason = reason;
        target.m_release = NetWork::instance().clientDestroy(target.m_handle);
        ++target.m_closed;
    };
    NetPeerConfig config;
    config.m_context = &channel;
    // 先限制提交池，再将 ptr 指向的离线通道绑定到会话，返回实际配置状态。
    config.m_configure = [](void* ptr, NetClientSession& session, NetSenderDispatch& dispatch) -> int32_t {
        NetSenderSubmissionPools pools;
        pools.m_fronts.initialCapacity = 2;
        pools.m_fronts.maximumCapacity = 2;
        const int32_t configured = dispatch.submission().configurePools(pools);
        return configured == NI_OK ? session.bindChannel(static_cast<NetWorkTestChannel*>(ptr)) : configured;
    };
    NetWork& api = NetWork::instance();
    CHECK_TEST(api.clientCreate(&table, &events.m_handle, config) == NI_OK);
    // 用例中途失败也要收敛借用。超时仍无法销毁时由失败进程保留回调目标，避免后台访问已释放内存。
    const auto cleanup = [&](NetWorkClientOpaque* handle) {
        api.clientClose(handle, NI_CANCELLED);
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (api.clientPoll(handle) == NI_READY && std::chrono::steady_clock::now() < until)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (api.clientDestroy(handle) != NI_OK)
        {
            channelOwner.release();
            eventOwner.release();
        }
    };
    std::unique_ptr<NetWorkClientOpaque, decltype(cleanup)> owner(events.m_handle, cleanup);
    CHECK_TEST(api.clientConfigureDispatch(events.m_handle, false) == NI_OK);
    NetSenderSubmissionPools submission;
    submission.m_fronts.initialCapacity = 1;
    submission.m_fronts.maximumCapacity = 1;
    CHECK_TEST(api.clientConfigureSubmissionPools(events.m_handle, submission, NetSenderSubmissionOptions()) == NI_OK);
    NetConnectionPoolConfig pools;
    pools.m_controlBurst = 9;
    CHECK_TEST(api.clientConfigureConnectionPools(events.m_handle, pools) == NI_OK);
    const uint32_t type = 11;
    CHECK_TEST(api.clientConfigureCompression(events.m_handle, &type, 1) == NI_OK);
    const NetWorkClientOptions options = TestConnectionOptions();
    const int32_t connected = api.clientConnect(events.m_handle, &options);
    CHECK_TEST(connected == NI_OK);
    const int32_t observed = api.clientPoll(events.m_handle);
    const auto handshakeDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    uint64_t generation = 0;
    int32_t ready = 0;
    while (api.clientState(events.m_handle, &generation, &ready) == NI_OK && !ready &&
        std::chrono::steady_clock::now() < handshakeDeadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    uint64_t first = 0, second = 99;
    int32_t begin = NI_INVALID_STATE, over = NI_INVALID_STATE;
    if (failWait)
    {
        begin = api.clientBegin(events.m_handle, 7, type, 5000, &first);
        over = api.clientBegin(events.m_handle, 7, type, 5000, &second);
    }
    else
    {
        std::atomic<bool> go(false);
        std::thread producer([&]() {
            while (!go.load())
            {
                std::this_thread::yield();
            }
            over = api.clientBegin(events.m_handle, 7, type, 5000, &second);
        });
        go.store(true);
        begin = api.clientBegin(events.m_handle, 7, type, 5000, &first);
        producer.join();
        if (over == NI_OK)
        {
            std::swap(begin, over);
            std::swap(first, second);
        }
    }
    const uint8_t bytes[] = {0, 0x8a, 0xff};
    const int32_t posted = api.clientPost(events.m_handle, first, bytes, sizeof(bytes));
    const auto responseDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (posted == NI_OK && events.m_replies.load() == 0 && std::chrono::steady_clock::now() < responseDeadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const int32_t active = api.clientDestroy(events.m_handle);
    if (active != NI_INVALID_STATE)
    {
        if (active == NI_OK)
        {
            owner.release();
        }
        std::fprintf(stderr, "activity=%d ready=%d begin=%d over=%d posted=%d replies=%d\n",
            active, ready, begin, over, posted, events.m_replies.load());
        return 1;
    }
    const int32_t changed = NetWork::configureWorkers(3);
    int32_t closing = NI_OK;
    if (failWait)
    {
        failWait->store(true);
    }
    else
    {
        closing = api.clientClose(events.m_handle, NI_CANCELLED);
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (api.clientPoll(events.m_handle) == NI_READY && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const int32_t retried = failWait ? api.clientConnect(events.m_handle, &options) : NI_INVALID_STATE;
    const int32_t released = api.clientDestroy(events.m_handle);
    if (released == NI_OK)
    {
        owner.release();
    }
    CHECK_TEST(released == NI_OK && closing == NI_OK && active == NI_INVALID_STATE && observed == NI_READY && changed == NI_INVALID_STATE);
    CHECK_TEST(!failWait || (retried == NI_INVALID_STATE && channel.m_reason == NI_INVALID_STATE && events.m_closeReason == NI_INVALID_STATE));
    CHECK_TEST(!failWait || (channel.m_closeTurns == 8 && channel.m_closeDeadline != 0));
    if (ready != 1 || generation == 0 || begin != NI_OK || first == 0)
    {
        std::fprintf(stderr, "ready=%d generation=%llu begin=%d first=%llu over=%d posted=%d replies=%d\n",
            ready, static_cast<unsigned long long>(generation), begin, static_cast<unsigned long long>(first),
            over, posted, events.m_replies.load());
        return 1;
    }
    CHECK_TEST(over == NI_LIMIT_EXCEEDED && second == 0 && posted == NI_OK);
    CHECK_TEST(events.m_replies.load() == 1 && events.m_invalidReplies == 0 && events.m_resultId == first && channel.m_compression == type);
    CHECK_TEST(channel.m_applied == 9 && channel.m_worker != std::this_thread::get_id() && events.m_callback == channel.m_worker &&
        events.m_closed == 1 && events.m_release == NI_INVALID_STATE);
    return 0;
}

/** 发现器拒绝开始后，由同一协议线程推进其异步停止
@return 原错误、活动状态、最终销毁及执行线程均与预期一致时为0
*/
static int DiscoveryCleanup()
{
    std::unique_ptr<NetWorkTestDiscovery> probe(new NetWorkTestDiscovery());
    NetPeerConfig config;
    config.m_context = probe.get();
    // 发现器和运输工厂借用同一个探针，返回会话的实际绑定结果。
    config.m_configure = [](void* context, NetClientSession& session, NetSenderDispatch& dispatch) -> int32_t {
        NetWorkTestDiscovery* source = static_cast<NetWorkTestDiscovery*>(context);
        return session.bindGateway(source, source);
    };
    NetWork& api = NetWork::instance();
    NetWorkClientHandle client = nullptr;
    NetWorkClientCallbacks table = Callbacks();
    table.context = &probe->m_callbacks;
    // 四类通知均通过 ctx 累计次数，用于确认被拒绝的连接没有业务回调。
    table.ready = [](void* ctx, uint64_t generation, uint32_t requests, uint32_t chunk) { ++*static_cast<std::atomic<unsigned>*>(ctx); };
    table.result = [](void* ctx, uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* bytes, uint32_t size) {
        ++*static_cast<std::atomic<unsigned>*>(ctx);
    };
    table.frame = [](void* ctx, uint64_t generation, const NetInterfaceFrame* frame) -> int32_t { ++*static_cast<std::atomic<unsigned>*>(ctx); return 1; };
    table.closed = [](void* ctx, uint64_t generation, int32_t reason, int32_t detail) { ++*static_cast<std::atomic<unsigned>*>(ctx); };
    CHECK_TEST(api.clientCreate(&table, &client, config) == NI_OK);
    const NetWorkClientOptions options = TestConnectionOptions();
    const int32_t result = api.clientConnectService(client, 7, &options);
    const int32_t pending = api.clientPoll(client);
    probe->m_release.store(true);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (api.clientPoll(client) == NI_READY && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const int32_t rebound = api.clientConfigureDispatch(client, false);
    if (api.clientDestroy(client) != NI_OK)
    {
        // 故障进程仍有借用者，保留发现器直至进程退出。
        probe.release();
        return 1;
    }
    CHECK_TEST(result == NI_CANCELLED && pending == NI_READY && rebound == NI_OK);
    CHECK_TEST(probe->m_starts == 1 && probe->m_pollsAfterRelease >= 2 && probe->m_stopping && !probe->m_busy &&
        probe->m_correctOwner && probe->m_owner != std::this_thread::get_id() && probe->m_transports == 0 && probe->m_callbacks.load() == 0);
    return 0;
}

/** 正常关闭已应答的工作线程会话
@return 全部通过为零
*/
static int WorkerLifecycle()
{
    return RunWorkerLifecycle(nullptr);
}

NetWorkTestSilentChannel::NetWorkTestSilentChannel() :
m_preparationTurns(0), m_hellos(0), m_announcedAt(0), m_closedAt(0)
{

}

bool NetWorkTestSilentChannel::poll()
{
    if (!m_listener || m_closing)
    {
        return NetWorkTestChannel::poll();
    }
    if (m_preparationTurns < 8)
    {
        ++m_preparationTurns;
        NetExecution::progress();
    }
    else if (!m_announced)
    {
        m_announced = true;
        m_announcedAt = NetInterface::monotonicMilliseconds();
        m_listener->onReady(11);
    }
    return true;
}

int32_t NetWorkTestSilentChannel::send(uint64_t peer, const NetInterfaceFrame& frame)
{
    const int32_t result = NetWorkTestChannel::send(peer, frame);
    if (frame.m_kind == NI_HELLO && result == NI_OK)
    {
        ++m_hellos;
    }
    return result;
}

void NetWorkTestSilentChannel::close(uint64_t peer, int32_t error)
{
    if (!m_closing)
    {
        m_closedAt = NetInterface::monotonicMilliseconds();
    }
    NetWorkTestChannel::close(peer, error);
    NetExecution::progress();
}

/** 无事件宿主，无业务唤醒；八轮本地进展后发起握手，再由协议自己的期限关闭
@return 五秒内完成且收敛原因为 NI_TIMEOUT 时为0
*/
static int FallbackDeadline()
{
    CHECK_TEST(NetExecution::configure(NetHostExecutionFunctions()) == NI_OK);
    NetWorkWorkerConfig serial;
    serial.m_fallbackWaitMs = 12000;
    CHECK_TEST(NetWork::configureWorkers(1, NetWorkWorkerConfig(), serial) == NI_OK);
    std::unique_ptr<NetWorkTestSilentChannel> channel(new NetWorkTestSilentChannel());
    NetPeerConfig config;
    config.m_context = channel.get();
    // context 借用用例通道至收敛，绑定失败直接交回调用者。
    config.m_configure = [](void* context, NetClientSession& session, NetSenderDispatch& dispatch) -> int32_t {
        return session.bindChannel(static_cast<NetWorkTestSilentChannel*>(context));
    };
    NetWork& api = NetWork::instance();
    NetWorkClientHandle client = nullptr;
    NetWorkClientCallbacks callbacks = Callbacks();
    CHECK_TEST(api.clientCreate(&callbacks, &client, config) == NI_OK);
    // 关闭低层句柄 handle，等待工作者收敛后回收句柄及借用的通道。
    const auto release = [&](NetWorkClientOpaque* handle) {
        api.clientClose(handle, NI_CANCELLED);
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (api.clientPoll(handle) == NI_READY && std::chrono::steady_clock::now() < until)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (api.clientDestroy(handle) != NI_OK)
        {
            channel.release();
        }
    };
    std::unique_ptr<NetWorkClientOpaque, decltype(release)> owner(client, release);
    CHECK_TEST(api.clientConfigureDispatch(client, false) == NI_OK);
    NetWorkClientOptions options = TestConnectionOptions();
    options.handshakeTimeoutMs = 100;
    CHECK_TEST(api.clientConnect(client, &options) == NI_OK);
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (api.clientPoll(client) == NI_READY && std::chrono::steady_clock::now() < until)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK_TEST(api.clientPoll(client) == NI_OK);
    CHECK_TEST(api.clientDestroy(client) == NI_OK);
    owner.release();
    CHECK_TEST(channel->m_preparationTurns == 8 && channel->m_announced && channel->m_hellos == 1 &&
        channel->m_reason == NI_TIMEOUT && channel->m_closedAt >= channel->m_announcedAt &&
        channel->m_closedAt - channel->m_announcedAt >= options.handshakeTimeoutMs &&
        channel->m_closedAt - channel->m_announcedAt <= 5000);
    CHECK_TEST(NetWork::configureWorkers(4, NetWorkWorkerConfig(), NetWorkWorkerConfig()) == NI_OK);
    return 0;
}

/** 在一次独立的宿主生命周期中核对绑定、等待失败及销毁；每种故障各用自己的回调状态。
@return 本轮所有协议通知、故障次数及释放行为均符合预期时为零
*/
template<bool FailBegin>
static int RunWaitFailureRound()
{
    static std::atomic<bool> s_fail(false);
    static std::atomic<unsigned> s_failedCalls(0), s_created(0), s_bound(0), s_restored(0), s_destroyed(0);
    static std::atomic<bool> s_began(false), s_waited(false), s_ownerMatched(true);
    static std::atomic<int32_t> s_reconfigured(NI_OK);
    static const std::thread::id s_lifecycle = std::this_thread::get_id();
#if defined(_MSC_VER) && _MSC_VER < 1900
    static __declspec(thread) bool s_createdHere;
    static __declspec(thread) void* s_current;
#else
    static thread_local bool s_createdHere = false;
    static thread_local void* s_current = nullptr;
#endif
    const auto clearFault = [](std::atomic<bool>* fail) { fail->store(false); };
    std::unique_ptr<std::atomic<bool>, decltype(clearFault)> faultScope(&s_fail, clearFault);
    s_fail.store(false);
    s_failedCalls.store(0);
    s_created.store(0);
    s_bound.store(0);
    s_restored.store(0);
    s_destroyed.store(0);
    s_began.store(false);
    s_waited.store(false);
    s_ownerMatched.store(true);
    s_reconfigured.store(NI_OK);

    NetHostExecutionFunctions host = {};
    host.create = [](void** instance) -> int32_t {
        if (s_createdHere || s_current || std::this_thread::get_id() == s_lifecycle)
        {
            s_ownerMatched.store(false);
        }
        s_createdHere = true;
        ++s_created;
        s_reconfigured.store(NetWork::configureWorkers(1));
        *instance = &s_fail;
        return 0;
    };
    host.exchange = [](void* instance) -> void* {
        void* previous = s_current;
        if (!s_createdHere || (instance ? (instance != &s_fail || previous) : previous != &s_fail))
        {
            s_ownerMatched.store(false);
        }
        if (instance)
        {
            ++s_bound;
        }
        else
        {
            ++s_restored;
        }
        s_current = instance;
        return previous;
    };
    host.begin = [](void* instance) -> uint64_t {
        if (!s_createdHere || s_current != &s_fail || instance != s_current || s_failedCalls.load() != 0)
        {
            s_ownerMatched.store(false);
        }
        s_began.store(true);
        // 先观察一次真实 wait，使两种故障都经过已绑定宿主的完整运行路径。
        if (FailBegin && s_waited.load() && s_fail.load())
        {
            ++s_failedCalls;
            throw std::runtime_error("execution begin");
        }
        return 0;
    };
    host.wait = [](void* instance, uint64_t observed, uint32_t timeoutMs) -> int32_t {
        if (!s_createdHere || s_current != &s_fail || instance != s_current || s_failedCalls.load() != 0)
        {
            s_ownerMatched.store(false);
        }
        s_waited.store(true);
        if (!FailBegin && s_fail.load())
        {
            ++s_failedCalls;
            return -1;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return 0;
    };
    host.wake = [](void* instance) {
        if (instance != &s_fail || s_failedCalls.load() != 0)
        {
            s_ownerMatched.store(false);
        }
    };
    host.destroy = [](void* instance) -> int32_t {
        if (!s_createdHere || s_current || instance != &s_fail)
        {
            s_ownerMatched.store(false);
        }
        s_createdHere = false;
        ++s_destroyed;
        return 0;
    };
    CHECK_TEST(NetExecution::configure(host) == NI_OK);
    CHECK_TEST(RunWorkerLifecycle(&s_fail) == 0);
    CHECK_TEST(NetWork::configureTaskManager(CTaskThreadManagerConfig()).m_status == CTaskThreadOk);
    CHECK_TEST(s_ownerMatched.load() && s_created.load() == 1 && s_bound.load() == 1 && s_restored.load() == 1 &&
        s_began.load() && s_waited.load() && s_failedCalls.load() == 1 && s_destroyed.load() == 1 &&
        s_reconfigured.load() == NI_INVALID_STATE);
    return 0;
}

/** 分别注入宿主 wait 错误和 begin 异常，核对两次独立的关闭及释放。
@return 两轮均成功且进程配置恢复为零
*/
static int WorkerWaitFailure()
{
    NetWorkWorkerConfig serial;
    serial.m_fallbackWaitMs = 12000;
    CHECK_TEST(NetWork::configureWorkers(1, NetWorkWorkerConfig(), serial) == NI_OK);
    CHECK_TEST(RunWaitFailureRound<false>() == 0);
    CHECK_TEST(RunWaitFailureRound<true>() == 0);
    CHECK_TEST(NetExecution::configure(NetHostExecutionFunctions()) == NI_OK);
    CHECK_TEST(NetWork::configureWorkers(4, NetWorkWorkerConfig(), NetWorkWorkerConfig()) == NI_OK);
    return 0;
}

/** 有限时间内等到文件回复；结果借用至 consume
@param [in] io 当前文件队列
@param [out] result 完成的首条结果
@return NI_READY 或超时、后端错误
*/
static int32_t FileReply(NetFileIo& io, NetFileIoResult& result)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    int32_t status = NI_NEED_MORE;
    while ((status = io.peek(result)) == NI_NEED_MORE && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return status;
}

/** 将测试文件名附加到本机目录，在 Windows 扩展路径中保留原始名称
@param [in] directory 非空的 UTF8 目录名
@param [in] name 不含分隔符的末级名称
@return 带本机分隔符的 UTF8 路径
*/
static std::string TestChildPath(std::string directory, const std::string& name)
{
#ifdef _WIN32
    std::replace(directory.begin(), directory.end(), '/', '\\');
    const char separator = '\\';
    // 裸盘符相对于该盘当前目录，不能将 D: 改写为根目录 D:\。
    if (directory.size() == 2 && directory[1] == ':')
    {
        return directory + name;
    }
#else
    const char separator = '/';
#endif
    if (directory.back() != separator)
    {
        directory.push_back(separator);
    }
    return directory + name;
}

/** 生成本进程当前用例独占创建的临时文件路径
@return 完整路径，缺少可写目录配置时为空
*/
static std::string TestFilePath()
{
#ifdef _WIN32
    const wchar_t* directory = _wgetenv(L"NET_WORK_TEST_DIR");
    const std::string base = directory && *directory ? CStringManager::UnicodeToUtf8(directory) : ".";
#else
    const char* directory = std::getenv("NET_WORK_TEST_DIR");
#if defined(__ANDROID__) || defined(__APPLE__)
    const std::string defaultDirectory = CSystem::GetSystemTempPath();
#else
    const std::string defaultDirectory = ".";
#endif
    const std::string base = directory && *directory ? directory : defaultDirectory;
#endif
    if (base.empty())
    {
        return std::string();
    }
    return TestChildPath(base, "NetWorkTest-" + std::to_string(CSystem::SystemThreadId()) + "-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp");
}

#ifdef _WIN32
/** 为 Win32 独立检查构造扩展路径，已有扩展拼写保持原样
@param [in] path UTF8 文件路径，支持盘符、UNC 和相对路径
@return 可交给宽字符文件 API 的扩展路径，无法得到绝对路径时为空
*/
static std::string ExtendedTestPath(const std::string& path)
{
    if (path.compare(0, 4, "\\\\?\\") == 0)
    {
        return path;
    }
    std::string full = CSystem::canonicalPathUtf8(path, false, true);
    if (full.empty())
    {
        return full;
    }
    std::replace(full.begin(), full.end(), '/', '\\');
    return full.compare(0, 2, "\\\\") == 0 ? "\\\\?\\UNC\\" + full.substr(2) : "\\\\?\\" + full;
}

/** 从 Windows 目录项读取文件名，核对实际保留的大小写
@param [in] path 已存在文件的 UTF8 路径
@return 找到相同拼写且释放枚举句柄时为真
*/
static bool ExactFileName(const std::string& path)
{
    WIN32_FIND_DATAW item = {};
    const std::wstring wide = CStringManager::Utf8ToUnicode(ExtendedTestPath(path));
    const std::wstring leaf = wide.substr(wide.find_last_of(L"/\\") + 1);
    HANDLE found = FindFirstFileW(wide.c_str(), &item);
    if (found == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    return FindClose(found) && leaf == item.cFileName;
}
#endif

/** 停止文件队列，在限定时间内等到后台归还所有句柄，再释放后端
@param [in,out] io 已初始化的文件队列
@return 五秒内正常停止时为真
*/
static bool StopFileIo(NetFileIo& io)
{
    io.stop();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!io.done() && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::yield();
    }
    if (!io.done())
    {
        return false;
    }
    io.uninit();
    return true;
}

/** 验证写入路径的末级、真实父目录及按文件号发布，普通文件由本例清理
@param [in,out] io 已启动的原生文件后端
@param [in] base 本进程的独立路径前缀
@return 路径和文件系统状态符合预期时为0
*/
static int NativeWritablePaths(NetFileIo& io, const std::string& base)
{
    // 按 kind 提交文件及路径参数，在规定时间内观察并消费结果。
    const auto operation = [&](uint32_t kind, const std::string& path, const std::string& destination,
        uint64_t file, NetFileIoResult& result) -> bool {
        NetFileIoRequest req = {};
        req.operation = kind;
        req.path = path.c_str();
        req.destination = destination.c_str();
        req.file = file;
        return io.nextRequestId(req.id) == NI_OK && io.submit(req) == NI_OK && FileReply(io, result) == NI_READY &&
            result.id == req.id && io.consume(req.id) == NI_OK;
    };
    const std::string tail = base + ".tail";
    const char separators[] = {
#ifdef _WIN32
        '\\',
#endif
        '/'
    };
    const uint32_t kinds[] = {NET_FILE_IO_OPEN_NEW, NET_FILE_IO_OPEN_WRITE, NET_FILE_IO_OPEN_TEMPORARY};
    NetFileIoResult result = {};
    for (char separator : separators)
    {
        const std::string invalid = tail + separator;
        for (uint32_t kind : kinds)
        {
            CHECK_TEST(operation(kind, invalid, "", 0, result));
            const bool rejected = result.result == NI_INVALID_STATE && result.file == 0 && result.detail != 0;
            if (result.file)
            {
                CHECK_TEST(operation(NET_FILE_IO_CLOSE, "", "", result.file, result));
            }
            CHECK_TEST(rejected && CSystem::canonicalPathUtf8(tail).empty());
        }
    }
    const std::string destination = base + ".destination";
    CHECK_TEST(operation(NET_FILE_IO_OPEN_NEW, tail, "", 0, result) && result.result == NI_OK && result.file && result.length == 0);
    const uint64_t firstFile = result.file;
    const uint8_t sentinel[] = {0xa7, 0, 0x53};
    NetFileIoRequest write = {};
    write.operation = NET_FILE_IO_WRITE;
    write.file = firstFile;
    write.bytes = sentinel;
    write.size = sizeof(sentinel);
    CHECK_TEST(io.nextRequestId(write.id) == NI_OK && io.submit(write) == NI_OK && FileReply(io, result) == NI_READY &&
        result.id == write.id && result.result == NI_OK && result.length == sizeof(sentinel) && io.consume(write.id) == NI_OK);
    // 唯一句柄槽正被占用时，拒绝新建不能遗留文件；释放后可立即重试同一路径。
    const std::string retryPath = base + ".retry";
    CHECK_TEST(operation(NET_FILE_IO_OPEN_NEW, retryPath, "", 0, result) && result.result == NI_LIMIT_EXCEEDED &&
        result.file == 0 && CSystem::canonicalPathUtf8(retryPath).empty());
    CHECK_TEST(operation(NET_FILE_IO_CLOSE, "", "", firstFile, result) && result.result == NI_OK && CSystem::plainFileUtf8(tail));
    CHECK_TEST(operation(NET_FILE_IO_OPEN_NEW, retryPath, "", 0, result) && result.result == NI_OK &&
        result.file && result.length == 0);
    CHECK_TEST(operation(NET_FILE_IO_CLOSE, "", "", result.file, result) && result.result == NI_OK &&
        CSystem::plainFileUtf8(retryPath));
    CHECK_TEST(operation(NET_FILE_IO_OPEN_TEMPORARY, destination, "", 0, result) && result.result == NI_OK &&
        result.file && result.length == 0);
    CHECK_TEST(operation(NET_FILE_IO_CLOSE, "", "", result.file, result) && result.result == NI_OK &&
        CSystem::canonicalPathUtf8(destination).empty());
    CHECK_TEST(operation(NET_FILE_IO_OPEN_NEW, tail, "", 0, result) && result.result == NI_INVALID_STATE &&
        result.file == 0 && result.detail && CSystem::plainFileUtf8(tail));
    // 多读一个字节，同时检查拒绝重复创建后保留的长度和原文。
    intptr_t existing = CSystem::openFileHandle(tail.c_str(), NET_FILE_IO_OPEN_READ);
    CHECK_TEST(existing != -1);
    uint8_t bytes[sizeof(sentinel) + 1] = {};
    uint32_t count = 0;
    const bool read = CSystem::readFileHandle(existing, 0, bytes, sizeof(bytes), &count);
    CHECK_TEST(CSystem::closeFileHandle(&existing) && read && count == sizeof(sentinel) &&
        std::memcmp(bytes, sentinel, sizeof(sentinel)) == 0);
    for (char separator : separators)
    {
        CHECK_TEST(operation(NET_FILE_IO_OPEN_WRITE, tail + separator, "", 0, result));
        const bool rejected = result.result == NI_INVALID_STATE && result.file == 0 && result.detail != 0;
        if (result.file)
        {
            CHECK_TEST(operation(NET_FILE_IO_CLOSE, "", "", result.file, result));
        }
        CHECK_TEST(rejected && CSystem::plainFileUtf8(tail));
        CHECK_TEST(operation(NET_FILE_IO_OPEN_WRITE, tail, "", 0, result) && result.result == NI_OK);
        CHECK_TEST(operation(NET_FILE_IO_PUBLISH, tail + separator, destination, result.file, result) &&
            result.result == NI_INVALID_STATE && result.detail && CSystem::plainFileUtf8(tail) &&
            CSystem::canonicalPathUtf8(destination).empty());
        CHECK_TEST(operation(NET_FILE_IO_OPEN_WRITE, tail, "", 0, result) && result.result == NI_OK);
        CHECK_TEST(operation(NET_FILE_IO_PUBLISH, tail, destination + separator, result.file, result) &&
            result.result == NI_INVALID_STATE && result.detail && CSystem::plainFileUtf8(tail) &&
            CSystem::canonicalPathUtf8(destination).empty());
    }
#ifdef _WIN32
    const std::string extended = ExtendedTestPath(base);
    CHECK_TEST(!extended.empty());
    std::string share = "\\\\?\\UNC\\localhost\\IPC$";
    if (extended.size() >= 8 && extended[7] == '\\' && CStringManager::MakeUpper(extended.substr(4, 3)) == "UNC")
    {
        const size_t hostEnd = extended.find('\\', 8);
        CHECK_TEST(hostEnd != std::string::npos);
        const size_t shareEnd = extended.find('\\', hostEnd + 1);
        CHECK_TEST(shareEnd != std::string::npos);
        share = extended.substr(0, shareEnd);
        // 真实共享根的直接子项仅请求只读打开。独占创建和发布均使用本用例的私有目录。
        const std::string id = CSystem::uuid(0);
        CHECK_TEST(!id.empty());
        CHECK_TEST(operation(NET_FILE_IO_OPEN_READ, share + "\\NetWorkTest-" + id + ".", "", 0, result) &&
            result.result == NI_INVALID_STATE && result.file == 0 && result.detail == ERROR_FILE_NOT_FOUND);
    }
    CHECK_TEST(operation(NET_FILE_IO_OPEN_WRITE, share, "", 0, result) && result.result == NI_INVALID_STATE &&
        result.file == 0 && result.detail == ERROR_INVALID_NAME);
    const std::string missingParent = extended + ".missing-parent";
    CHECK_TEST(operation(NET_FILE_IO_OPEN_NEW, missingParent + "\\Name.", "", 0, result) &&
        result.result == NI_INVALID_STATE && result.file == 0 &&
        (result.detail == ERROR_FILE_NOT_FOUND || result.detail == ERROR_PATH_NOT_FOUND) && !ExactFileName(missingParent));
    const std::string shortFile = base + ".exact";
    const std::string dotted = extended + ".exact.";
    CHECK_TEST(operation(NET_FILE_IO_OPEN_NEW, shortFile, "", 0, result) && result.result == NI_OK && result.file != 0);
    CHECK_TEST(operation(NET_FILE_IO_CLOSE, "", "", result.file, result) && result.result == NI_OK && ExactFileName(shortFile));
    CHECK_TEST(operation(NET_FILE_IO_OPEN_NEW, extended + ".exact\\child", "", 0, result) &&
        result.result == NI_INVALID_STATE && result.file == 0 && result.detail == ERROR_DIRECTORY && CSystem::plainFileUtf8(shortFile));
    CHECK_TEST(operation(NET_FILE_IO_OPEN_NEW, dotted, "", 0, result) && result.result == NI_OK && result.file != 0 &&
        result.length == 0 && ExactFileName(dotted));
    const uint64_t dottedFile = result.file;
    CHECK_TEST(operation(NET_FILE_IO_PUBLISH, shortFile, destination, dottedFile, result) && result.result == NI_INVALID_STATE &&
        result.detail != 0 && ExactFileName(shortFile) && ExactFileName(dotted) && !CSystem::plainFileUtf8(destination));
    CHECK_TEST(operation(NET_FILE_IO_SIZE, "", "", dottedFile, result) && result.result == NI_NOT_FOUND);
    // 可用普通拼写访问同一文件时，以普通名打开、扩展名发布。长路径或字面尾点父目录可能只有扩展名有效。
    const std::string exactExtended = extended + ".exact";
    const std::string ordinary = CSystem::canonicalPathUtf8(exactExtended, true, true);
    CHECK_TEST(!ordinary.empty());
    const bool hasOrdinaryAlias = CStringManager::Utf8ToUnicode(ordinary).size() < MAX_PATH &&
        CSystem::canonicalPathUtf8(ordinary, true, true) == ordinary;
    const std::string& openName = hasOrdinaryAlias ? ordinary : shortFile;
    CHECK_TEST(!hasOrdinaryAlias || openName != exactExtended);
    CHECK_TEST(operation(NET_FILE_IO_OPEN_WRITE, openName, "", 0, result) && result.result == NI_OK);
    CHECK_TEST(operation(NET_FILE_IO_PUBLISH, exactExtended, destination, result.file, result) && result.result == NI_OK &&
        !ExactFileName(shortFile) && ExactFileName(dotted) && ExactFileName(destination));
    // 每一级均短于文件系统分量上限，总长超过传统 MAX_PATH。第一级末尾的点检验实际建目录的拼写。
    const std::string firstDirectory = extended + ".dirs.";
    const std::wstring wideDirectory = CStringManager::Utf8ToUnicode(firstDirectory);
    CHECK_TEST(!wideDirectory.empty());
    std::string directory = firstDirectory;
    // Windows 按 UTF-16 码元计算路径。新增分量只有 ASCII，每个字节正好增加一个码元。
    const std::string component = "\\" + std::string(48, 'd');
    for (size_t units = wideDirectory.size(); units < MAX_PATH + 40; units += component.size())
    {
        directory += component;
    }
    const std::string draft = directory + "\\draft.";
    const std::string published = directory + "\\installed.";
    CHECK_TEST(CStringManager::Utf8ToUnicode(draft).size() > MAX_PATH + 8);
    CHECK_TEST(operation(NET_FILE_IO_OPEN_TEMPORARY, draft, "", 0, result) && result.result == NI_OK && ExactFileName(draft));
    CHECK_TEST(ExactFileName(firstDirectory) && !ExactFileName(base + ".dirs"));
    CHECK_TEST(operation(NET_FILE_IO_CLOSE, "", "", result.file, result) && result.result == NI_OK && !ExactFileName(draft));
    CHECK_TEST(operation(NET_FILE_IO_OPEN_TEMPORARY, draft, "", 0, result) && result.result == NI_OK);
    CHECK_TEST(operation(NET_FILE_IO_PUBLISH, draft, published, result.file, result) && result.result == NI_OK &&
        !ExactFileName(draft) && ExactFileName(published));
    CHECK_TEST(operation(NET_FILE_IO_OPEN_WRITE, published, "", 0, result) && result.result == NI_OK);
    CHECK_TEST(operation(NET_FILE_IO_CLOSE, "", "", result.file, result) && result.result == NI_OK && ExactFileName(published));
#else
    const std::string root = base + ".tree";
    const std::string physical = root + "/physical";
    const std::string nested = physical + "/nested";
    const std::string link = root + "/alias";
    const std::string through = link + "/..";
    const std::string child = nested + "/child";
    const std::string draft = link + "/child/temporary";
    CHECK_TEST(CSystem::CreateDir(root));
    CHECK_TEST(CSystem::CreateDir(physical) && CSystem::CreateDir(nested) && ::symlink("physical/nested", link.c_str()) == 0);
    // 普通文件打开按内核跟随父目录别名；临时创建要求其直接父项及每次 mkdir 的直接父项为普通目录。
    CSystem::saveFile("alias", nested + "/existing");
    CHECK_TEST(operation(NET_FILE_IO_OPEN_WRITE, link + "/existing", "", 0, result) &&
        result.result == NI_OK && result.length == 5);
    CHECK_TEST(operation(NET_FILE_IO_CLOSE, "", "", result.file, result) && result.result == NI_OK);
    CHECK_TEST(operation(NET_FILE_IO_OPEN_TEMPORARY, link + "/direct", "", 0, result) &&
        result.result == NI_INVALID_STATE && result.detail == ENOTDIR && !result.file && !CSystem::DirOrFileExist(nested + "/direct"));
    CHECK_TEST(operation(NET_FILE_IO_OPEN_TEMPORARY, draft, "", 0, result) &&
        result.result == NI_INVALID_STATE && result.detail == ENOTDIR && !result.file && !CSystem::DirOrFileExist(child));
    // 同一请求的直接父项现为实际普通子目录；按物理源路径发布后设备号和 inode 保持一致。
    CHECK_TEST(CSystem::CreateDir(child));
    CHECK_TEST(operation(NET_FILE_IO_OPEN_TEMPORARY, draft, "", 0, result) && result.result == NI_OK);
    struct stat before = {}, after = {};
    CHECK_TEST(::stat((child + "/temporary").c_str(), &before) == 0);
    CHECK_TEST(operation(NET_FILE_IO_PUBLISH, child + "/temporary", link + "/child/installed", result.file, result) &&
        result.result == NI_OK && !CSystem::DirOrFileExist(child + "/temporary") &&
        ::stat((child + "/installed").c_str(), &after) == 0 && before.st_dev == after.st_dev && before.st_ino == after.st_ino);
    CHECK_TEST(operation(NET_FILE_IO_OPEN_TEMPORARY, draft, "", 0, result) && result.result == NI_OK);
    CHECK_TEST(operation(NET_FILE_IO_CLOSE, "", "", result.file, result) && result.result == NI_OK &&
        !CSystem::DirOrFileExist(child + "/temporary") && !CSystem::DirOrFileExist(root + "/child"));
    CHECK_TEST(operation(NET_FILE_IO_OPEN_NEW, through + "/item", "", 0, result) && result.result == NI_OK);
    CHECK_TEST(operation(NET_FILE_IO_CLOSE, "", "", result.file, result) && result.result == NI_OK);
    CHECK_TEST(CSystem::plainFileUtf8(physical + "/item") && !CSystem::plainFileUtf8(root + "/item"));
    CHECK_TEST(operation(NET_FILE_IO_OPEN_WRITE, through + "/item", "", 0, result) && result.result == NI_OK);
    CHECK_TEST(operation(NET_FILE_IO_PUBLISH, physical + "/item", through + "/published", result.file, result) &&
        result.result == NI_OK && CSystem::plainFileUtf8(physical + "/published") && !CSystem::plainFileUtf8(root + "/published"));
    CHECK_TEST(operation(NET_FILE_IO_OPEN_TEMPORARY, through + "/child/temporary", "", 0, result) && result.result == NI_OK);
    CHECK_TEST(CSystem::plainFileUtf8(physical + "/child/temporary") && !CSystem::DirOrFileExist(root + "/child"));
    CHECK_TEST(operation(NET_FILE_IO_CLOSE, "", "", result.file, result) && result.result == NI_OK &&
        !CSystem::plainFileUtf8(physical + "/child/temporary"));
#endif
    return 0;
}

/** 在本次测试独占的目录内验证原生后端的文件、线程和结果所有权
@param [in] basePath 本次用例的文件名前缀，保留调用者提供的本机路径拼写
@return 全部文件操作和断言通过时为零
*/
static int RunNativeFiles(const std::string& basePath)
{
    NetWorkFilePools pools;
    pools.m_queue.m_capacitySleepMs = 0;
    CHECK_TEST(NetWork::configureFilePools(pools) == NI_INVALID_ARGUMENT);
    pools.m_queue.m_capacitySleepMs = 1;
    pools.m_files.initialCapacity = 1;
    pools.m_files.maximumCapacity = 1;
    pools.m_idleWaitMs = 3;
    pools.m_maintenanceBudget = 2;
    pools.m_hashChunkBytes = 1;
    std::shared_ptr<CTaskThreadConfig> thread(new CTaskThreadConfig());
    thread->m_maximumTasks = 0;
    pools.m_thread = thread;
    CHECK_TEST(NetWork::configureFilePools(pools) == NI_OK);
    thread->m_maximumTasks = -1;
    CHECK_TEST(NetWork::configureNativeFileIo() == NI_OK);
    {
        NetFileIo denied;
        CHECK_TEST(denied.init() == NI_LIMIT_EXCEEDED);
    }
    CHECK_TEST(NetWork::configureFilePools(pools) == NI_OK);
    NetFileIo io;
    CHECK_TEST(io.init() == NI_OK && NetWork::configureFilePools(pools) == NI_INVALID_STATE);
    CHECK_TEST(NativeWritablePaths(io, basePath) == 0);
#ifdef _WIN32
    const std::string& path = basePath;
#else
    // POSIX 的反斜杠是文件名字符。不得把它之前的部分作为子目录创建。
    struct stat observed = {};
    CHECK_TEST(::lstat(basePath.c_str(), &observed) == -1 && errno == ENOENT);
    const std::string path = basePath + "\\MiXeD";
#endif
    CHECK_TEST(!path.empty());
    NetFileIoRequest req = {};
    req.operation = NET_FILE_IO_OPEN_TEMPORARY;
    req.path = path.c_str();
    NetFileIoResult result = {};
    CHECK_TEST(io.nextRequestId(req.id) == NI_OK && io.submit(req) == NI_OK);
    CHECK_TEST(FileReply(io, result) == NI_READY && result.id == req.id && result.result == NI_OK && result.file != 0);
    req.file = result.file;
    CHECK_TEST(io.consume(req.id) == NI_OK);
#ifdef _WIN32
    CHECK_TEST(ExactFileName(path));
#else
    CHECK_TEST(::lstat(path.c_str(), &observed) == 0 && S_ISREG(observed.st_mode));
    CHECK_TEST(::lstat(basePath.c_str(), &observed) == -1 && errno == ENOENT);
#endif
    uint8_t body[] = {0, 0x12, 0x80, 0xff};
    req.path = nullptr;
    req.operation = NET_FILE_IO_WRITE;
    req.size = sizeof(body);
    req.bytes = body;
    CHECK_TEST(io.nextRequestId(req.id) == NI_OK && io.submit(req) == NI_OK);
    body[1] = 0;
    CHECK_TEST(FileReply(io, result) == NI_READY && result.result == NI_OK && result.length == sizeof(body));
    CHECK_TEST(io.consume(req.id) == NI_OK);
    req.operation = NET_FILE_IO_READ;
    req.bytes = nullptr;
    CHECK_TEST(io.nextRequestId(req.id) == NI_OK && io.submit(req) == NI_OK);
    CHECK_TEST(FileReply(io, result) == NI_READY && result.result == NI_OK && result.size == sizeof(body) &&
        result.bytes && result.bytes[0] == 0 && result.bytes[1] == 0x12 && result.bytes[2] == 0x80 && result.bytes[3] == 0xff);
    CHECK_TEST(io.consume(req.id) == NI_OK);
    req.operation = NET_FILE_IO_HASH;
    req.size = 0;
    CHECK_TEST(io.nextRequestId(req.id) == NI_OK && io.submit(req) == NI_OK);
    const uint8_t digest[] = {0x68, 0xf9, 0x0b, 0xfe, 0x8d, 0x8a, 0xc6, 0x2b, 0x4c, 0x42, 0x1d, 0x9e, 0xf1, 0x00, 0xe7, 0xf9, 0xd4, 0xe2, 0xc2, 0x60, 0xb1, 0x59, 0x9b, 0x37, 0xe3, 0x0c, 0x09, 0x4a, 0x12, 0x22, 0xe2, 0x9b};
    CHECK_TEST(FileReply(io, result) == NI_READY && result.result == NI_OK && result.length == sizeof(body) &&
        result.size == sizeof(digest) && result.bytes && std::memcmp(result.bytes, digest, sizeof(digest)) == 0);
    CHECK_TEST(io.consume(req.id) == NI_OK);
    req.operation = NET_FILE_IO_CLOSE;
    req.size = 0;
    CHECK_TEST(io.nextRequestId(req.id) == NI_OK && io.submit(req) == NI_OK);
    CHECK_TEST(FileReply(io, result) == NI_READY && result.result == NI_OK && io.consume(req.id) == NI_OK);
    CHECK_TEST(CSystem::canonicalPathUtf8(path).empty());
    const std::string destination = path + ".Published";
    req = NetFileIoRequest();
    req.operation = NET_FILE_IO_PUBLISH;
    req.path = path.c_str();
    req.destination = destination.c_str();
    CHECK_TEST(io.nextRequestId(req.id) == NI_OK && io.submit(req) == NI_OK);
#ifdef _WIN32
    const uint32_t missingError = ERROR_FILE_NOT_FOUND;
#else
    const uint32_t missingError = ENOENT;
#endif
    CHECK_TEST(FileReply(io, result) == NI_READY && result.result == NI_INVALID_STATE &&
        result.detail == missingError && io.consume(req.id) == NI_OK);
    req.destination = nullptr;
    req.operation = NET_FILE_IO_OPEN_NEW;
    CHECK_TEST(io.nextRequestId(req.id) == NI_OK && io.submit(req) == NI_OK);
    CHECK_TEST(FileReply(io, result) == NI_READY && result.result == NI_OK && result.file);
#ifdef _WIN32
    CHECK_TEST(ExactFileName(path));
#endif
    req.file = result.file;
    CHECK_TEST(io.consume(req.id) == NI_OK);
    req.path = nullptr;
    req.operation = NET_FILE_IO_CLOSE;
    CHECK_TEST(io.nextRequestId(req.id) == NI_OK && io.submit(req) == NI_OK);
    CHECK_TEST(FileReply(io, result) == NI_READY && result.result == NI_OK && io.consume(req.id) == NI_OK);
    req.file = 0;
    const std::string child = TestChildPath(path, "child");
    req.operation = NET_FILE_IO_OPEN_TEMPORARY;
    req.path = child.c_str();
    CHECK_TEST(io.nextRequestId(req.id) == NI_OK && io.submit(req) == NI_OK);
#ifdef _WIN32
    const uint32_t wrongParent = ERROR_DIRECTORY;
#else
    const uint32_t wrongParent = ENOTDIR;
#endif
    CHECK_TEST(FileReply(io, result) == NI_READY && result.result == NI_INVALID_STATE &&
        result.detail == wrongParent && result.file == 0 && io.consume(req.id) == NI_OK);
    req.path = path.c_str();
    req.operation = NET_FILE_IO_OPEN_WRITE;
    CHECK_TEST(io.nextRequestId(req.id) == NI_OK && io.submit(req) == NI_OK);
    CHECK_TEST(FileReply(io, result) == NI_READY && result.result == NI_OK && result.file);
    req.file = result.file;
    CHECK_TEST(io.consume(req.id) == NI_OK);
    req.path = nullptr;
    req.operation = NET_FILE_IO_WRITE;
    req.bytes = body;
    req.size = sizeof(body);
    CHECK_TEST(io.nextRequestId(req.id) == NI_OK && io.submit(req) == NI_OK);
    CHECK_TEST(FileReply(io, result) == NI_READY && result.result == NI_OK &&
        result.length == sizeof(body) && io.consume(req.id) == NI_OK);
    req.operation = NET_FILE_IO_PUBLISH;
    req.bytes = nullptr;
    req.size = 0;
    req.path = path.c_str();
#ifdef _WIN32
    // 普通 Windows 目录中同一文件可用不同大小写指定，敏感目录则按实际拼写发布。
    const std::string alternate = path.substr(0, path.size() - 3) + "TMP";
    if (CSystem::plainFileUtf8(alternate))
    {
        req.path = alternate.c_str();
    }
#endif
    req.destination = destination.c_str();
    CHECK_TEST(io.nextRequestId(req.id) == NI_OK && io.submit(req) == NI_OK);
    CHECK_TEST(FileReply(io, result) == NI_READY && result.result == NI_OK);
#ifdef _WIN32
    CHECK_TEST(ExactFileName(destination));
#endif
    CHECK_TEST(result.detail == 0 && io.consume(req.id) == NI_OK && CSystem::canonicalPathUtf8(path).empty());
    req = NetFileIoRequest();
    req.operation = NET_FILE_IO_OPEN_TEMPORARY;
    req.path = path.c_str();
    CHECK_TEST(io.nextRequestId(req.id) == NI_OK && io.submit(req) == NI_OK);
    CHECK_TEST(FileReply(io, result) == NI_READY && result.result == NI_OK && result.file);
    req.file = result.file;
    CHECK_TEST(io.consume(req.id) == NI_OK);
#ifdef _WIN32
    const std::wstring protectedPath = CStringManager::Utf8ToUnicode(path);
    CHECK_TEST(SetFileAttributesW(protectedPath.c_str(), FILE_ATTRIBUTE_READONLY));
    const uint32_t removeError = ERROR_ACCESS_DENIED;
#else
    CHECK_TEST(CSystem::deleteFile(path.c_str()));
    const uint32_t removeError = ENOENT;
#endif
    req.operation = NET_FILE_IO_CLOSE;
    req.path = nullptr;
    CHECK_TEST(io.nextRequestId(req.id) == NI_OK && io.submit(req) == NI_OK);
    CHECK_TEST(FileReply(io, result) == NI_READY && result.result == NI_INVALID_STATE &&
        result.detail == removeError && io.consume(req.id) == NI_OK);
    CHECK_TEST(StopFileIo(io));
    intptr_t published = CSystem::openFileHandle(destination.c_str(), NET_FILE_IO_OPEN_READ);
    CHECK_TEST(published != -1);
    uint8_t data[sizeof(body) + 1] = {};
    uint32_t received = 0;
    const bool read = CSystem::readFileHandle(published, 0, data, sizeof(data), &received);
    CHECK_TEST(CSystem::closeFileHandle(&published) && read && received == sizeof(body) && std::memcmp(data, body, sizeof(body)) == 0);
    CHECK_TEST(NetWork::configureFilePools(NetWorkFilePools()) == NI_OK);
    return 0;
}

#ifdef _WIN32
/** 移除此用例独占目录的内容，扩展路径保留尾点和长文件名，重解析点只移除目录项
@param [in] path 独占建成的目录或在其中枚举到的子项的绝对宽字符路径
@return 全部子项及 path 自身均已移除时为真
*/
static bool RemoveNativeFileFixture(const std::wstring& path)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        return false;
    }
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY))
    {
        // 删除失败用例会留下只读标志。关闭文件后才清除该标志；链接自身不需要更改目标属性。
        if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT) && (attributes & FILE_ATTRIBUTE_READONLY) &&
            !SetFileAttributesW(path.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY))
        {
            return false;
        }
        return DeleteFileW(path.c_str()) != FALSE;
    }
    if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT))
    {
        WIN32_FIND_DATAW item = {};
        const HANDLE found = FindFirstFileW((path + L"\\*").c_str(), &item);
        if (found == INVALID_HANDLE_VALUE)
        {
            if (GetLastError() != ERROR_FILE_NOT_FOUND)
            {
                return false;
            }
        }
        else
        {
            std::unique_ptr<void, decltype(&FindClose)> search(found, &FindClose);
            bool removed = true;
            do
            {
                if (std::wcscmp(item.cFileName, L".") != 0 && std::wcscmp(item.cFileName, L"..") != 0)
                {
                    if (!RemoveNativeFileFixture(path + L"\\" + item.cFileName))
                    {
                        removed = false;
                    }
                }
            } while (FindNextFileW(found, &item));
            if (GetLastError() != ERROR_NO_MORE_FILES || !removed)
            {
                return false;
            }
        }
    }
    return RemoveDirectoryW(path.c_str()) != FALSE;
}
#else
/** 按本机字节路径移除此用例独占目录的内容，符号链接只移除链接自身
@param [in] path 独占建成的目录或在其中枚举到的子项
@return 全部子项及 path 自身均已移除时为真
*/
static bool RemoveNativeFileFixture(const std::string& path)
{
    struct stat item = {};
    if (::lstat(path.c_str(), &item) != 0)
    {
        return false;
    }
    if (!S_ISDIR(item.st_mode))
    {
        return ::unlink(path.c_str()) == 0;
    }
    {
        std::unique_ptr<DIR, decltype(&::closedir)> directory(::opendir(path.c_str()), &::closedir);
        if (!directory)
        {
            return false;
        }
        bool removed = true;
        for (;;)
        {
            errno = 0;
            const dirent* entry = ::readdir(directory.get());
            if (!entry)
            {
                if (errno != 0 || !removed)
                {
                    return false;
                }
                break;
            }
            if (std::strcmp(entry->d_name, ".") != 0 && std::strcmp(entry->d_name, "..") != 0)
            {
                if (!RemoveNativeFileFixture(TestChildPath(path, entry->d_name)))
                {
                    removed = false;
                }
            }
        }
    }
    return ::rmdir(path.c_str()) == 0;
}
#endif

/** 独占建目录后运行文件场景，在文件后端和所有借用者退出后检查清理结果
@param [in] run 使用独占目录中的文件路径执行一个原生文件用例
@return 场景断言或资源清理失败时为非零
*/
static int RunFileFixture(int (*run)(const std::string&))
{
    const std::string directory = TestFilePath();
    CHECK_TEST(!directory.empty());
#ifdef _WIN32
    const std::string extended = ExtendedTestPath(directory);
    const std::wstring owned = CStringManager::Utf8ToUnicode(extended);
    const std::wstring supplied = CStringManager::Utf8ToUnicode(directory);
    CHECK_TEST(!owned.empty() && !supplied.empty());
    // 短路径保留调用者的拼写。给最长的普通文件名、尾分隔符和终止符预留空间。
    const size_t longestSuffix = sizeof("\\FiLe.tmp.destination\\");
    const bool useExtended = (std::max)(owned.size(), supplied.size()) + longestSuffix >= MAX_PATH;
    const std::string basePath = TestChildPath(useExtended ? extended : directory, "FiLe.tmp");
    CHECK_TEST(CreateDirectoryW(owned.c_str(), nullptr) != FALSE);
#else
    const std::string& owned = directory;
    const std::string basePath = TestChildPath(directory, "FiLe.tmp");
    CHECK_TEST(::mkdir(owned.c_str(), 0700) == 0);
#endif
    int result = 1;
    try
    {
        result = run(basePath);
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "native file case exception: %s\n", error.what());
    }
    catch (...)
    {
        std::fprintf(stderr, "unknown native file case exception\n");
    }
    // 只有独占创建成功才会到达这里。此时文件执行者已退出，排队的创建也已收敛。
    if (!RemoveNativeFileFixture(owned))
    {
        std::fprintf(stderr, "could not clean native file fixture: %s\n", directory.c_str());
        return 1;
    }
    return result;
}

/** 在独占目录中验证原生文件请求、发布及关闭
@return 文件结果和目录清理均符合预期时为零
*/
static int NativeFiles()
{
    return RunFileFixture(RunNativeFiles);
}

#ifdef _WIN32
/** 把绑定宿主完成端口的异步磁盘句柄交给后端，核对偏移、文件尾与完成通知的归属
@param [in,out] io 已启动并排空上一条回复的文件后端
@param [in] path 内容为 e1 00 35 的本次用例文件
@return 后端从副本读取正确且宿主未收到后台读操作的通知时为零
*/
static int ReadOverlappedFile(NetFileIo& io, const std::string& path)
{
    const std::wstring wide = CStringManager::Utf8ToUnicode(ExtendedTestPath(path));
    const HANDLE native = CreateFileW(wide.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    CHECK_TEST(native != INVALID_HANDLE_VALUE);
    std::unique_ptr<void, decltype(&CloseHandle)> original(native, &CloseHandle);
    std::unique_ptr<void, decltype(&CloseHandle)> port(CreateIoCompletionPort(native, nullptr, 1, 1), &CloseHandle);
    CHECK_TEST(port.get() != nullptr);
    NetFileIoRequest request = {};
    request.operation = NET_FILE_IO_DUPLICATE_READ;
    request.descriptor = reinterpret_cast<intptr_t>(native);
    CHECK_TEST(io.nextRequestId(request.id) == NI_OK && io.submit(request) == NI_OK);
    original.reset();
    NetFileIoResult reply = {};
    CHECK_TEST(FileReply(io, reply) == NI_READY && reply.id == request.id && reply.result == NI_OK &&
        reply.file != 0 && reply.length == 3);
    const uint64_t file = reply.file;
    CHECK_TEST(io.consume(request.id) == NI_OK);
    request = NetFileIoRequest();
    request.operation = NET_FILE_IO_READ;
    request.file = file;
    request.offset = 1;
    request.size = 4;
    CHECK_TEST(io.nextRequestId(request.id) == NI_OK && io.submit(request) == NI_OK);
    CHECK_TEST(FileReply(io, reply) == NI_READY && reply.id == request.id && reply.result == NI_OK &&
        reply.detail == 0 && reply.length == 2 && reply.size == 2 && reply.bytes &&
        reply.bytes[0] == 0 && reply.bytes[1] == 0x35 && io.consume(request.id) == NI_OK);
    request.offset = 3;
    CHECK_TEST(io.nextRequestId(request.id) == NI_OK && io.submit(request) == NI_OK);
    CHECK_TEST(FileReply(io, reply) == NI_READY && reply.id == request.id && reply.result == NI_OK &&
        reply.detail == 0 && reply.length == 0 && reply.size == 0 && io.consume(request.id) == NI_OK);
    request.operation = NET_FILE_IO_CLOSE;
    request.offset = 0;
    request.size = 0;
    CHECK_TEST(io.nextRequestId(request.id) == NI_OK && io.submit(request) == NI_OK);
    CHECK_TEST(FileReply(io, reply) == NI_READY && reply.id == request.id && reply.result == NI_OK && io.consume(request.id) == NI_OK);
    DWORD transferred = 0;
    ULONG_PTR key = 0;
    OVERLAPPED* completion = nullptr;
    CHECK_TEST(!GetQueuedCompletionStatus(port.get(), &transferred, &key, &completion, 0) &&
        GetLastError() == WAIT_TIMEOUT && !completion);
    return 0;
}
#endif

/** 让文件执行者在取得句柄槽之前等待宿主关闭原件，核对独立副本和结果持有的请求配额
@param [in] path 独占目录内尚未创建的源文件
@return 所有权、字节内容和配额均符合预期时为零
*/
static int RunFileDescriptorLifetime(const std::string& path)
{
    const auto released = std::make_shared<std::atomic<bool>>(false);
    NetWorkFilePools pools;
    pools.m_entries.initialCapacity = pools.m_entries.maximumCapacity = 1;
    pools.m_files.initialCapacity = 0;
    pools.m_files.maximumCapacity = 1;
    // 仅在原件关闭后授予一个文件槽，超时返回零让测试失败。
    pools.m_files.growPolicy = [released](const LockFreeHashMapGrowContext& context) -> size_t {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!released->load() && std::chrono::steady_clock::now() < end)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return released->load() ? 1 : 0;
    };
    CHECK_TEST(NetWork::configureFilePools(pools) == NI_OK && NetWork::configureNativeFileIo() == NI_OK);
    const std::string destination = path + ".published";
    CHECK_TEST(CSystem::canonicalPathUtf8(destination).empty());
    intptr_t original = CSystem::openFileHandle(path.c_str(), NET_FILE_IO_OPEN_NEW);
    CHECK_TEST(original != -1);
    // 提早返回时也要先释放宿主句柄，退出测试函数后由独占目录统一回收文件。
    const auto cleanup = [](intptr_t* native) {
        CSystem::closeFileHandle(native);
    };
    std::unique_ptr<intptr_t, decltype(cleanup)> fixture(&original, cleanup);
    const uint8_t expected[] = {0xe1, 0, 0x35};
    CHECK_TEST(CSystem::writeFileHandle(original, 0, expected, sizeof(expected)));
    NetFileIo io;
    // 若提早退出，先关闭宿主原件并放行增长策略，之后文件执行者析构才可回收任务。
    const auto unblock = [released](intptr_t* native) {
        CSystem::closeFileHandle(native);
        released->store(true);
    };
    std::unique_ptr<intptr_t, decltype(unblock)> pending(&original, unblock);
    CHECK_TEST(io.init() == NI_OK);
    NetFileIoRequest request = {};
    request.operation = NET_FILE_IO_DUPLICATE_READ;
    request.descriptor = original;
    CHECK_TEST(io.nextRequestId(request.id) == NI_OK);
    const uint64_t invalidId = request.id;
    request.size = 65537;
    CHECK_TEST(io.submit(request) == NI_INVALID_ARGUMENT);
    request.size = 0;
    CHECK_TEST(io.submit(request) == NI_INVALID_ARGUMENT);
    CHECK_TEST(io.nextRequestId(request.id) == NI_OK && request.id > invalidId && io.submit(request) == NI_OK);
    const bool closed = CSystem::closeFileHandle(&original);
    released->store(true);
    NetFileIoResult reply = {};
    CHECK_TEST(closed && FileReply(io, reply) == NI_READY && reply.result == NI_OK &&
        reply.file != 0 && reply.length == sizeof(expected));
    const uint64_t first = request.id;
    request.file = reply.file;
    request.operation = NET_FILE_IO_READ;
    request.size = sizeof(expected);
    CHECK_TEST(io.nextRequestId(request.id) == NI_OK && io.submit(request) == NI_LIMIT_EXCEEDED);
    CHECK_TEST(io.consume(first) == NI_OK && io.submit(request) == NI_INVALID_ARGUMENT);
    CHECK_TEST(io.nextRequestId(request.id) == NI_OK && io.submit(request) == NI_OK);
    CHECK_TEST(FileReply(io, reply) == NI_READY && reply.result == NI_OK && reply.bytes &&
        reply.size == sizeof(expected) && std::memcmp(reply.bytes, expected, sizeof(expected)) == 0);
    CHECK_TEST(io.consume(request.id) == NI_OK);
    request.operation = NET_FILE_IO_WRITE;
    const uint8_t replacement[] = {1, 2, 3};
    request.bytes = replacement;
#ifdef _WIN32
    const uint32_t denied = ERROR_ACCESS_DENIED;
    const uint32_t invalidDescriptor = ERROR_INVALID_PARAMETER;
#else
    const uint32_t denied = EACCES;
    const uint32_t invalidDescriptor = EINVAL;
#endif
    CHECK_TEST(io.nextRequestId(request.id) == NI_OK && io.submit(request) == NI_OK);
    CHECK_TEST(FileReply(io, reply) == NI_READY && reply.id == request.id && reply.result == NI_INVALID_STATE && reply.detail == denied &&
        reply.length == 0 && io.consume(request.id) == NI_OK);
    request.bytes = nullptr;
    request.size = 0;
    request.operation = NET_FILE_IO_PUBLISH;
    request.path = path.c_str();
    request.destination = destination.c_str();
    CHECK_TEST(io.nextRequestId(request.id) == NI_OK && io.submit(request) == NI_OK);
    CHECK_TEST(FileReply(io, reply) == NI_READY && reply.id == request.id && reply.result == NI_INVALID_STATE && reply.detail == denied &&
        io.consume(request.id) == NI_OK && CSystem::canonicalPathUtf8(destination).empty());
    intptr_t preserved = CSystem::openFileHandle(path.c_str(), NET_FILE_IO_OPEN_READ);
    CHECK_TEST(preserved != -1);
    uint8_t observed[sizeof(expected) + 1] = {};
    uint32_t received = 0;
    const bool read = CSystem::readFileHandle(preserved, 0, observed, sizeof(observed), &received);
    CHECK_TEST(CSystem::closeFileHandle(&preserved) && read && received == sizeof(expected) &&
        std::memcmp(observed, expected, sizeof(expected)) == 0);
    request.operation = NET_FILE_IO_SIZE;
    request.path = request.destination = nullptr;
    CHECK_TEST(io.nextRequestId(request.id) == NI_OK && io.submit(request) == NI_OK);
    CHECK_TEST(FileReply(io, reply) == NI_READY && reply.result == NI_NOT_FOUND && io.consume(request.id) == NI_OK);
    request.operation = NET_FILE_IO_DUPLICATE_READ;
    request.file = 0;
    request.descriptor = -1;
    CHECK_TEST(io.nextRequestId(request.id) == NI_OK && io.submit(request) == NI_OK);
    CHECK_TEST(FileReply(io, reply) == NI_READY && reply.id == request.id && reply.result == NI_INVALID_STATE &&
        reply.detail == invalidDescriptor && !reply.file);
    CHECK_TEST(io.consume(request.id) == NI_OK);
#ifdef _WIN32
    CHECK_TEST(ReadOverlappedFile(io, path) == 0);
#endif
    CHECK_TEST(StopFileIo(io) && NetWork::configureFilePools(NetWorkFilePools()) == NI_OK);
    return 0;
}

/** 在独占目录中运行宿主文件句柄交接场景
@return 副本、权限、文件内容和目录清理均符合预期时为零
*/
static int FileDescriptorLifetime()
{
    return RunFileFixture(RunFileDescriptorLifetime);
}
#endif

void NetWorkTestObserver::onConnected(uint64_t peer)
{
    m_connectedIds.push_back(peer);
    m_events += peer == 7 ? "C" : (peer == 8 ? "B" : "?");
}

void NetWorkTestObserver::onData(uint64_t peer, const uint8_t* bytes, uint32_t size)
{
    uint8_t expectedTag = 0;
    if (!m_expectedTags.empty())
    {
        expectedTag = m_expectedTags.front();
        m_expectedTags.pop_front();
    }
    m_events += peer == 7 && size == 2 && bytes && bytes[0] == 0xe1 && bytes[1] == expectedTag ? "D" : "?";
}

void NetWorkTestObserver::onWritable(uint64_t peer)
{
    m_events += peer == 7 ? "W" : "?";
}

void NetWorkTestObserver::onClosed(uint64_t peer, int32_t reason, int32_t detail)
{
    m_events += peer == 7 ? "X" : (peer == 8 ? "Y" : "?");
    m_closedIds.push_back(peer);
    m_closeReasons.push_back(reason);
    m_closeDetails.push_back(detail);
}

/** 让暂停的连接占住唯一的等待资源，核对另一连接的关闭诊断和复用
@param [in,out] host 已登记的字节宿主，回调只在当前套接字存活期间使用
@param [in] pools 将正文池、输入记录池或跨线程队列之一限制为单个可用项的配置
@return 失败连接恰好关闭一次、存活连接和新实例均能收到原始正文时为零
*/
static int HostInputCapacity(NetWorkTestHost& host, const NetWorkHostPools& pools)
{
    CHECK_TEST(NetWork::configureHostPools(pools) == NI_OK);
    const int before = host.m_destroyed;
    NetWorkTestObserver observed;
    NetHostSocket listener;
    CHECK_TEST(listener.listen("127.0.0.1", 32001, &observed, 2) == NI_OK);
    host.m_peers = 2;
    host.m_connected(host.m_observer, 7);
    host.m_connected(host.m_observer, 8);
    for (int i = 0; i < 8 && observed.m_events.size() < 2; ++i)
    {
        listener.poll();
    }
    CHECK_TEST(observed.m_events == "CB" || observed.m_events == "BC");
    const std::string connected = observed.m_events;
    const uint8_t payload[] = {0xe1, 0};
    host.m_data(host.m_observer, 7, payload, sizeof(payload));
    host.m_data(host.m_observer, 8, payload, sizeof(payload));
    for (int i = 0; i < 8 && observed.m_closeReasons.empty(); ++i)
    {
        listener.poll();
    }
    // v1 宿主只传递一个原始原因。NetHostSocket 将非零原因作为 detail 上报。
    CHECK_TEST(observed.m_events == connected + "Y" && observed.m_closeReasons.size() == 1 &&
        observed.m_closeReasons[0] == NI_INVALID_STATE && observed.m_closeDetails[0] == NI_LIMIT_EXCEEDED);
    host.m_closed(host.m_observer, 8, NI_CANCELLED);
    CHECK_TEST(listener.pauseRead(7, false) == NI_OK);
    for (int i = 0; i < 8; ++i)
    {
        listener.poll();
    }
    CHECK_TEST(observed.m_events == connected + "YD" && observed.m_closeReasons.size() == 1);
    std::string delivered = observed.m_events;
    if (pools.m_incoming.maximumCapacity == 2)
    {
        // 第一条进入暂停连接的邮箱后队列重新空闲，第二条须能使用先前拒绝时退回的记录槽。
        observed.m_expectedTags.push_back(0x31);
        observed.m_expectedTags.push_back(0x72);
        uint8_t tagged[] = {0xe1, 0x31};
        host.m_data(host.m_observer, 7, tagged, sizeof(tagged));
        listener.poll();
        tagged[1] = 0x72;
        host.m_data(host.m_observer, 7, tagged, sizeof(tagged));
        tagged[1] = 0;
        for (unsigned int i = 0; i < 2; ++i)
        {
            CHECK_TEST(listener.pauseRead(7, false) == NI_OK);
            delivered += 'D';
            for (int poll = 0; poll < 8 && observed.m_events.size() < delivered.size(); ++poll)
            {
                listener.poll();
            }
            CHECK_TEST(observed.m_events == delivered);
        }
        CHECK_TEST(observed.m_expectedTags.empty());
    }
    listener.close(7, NI_CANCELLED);
    for (int i = 0; i < 8; ++i)
    {
        listener.poll();
    }
    listener.shutdown();
    CHECK_TEST(listener.uninit() == NI_OK && host.m_destroyed == before + 1 &&
        observed.m_events == delivered + "X" && observed.m_closeReasons.size() == 2 &&
        observed.m_closeReasons[1] == NI_CANCELLED && observed.m_closeDetails[1] == 0);
    // 同一额度的新实例重新接受连接和一段正文，关闭后不能残留旧故障。
    NetWorkTestObserver recovered;
    NetHostSocket next;
    uint64_t peer = 0;
    CHECK_TEST(next.connect("127.0.0.1", 32000, &recovered, peer) == NI_OK && peer == 7);
    for (int i = 0; i < 8 && recovered.m_events.empty(); ++i)
    {
        next.poll();
    }
    CHECK_TEST(recovered.m_events == "C" && next.pauseRead(peer, false) == NI_OK);
    host.m_data(host.m_observer, peer, payload, sizeof(payload));
    for (int i = 0; i < 8 && recovered.m_events.size() < 2; ++i)
    {
        next.poll();
    }
    CHECK_TEST(recovered.m_events == "CD");
    next.close(peer, NI_CANCELLED);
    for (int i = 0; i < 8; ++i)
    {
        next.poll();
    }
    next.shutdown();
    CHECK_TEST(next.uninit() == NI_OK && host.m_destroyed == before + 2 && recovered.m_events == "CDX" &&
        recovered.m_closeReasons.size() == 1 && recovered.m_closeReasons[0] == NI_CANCELLED && recovered.m_closeDetails[0] == 0);
    return 0;
}

#ifndef __EMSCRIPTEN__
/** 原始拨号已返回，首次登记连接时让宿主线程在 connected 前报告失败。
@param [in,out] host 已登记的原始宿主，本次拨号不发送成功通知
@return 连接只收到一次包含原始诊断的关闭通知，并能销毁时为零
*/
static int HostDialEarlyClose(NetWorkTestHost& host)
{
    const auto phase = std::make_shared<std::atomic<int>>(0);
    NetWorkHostPools pools;
    pools.m_mail.initialCapacity = 0;
    pools.m_mail.growFreeThreshold = 0;
    // 新的池块已发布，owner 尚未把连接插入索引。此时宿主线程可使用同一池的空闲槽。
    pools.m_mail.setGrowthObserver([phase](size_t, uint64_t) {
        int idle = 0;
        if (phase->compare_exchange_strong(idle, 1) && !WaitForTicketState([&]() { return phase->load() == 2; }))
        {
            phase->store(-1);
        }
    });
    CHECK_TEST(NetWork::configureHostPools(pools) == NI_OK);
    NetWorkTestObserver observed;
    NetHostSocket socket;
    host.m_deferConnected = true;
    const int before = host.m_destroyed;
    auto producer = std::async(std::launch::async, [&]() {
        if (!WaitForTicketState([&]() { return phase->load() == 1; }))
        {
            return false;
        }
        host.m_closed(host.m_observer, 7, 91);
        int running = 1;
        return phase->compare_exchange_strong(running, 2);
    });
    uint64_t peer = 0;
    const int32_t dialed = socket.connect("127.0.0.1", 32000, &observed, peer);
    CHECK_TEST(producer.get() && dialed == NI_OK && peer == 7);
    for (unsigned turn = 0; turn < 8; ++turn)
    {
        socket.poll();
    }
    const bool closed = observed.m_events == "X" && observed.m_closedIds.size() == 1 &&
        observed.m_closedIds[0] == peer && observed.m_closeReasons.size() == 1 && observed.m_closeDetails.size() == 1 &&
        observed.m_closeReasons[0] == NI_INVALID_STATE && observed.m_closeDetails[0] == 91;
    socket.shutdown();
    CHECK_TEST(socket.uninit() == NI_OK && host.m_destroyed == before + 1 && closed && observed.m_events == "X");
    return 0;
}

/** 在一次正文消费期间，让独立宿主线程依次登记两个连接并提交后一连接的首段正文。
@param [in,out] host 已登记的字节宿主，只读回调入口由生产者使用
@return 连接按分配顺序通告、正文准确且三条连接均正常收尾时为零
*/
static int HostConcurrentConnections(NetWorkTestHost& host)
{
    const auto phase = std::make_shared<std::atomic<int>>(0);
    NetWorkHostPools pools;
    pools.m_deliveryBudget = 1;
    pools.m_incoming.m_maintenanceInterval = 1;
    // 在已有正文出队的维护回调中放行生产者。超时标为失败，两个线程都可退出。
    pools.m_incoming.m_shrink = [phase](const LockFreeQueueShrinkContext&) -> LockFreeQueueShrinkDecision {
        int armed = 1;
        if (phase->compare_exchange_strong(armed, 2) && !WaitForTicketState([&]() { return phase->load() == 3; }))
        {
            phase->store(-1);
        }
        return LockFreeQueueShrinkDecision();
    };
    CHECK_TEST(NetWork::configureHostPools(pools) == NI_OK);
    NetWorkTestObserver observed;
    NetHostSocket listener;
    CHECK_TEST(listener.listen("127.0.0.1", 32001, &observed, 3) == NI_OK);
    host.m_peers = 3;
    host.m_connected(host.m_observer, 5);
    listener.poll();
    CHECK_TEST(observed.m_connectedIds.size() == 1 && observed.m_connectedIds[0] == 5);
    const uint8_t bytes[] = {0xe1, 0};
    auto producer = std::async(std::launch::async, [&]() {
        if (!WaitForTicketState([&]() { return phase->load() == 2; }))
        {
            return false;
        }
        host.m_connected(host.m_observer, 6);
        host.m_connected(host.m_observer, 7);
        host.m_data(host.m_observer, 7, bytes, sizeof(bytes));
        int publishing = 2;
        return phase->compare_exchange_strong(publishing, 3);
    });
    host.m_data(host.m_observer, 5, bytes, sizeof(bytes));
    phase->store(1);
    listener.poll();
    CHECK_TEST(producer.get() && phase->load() == 3);
    for (unsigned turn = 0; turn < 8 && observed.m_connectedIds.size() < 3; ++turn)
    {
        listener.poll();
    }
    CHECK_TEST(observed.m_connectedIds.size() == 3 && observed.m_connectedIds[1] == 6 &&
        observed.m_connectedIds[2] == 7 && observed.m_closeReasons.empty());
    CHECK_TEST(listener.pauseRead(7, false) == NI_OK);
    listener.poll();
    CHECK_TEST(observed.m_events.size() == 4 && observed.m_events.back() == 'D');
    for (uint64_t peer = 5; peer <= 7; ++peer)
    {
        listener.close(peer, NI_CANCELLED);
    }
    for (unsigned turn = 0; turn < 8 && observed.m_closeReasons.size() < 3; ++turn)
    {
        listener.poll();
    }
    CHECK_TEST(observed.m_closeReasons == std::vector<int32_t>(3, NI_CANCELLED) &&
        observed.m_closeDetails == std::vector<int32_t>(3, 0));
    std::sort(observed.m_closedIds.begin(), observed.m_closedIds.end());
    CHECK_TEST(observed.m_closedIds.size() == 3 && observed.m_closedIds[0] == 5 &&
        observed.m_closedIds[1] == 6 && observed.m_closedIds[2] == 7);
    listener.shutdown();
    return listener.uninit() == NI_OK ? 0 : 1;
}
#endif

void NetWorkTestStreamObserver::onData(uint64_t peer, const uint8_t* bytes, uint32_t size)
{
    m_events += peer == 7 ? 'D' : '?';
    m_sizes.push_back(size);
    m_bytes.insert(m_bytes.end(), bytes, bytes + size);
}

/** 以一次提供方读取和紧随的远端关闭检查分段边界、暂停恢复、正文所有权及单次终态
@param [in,out] host 已登记的大读块宿主，只在当前套接字有效期间发起回调
@return 32769字节按原序交付，第一字节越上限时报告连接错误，则返回零
*/
static int HostStreamRead(NetWorkTestHost& host)
{
    NetWorkTestStreamObserver observer;
    std::vector<uint8_t> input(32769);
    for (size_t i = 0; i < input.size(); ++i)
    {
        input[i] = static_cast<uint8_t>((i * 17 + (i >> 8)) & 255U);
    }
    const std::vector<uint8_t> expected = input;
    NetHostSocket socket;
    uint64_t peer = 0;
    CHECK_TEST(socket.connect("127.0.0.1", 32000, &observer, peer) == NI_OK && peer == 7);
    host.m_data(host.m_observer, peer, input.data(), static_cast<uint32_t>(input.size()));
    std::fill(input.begin(), input.end(), 0);
    host.m_active = false;
    host.m_closed(host.m_observer, peer, 0);
    for (unsigned turn = 0; turn < 8; ++turn) { socket.poll(); }
    CHECK_TEST(observer.m_events == "C");
    for (unsigned segment = 1; segment <= 3; ++segment)
    {
        CHECK_TEST(socket.pauseRead(peer, false) == NI_OK);
        for (unsigned turn = 0; turn < 8; ++turn) { socket.poll(); }
        CHECK_TEST(observer.m_sizes.size() == segment);
    }
    CHECK_TEST(observer.m_events == "CDDDX" && observer.m_sizes[0] == 16384 && observer.m_sizes[1] == 16384 &&
        observer.m_sizes[2] == 1 && observer.m_bytes == expected && observer.m_closedIds.size() == 1);
    socket.shutdown();
    CHECK_TEST(socket.uninit() == NI_OK);
    NetWorkTestObserver rejected;
    NetHostSocket invalid;
    CHECK_TEST(invalid.connect("127.0.0.1", 32000, &rejected, peer) == NI_OK);
    input.push_back(1);
    host.m_data(host.m_observer, peer, input.data(), static_cast<uint32_t>(input.size()));
    for (unsigned turn = 0; turn < 16 && rejected.m_closeDetails.empty(); ++turn) { invalid.poll(); }
    CHECK_TEST(rejected.m_events == "CX" && rejected.m_closeDetails.size() == 1 && rejected.m_closeDetails[0] == NI_INVALID_ARGUMENT);
    invalid.shutdown();
    return invalid.uninit() == NI_OK ? 0 : 1;
}

/** 通过注入的原始字节宿主检查真实宿主桥的接纳、数据复制和唯一终态
@return 全部通过为零
*/
static int HostBridge()
{
    static NetWorkTestHost s_byteHost = {};
    // 字节宿主登记有效到进程退出；所有套接字归还后清空测试回调借用及写入标志。
    const auto clearHost = [](NetWorkTestHost* state) { *state = NetWorkTestHost(); };
    std::unique_ptr<NetWorkTestHost, decltype(clearHost)> hostScope(&s_byteHost, clearHost);
    NetHostFunctions table = {};
    table.structSize = sizeof(table);
    table.version = 1;
    table.context = &s_byteHost;
    table.create = [](void* ctx, void* observer, NetHostConnected connected, NetHostData data,
        NetHostWritable writable, NetHostClosed closed, void** instance) -> int32_t {
        NetWorkTestHost& h = *static_cast<NetWorkTestHost*>(ctx);
        h.m_observer = observer;
        h.m_connected = connected;
        h.m_data = data;
        h.m_writable = writable;
        h.m_closed = closed;
        *instance = ctx;
        return 0;
    };
    table.connect = [](void* ctx, const char* address, uint32_t port, uint64_t* peer) -> int32_t {
        NetWorkTestHost& h = *static_cast<NetWorkTestHost*>(ctx);
        h.m_active = true;
        h.m_peers = 1;
        *peer = 7;
        if (h.m_deferConnected)
        {
            h.m_deferConnected = false;
        }
        else
        {
            h.m_connected(h.m_observer, *peer);
        }
        return 0;
    };
    table.listen = [](void* ctx, const char* address, uint32_t port, uint32_t maxPeers) -> int32_t {
        NetWorkTestHost& h = *static_cast<NetWorkTestHost*>(ctx);
        h.m_active = true;
        h.m_peers = 0;
        return 0;
    };
    table.poll = [](void* ctx) -> int32_t {
        NetWorkTestHost& h = *static_cast<NetWorkTestHost*>(ctx);
        const uint64_t completed = h.m_completedWrite;
        h.m_completedWrite = 0;
        if (completed)
        {
            h.m_writable(h.m_observer, completed);
        }
        return h.m_active ? 1 : 0;
    };
    table.write = [](void* ctx, uint64_t peer, const uint8_t* bytes, uint32_t size) -> int32_t {
        NetWorkTestHost& h = *static_cast<NetWorkTestHost*>(ctx);
        if (!h.m_acceptWrite)
        {
            return 1;
        }
        h.m_completedWrite = peer;
        return 0;
    };
    table.pauseRead = [](void* context, uint64_t peer, int32_t paused) -> int32_t { return 0; };
    table.close = [](void* ctx, uint64_t peer, int32_t reason) -> int32_t {
        NetWorkTestHost& h = *static_cast<NetWorkTestHost*>(ctx);
        if (h.m_active && h.m_peers != 0)
        {
            --h.m_peers;
            h.m_active = h.m_peers != 0;
            h.m_closed(h.m_observer, peer, reason);
        }
        return 0;
    };
    table.shutdown = [](void* ctx) -> int32_t {
        NetWorkTestHost& h = *static_cast<NetWorkTestHost*>(ctx);
        if (h.m_active)
        {
            h.m_active = false;
            h.m_closed(h.m_observer, 7, 0);
        }
        return 0;
    };
    table.destroy = [](void* ctx) -> int32_t { ++static_cast<NetWorkTestHost*>(ctx)->m_destroyed; return 0; };
    table.localPort = [](void* context) -> uint32_t { return 0; };
    table.peerCount = [](void* ctx) -> uint32_t {
        NetWorkTestHost& h = *static_cast<NetWorkTestHost*>(ctx);
        return h.m_active ? h.m_peers : 0;
    };
    // 固定字节仅用于核对回调转发；两字节请求模拟宿主已部分写入后报告失败。
    table.entropy = [](void* context, uint8_t* output, uint32_t size) -> int32_t {
        std::memset(output, 0xa5, size);
        return size == 2 ? -1 : 0;
    };
    NetWorkHostPools pools;
    pools.m_inputBudget = 0;
    CHECK_TEST(NetWork::configureHostPools(pools) == NI_INVALID_ARGUMENT);
    pools.m_inputBudget = pools.m_deliveryBudget = pools.m_announcementBudget = 1;
    pools.m_incoming.m_consumerYield = 0;
    CHECK_TEST(NetWork::configureHostPools(pools) == NI_INVALID_ARGUMENT);
    pools.m_incoming.m_consumerYield = 1;
    CHECK_TEST(NetWork::configureHostPools(pools) == NI_OK);
    CHECK_TEST(NetWork::configureHost(table, nullptr, 0) == NI_INVALID_ARGUMENT);
    CHECK_TEST(NetWork::configureHost(table, nullptr, 32769) == NI_OK && NetWork::configureHost(table) == NI_INVALID_STATE);
    uint8_t sample[] = {17, 17, 17, 17};
    CHECK_TEST(NetWork::randomBytes(nullptr, 0) == NI_OK && NetWork::randomBytes(nullptr, 1) == NI_INVALID_ARGUMENT);
    uint8_t oversized[8193] = {17};
    CHECK_TEST(NetWork::randomBytes(oversized, sizeof(oversized)) == NI_INVALID_ARGUMENT && oversized[0] == 17);
    CHECK_TEST(NetWork::randomBytes(sample, 3) == NI_OK &&
        sample[0] == 0xa5 && sample[1] == 0xa5 && sample[2] == 0xa5 && sample[3] == 17);
    CHECK_TEST(NetWork::randomBytes(sample, 2) == NI_INVALID_STATE &&
        !sample[0] && !sample[1] && sample[2] == 0xa5 && sample[3] == 17);
    NetWorkTestObserver observer;
    NetHostSocket socket;
    uint64_t peer = 0;
    CHECK_TEST(socket.connect("127.0.0.1", 32000, &observer, peer) == NI_OK && peer == 7);
    CHECK_TEST(NetWork::configureHostPools(pools) == NI_INVALID_STATE);
    for (int poll = 0; poll < 8 && observer.m_events.empty(); ++poll)
    {
        socket.poll();
    }
    CHECK_TEST(observer.m_events == "C" && socket.pauseRead(peer, false) == NI_OK);
    uint8_t payload[] = {0xe1, 0};
    s_byteHost.m_data(s_byteHost.m_observer, peer, payload, sizeof(payload));
    payload[0] = 0;
    for (int poll = 0; poll < 8 && observer.m_events.size() < 2; ++poll)
    {
        socket.poll();
    }
    CHECK_TEST(observer.m_events == "CD");
    CHECK_TEST(socket.write(peer, payload, sizeof(payload)) == NI_LIMIT_EXCEEDED);
    std::string expected = "CD";
#ifndef __EMSCRIPTEN__
    // 宿主线程只调用输入回调，套接字和观察者仍由当前线程独占。
    CHECK_TEST(socket.pauseRead(peer, false) == NI_OK);
    const unsigned int messages = 32;
    expected.append(messages, 'D');
    for (unsigned int tag = 1; tag <= messages; ++tag)
    {
        observer.m_expectedTags.push_back(static_cast<uint8_t>(tag));
    }
    auto producer = std::async(std::launch::async, [&]() {
        for (unsigned int i = 0; i < messages; ++i)
        {
            uint8_t body[] = {0xe1, static_cast<uint8_t>(i + 1)};
            s_byteHost.m_data(s_byteHost.m_observer, peer, body, sizeof(body));
            body[0] = 0;
        }
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (observer.m_events.size() < expected.size() && std::chrono::steady_clock::now() < deadline)
    {
        const size_t previous = observer.m_events.size();
        socket.poll();
        if (previous != observer.m_events.size())
        {
            CHECK_TEST(observer.m_events.back() == 'D' && socket.pauseRead(peer, false) == NI_OK);
        }
        else
        {
            std::this_thread::yield();
        }
    }
    producer.get();
    CHECK_TEST(observer.m_events == expected && observer.m_expectedTags.empty());
#endif
    socket.close(peer, NI_CANCELLED);
    expected += 'X';
    for (int poll = 0; poll < 8 && observer.m_events.size() < expected.size(); ++poll)
    {
        socket.poll();
    }
    CHECK_TEST(observer.m_events == expected);
    socket.shutdown();
    CHECK_TEST(socket.uninit() == NI_OK && s_byteHost.m_destroyed == 1 && observer.m_events == expected);
    // 首条输入已进入暂停连接的 FIFO，第二条仍在跨线程队列。主动关闭后两条都不得交付。
    NetWorkTestObserver cancelled;
    NetHostSocket paused;
    CHECK_TEST(paused.connect("127.0.0.1", 32000, &cancelled, peer) == NI_OK && peer == 7);
    payload[0] = 0xe1;
    s_byteHost.m_data(s_byteHost.m_observer, peer, payload, sizeof(payload));
    s_byteHost.m_data(s_byteHost.m_observer, peer, payload, sizeof(payload));
    for (int poll = 0; poll < 8 && cancelled.m_events.empty(); ++poll)
    {
        paused.poll();
    }
    CHECK_TEST(cancelled.m_events == "C");
    NetExecution execution;
    NetExecutionScope bound(execution);
    // 将额外正文排在暂停连接中；关闭后只导入一个丢弃项时，其余已接纳项仍需推进。
    s_byteHost.m_data(s_byteHost.m_observer, peer, payload, sizeof(payload));
    s_byteHost.m_data(s_byteHost.m_observer, peer, payload, sizeof(payload));
    paused.close(peer, NI_CANCELLED);
    execution.beginLocal();
    paused.poll();
    CHECK_TEST(cancelled.m_events == "C" && execution.remainingWaitMs(12000) == 0);
    for (int poll = 0; poll < 8 && cancelled.m_events.size() < 2; ++poll)
    {
        paused.poll();
    }
    CHECK_TEST(cancelled.m_events == "CX");
    paused.shutdown();
    CHECK_TEST(paused.uninit() == NI_OK && s_byteHost.m_destroyed == 2 && cancelled.m_events == "CX");
    // 对端正常结束时，暂停的尾部数据仍要在恢复读取后先于关闭通知交付。
    NetWorkTestObserver remote;
    NetHostSocket ended;
    CHECK_TEST(ended.connect("127.0.0.1", 32000, &remote, peer) == NI_OK && peer == 7);
    s_byteHost.m_data(s_byteHost.m_observer, peer, payload, sizeof(payload));
    s_byteHost.m_active = false;
    s_byteHost.m_closed(s_byteHost.m_observer, peer, 0);
    for (int poll = 0; poll < 8 && remote.m_events.empty(); ++poll)
    {
        ended.poll();
    }
    CHECK_TEST(remote.m_events == "C" && ended.pauseRead(peer, false) == NI_OK);
    // 原始 EOF 已到，宿主桥正在保留暂停的尾部；反向写须暂缓而且不能再触碰原始实例。
    s_byteHost.m_acceptWrite = true;
    CHECK_TEST(ended.write(peer, payload, sizeof(payload)) == NI_LIMIT_EXCEEDED && !s_byteHost.m_completedWrite);
    for (int poll = 0; poll < 8 && remote.m_events.size() < 3; ++poll)
    {
        ended.poll();
    }
    CHECK_TEST(remote.m_events == "CDX");
    ended.shutdown();
    CHECK_TEST(ended.uninit() == NI_OK && s_byteHost.m_destroyed == 3 && remote.m_events == "CDX");
    NetWorkTestObserver listeners;
    NetHostSocket listening;
    CHECK_TEST(listening.listen("127.0.0.1", 32001, &listeners, 2) == NI_OK);
    s_byteHost.m_peers = 2;
    s_byteHost.m_connected(s_byteHost.m_observer, 7);
    s_byteHost.m_connected(s_byteHost.m_observer, 8);
    for (int poll = 0; poll < 4 && listeners.m_events.size() < 2; ++poll)
    {
        execution.beginLocal();
        listening.poll();
        CHECK_TEST(listeners.m_events.size() == 2 || execution.remainingWaitMs(12000) == 0);
    }
    CHECK_TEST(listeners.m_events == "CB" || listeners.m_events == "BC");
    execution.beginLocal();
    listening.poll();
    CHECK_TEST(execution.remainingWaitMs(12000) == 12000);
    s_byteHost.m_closed(s_byteHost.m_observer, 7, 0);
    s_byteHost.m_closed(s_byteHost.m_observer, 8, 0);
    s_byteHost.m_active = false;
    for (int poll = 0; poll < 4 && listeners.m_events.size() < 4; ++poll)
    {
        listening.poll();
    }
    CHECK_TEST(listeners.m_events.size() == 4 && (listeners.m_events.substr(2) == "XY" || listeners.m_events.substr(2) == "YX"));
    listening.shutdown();
    CHECK_TEST(listening.uninit() == NI_OK && s_byteHost.m_destroyed == 4);
    NetWorkTestObserver duplex;
    NetHostSocket stream;
    CHECK_TEST(stream.connect("127.0.0.1", 32000, &duplex, peer) == NI_OK);
    for (int turn = 0; turn < 4 && duplex.m_events.empty(); ++turn)
    {
        stream.poll();
    }
    CHECK_TEST(duplex.m_events == "C" && stream.pauseRead(peer, false) == NI_OK);
    s_byteHost.m_acceptWrite = true;
    for (int pair = 0; pair < 4; ++pair)
    {
        const size_t before = duplex.m_events.size();
        for (int turn = 0; turn < 2; ++turn)
        {
            s_byteHost.m_data(s_byteHost.m_observer, peer, payload, sizeof(payload));
            CHECK_TEST(stream.write(peer, payload, sizeof(payload)) == NI_OK);
            const size_t previous = duplex.m_events.size();
            stream.poll();
            CHECK_TEST(duplex.m_events.size() == previous + 1);
            if (duplex.m_events.back() == 'D')
            {
                CHECK_TEST(stream.pauseRead(peer, false) == NI_OK);
            }
        }
        const std::string delivered = duplex.m_events.substr(before);
        if (delivered != "WD" && delivered != "DW")
        {
            std::fprintf(stderr, "duplex turn %d, events [%s]\n", pair, duplex.m_events.c_str());
        }
        CHECK_TEST(delivered == "WD" || delivered == "DW");
    }
    s_byteHost.m_acceptWrite = false;
    stream.close(peer, NI_CANCELLED);
    for (int turn = 0; turn < 8 && duplex.m_events.back() != 'X'; ++turn)
    {
        stream.poll();
    }
    CHECK_TEST(duplex.m_events.back() == 'X');
    stream.shutdown();
    CHECK_TEST(stream.uninit() == NI_OK && s_byteHost.m_destroyed == 5);
    // v1 拨号只报告接纳或拒绝；连接索引没有可用节点时，不发布连接号和业务通知。
    pools.m_index.initialCapacity = 0;
    pools.m_index.maximumCapacity = 0;
    CHECK_TEST(NetWork::configureHostPools(pools) == NI_OK);
    NetWorkTestObserver rejectedEvents;
    NetHostSocket rejected;
    peer = 123;
    CHECK_TEST(rejected.connect("127.0.0.1", 32000, &rejectedEvents, peer) == NI_INVALID_STATE &&
        peer == 0 && rejectedEvents.m_events.empty());
    rejected.shutdown();
    CHECK_TEST(rejected.uninit() == NI_OK && s_byteHost.m_destroyed == 6 && rejectedEvents.m_events.empty());
    NetWorkHostPools recordLimit, bodyLimit, queueLimit;
    recordLimit.m_records.initialCapacity = recordLimit.m_records.maximumCapacity = 1;
    bodyLimit.m_bodies.m_classes[0].initialCapacity = bodyLimit.m_bodies.m_classes[0].maximumCapacity = 1;
    // 队列自身的保留槽占一个位置，第二个位置供一条正文等待消费。
    queueLimit.m_incoming.initialCapacity = queueLimit.m_incoming.maximumCapacity = 2;
    queueLimit.m_records.initialCapacity = queueLimit.m_records.maximumCapacity = 2;
    CHECK_TEST(NetWork::configureHostPools(NetWorkHostPools()) == NI_OK && HostStreamRead(s_byteHost) == 0);
    CHECK_TEST(HostInputCapacity(s_byteHost, recordLimit) == 0 && HostInputCapacity(s_byteHost, bodyLimit) == 0 &&
        HostInputCapacity(s_byteHost, queueLimit) == 0);
#ifndef __EMSCRIPTEN__
    CHECK_TEST(HostConcurrentConnections(s_byteHost) == 0 && HostDialEarlyClose(s_byteHost) == 0);
#endif
    CHECK_TEST(NetWork::configureHostPools(NetWorkHostPools()) == NI_OK);
    return 0;
}

#ifndef __EMSCRIPTEN__
/** 核对公开的物理节点额度和队列调度默认值
@param [in] queue 待检查的独立队列配置
@param [in] initial 预热节点数
@param [in] maximum 节点上限，-1 表示未设上限
@param [in] producers 生产者保护记录数
@return 所有队列字段符合预期时返回 true
*/
static bool QueueDefaultsMatch(const NetWorkQueueConfig& queue, size_t initial, int64_t maximum, size_t producers)
{
    return queue.initialCapacity == initial && queue.maximumCapacity == maximum && queue.maximumProducers == producers &&
        queue.growThreshold == 0 && queue.producerYieldInterval == 4096 && !queue.m_onGrowth &&
        queue.m_maintenanceInterval == 64 && queue.m_maintenanceBudget == 8 && queue.m_consumerYield == 4096 &&
        queue.m_capacityRetries == 4096 && queue.m_capacitySleepMs == 1 && !queue.m_distributedCounters &&
        !queue.m_cancelableReservations && !queue.m_grow && !queue.m_shrink;
}

/** 核对公开设置项的边界、配置拒绝后的独立状态与默认管理器参数
@return 全部通过为零
*/
static int SettingLimits()
{
    NetWork& api = NetWork::instance();
    NetWorkHostPools host;
    NetWorkFilePools file;
    const LockFreeHashMapPoolConfig* const objectPools[] = {
        &host.m_mail, &host.m_records, &host.m_index, &file.m_entries, &file.m_files
    };
    for (const auto* pool : objectPools)
    {
        CHECK_TEST(pool->initialCapacity == 128 && pool->directoryCapacity == 128 && pool->lookupCacheCapacity == 0);
        CHECK_TEST(pool->maximumCapacity >= 128 && pool->maximumCapacity <= 8388608);
    }
    CHECK_TEST(host.m_index.maximumCapacity == 65536);
    CHECK_TEST(QueueDefaultsMatch(host.m_incoming, 128, 65536, 128));
    CHECK_TEST(QueueDefaultsMatch(file.m_queue, 128, 65536, 4));
    CHECK_TEST(host.m_indexBuckets == 256 && host.m_inputBudget == 4096 && host.m_deliveryBudget == 256);
    CHECK_TEST(host.m_announcementBudget == 32 && host.m_maintenanceBudget == 16 && host.m_contentionYield == 64);
    uint32_t NetWorkHostPools::* hostBudgets[] = {&NetWorkHostPools::m_inputBudget, &NetWorkHostPools::m_deliveryBudget,
        &NetWorkHostPools::m_announcementBudget, &NetWorkHostPools::m_contentionYield};
    for (auto field : hostBudgets)
    {
        const uint32_t original = host.*field;
        host.*field = 0;
        CHECK_TEST(api.configureHostPools(host) == NI_INVALID_ARGUMENT);
        host.*field = original;
    }
    host.m_maintenanceBudget = 0;
    CHECK_TEST(api.configureHostPools(host) == NI_INVALID_ARGUMENT);
    host.m_maintenanceBudget = 1;
    host.m_indexBuckets = 0;
    CHECK_TEST(api.configureHostPools(host) == NI_INVALID_ARGUMENT);
    CHECK_TEST(file.m_idleWaitMs == 100 && file.m_maintenanceBudget == 16 && file.m_hashChunkBytes == 65536);
    CHECK_TEST(!file.m_thread);
    file.m_hashChunkBytes = 65537;
    CHECK_TEST(api.configureFilePools(file) == NI_INVALID_ARGUMENT);
    file.m_hashChunkBytes = 1;
    file.m_idleWaitMs = 0;
    CHECK_TEST(api.configureFilePools(file) == NI_INVALID_ARGUMENT);
    file.m_idleWaitMs = 1;
    file.m_maintenanceBudget = 0;
    CHECK_TEST(api.configureFilePools(file) == NI_INVALID_ARGUMENT);
    file.m_maintenanceBudget = 1;
    file.m_wake.configureEventPool().maxCapacity = -2;
    CHECK_TEST(api.configureFilePools(file) == NI_INVALID_ARGUMENT);
    file.m_wake = SemaphoreConfig();
    CHECK_TEST(api.configureFilePools(file) == NI_OK && api.configureFilePools(NetWorkFilePools()) == NI_OK);
    // 队列仅有一个保留槽；文件后端启动成功，但首项提交须带回真实容量错误。
    file.m_queue.initialCapacity = 1;
    file.m_queue.maximumCapacity = 1;
    CHECK_TEST(api.configureFilePools(file) == NI_OK && api.configureNativeFileIo() == NI_OK);
    NetFileIo limited;
    CHECK_TEST(limited.init() == NI_OK);
    NetFileIoRequest request = {};
    request.operation = NET_FILE_IO_SIZE;
    request.file = 1;
    CHECK_TEST(limited.nextRequestId(request.id) == NI_OK && limited.submit(request) == NI_LIMIT_EXCEEDED);
    CHECK_TEST(StopFileIo(limited) && api.configureFilePools(NetWorkFilePools()) == NI_OK);
    NetWorkQueueConfig queue;
    CHECK_TEST(QueueDefaultsMatch(queue, 64, -1, 1024));
    queue.maximumCapacity = -1;
    queue.m_distributedCounters = true;
    queue.m_cancelableReservations = true;
    uint32_t NetWorkQueueConfig::* queueBudgets[] = {&NetWorkQueueConfig::m_maintenanceInterval,
        &NetWorkQueueConfig::m_consumerYield, &NetWorkQueueConfig::m_capacitySleepMs};
    for (auto field : queueBudgets)
    {
        const uint32_t original = queue.*field;
        queue.*field = 0;
        LockFreeQueue<int> invalid(false);
        CHECK_TEST(queue.apply(invalid) != LockFreeQueueSuccess);
        queue.*field = original;
    }
    uint32_t grew = 0, maintained = 0;
    queue.initialCapacity = 1;
    queue.m_maintenanceInterval = 1;
    // 记录一次增长回调并批准四个节点；回收策略另行记录实际调用。
    queue.m_grow = [&](const LockFreeQueueGrowContext& context) -> size_t { ++grew; return 4; };
    queue.m_shrink = [&](const LockFreeQueueShrinkContext& context) -> LockFreeQueueShrinkDecision {
        ++maintained;
        LockFreeQueueShrinkDecision keep = {};
        return keep;
    };
    LockFreeQueue<int> actual(false);
    int item = 0;
    CHECK_TEST(queue.apply(actual) == LockFreeQueueSuccess && actual.tryInit() == LockFreeQueueSuccess &&
        actual.tryPush(42, true, false) == LockFreeQueueSuccess && actual.pop(&item) && item == 42);
    actual.maintain(8);
    CHECK_TEST(grew > 0 && maintained > 0);
    NetWorkWorkerConfig parallel, serial;
    CHECK_TEST(QueueDefaultsMatch(parallel.m_commands, 64, -1, 1024) && QueueDefaultsMatch(serial.m_commands, 64, -1, 1024));
    CHECK_TEST(parallel.m_commandBudget == 64 && parallel.m_maximumClients == -1);
    CHECK_TEST(parallel.m_idleWaitMs == 100 && parallel.m_fallbackWaitMs == 2 && !parallel.m_thread);
    parallel.m_maximumClients = -2;
    CHECK_TEST(api.configureWorkers(1, parallel, serial) == NI_INVALID_ARGUMENT);
    parallel.m_maximumClients = 0;
    serial.m_idleWaitMs = UINT32_MAX;
    CHECK_TEST(api.configureWorkers(1, parallel, serial) == NI_INVALID_ARGUMENT);
    serial.m_idleWaitMs = 1;
    serial.m_fallbackWaitMs = 0;
    CHECK_TEST(api.configureWorkers(1, parallel, serial) == NI_INVALID_ARGUMENT);
    serial.m_fallbackWaitMs = 1;
    CHECK_TEST(api.configureWorkers(1, parallel, serial) == NI_OK);
    NetWorkClientHandle handle = nullptr;
    NetWorkClientCallbacks events = Callbacks();
    CHECK_TEST(api.clientCreate(&events, &handle) == NI_OK);
    // 作用域退出时释放与回调表配对的低层句柄 value。
    const auto release = [&](NetWorkClientHandle value) { api.clientDestroy(value); };
    std::unique_ptr<NetWorkClientOpaque, decltype(release)> owner(handle, release);
    NetWorkClientOptions options = {};
    options.structSize = sizeof(options);
    options.version = 1;
    CHECK_TEST(api.clientConnect(handle, &options) == NI_LIMIT_EXCEEDED);
    CHECK_TEST(api.clientConfigureDispatch(handle, false) == NI_OK && api.clientConnect(handle, &options) == NI_INVALID_ARGUMENT);
    CTaskThreadManagerConfig manager;
    manager.m_defaultThread.m_maximumTasks = 0;
    CHECK_TEST(api.configureTaskManager(manager).m_status == CTaskThreadOk);
    CHECK_TEST(api.clientConnect(handle, &options) == NI_LIMIT_EXCEEDED);
    CTaskThreadManagerConfig noThreads;
    noThreads.m_threadMap.nodes.setCapacity(0, 0);
    CHECK_TEST(api.configureTaskManager(noThreads).m_status == CTaskThreadOk);
    CHECK_TEST(api.clientConnect(handle, &options) == NI_LIMIT_EXCEEDED);
    CHECK_TEST(api.configureNativeFileIo() == NI_OK);
    NetFileIo denied;
    CHECK_TEST(denied.init() == NI_LIMIT_EXCEEDED);
    CHECK_TEST(api.configureTaskManager(CTaskThreadManagerConfig()).m_status == CTaskThreadOk);
    CHECK_TEST(api.configureWorkers(4, NetWorkWorkerConfig(), NetWorkWorkerConfig()) == NI_OK);
    LockFreeHashMapPoolConfig requests;
    requests.maximumCapacity = -2;
    CHECK_TEST(api.clientConfigureRequestPool(handle, requests) == NI_INVALID_ARGUMENT);
    requests.maximumCapacity = -1;
    CHECK_TEST(api.clientConfigureRequestPool(handle, requests) == NI_OK);
    CHECK_TEST(api.clientDestroy(handle) == NI_OK);
    owner.release();
    return 0;
}

/** 以各自的执行者占用管理器登记的保护记录，验证线程注销失败后可重试
@return 资源不足时保留可重试的文件后端，恢复后全部登记已释放时为零
*/
static int ThreadReleaseRetry()
{
    NetWork& api = NetWork::instance();
    CHECK_TEST(api.configureNativeFileIo() == NI_OK);
    // 让四次合法的并发登记停在增长策略中，暂时用满共享登记表的保护记录。
    // 文件任务已经归还句柄；uninit 仍须等到能注销其线程，不能只清掉本地编号。
    const auto entered = std::make_shared<std::atomic<unsigned>>(0);
    const auto releaseRecords = std::make_shared<std::atomic<bool>>(false);
    CTaskThreadManagerConfig bounded;
    bounded.m_threadMap.operationRecordLimit = 4;
    bounded.m_threadMap.nodes.setCapacity(4, -1);
    bounded.m_threadMap.nodes.setGrow([entered, releaseRecords](const LockFreeMapGrowContext&) -> size_t {
        entered->fetch_add(1);
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!releaseRecords->load() && std::chrono::steady_clock::now() < end)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return 0;
    });
    CHECK_TEST(api.configureTaskManager(bounded).m_status == CTaskThreadOk);
    // C 门面选择串行工作者。首个命令需要扩容时，线程已登记，先让四个竞争者占满保护记录。
    const auto startContenders = std::make_shared<std::atomic<bool>>(false);
    NetWorkWorkerConfig serial;
    serial.m_commands.initialCapacity = 1;
    serial.m_commands.maximumCapacity = -1;
    // 在串行工作者的队列增长阶段放行竞争线程，检查注销资源暂时不足的路径。
    serial.m_commands.m_grow = [entered, startContenders](const LockFreeQueueGrowContext& context) -> size_t {
        startContenders->store(true);
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (entered->load() < 4 && std::chrono::steady_clock::now() < end)
        {
            std::this_thread::yield();
        }
        return 2;
    };
    CHECK_TEST(api.configureWorkers(1, NetWorkWorkerConfig(), serial) == NI_OK);
    NetFileIo fileWorker;
    CHECK_TEST(fileWorker.init() == NI_OK);
    std::unique_ptr<NetFileIo> fileScope(new NetFileIo());
    CHECK_TEST(fileScope->init() == NI_OK);
    std::unique_ptr<NetWorkTestChannel> channel(new NetWorkTestChannel());
    NetPeerConfig config;
    config.m_context = channel.get();
    // context 借用用例通道至收敛，绑定失败直接交回调用者。
    config.m_configure = [](void* context, NetClientSession& session, NetSenderDispatch& dispatch) -> int32_t {
        return session.bindChannel(static_cast<NetWorkTestChannel*>(context));
    };
    NetWorkClientHandle protocol = nullptr;
    NetWorkClientCallbacks callbacks = Callbacks();
    CHECK_TEST(api.clientCreate(&callbacks, &protocol, config) == NI_OK);
    // 关闭本例保留的客户端 value，等待收敛后从原提供方释放。
    const auto cleanupClient = [&](NetWorkClientOpaque* value) {
        api.clientClose(value, NI_CANCELLED);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (api.clientPoll(value) == NI_READY && std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (api.clientDestroy(value) != NI_OK)
        {
            channel.release();
        }
    };
    std::unique_ptr<NetWorkClientOpaque, decltype(cleanupClient)> protocolOwner(protocol, cleanupClient);
    const NetWorkClientOptions options = TestConnectionOptions();
    CHECK_TEST(api.clientConnect(protocol, &options) == NI_OK && api.clientClose(protocol, NI_CANCELLED) == NI_OK);
    const auto closedBy = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (api.clientPoll(protocol) == NI_READY && std::chrono::steady_clock::now() < closedBy)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK_TEST(api.clientPoll(protocol) == NI_OK);
    // 先建立句柄清理器，失败退出时先放行并回收竞争线程，再重试释放句柄。
    void* cClient = nullptr;
    // 在资源恢复后释放 retained 中保留的 C 句柄。
    const auto releaseCClient = [](void** retained) {
        if (*retained)
        {
            NetWorkTestCDestroy(*retained);
        }
    };
    std::unique_ptr<void*, decltype(releaseCClient)> cOwner(&cClient, releaseCClient);
    std::thread contenders[4];
    // 即使启动部分线程后抛出异常，也先放行策略并收回已启动的执行者。
    const auto joinContenders = [&](std::thread* threads) {
        releaseRecords->store(true);
        for (auto& thread : contenders)
        {
            if (thread.joinable())
            {
                thread.join();
            }
        }
    };
    std::unique_ptr<std::thread, decltype(joinContenders)> contendersOwner(contenders, joinContenders);
    for (auto& thread : contenders)
    {
        thread = std::thread([startContenders, releaseRecords]() {
            const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (!startContenders->load() && !releaseRecords->load() && std::chrono::steady_clock::now() < until)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            if (!startContenders->load() || releaseRecords->load())
            {
                return;
            }
            NetFileIo contender;
            if (contender.init() == NI_OK)
            {
                StopFileIo(contender);
            }
        });
    }
    CHECK_TEST(NetWorkTestCPrepareDestroyRetry(&cClient) == NI_INVALID_ARGUMENT && cClient && entered->load() == 4);
    CHECK_TEST(NetWorkTestCReconfigureDispatch(cClient) == NI_LIMIT_EXCEEDED);
    const int32_t cRefused = NetWorkTestCDestroy(cClient);
    if (cRefused == NI_OK)
    {
        cClient = nullptr;
    }
    CHECK_TEST(cRefused == NI_LIMIT_EXCEEDED);
    const int32_t refused = api.clientDestroy(protocol);
    if (refused == NI_OK)
    {
        protocolOwner.release();
    }
    CHECK_TEST(refused == NI_LIMIT_EXCEEDED);
    fileWorker.stop();
    const auto observe = std::chrono::steady_clock::now() + std::chrono::milliseconds(40);
    do
    {
        fileWorker.uninit();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (!fileWorker.released() && std::chrono::steady_clock::now() < observe);
    const bool retained = !fileWorker.released();
    // 另一个外层对象直接退出作用域；文件任务独立持有状态，旧登记留到下次静止配置回收。
    fileScope.reset();
    contendersOwner.reset();
    CHECK_TEST(retained && StopFileIo(fileWorker) && fileWorker.released());
    CHECK_TEST(api.clientDestroy(protocol) == NI_OK);
    protocolOwner.release();
    CHECK_TEST(NetWorkTestCReconfigureDispatch(cClient) == NI_OK);
    CHECK_TEST(NetWorkTestCDestroy(cClient) == NI_OK);
    cClient = nullptr;
    CHECK_TEST(api.configureWorkers(4, NetWorkWorkerConfig(), NetWorkWorkerConfig()) == NI_OK);
    CHECK_TEST(api.configureTaskManager(CTaskThreadManagerConfig()).m_status == CTaskThreadOk);
    return 0;
}
#endif

/** 错误配置不妨碍正确配置和独立客户端
@return 全部通过为0
*/
static int Configuration()
{
    NetWork& api = NetWork::instance();
    NetWorkSenderState* client = nullptr;
    NetWorkSenderState* other = nullptr;
#ifndef __EMSCRIPTEN__
    std::unique_ptr<NetWorkTestTicketChannel> channels[2];
    channels[0].reset(new NetWorkTestTicketChannel());
    channels[1].reset(new NetWorkTestTicketChannel());
    bool released = true;
    const auto release = [&](NetWorkSenderState* state) {
        const unsigned int index = state == client ? 0 : 1;
        api.closeGateway(state, NI_CANCELLED);
        if (!WaitForTicketState([&]() { return api.pollGateway(state) == NI_OK && api.destroyClient(state) == NI_OK; }))
        {
            // 后台仍可能持有回调目标。保留借用，令测试报告清理失败。
            channels[index].release();
            released = false;
        }
    };
#else
    const auto release = [&](NetWorkSenderState* state) { api.destroyClient(state); };
#endif
    CHECK_TEST(api.createClient(client) == NI_OK && client);
    std::unique_ptr<NetWorkSenderState, decltype(release)> owner(client, release);
    CHECK_TEST(api.createClient(other) == NI_OK && client != other);
    std::unique_ptr<NetWorkSenderState, decltype(release)> second(other, release);
#ifndef __EMSCRIPTEN__
    NetWorkSenderState* clients[] = {client, other};
    for (unsigned int i = 0; i < 2; ++i)
    {
        NetPeerConfig config;
        config.m_context = channels[i].get();
        config.m_configure = [](void* context, NetClientSession& session, NetSenderDispatch&) -> int32_t {
            return session.bindChannel(static_cast<NetWorkTestTicketChannel*>(context));
        };
        CHECK_TEST(api.prepareGateway(clients[i], config) == NI_OK);
    }
#else
    CHECK_TEST(api.prepareGateway(client) == NI_OK && api.prepareGateway(other) == NI_OK);
#endif
    const uint32_t types[] = {17, 257}, invalid[] = {17, 0};
    CHECK_TEST(api.configureCompression(client, nullptr, 2) == NI_INVALID_ARGUMENT &&
        api.configureCompression(client, invalid, 2) == NI_INVALID_ARGUMENT);
    CHECK_TEST(api.configureCompression(client, types, 2) == NI_OK && api.configureCompression(other, nullptr, 0) == NI_OK);
    CHECK_TEST(api.configureDispatch(client, true) == NI_OK && api.configureDispatch(other, false) == NI_OK);
    const std::string oversized(4097, 'x');
    CHECK_TEST(api.configureGateways(client, oversized.c_str(), nullptr) == NI_INVALID_ARGUMENT &&
        api.configureGateways(client, nullptr, oversized.c_str()) == NI_INVALID_ARGUMENT);
    CHECK_TEST(api.configureGateways(client, "127.0.0.1:8000", nullptr) == NI_OK &&
        api.configureGateways(other, nullptr, nullptr) == NI_OK);
    NetConnectionPoolConfig connection;
    connection.m_controlBurst = 0;
    CHECK_TEST(api.configureConnectionPools(client, connection) == NI_INVALID_ARGUMENT);
    connection.m_controlBurst = 9;
    CHECK_TEST(api.configureConnectionPools(client, connection) == NI_OK);
    LockFreeHashMapPoolConfig requests;
    requests.maximumCapacity = -2;
    CHECK_TEST(api.configureRequestPool(client, requests) == NI_INVALID_ARGUMENT);
    requests.maximumCapacity = -1;
    CHECK_TEST(api.configureRequestPool(client, requests) == NI_OK);
    NetSenderSubmissionPools pools;
    NetSenderSubmissionOptions options;
    options.m_inputBatchSize = 0;
    CHECK_TEST(api.configureSubmissionPools(client, pools, options) == NI_INVALID_ARGUMENT);
    options.m_inputBatchSize = 1;
    CHECK_TEST(api.configureSubmissionPools(client, pools, options) == NI_OK &&
        api.configureSubmissionPools(other, pools) == NI_OK);
#ifndef __EMSCRIPTEN__
    const uint32_t typesByClient[] = {11, 13};
    const uint32_t bursts[] = {9, 15};
    for (unsigned int i = 0; i < 2; ++i)
    {
        connection.m_controlBurst = bursts[i];
        pools.m_fronts.initialCapacity = pools.m_fronts.maximumCapacity = i + 1;
        CHECK_TEST(api.configureCompression(clients[i], &typesByClient[i], 1) == NI_OK &&
            api.configureConnectionPools(clients[i], connection) == NI_OK && api.configureSubmissionPools(clients[i], pools) == NI_OK);
    }
    // 两份配置都已写入再建连，两个通道同时存活，能观察到错误的跨客户端覆盖。
    NetSenderGatewayOptions optionsGateway = {};
    optionsGateway.m_network = TestConnectionOptions();
    for (unsigned int i = 0; i < 2; ++i)
    {
        CHECK_TEST(api.connectGateway(clients[i], optionsGateway, channels[i].get()) == NI_OK);
    }
    CHECK_TEST(WaitForTicketState([&]() { return api.gatewayReady(client) && api.gatewayReady(other); }));
    for (unsigned int i = 0; i < 2; ++i)
    {
        uint64_t request = 0;
        for (unsigned int n = 0; n <= i; ++n)
        {
            CHECK_TEST(api.beginRequest(clients[i], 7, typesByClient[i], 10000, request) == NI_OK && request != 0);
        }
        CHECK_TEST(api.beginRequest(clients[i], 7, typesByClient[i], 10000, request) == NI_LIMIT_EXCEEDED && request == 0);
    }
    second.reset();
    owner.reset();
    CHECK_TEST(released);
    CHECK_TEST(channels[0]->m_applied == bursts[0] && channels[1]->m_applied == bursts[1]);
    CHECK_TEST(channels[0]->m_compression == typesByClient[0] && channels[1]->m_compression == typesByClient[1]);
    CHECK_TEST(channels[0]->m_worker != channels[1]->m_worker &&
        channels[0]->m_worker != std::this_thread::get_id() && channels[1]->m_worker != std::this_thread::get_id());
#endif
    return 0;
}

/** 度量已准备但未连接的客户端状态读取，逐次检查代次和就绪位
@return 成功为0
*/
static int Benchmark()
{
    NetWork& api = NetWork::instance();
    NetWorkSenderState* client = nullptr;
    CHECK_TEST(api.createClient(client) == NI_OK && client);
    // 作用域退出时释放本测试拥有的静止客户端 state。
    const auto release = [&](NetWorkSenderState* state) { api.destroyClient(state); };
    std::unique_ptr<NetWorkSenderState, decltype(release)> owner(client, release);
    CHECK_TEST(api.prepareGateway(client) == NI_OK);
    LibraryBenchmark::run("NetWork.idleState", [&](uint32_t count) -> uint64_t {
        uint64_t generation = 17;
        bool ready = true;
        uint64_t observed = 0;
        for (uint32_t i = 0; i < count; ++i)
        {
            const int32_t result = api.gatewayState(client, generation, ready);
            observed |= generation | static_cast<uint32_t>(result) | static_cast<uint32_t>(ready);
        }
        if (observed != 0)
        {
            throw std::runtime_error("idleState");
        }
        return count;
    });
    return 0;
}

/** 执行会改动进程设置的用例；失败时在该用例的对象全部退出作用域后恢复默认配置
@return 原用例结果，抛出异常按失败处理并输出诊断
*/
template<int (*Run)(), unsigned Settings>
static int RunConfiguredCase()
{
    int result = 1;
    try
    {
        result = Run();
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "case exception: %s\n", error.what());
    }
    catch (...)
    {
        std::fprintf(stderr, "unknown case exception\n");
    }
    if (result == 0)
    {
        return 0;
    }
    // 入口已报告失败。每项恢复单独尝试，保留其系统结果以便定位未归还的依赖。
    const auto check = [](const char* setting, int32_t status) {
        if (status != 0)
        {
            std::fprintf(stderr, "could not restore %s (%d)\n", setting, status);
        }
    };
    if (Settings & NetWorkTestExecutionHost)
    {
        check("execution host", NetExecution::configure(NetHostExecutionFunctions()));
    }
    if (Settings & NetWorkTestWorkerSettings)
    {
        check("workers", NetWork::configureWorkers(4, NetWorkWorkerConfig(), NetWorkWorkerConfig()));
    }
    if (Settings & NetWorkTestManagerSettings)
    {
        check("task manager", NetWork::configureTaskManager(CTaskThreadManagerConfig()).m_status);
    }
    if (Settings & NetWorkTestFileSettings)
    {
        check("file pools", NetWork::configureFilePools(NetWorkFilePools()));
    }
    if (Settings & NetWorkTestHostSettings)
    {
        check("host pools", NetWork::configureHostPools(NetWorkHostPools()));
    }
    return result;
}

// 旧版 MSVC 以本机代码页生成窄字符串。登记和报告统一使用 UTF-8。
#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif

/** 检查 UTF-8 元数据至少包含一个常用汉字
@param [in] text 以零结束的用例名称、场景或预期
@return 包含基本汉字区字符时为 true
*/
static bool HasChineseText(const char* text)
{
    if (!text)
    {
        return false;
    }
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); *p; ++p)
    {
        // U+4E00 到 U+9FFF 的三个 UTF-8 字节。
        if (*p >= 0xe4 && *p <= 0xe9 && p[1] >= (*p == 0xe4 ? 0xb8 : 0x80) &&
            p[1] <= 0xbf && p[2] >= 0x80 && p[2] <= 0xbf)
        {
            return true;
        }
    }
    return false;
}

/** 检查每个已分配编号、中文元数据以及当前平台实现的唯一对应
@param [in] info 按稳定编号登记的全平台资料
@param [in] count 全平台登记的条数
@param [in] cases 当前平台有实现的条目，按编号升序
@param [in] available 当前平台的用例数
@return 全部条目有效且覆盖所有编号时为 true
*/
static bool ValidCaseRegistry(const NetWorkTestCaseInfo* info, size_t count,
    const LibraryTestCase* cases, size_t available)
{
    if (count != NetWorkTestLastAssignedId)
    {
        return false;
    }
    size_t current = 0;
    for (size_t i = 0; i < count; ++i)
    {
        const NetWorkTestCaseInfo& item = info[i];
        if (static_cast<unsigned>(item.m_id) != i + 1 ||
            (item.m_type != NetWorkTestInstant && item.m_type != NetWorkTestStress) ||
            !HasChineseText(item.m_name) || !HasChineseText(item.m_scenario) || !HasChineseText(item.m_expected))
        {
            return false;
        }
        for (size_t j = 0; j < i; ++j)
        {
            if (std::strcmp(item.m_name, info[j].m_name) == 0)
            {
                return false;
            }
        }
        if (item.m_enabled)
        {
            if (current >= available || cases[current].id != static_cast<unsigned>(item.m_id) ||
                cases[current].stress != (item.m_type == NetWorkTestStress) || !cases[current].run)
            {
                return false;
            }
            for (size_t j = 0; j < current; ++j)
            {
                if (cases[j].run == cases[current].run)
                {
                    return false;
                }
            }
            ++current;
        }
    }
    return current == available;
}

/** 按稳定编号或分类执行选中的用例，全量依次运行瞬时组和压力组
@param [in] argc 参数个数
@param [in] argv 命令行参数
@return 全部通过为0，断言失败为1，参数或登记错误为2
*/
int main(int argc, char** argv)
try
{
#ifdef __EMSCRIPTEN__
    const bool native = false;
#else
    const bool native = true;
#endif
    static const NetWorkTestCaseInfo s_info[] = {
#define NET_WORK_TEST_CASE(id, number, type, name, scenario, expected, ...) \
        {id, NetWorkTest##type, name, scenario, expected, true},
#define NET_WORK_TEST_NATIVE_CASE(id, number, type, name, scenario, expected, ...) \
        {id, NetWorkTest##type, name, scenario, expected, native},
#include "NetWorkTestCases.inc"
#undef NET_WORK_TEST_NATIVE_CASE
#undef NET_WORK_TEST_CASE
    };
    static const LibraryTestCase s_cases[] = {
#define NET_WORK_TEST_CASE(id, number, type, name, scenario, expected, ...) \
        {id, NetWorkTest##type == NetWorkTestStress, __VA_ARGS__},
#ifdef __EMSCRIPTEN__
#define NET_WORK_TEST_NATIVE_CASE(...)
#else
#define NET_WORK_TEST_NATIVE_CASE NET_WORK_TEST_CASE
#endif
#include "NetWorkTestCases.inc"
#undef NET_WORK_TEST_NATIVE_CASE
#undef NET_WORK_TEST_CASE
    };
    if (!ValidCaseRegistry(s_info, sizeof(s_info) / sizeof(s_info[0]), s_cases, sizeof(s_cases) / sizeof(s_cases[0])))
    {
        std::fprintf(stderr, "Invalid NetWorkTest case registry\n");
        return 2;
    }
    if (argc == 2 && std::strcmp(argv[1], "--benchmark") == 0)
    {
        return Benchmark();
    }
    const auto execute = [](const LibraryTestCase& item) -> int {
        const NetWorkTestCaseInfo& entry = s_info[item.id - 1];
        std::printf("%u %s %s | %s | %s\n", item.id, item.stress ? "压力" : "瞬时",
            entry.m_name, entry.m_scenario, entry.m_expected);
        return item.run();
    };
    if (argc == 1 || (argc == 2 && std::strcmp(argv[1], "--all") == 0))
    {
        char instant[] = "--instant";
        char stress[] = "--stress";
        char* group[] = {argv[0], instant, nullptr};
        const int first = LibraryCaseSelection::run(2, group, s_cases, execute);
        group[1] = stress;
        const int second = LibraryCaseSelection::run(2, group, s_cases, execute);
        return (std::max)(first, second);
    }
    return LibraryCaseSelection::run(argc, argv, s_cases, execute);
}
catch (const std::exception& error)
{
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}