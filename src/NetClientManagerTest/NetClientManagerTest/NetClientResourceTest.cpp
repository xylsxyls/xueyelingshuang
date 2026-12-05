#include "NetClientManagerTest.h"
#include "NetClientResourceTest.h"
#include "CSystem/CSystemAPI.h"
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include "libuv/uv.h"

// 核对资源配置及实际消费，失败输出位置并返回用例错误，不主动终止进程。
#define CHECK_RESOURCE(expr)                                                \
    do                                                                      \
    {                                                                       \
        if (!(expr))                                                        \
        {                                                                   \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
            return 1;                                                       \
        }                                                                   \
    } while (false)

// 只保存显式实例化登记的成员，供本文件观察实际生产对象。
ClientDialMember g_clientDial = nullptr;
ClientOptionsMember g_clientOptions = nullptr;
template struct ClientRegisterDial<&NetClientGateway::connectRemote>;
template struct ClientRegisterOptions<&NetClientGateway::m_options>;

/** 接受一次内存宿主创建，不建立网络资源
@param [in] context 作为虚拟宿主原样返回，仅借用
@param [in] owner,connected,data,writable,closed 只保持宿主接口形状，本替身不保存或调用
@param [out] instance 非空，写入 context
@return 0，表示宿主创建已接纳
*/
static int32_t CreateHost(void* context, void* owner, NetHostConnected connected, NetHostData data,
    NetHostWritable writable, NetHostClosed closed, void** instance)
{
    (void)owner; (void)connected; (void)data; (void)writable; (void)closed;
    *instance = context;
    return 0;
}

// 仅在此用例执行线程内控制虚拟 Libuv 拨号结果和实际调用数。
static int32_t g_clientRawDialStatus = 0;
static uint32_t g_clientRawDialCalls = 0;

/** 返回场景指定的 Libuv 错误，不建立系统连接
@param [in] host,address,port 仅保持真实宿主形状
@param [out] peer 成功为 1，失败为 0
@return 本场景指定的 Libuv 结果
*/
static int32_t RawConnectHost(void* host, const char* address, uint32_t port, uint64_t* peer)
{
    (void)host; (void)address; (void)port;
    ++g_clientRawDialCalls;
    *peer = g_clientRawDialStatus == 0 ? 1 : 0;
    return g_clientRawDialStatus;
}

/** 调用完整宿主包装，旧实现走原有 apply 路径以暴露缺少分类的负例
@param [in] host,address,port 同步借用的宿主地址及端口
@param [out] peer 成功写非零代次，失败为零
@return 实际同步结果
*/
template<typename T>
static auto ClassifiedConnect(void* host, const char* address, uint32_t port, uint64_t* peer, int)
    -> decltype(T::connectHost(RawConnectHost, host, address, port, peer))
{
    return T::connectHost(RawConnectHost, host, address, port, peer);
}

/** 保留旧实现行为，使缺失接口成为运行失败而非跳过用例
@param [in] host,address,port 同步借用
@param [out] peer 真实宿主输出
@return 原配置或宿主结果
*/
template<typename T>
static int32_t ClassifiedConnect(void* host, const char* address, uint32_t port, uint64_t* peer, long)
{
    const int32_t result = T::apply(host);
    *peer = 0;
    return result == NI_OK ? RawConnectHost(host, address, port, peer) : result;
}

/** 读取同步错误来源判定
@param [in] operation 本次真实作用域
@return 仅明确的网络暂时错误为 true
*/
template<typename T>
static auto DialRetryable(const T& operation, int) -> decltype(operation.retryable())
{
    return operation.retryable();
}

/** 缺失错误来源接口时不得假装可重试
@param [in] operation 旧作用域，仅保持接口形状
@return false，使暂时网络错误正例失败
*/
template<typename T>
static bool DialRetryable(const T& operation, long)
{
    (void)operation;
    return false;
}

/** 经过真实配置包装发起一次虚拟 Libuv 拨号
@param [in] host,address,port 同步借用，不建立网络
@param [out] peer 成功为 1，失败为 0
@return 真实配置或 Libuv 结果
*/
static int32_t ConnectHost(void* host, const char* address, uint32_t port, uint64_t* peer)
{
    return ClassifiedConnect<NetClientDialOperation>(host, address, port, peer, 0);
}

/** 接受无资源的虚拟宿主操作
@param [in] host 不读取或保存
@return 0
*/
static int32_t HostZero(void* host)
{
    (void)host;
    return 0;
}

/** 接受无资源的虚拟连接操作
@param [in] host,peer,value 不读取或保存，不操作系统连接
@return 0
*/
static int32_t PeerZero(void* host, uint64_t peer, int32_t value)
{
    (void)host; (void)peer; (void)value;
    return 0;
}

/** 查询虚拟宿主的空端口或连接集合
@param [in] host 不读取或保存
@return 0
*/
static uint32_t HostCount(void* host)
{
    (void)host;
    return 0;
}

/** 接受虚拟宿主的借用字节，不保存正文
@param [in] host,peer,data,size 仅保持写入接口形状，不读取或排队
@return 0，表示全部接纳
*/
static int32_t WriteHost(void* host, uint64_t peer, const uint8_t* data, uint32_t size)
{
    (void)host; (void)peer; (void)data; (void)size;
    return 0;
}

// 使用 mbedTLS 公开测试 CA，只在真实客户端运输的同步参数检查中解析证书。
static const uint8_t kClientTestAuthority[] =
"-----BEGIN CERTIFICATE-----\r\n"
    "MIIDQTCCAimgAwIBAgIBAzANBgkqhkiG9w0BAQsFADA7MQswCQYDVQQGEwJOTDER\r\n"
    "MA8GA1UECgwIUG9sYXJTU0wxGTAXBgNVBAMMEFBvbGFyU1NMIFRlc3QgQ0EwHhcN\r\n"
    "MTkwMjEwMTQ0NDAwWhcNMjkwMjEwMTQ0NDAwWjA7MQswCQYDVQQGEwJOTDERMA8G\r\n"
    "A1UECgwIUG9sYXJTU0wxGTAXBgNVBAMMEFBvbGFyU1NMIFRlc3QgQ0EwggEiMA0G\r\n"
    "CSqGSIb3DQEBAQUAA4IBDwAwggEKAoIBAQDA3zf8F7vglp0/ht6WMn1EpRagzSHx\r\n"
    "mdTs6st8GFgIlKXsm8WL3xoemTiZhx57wI053zhdcHgH057Zk+i5clHFzqMwUqny\r\n"
    "50BwFMtEonILwuVA+T7lpg6z+exKY8C4KQB0nFc7qKUEkHHxvYPZP9al4jwqj+8n\r\n"
    "YMPGn8u67GB9t+aEMr5P+1gmIgNb1LTV+/Xjli5wwOQuvfwu7uJBVcA0Ln0kcmnL\r\n"
    "R7EUQIN9Z/SG9jGr8XmksrUuEvmEF/Bibyc+E1ixVA0hmnM3oTDPb5Lc9un8rNsu\r\n"
    "KNF+AksjoBXyOGVkCeoMbo4bF6BxyLObyavpw/LPh5aPgAIynplYb6LVAgMBAAGj\r\n"
    "UDBOMAwGA1UdEwQFMAMBAf8wHQYDVR0OBBYEFLRa5KWz3tJS9rnVppUP6z68x/3/\r\n"
    "MB8GA1UdIwQYMBaAFLRa5KWz3tJS9rnVppUP6z68x/3/MA0GCSqGSIb3DQEBCwUA\r\n"
    "A4IBAQA4qFSCth2q22uJIdE4KGHJsJjVEfw2/xn+MkTvCMfxVrvmRvqCtjE4tKDl\r\n"
    "oK4MxFOek07oDZwvtAT9ijn1hHftTNS7RH9zd/fxNpfcHnMZXVC4w4DNA1fSANtW\r\n"
    "5sY1JB5Je9jScrsLSS+mAjyv0Ow3Hb2Bix8wu7xNNrV5fIf7Ubm+wt6SqEBxu3Kb\r\n"
    "+EfObAT4huf3czznhH3C17ed6NSbXwoXfby7stWUDeRJv08RaFOykf/Aae7bY5PL\r\n"
    "yTVrkAnikMntJ9YI+hNNYt3inqq11A5cN0+rVTst8UKCxzQ4GpvroSwPKTFkbMw4\r\n"
    "/anT1dVxr/BtwJfiESoK3/4CeXR1\r\n"
    "-----END CERTIFICATE-----\r\n";

ClientHandshakeChannel::ClientHandshakeChannel(const NetInterfaceHandshakeOptions& options) :
m_server(options, NetInterface::monotonicMilliseconds()), m_listener(nullptr)
{

}

int32_t ClientHandshakeChannel::connect(const char* address, uint32_t port, const NetInterfaceTlsOptions& tls, NetTransportListener* listener, uint64_t& peer)
{
    peer = 1;
    m_listener = listener;
    return NI_OK;
}

int32_t ClientHandshakeChannel::send(uint64_t peer, const NetInterfaceFrame& frame)
{
    const int32_t result = m_server.accept(frame, NetInterface::monotonicMilliseconds());
    return result < 0 ? result : NI_OK;
}

bool ClientHandshakeChannel::poll()
{
    return m_listener != nullptr;
}

void ClientHandshakeChannel::close(uint64_t peer, int32_t reason)
{

}

void ClientHandshakeChannel::shutdown()
{
    m_listener = nullptr;
}

ClientSessionObserver::ClientSessionObserver() :
m_requests(0), m_chunk(0)
{

}

void ClientSessionObserver::onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk)
{
    m_requests = requests; m_chunk = chunk;
}

void ClientSessionObserver::onSessionResult(uint64_t generation, uint64_t requestId, uint32_t product, uint32_t type, uint32_t status, const uint8_t* data, uint32_t size)
{

}

bool ClientSessionObserver::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    return true;
}

void ClientSessionObserver::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{

}

/** 核对回调重入、嵌套、异常和下一次拨号的来源彼此隔离
@return 各作用域分类符合独立预期时 0，否则 1
*/
static int CheckDialNestedDomains()
{
    for (uint32_t mode = 0; mode < 4; ++mode)
    {
        bool nestedChecked = false;
        /** 内层拨号后恢复外层原始宿主结果，配置失败和异常不得继承内层可重试状态
        @param [in] host 同步借用的虚拟宿主
        @return 外层配置的指定结果
        */
        std::function<int32_t(void*)> configure = [&](void* host) -> int32_t
        {
            g_clientRawDialStatus = UV_ECONNREFUSED;
            std::function<int32_t(void*)> empty;
            if (mode < 3)
            {
                NetClientDialOperation nested(empty);
                uint64_t peer = 0;
                const int32_t result = ClassifiedConnect<NetClientDialOperation>(host, "127.0.0.1", 1, &peer, 0);
                nestedChecked = result == UV_ECONNREFUSED && peer == 0 && DialRetryable(nested, 0);
            }
            else
            {
                // 无内层作用域时配置回调内的宿主调用同样不能改写外层元信息。
                uint64_t peer = 0;
                nestedChecked = ClassifiedConnect<NetClientDialOperation>(host, "127.0.0.1", 1, &peer, 0) == UV_ECONNREFUSED;
            }
            g_clientRawDialStatus = mode == 1 ? UV_ETIMEDOUT : UV_ENOMEM;
            if (mode == 2) { throw std::runtime_error("dial configure fixture"); }
            return mode == 0 ? NI_NO_MEMORY : NI_OK;
        };
        NetClientDialOperation outer(configure);
        uint64_t peer = 99;
        const int32_t status = ClassifiedConnect<NetClientDialOperation>(nullptr, "127.0.0.1", 1, &peer, 0);
        CHECK_RESOURCE(nestedChecked && peer == 0);
        CHECK_RESOURCE(outer.result(status) == (mode == 0 ? NI_NO_MEMORY :
            mode == 1 ? UV_ETIMEDOUT : mode == 2 ? NI_INVALID_STATE : UV_ENOMEM));
        CHECK_RESOURCE(DialRetryable(outer, 0) == (mode == 1));
    }
    g_clientRawDialStatus = 0;
    std::function<int32_t(void*)> empty;
    NetClientDialOperation clean(empty);
    uint64_t peer = 0;
    CHECK_RESOURCE(ClassifiedConnect<NetClientDialOperation>(nullptr, "127.0.0.1", 1, &peer, 0) == NI_OK &&
        peer == 1 && clean.result(NI_OK) == NI_OK && !DialRetryable(clean, 0));
    return 0;
}

/** 用真实 NetSession/NetWork 桥验证相同错误数值不能跨域推断重试
@param [in] remote 仅在本次同步建连借用的有效 TLS 与握手配置
@return 全部错误域及下一次作用域无残留时 0，否则 1
*/
static int CheckDialErrorDomains(const NetWorkClientOptions& remote)
{
    const int32_t raw[] = { UV_ECONNREFUSED, UV_ETIMEDOUT, UV_ENETUNREACH, UV_EHOSTUNREACH,
        UV_ENOMEM, UV_EACCES, UV_EINVAL, -1, UV_ECONNREFUSED, UV_ECONNREFUSED, 0 };
    for (uint32_t index = 0; index < sizeof(raw) / sizeof(raw[0]); ++index)
    {
        g_clientRawDialStatus = raw[index];
        g_clientRawDialCalls = 0;
        unsigned configured = 0;
        /** 注入配置域负值；即便数值恰好等于 UV 网络错误也不能重试
        @param [in] host 本次桥的宿主，同步借用
        @return 本场景配置结果
        */
        std::function<int32_t(void*)> configure = [&](void* host) -> int32_t
        {
            (void)host;
            ++configured;
            return index == 8 ? UV_ECONNREFUSED : index == 9 ? NI_NO_MEMORY : NI_OK;
        };
        NetTransport transport;
        NetSession session;
        ClientSessionObserver observer;
        CHECK_RESOURCE(session.bindChannel(&transport) == NI_OK);
        NetInterfaceHandshakeOptions limits = {};
        limits.m_platform = 1;
        limits.m_capabilities = 7;
        limits.m_maxRequests = 32;
        limits.m_maxChunk = 65536;
        limits.m_timeoutMs = 5000;
        limits.m_device[0] = 1;
        NetClientDialOperation operation(configure);
        const int32_t status = session.connect(remote.address, remote.port, remote.tls, limits, &observer);
        CHECK_RESOURCE(configured == 1 && g_clientRawDialCalls == (index == 8 || index == 9 ? 0U : 1U));
        CHECK_RESOURCE(status == (index == 10 ? NI_OK : NI_INVALID_STATE));
        CHECK_RESOURCE(operation.result(status) == (index == 8 ? UV_ECONNREFUSED : index == 9 ? NI_NO_MEMORY : status));
        CHECK_RESOURCE(DialRetryable(operation, 0) == (index < 4));
        session.shutdown();
    }
    g_clientRawDialStatus = 0;
    return CheckDialNestedDomains();
}

int TestClientDialPools()
{
    static int s_provider = 0;
    NetHostFunctions functions = {};
    functions.structSize = sizeof(functions);
    functions.version = 1;
    functions.context = &s_provider;
    functions.create = CreateHost;
    functions.connect = ConnectHost;
    functions.poll = HostZero;
    functions.write = WriteHost;
    functions.pauseRead = PeerZero;
    functions.close = PeerZero;
    functions.shutdown = HostZero;
    functions.destroy = HostZero;
    functions.localPort = HostCount;
    functions.peerCount = HostCount;
    functions.entropy = CSystem::secureRandomBytesCallback;
    CHECK_RESOURCE(NetWork::configureHost(functions) == NI_OK);
    NetClientSessionConfig config;
    unsigned grows = 0, calls = 0;
    config.m_dialHostPools.m_enabled = true;
    config.m_dialHostPools.m_pools.m_mail.initialCapacity = 0;
    /** 记录该位置真实物理邮箱增长次数
    @param [in] context 同步借用的增长上下文，本回调不修改
    @return 本次只增长一个物理槽
    */
    config.m_dialHostPools.m_pools.m_mail.growPolicy = [&](const LockFreeHashMapGrowContext& context) -> size_t
    {
        ++grows;
        return 1;
    };
    NetWorkHostPools invalid;
    invalid.m_deliveryBudget = 0;
    std::function<int32_t(void*)> empty;
    /** 核对本次真实宿主已应用模板，嵌套未取用模板仍须报告失败
    @param [in] host 同步借用的真实宿主，不保存指针
    @return 两项独立断言均成立时 NI_OK，否则 NI_INVALID_STATE
    */
    config.m_configureDialHost = [&](void* host) -> int32_t
    {
        ++calls;
        // 本次模板已取用；嵌套作用域中未建桥时显式预算不能被误报为已应用。
        if (NetClientDialOperation::apply(host) != NI_OK)
        {
            return NI_INVALID_STATE;
        }
        NetClientDialOperation nested(empty, &invalid);
        return nested.result(NI_OK) == NI_INVALID_STATE ? NI_OK : NI_INVALID_STATE;
    };
    NetClientGateway gateway(config, &invalid);
    CHECK_RESOURCE(g_clientOptions != nullptr && g_clientDial != nullptr);
    NetWorkClientOptions& remote = gateway.*g_clientOptions;
    remote.address = "127.0.0.1";
    remote.port = 1;
    remote.capabilities = 7;
    remote.maxRequests = 32;
    remote.maxChunk = 65536;
    remote.handshakeTimeoutMs = 5000;
    remote.device[0] = 1;
    remote.tls.hostname = "fixture.test";
    remote.tls.authority = kClientTestAuthority;
    remote.tls.authoritySize = sizeof(kClientTestAuthority);
    remote.tls.entropy = CSystem::secureRandomBytesCallback;
    CHECK_RESOURCE((gateway.*g_clientDial)() == NI_OK && calls == 1 && grows == 1);
    gateway.shutdown();
    return CheckDialErrorDomains(remote);
}

int TestClientHandshakeLimits()
{
    NetInterfaceHandshakeOptions server = {}, client = {};
    server.m_server = 1;
    server.m_capabilities = 5;
    server.m_maxRequests = 8;
    server.m_maxChunk = 8192;
    server.m_timeoutMs = 5000;
    server.m_nonce[0] = 2;
    client.m_platform = 1;
    client.m_capabilities = 7;
    client.m_maxRequests = 16;
    client.m_maxChunk = 16384;
    client.m_timeoutMs = 5000;
    client.m_device[0] = 1;
    NetInterfaceTlsOptions tls = {};
    tls.entropy = CSystem::secureRandomBytesCallback;
    ClientHandshakeChannel channel(server);
    ClientSessionObserver observer;
    NetSession session;
    CHECK_RESOURCE(session.negotiatedCapabilities() == 0 && session.bindChannel(&channel) == NI_OK);
    client.m_capabilities = 0;
    CHECK_RESOURCE(session.connect("127.0.0.1", 1, tls, client, &observer) == NI_INVALID_ARGUMENT && channel.m_listener == nullptr);
    client.m_capabilities = 7;
    CHECK_RESOURCE(session.connect("127.0.0.1", 1, tls, client, &observer) == NI_OK && session.negotiatedCapabilities() == 0);
    channel.m_listener->onReady(1);
    NetInterfaceFrame reply = {};
    CHECK_RESOURCE(channel.m_server.peekOutput(reply) == NI_READY && channel.m_listener->onFrame(1, reply));
    CHECK_RESOURCE(session.negotiatedCapabilities() == 5 && observer.m_requests == 8 && observer.m_chunk == 8192);
    NetClientResourceConfig resources;
    NetClientSessionConfig& local = resources.m_session;
    const NetInterfaceHandshakeOptions missing = local.localHandshake(0, 8, 8192);
    CHECK_RESOURCE(!NetInterfaceHandshake::validLimits(missing.m_capabilities, missing.m_maxRequests, missing.m_maxChunk, missing.m_timeoutMs));
    NetInterfaceHandshakeOptions offer = local.localHandshake(session.negotiatedCapabilities(), observer.m_requests, observer.m_chunk);
    CHECK_RESOURCE(offer.m_capabilities == 5 && offer.m_maxRequests == 8 && offer.m_maxChunk == 8192);
    local.m_localCapabilities = 3;
    local.m_localRequestsPerPeer = 4;
    local.m_localChunkBytes = 4096;
    CHECK_RESOURCE(resources.valid());
    offer = local.localHandshake(session.negotiatedCapabilities(), observer.m_requests, observer.m_chunk);
    CHECK_RESOURCE(offer.m_capabilities == 1 && offer.m_maxRequests == 4 && offer.m_maxChunk == 4096);
    local.m_localCapabilities = 6;
    CHECK_RESOURCE(!resources.valid());
    local.m_localCapabilities = 1;
    local.m_localChunkBytes = 1023;
    CHECK_RESOURCE(!resources.valid());
    session.close();
    CHECK_RESOURCE(session.negotiatedCapabilities() == 0);
    session.shutdown();
    CHECK_RESOURCE(session.negotiatedCapabilities() == 0);
    return 0;
}