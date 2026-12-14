#include "NetSenderMacro.h"
#include "NetSenderIpc.h"
#include "NetSenderMemory.h"
#include "NetSenderGatewayState.h"
#include "NetSenderLocalHub.h"
#include "NetSenderDesktopBackend.h"
#include "NetSenderGatewayLaunch.h"
#include <cstring>
#include "CSystem/CSystemAPI.h"

/** 记录桌面门面最近一次配置或提交结果
@param [in,out] client 有效客户端保存结果，空指针仅返回结果
@param [in] result 本次操作的返回码
@return 原返回码
*/
static int32_t SenderResult(NetSenderGatewayState* client, int32_t result)
{
    if (client != nullptr)
    {
        client->m_lastError = result;
    }
    return result;
}

/** 保存提交结果，并提示当前执行者推进已经接纳的工作
@param [in,out] client 本次提交所属客户端
@param [in] result 提交入口返回码
@return 原返回码
*/
static int32_t SenderSubmissionResult(NetSenderGatewayState* client, int32_t result)
{
    if (result == NI_OK)
    {
        NetExecution::progress();
    }
    return SenderResult(client, result);
}

/** 将同一组公开客户端握手设置传给直连和服务连接
@param [in] network 已校验版本的客户端参数
@return 值复制的握手参数，不借用设备字节
*/
static NetInterfaceHandshakeOptions SenderHandshake(const NetWorkClientOptions& network)
{
    NetInterfaceHandshakeOptions handshake = {};
    handshake.m_platform = network.platform;
    handshake.m_capabilities = network.capabilities;
    handshake.m_maxRequests = network.maxRequests;
    handshake.m_maxChunk = network.maxChunk;
    handshake.m_timeoutMs = network.handshakeTimeoutMs;
    std::memcpy(handshake.m_device, network.device, sizeof(handshake.m_device));
    return handshake;
}

/** 在解绑旧通道和发现网关之前检查两个入口共用的客户端握手参数
@param [in,out] client 已登记租约和收件箱的客户端
@param [in] network 已校验结构版本和平台的客户端设置
@return NI_OK 表示旧通道已解绑，可开始准备本次运输
*/
static int32_t SenderPrepareConnection(NetSenderGatewayState& client, const NetWorkClientOptions& network)
{
    // 活跃会话仍借用旧通道，保持既有状态错误的优先级。
    if (!client.m_dispatch.quiescent())
    {
        return NI_INVALID_STATE;
    }
    const uint8_t emptyDevice[sizeof(network.device)] = {};
    NetInterfaceTlsOptions tls = {};
    if (network.tls.server != 0 || !tls.setHandshakeTimeout(network.tls.handshakeTimeoutMs) ||
        !NetInterfaceHandshake::validLimits(network.capabilities, network.maxRequests, network.maxChunk, network.handshakeTimeoutMs) ||
        std::memcmp(network.device, emptyDevice, sizeof(emptyDevice)) == 0)
    {
        return NI_INVALID_ARGUMENT;
    }
    return client.m_session.bindChannel(nullptr);
}

/** 将已启动的会话绑定提交代次，提交端无法启动时收敛已接纳的会话
@param [in,out] client 已准备监听者的客户端
@param [in] product 直连为零，服务连接为本代目标
@return NI_OK或提交层启动错误
*/
static int32_t SenderStartDispatch(NetSenderGatewayState* client, uint32_t product)
{
    const int32_t result = client->m_dispatch.started(client->m_session.generation(), product);
    if (result != NI_OK)
    {
        client->m_dispatch.shutdown();
    }
    return result;
}

NetSenderIpc::NetSenderIpc()
{

}

NetSenderIpc::~NetSenderIpc()
{

}

NetSenderIpc& NetSenderIpc::instance()
{
    static NetSenderIpc s_instance;
    return s_instance;
}

int32_t NetSenderIpc::createClient(NetSenderGatewayState*& client)
{
    return NetSenderDesktopBackend::createClient(client, NetSenderDesktopConfig());
}

int32_t NetSenderIpc::prepareGateway(NetSenderGatewayState* client, bool useMemoryProfile)
{
    if (client == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (client->m_dispatch.executing())
    {
        return SenderResult(client, NI_INVALID_STATE);
    }
    try
    {
        if (!client->m_receiverLease)
        {
            const int32_t acquired = NetSenderLocalHub::instance().acquire(useMemoryProfile);
            if (acquired != NI_OK)
            {
                return SenderResult(client, acquired);
            }
            client->m_receiverLease = true;
        }
        if (!client->m_registered)
        {
            const int32_t attached = NetSenderLocalHub::instance().attach(&client->m_inbox);
            if (attached != NI_OK)
            {
                NetSenderLocalHub::instance().release();
                client->m_receiverLease = false;
                return SenderResult(client, attached);
            }
            client->m_registered = true;
        }
        client->m_lastError = NI_OK;
        return NI_OK;
    }
    catch (...)
    {
        return SenderResult(client, NI_NO_MEMORY);
    }
}

int32_t NetSenderIpc::connectGateway(NetSenderGatewayState* client, const NetSenderGatewayOptions& options, NetSessionListener* listener)
{
    if (client == nullptr || !client->m_receiverLease || !client->m_registered)
    {
        return SenderResult(client, NI_INVALID_STATE);
    }
    if (options.m_network.structSize != sizeof(NetWorkClientOptions) || options.m_network.version != 1 ||
        options.m_localGatewayPid != 0 || options.m_network.platform < 1 || options.m_network.platform > 3 || listener == nullptr)
    {
        client->m_lastError = NI_INVALID_ARGUMENT;
        return client->m_lastError;
    }
    const int32_t prepared = SenderPrepareConnection(*client, options.m_network);
    if (prepared != NI_OK)
    {
        return SenderResult(client, prepared);
    }
    try
    {
        const NetInterfaceHandshakeOptions handshake = SenderHandshake(options.m_network);
        client->m_serviceFactory.reset();
        const int32_t pid = client->m_backendPid;
        client->m_channel.reset(new NetSenderClientChannel(client->m_inbox, pid, client->m_config, true));
        const int32_t bound = client->m_session.bindChannel(client->m_channel.get());
        if (bound != NI_OK)
        {
            client->m_lastError = bound;
            return bound;
        }
        client->m_lastError = client->m_dispatch.prepare(listener);
        if (client->m_lastError != NI_OK)
        {
            return client->m_lastError;
        }
        client->m_lastError = client->m_session.connect("local", 1, NetSenderGatewayState::clientTls(options.m_network.tls), handshake, client->m_dispatch.listener());
        if (client->m_lastError == NI_OK)
        {
            client->m_lastError = SenderStartDispatch(client, 0);
        }
        return client->m_lastError;
    }
    catch (...)
    {
        return SenderResult(client, NI_NO_MEMORY);
    }
}

int32_t NetSenderIpc::connectServiceGateway(NetSenderGatewayState* client, uint32_t product, const NetSenderGatewayOptions& options, NetSessionListener* listener)
{
    if (client == nullptr || !client->m_receiverLease || !client->m_registered)
    {
        return SenderResult(client, NI_INVALID_STATE);
    }
    if (product == 0 || product > INT32_MAX || listener == nullptr || options.m_network.structSize != sizeof(NetWorkClientOptions) || options.m_network.version != 1 ||
        options.m_localGatewayPid != 0 || options.m_network.platform < 1 || options.m_network.platform > 3)
    {
        client->m_lastError = NI_INVALID_ARGUMENT;
        return NI_INVALID_ARGUMENT;
    }
    const int32_t prepared = SenderPrepareConnection(*client, options.m_network);
    if (prepared != NI_OK)
    {
        return SenderResult(client, prepared);
    }
    try
    {
        const NetInterfaceHandshakeOptions handshake = SenderHandshake(options.m_network);
        client->m_serviceFactory.reset(new NetSenderGatewayTransportFactory(client->m_inbox, client->m_backendPid, client->m_config));
        const int32_t acquired = client->m_serviceFactory->prepareGateway();
        if (acquired != NI_OK) { return SenderResult(client, acquired); }
        client->m_lastError = client->m_dispatch.prepare(listener);
        if (client->m_lastError != NI_OK)
        {
            return client->m_lastError;
        }
        client->m_lastError = client->m_session.connectService(product, "local", 1,
            NetSenderGatewayState::clientTls(options.m_network.tls), handshake, client->m_dispatch.listener(), client->m_serviceFactory.get());
        if (client->m_lastError == NI_OK)
        {
            client->m_serviceProduct = product;
            client->m_lastError = SenderStartDispatch(client, product);
        }
        return client->m_lastError;
    }
    catch (...)
    {
        return SenderResult(client, NI_NO_MEMORY);
    }
}

int32_t NetSenderIpc::configureConnectionPools(NetSenderGatewayState* client, const NetConnectionPoolConfig& config)
{
    if (client == nullptr || !client->m_receiverLease || !client->m_registered || !client->m_dispatch.quiescent())
    {
        return SenderResult(client, NI_INVALID_STATE);
    }
    client->m_lastError = client->m_session.configureConnectionPools(config);
    return client->m_lastError;
}

int32_t NetSenderIpc::configureRequestPool(NetSenderGatewayState* client, const LockFreeHashMapPoolConfig& config)
{
    if (client == nullptr || !client->m_receiverLease || !client->m_registered || !client->m_dispatch.quiescent())
    {
        return SenderResult(client, NI_INVALID_STATE);
    }
    client->m_lastError = client->m_session.configureRequestPool(config);
    return client->m_lastError;
}

int32_t NetSenderIpc::configureSubmissionPools(NetSenderGatewayState* client, const NetSenderSubmissionPools& pools)
{
    if (client == nullptr || !client->m_receiverLease || !client->m_registered || !client->m_dispatch.quiescent())
    {
        return SenderResult(client, NI_INVALID_STATE);
    }
    client->m_lastError = client->m_dispatch.submission().configurePools(pools);
    return client->m_lastError;
}

int32_t NetSenderIpc::configureCompression(NetSenderGatewayState* client, const uint32_t* types, uint32_t count)
{
    if (client == nullptr || !client->m_receiverLease || !client->m_registered)
    {
        return SenderResult(client, NI_INVALID_STATE);
    }
    client->m_lastError = client->m_session.configureCompression(types, count);
    return client->m_lastError;
}

int32_t NetSenderIpc::pollGateway(NetSenderGatewayState* client)
{
    if (client == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (client->m_dispatch.executing())
    {
        return SenderResult(client, NI_INVALID_STATE);
    }
    NetSenderGatewayLaunch::advance();
    return client->m_dispatch.poll() ? NI_READY : NI_OK;
}

int32_t NetSenderIpc::beginRequest(NetSenderGatewayState* client, uint32_t product, uint32_t type, uint32_t timeoutMs, uint64_t& requestId)
{
    requestId = 0;
    if (client == nullptr)
    {
        return NI_INVALID_STATE;
    }
    if (client->m_session.serviceMode() && client->m_serviceProduct != 0 && product != client->m_serviceProduct)
    {
        client->m_lastError = NI_INVALID_ARGUMENT;
        return NI_INVALID_ARGUMENT;
    }
    return SenderSubmissionResult(client, client->m_dispatch.submission().begin(product, type, timeoutMs, requestId));
}

int32_t NetSenderIpc::postRequest(NetSenderGatewayState* client, uint64_t requestId, const uint8_t* bytes, uint32_t size)
{
    if (client == nullptr)
    {
        return NI_INVALID_STATE;
    }
    return SenderSubmissionResult(client, client->m_dispatch.submission().send(requestId, bytes, size));
}

int32_t NetSenderIpc::cancelRequest(NetSenderGatewayState* client, uint64_t requestId)
{
    if (client == nullptr)
    {
        return NI_INVALID_STATE;
    }
    return SenderSubmissionResult(client, client->m_dispatch.submission().cancel(requestId));
}

int32_t NetSenderIpc::postData(NetSenderGatewayState* client, const NetInterfaceFrame& frame)
{
    if (client == nullptr)
    {
        return NI_INVALID_STATE;
    }
    return SenderSubmissionResult(client, client->m_dispatch.submission().data(frame));
}

void NetSenderIpc::closeGateway(NetSenderGatewayState* client, int32_t reason)
{
    if (client != nullptr)
    {
        NetSenderSubmission& submission = client->m_dispatch.submission();
        int32_t previous = NI_OK;
        const bool firstClose = !submission.closeRequested(previous) && !client->m_session.quiescent();
        submission.close(reason);
        if (firstClose)
        {
            NetExecution::progress();
        }
    }
}

void NetSenderIpc::uninitGateway(NetSenderGatewayState* client)
{
    closeGateway(client, 0);
}

int32_t NetSenderIpc::destroyClient(NetSenderGatewayState*& client)
{
    if (client != nullptr && !client->m_dispatch.quiescent())
    {
        client->m_lastError = NI_INVALID_STATE;
        return NI_INVALID_STATE;
    }
    if (client != nullptr && client->m_registered)
    {
        NetSenderLocalHub::instance().detach(&client->m_inbox);
    }
    if (client != nullptr && client->m_receiverLease)
    {
        NetSenderLocalHub::instance().release();
    }
    delete client;
    client = nullptr;
    return NI_OK;
}

bool NetSenderIpc::gatewayReady(NetSenderGatewayState* client) const
{
    uint64_t generation = 0; bool ready = false;
    if (client != nullptr)
    {
        client->m_dispatch.submission().state(generation, ready);
    }
    return ready;
}

uint64_t NetSenderIpc::gatewayGeneration(NetSenderGatewayState* client) const
{
    uint64_t generation = 0; bool ready = false;
    if (client != nullptr)
    {
        client->m_dispatch.submission().state(generation, ready);
    }
    return generation;
}

int32_t NetSenderIpc::lastGatewayError(NetSenderGatewayState* client) const
{
    return client != nullptr ? client->m_lastError : NI_INVALID_STATE;
}

int32_t NetSenderIpc::sendRequest(NetSenderGatewayState* client, uint64_t requestId, const uint8_t* bytes, uint32_t size)
{
    if (client == nullptr)
    {
        return NI_INVALID_STATE;
    }
    client->m_lastError = client->m_dispatch.sendRequest(requestId, bytes, size);
    return client->m_lastError;
}

int32_t NetSenderIpc::sendData(NetSenderGatewayState* client, const NetInterfaceFrame& frame)
{
    if (client == nullptr)
    {
        return NI_INVALID_STATE;
    }
    client->m_lastError = client->m_dispatch.sendData(frame);
    return client->m_lastError;
}

int32_t NetSenderIpc::gatewayState(NetSenderGatewayState* client, uint64_t& generation, bool& ready)
{
    generation = 0;
    ready = false;
    if (client == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    client->m_dispatch.submission().state(generation, ready);
    return NI_OK;
}

int32_t NetSenderIpc::beginSendRequest(NetSenderGatewayState* client, uint64_t requestId, const uint8_t* bytes, uint32_t size, uint64_t& ticket)
{
    if (NetSenderMemory::overlaps(&ticket, sizeof(ticket), bytes, size))
    {
        return SenderResult(client, NI_INVALID_ARGUMENT);
    }
    ticket = 0;
    if (client == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (client->m_dispatch.executing())
    {
        return SenderResult(client, NI_INVALID_STATE);
    }
    try
    {
        const int32_t capability = client->m_session.outputState();
        if (capability < 0)
        {
            return SenderResult(client, capability);
        }
        return SenderSubmissionResult(client, client->m_dispatch.submission().sendSynchronous(requestId, bytes, size, ticket));
    }
    catch (...)
    {
        return SenderResult(client, NI_NO_MEMORY);
    }
}

int32_t NetSenderIpc::beginSendData(NetSenderGatewayState* client, const NetInterfaceFrame& frame, uint64_t& ticket)
{
    if (NetSenderMemory::overlaps(&ticket, sizeof(ticket), &frame, sizeof(frame)) ||
        NetSenderMemory::overlaps(&ticket, sizeof(ticket), frame.m_payload, frame.m_payloadSize))
    {
        return SenderResult(client, NI_INVALID_ARGUMENT);
    }
    ticket = 0;
    if (client == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (client->m_dispatch.executing())
    {
        return SenderResult(client, NI_INVALID_STATE);
    }
    try
    {
        const int32_t capability = client->m_session.outputState();
        if (capability < 0)
        {
            return SenderResult(client, capability);
        }
        return SenderSubmissionResult(client, client->m_dispatch.submission().dataSynchronous(frame, ticket));
    }
    catch (...)
    {
        return SenderResult(client, NI_NO_MEMORY);
    }
}

int32_t NetSenderIpc::sendResult(NetSenderGatewayState* client, uint64_t ticket)
{
    if (client == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        return client->m_dispatch.submission().synchronousResult(ticket, true);
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

NetFileProtocol& NetSenderIpc::fileProtocol()
{
    static NetFileProtocol s_protocol;
    return s_protocol;
}

uint32_t NetSenderIpc::pointerBytes()
{
    return static_cast<uint32_t>(sizeof(void*));
}

int32_t NetSenderIpc::randomBytes(uint8_t* output, uint32_t size)
{
    if ((output == nullptr && size != 0) || size > 8192)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (size == 0)
    {
        return NI_OK;
    }
    try
    {
        if (CSystem::secureRandomBytes(output, size))
        {
            return NI_OK;
        }
    }
    catch (...)
    {
        // 熵源失败时统一清理有效输出，不能将未完成数据用于密码学用途
    }
    volatile uint8_t* target = output;
    for (uint32_t index = 0; index < size; ++index)
    {
        target[index] = 0;
    }
    return NI_INVALID_STATE;
}

NetSenderDesktopBackend& NetSenderIpc::backend()
{
    static NetSenderDesktopBackend s_backend;
    return s_backend;
}

int32_t NetSenderIpc::configureWorkers(uint32_t count)
{
    return count == 0 ? NI_INVALID_ARGUMENT : (count == 1 ? NI_OK : NI_NOT_SUPPORTED);
}

int32_t NetSenderIpc::configureDispatch(NetSenderGatewayState* client, bool parallel)
{
    (void)parallel;
    if (client == nullptr) { return NI_INVALID_ARGUMENT; }
    return SenderResult(client, client->m_registered && client->m_receiverLease &&
        client->m_dispatch.quiescent() && gatewayGeneration(client) == 0 ? NI_OK : NI_INVALID_STATE);
}