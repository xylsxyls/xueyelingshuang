#include "NetWorkMacro.h"
#include "NetWorkClientState.h"
#include "NetWorkWorker.h"
#include "NetWork.h"
#include "NetWorkSenderState.h"
#include "NetWorkTicket.h"
#include "NetWorkHostBridge.h"
#ifndef __EMSCRIPTEN__
#include "NetNativeFileIo.h"
#endif

#include "NetHostSocket.h"
#include <memory>
#include <new>

// 文件工厂在静止期登记一次，成功安装本模块原生工厂后保留到进程退出。
static bool g_nativeFileIoConfigured = false;

NetWork::NetWork()
{

}

NetWork::~NetWork()
{

}

NetWork& NetWork::instance()
{
    static NetWork s_instance;
    return s_instance;
}

int32_t NetWork::clientCreate(const NetWorkClientCallbacks* callbacks, NetWorkClientHandle* handle)
{
    try
    {
        return clientCreate(callbacks, handle, NetPeerConfig());
    }
    catch (...)
    {
        if (handle != nullptr)
        {
            *handle = nullptr;
        }
        return NI_NO_MEMORY;
    }
}

int32_t NetWork::clientCreate(const NetWorkClientCallbacks* callbacks, NetWorkClientHandle* handle, const NetPeerConfig& config)
{
    if (handle != nullptr)
    {
        *handle = nullptr;
    }
    if (handle == nullptr || callbacks == nullptr || callbacks->structSize != sizeof(*callbacks) || callbacks->version != 1 ||
        callbacks->ready == nullptr || callbacks->result == nullptr || callbacks->frame == nullptr || callbacks->closed == nullptr || !config.valid())
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        std::unique_ptr<NetWorkClientOpaque> client(new NetWorkClientOpaque(*callbacks));

        NetInterfaceClientCallbacks table = *callbacks;
        table.context = client.get();
        table.ready = NetWorkClientOpaque::ready;
        table.result = NetWorkClientOpaque::result;
        table.frame = NetWorkClientOpaque::frame;
        table.closed = NetWorkClientOpaque::closed;
        int32_t result = NI_OK;
#ifndef __EMSCRIPTEN__
        result = NetWork::configureNativeFileIo();
#endif
        if (result == NI_OK)
        {
            NetWorkClientPreparation preparation = { *client, config };
            NetPeerConfig parameters(config);
            parameters.m_context = &preparation;
            parameters.m_configure = NetWorkClientOpaque::configurePeer;
            result = NetPeer::instance().clientCreate(&table, &client->m_peer, parameters);
        }
        if (result != NI_OK)
        {
            return result;
        }
        *handle = client.release();
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t NetWork::clientDestroy(NetWorkClientHandle handle)
{
    try
    {
        if (handle == nullptr)
        {
            return NI_OK;
        }
        // 这里只回收已完成任务；活跃时不等待，且禁止在自己的回调中join。
        const int32_t reaped = handle->reap();
        if (reaped != NI_OK)
        {
            return reaped;
        }
        if (handle->m_peer)
        {
            /** 在所属执行者内销毁捕获的客户端，无显式参数
            @return 底层 clientDestroy 的实际结果，失败由外层保留句柄
            */
            const int32_t destroyed = handle->m_worker ?
                handle->m_worker->invoke([&]() { return NetPeer::instance().clientDestroy(handle->m_peer); }) :
                NetPeer::instance().clientDestroy(handle->m_peer);
            if (destroyed != NI_OK)
            {
                return destroyed;
            }
            handle->m_peer = nullptr;
        }
        const int32_t released = NetWorkWorker::release(handle->m_worker);
        if (released != NI_OK)
        {
            return released;
        }
        delete handle;
        return NI_OK;
    }
    catch (const std::bad_alloc&)
    {
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

int32_t NetWork::clientConfigureConnectionPools(NetWorkClientHandle handle, const NetConnectionPoolConfig& config)
{
    if (handle == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (handle->m_running.load() || handle->onOwner())
    {
        return NI_INVALID_STATE;
    }
    return NetPeer::instance().clientConfigureConnectionPools(handle->m_peer, config);
}

int32_t NetWork::clientConfigureRequestPool(NetWorkClientHandle handle, const LockFreeHashMapPoolConfig& config)
{
    if (handle == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (handle->m_running.load() || handle->onOwner())
    {
        return NI_INVALID_STATE;
    }
    return NetPeer::instance().clientConfigureRequestPool(handle->m_peer, config);
}

int32_t NetWork::clientConfigureSubmissionPools(NetWorkClientHandle handle, const NetSenderSubmissionPools& pools)
{
    return clientConfigureSubmissionPools(handle, pools, NetSenderSubmissionOptions());
}

int32_t NetWork::clientConfigureSubmissionPools(NetWorkClientHandle handle, const NetSenderSubmissionPools& pools,
    const NetSenderSubmissionOptions& options)
{
    if (handle == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (handle->m_running.load() || handle->onOwner())
    {
        return NI_INVALID_STATE;
    }
    return NetPeer::instance().clientConfigureSubmissionPools(handle->m_peer, pools, options);
}

int32_t NetWork::clientConfigureCompression(NetWorkClientHandle handle, const uint32_t* types, uint32_t count)
{
    try
    {
        if (handle == nullptr)
        {
            return NI_INVALID_ARGUMENT;
        }
        if (handle->m_running.load())
        {
            return NI_INVALID_STATE;
        }
        return NetPeer::instance().clientConfigureCompression(handle->m_peer, types, count);
    }
    catch (const std::bad_alloc&)
    {
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

int32_t NetWork::clientConfigureGateways(NetWorkClientHandle handle, const char* seeds, const char* cachePath)
{
    try
    {
        if (handle == nullptr)
        {
            return NI_INVALID_ARGUMENT;
        }
        if (handle->m_running.load())
        {
            return NI_INVALID_STATE;
        }
        return NetPeer::instance().clientConfigureGateways(handle->m_peer, seeds, cachePath);
    }
    catch (const std::bad_alloc&)
    {
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

/** 静止生命期owner接纳连接，再把唯一Peer所有权交给CTask
@param [in] handle 已验证句柄
@param [in] product 0为直连，非0为逻辑服务
@param [in] options 调用时借用的配置
@return OK或明确未接纳错误
*/
static int32_t NetWorkConnect(NetWorkClientHandle handle, uint32_t product, const NetWorkClientOptions* options)
{
    if (handle == nullptr || options == nullptr || options->structSize != sizeof(*options) || options->version != 1)
    {
        return NI_INVALID_ARGUMENT;
    }
    const int32_t reaped = handle->reap();
    if (reaped != NI_OK)
    {
        return reaped;
    }
    if (!handle->m_peer)
    {
        return NI_INVALID_STATE;
    }
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    // NetWork 的协议执行者需要独立线程；单线程宿主通过 NetPeer 驱动会话。
    (void)product;
    (void)options;
    return NI_NOT_SUPPORTED;
#else
    const bool firstWorker = !handle->m_worker;
    int32_t status = NI_OK;
    if (firstWorker)
    {
        handle->m_worker = NetWorkWorker::acquire(handle->m_parallel, status);
    }
    if (!handle->m_worker)
    {
        return status;
    }
    try
    {
        /** 在捕获的执行者内准备并启动客户端，无显式参数
        @return 准备失败原样返回；其余返回实际建连结果，并登记仍需推进的客户端
        */
        status = handle->m_worker->invoke([&]() {
            const int32_t prepared = handle->m_worker->prepareClient();
            if (prepared != NI_OK)
            {
                return prepared;
            }
            const int32_t connected = product == 0 ? NetPeer::instance().clientConnect(handle->m_peer, options) :
                NetPeer::instance().clientConnectService(handle->m_peer, product, options);
            if (connected == NI_OK || NetPeer::instance().clientPoll(handle->m_peer) != NI_OK)
            {
                handle->m_worker->add(handle, connected != NI_OK);
            }
            return connected;
        });
    }
    catch (const std::bad_alloc&)
    {
        status = NI_NO_MEMORY;
    }
    catch (...)
    {
        status = NI_INVALID_STATE;
    }
    if (status != NI_OK && firstWorker)
    {
        handle->m_releaseFailedWorker = true;
        handle->reap();
    }
    return status;
#endif
}

int32_t NetWork::clientConnect(NetWorkClientHandle handle, const NetWorkClientOptions* options)
{
    try
    {
        return NetWorkConnect(handle, 0, options);
    }
    catch (const std::bad_alloc&)
    {
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

int32_t NetWork::clientConnectService(NetWorkClientHandle handle, uint32_t product, const NetWorkClientOptions* options)
{
    try
    {
        if (product == 0 || product > INT32_MAX)
        {
            return NI_INVALID_ARGUMENT;
        }
        return NetWorkConnect(handle, product, options);
    }
    catch (const std::bad_alloc&)
    {
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

int32_t NetWork::clientPoll(NetWorkClientHandle handle)
{
    try
    {
        if (handle == nullptr)
        {
            return NI_INVALID_ARGUMENT;
        }
        if (handle->onOwner())
        {
            return NI_INVALID_STATE;
        }
        // 观察不会调用Peer；定时推进和回调不依赖调用者继续poll。
        return handle->m_running.load() ? NI_READY : NI_OK;
    }
    catch (const std::bad_alloc&)
    {
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

int32_t NetWork::clientBegin(NetWorkClientHandle handle, uint32_t product, uint32_t type, uint32_t timeoutMs, uint64_t* requestId)
{
    try
    {
        if (requestId != nullptr)
        {
            *requestId = 0;
        }
        if (handle == nullptr || requestId == nullptr)
        {
            return NI_INVALID_ARGUMENT;
        }
        return handle->m_submission.begin(product, type, timeoutMs, *requestId);
    }
    catch (const std::bad_alloc&)
    {
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

int32_t NetWork::clientPost(NetWorkClientHandle handle, uint64_t requestId, const uint8_t* bytes, uint32_t size)
{
    try
    {
        return handle == nullptr ? NI_INVALID_ARGUMENT : handle->m_submission.send(requestId, bytes, size);
    }
    catch (const std::bad_alloc&)
    {
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

int32_t NetWork::clientCancel(NetWorkClientHandle handle, uint64_t requestId)
{
    try
    {
        return handle == nullptr ? NI_INVALID_ARGUMENT : handle->m_submission.cancel(requestId);
    }
    catch (const std::bad_alloc&)
    {
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

int32_t NetWork::clientPostData(NetWorkClientHandle handle, const NetInterfaceFrame* frame)
{
    try
    {
        return handle == nullptr || frame == nullptr ? NI_INVALID_ARGUMENT : handle->m_submission.data(*frame);
    }
    catch (const std::bad_alloc&)
    {
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

int32_t NetWork::clientClose(NetWorkClientHandle handle, int32_t reason)
{
    try
    {
        if (handle == nullptr)
        {
            return NI_INVALID_ARGUMENT;
        }
        handle->m_submission.close(reason);
        return NI_OK;
    }
    catch (const std::bad_alloc&)
    {
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

int32_t NetWork::clientState(NetWorkClientHandle handle, uint64_t* generation, int32_t* ready)
{
    try
    {
        if (generation != nullptr)
        {
            *generation = 0;
        }
        if (ready != nullptr)
        {
            *ready = 0;
        }
        if (handle == nullptr || generation == nullptr || ready == nullptr)
        {
            return NI_INVALID_ARGUMENT;
        }
        bool value = false;
        handle->m_submission.state(*generation, value);
        *ready = value ? 1 : 0;
        return NI_OK;
    }
    catch (const std::bad_alloc&)
    {
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

uint32_t NetWork::pointerBytes()
{
    return static_cast<uint32_t>(sizeof(void*));
}

int32_t NetWork::createClient(NetWorkSenderState*& client)
{
    if (client != nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        client = new NetWorkSenderState();
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t NetWork::prepareGateway(NetWorkSenderState* client)
{
    if (client == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (client->m_preparing)
    {
        client->m_lastError = NI_INVALID_STATE;
        return NI_INVALID_STATE;
    }
    try
    {
        if (client->m_client != nullptr)
        {
            const int32_t result = client->m_client->onOwner() ? NI_INVALID_STATE : NI_OK;
            client->m_lastError = result;
            return result;
        }
        return prepareGateway(client, NetPeerConfig());
    }
    catch (...)
    {
        client->m_lastError = NI_NO_MEMORY;
        return NI_NO_MEMORY;
    }
}

int32_t NetWork::prepareGateway(NetWorkSenderState* client, const NetPeerConfig& config)
{
    if (client == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (client->m_preparing || client->m_client != nullptr)
    {
        client->m_lastError = NI_INVALID_STATE;
        return NI_INVALID_STATE;
    }
    const NetInterfaceClientCallbacks callbacks = client->callbacks();
    client->m_preparing = true;
    const int32_t result = clientCreate(&callbacks, &client->m_client, config);
    client->m_preparing = false;
    client->m_lastError = result;
    return result;
}

/** 在生命期owner上验证可更换监听者，不阻塞等待工作线程
@param [in] state 已准备适配或空
@param [in] options 完整连接配置
@param [in] listener 借用至连接及回调收敛
@return OK或明确错误
*/
static int32_t NetWorkSenderPrepareConnect(NetWorkSenderState* state, const NetSenderGatewayOptions& options, NetSessionListener* listener)
{
    if (state == nullptr || state->m_client == nullptr)
    {
        return NI_INVALID_STATE;
    }
    if (listener == nullptr || options.m_localGatewayPid != 0 || options.m_network.structSize != sizeof(NetInterfaceClientOptions) || options.m_network.version != 1)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (NetWork::instance().clientPoll(state->m_client) != NI_OK)
    {
        return NI_INVALID_STATE;
    }
    state->m_listener = listener;
    return NI_OK;
}

int32_t NetWork::connectGateway(NetWorkSenderState* client, const NetSenderGatewayOptions& options, NetSessionListener* listener)
{
    int32_t result = NetWorkSenderPrepareConnect(client, options, listener);
    if (result == NI_OK)
    {
        result = NetWork::instance().clientConnect(client->m_client, &options.m_network);
        if (result != NI_OK)
        {
            client->m_listener = nullptr;
        }
    }
    if (client != nullptr)
    {
        client->m_lastError.store(result, std::memory_order_relaxed);
    }
    return result;
}

int32_t NetWork::connectServiceGateway(NetWorkSenderState* client, uint32_t product, const NetSenderGatewayOptions& options, NetSessionListener* listener)
{
    int32_t result = NetWorkSenderPrepareConnect(client, options, listener);
    if (result == NI_OK)
    {
        result = NetWork::instance().clientConnectService(client->m_client, product, &options.m_network);
        if (result != NI_OK)
        {
            client->m_listener = nullptr;
        }
    }
    if (client != nullptr)
    {
        client->m_lastError.store(result, std::memory_order_relaxed);
    }
    return result;
}

int32_t NetWork::configureConnectionPools(NetWorkSenderState* client, const NetConnectionPoolConfig& config)
{
    if (client == nullptr)
    {
        return NI_INVALID_STATE;
    }
    const int32_t result = client->m_client == nullptr ? NI_INVALID_STATE : clientConfigureConnectionPools(client->m_client, config);
    client->m_lastError.store(result, std::memory_order_relaxed);
    return result;
}

int32_t NetWork::configureRequestPool(NetWorkSenderState* client, const LockFreeHashMapPoolConfig& config)
{
    if (client == nullptr)
    {
        return NI_INVALID_STATE;
    }
    const int32_t result = client->m_client == nullptr ? NI_INVALID_STATE : clientConfigureRequestPool(client->m_client, config);
    client->m_lastError.store(result, std::memory_order_relaxed);
    return result;
}

int32_t NetWork::configureSubmissionPools(NetWorkSenderState* client, const NetSenderSubmissionPools& pools)
{
    return configureSubmissionPools(client, pools, NetSenderSubmissionOptions());
}

int32_t NetWork::configureSubmissionPools(NetWorkSenderState* client, const NetSenderSubmissionPools& pools,
    const NetSenderSubmissionOptions& options)
{
    if (client == nullptr)
    {
        return NI_INVALID_STATE;
    }
    const int32_t result = client->m_client == nullptr ? NI_INVALID_STATE : clientConfigureSubmissionPools(client->m_client, pools, options);
    client->m_lastError.store(result, std::memory_order_relaxed);
    return result;
}

int32_t NetWork::configureCompression(NetWorkSenderState* client, const uint32_t* types, uint32_t count)
{
    const int32_t result = client == nullptr || client->m_client == nullptr ? NI_INVALID_STATE : NetWork::instance().clientConfigureCompression(client->m_client, types, count);
    if (client != nullptr)
    {
        client->m_lastError.store(result, std::memory_order_relaxed);
    }
    return result;
}

int32_t NetWork::pollGateway(NetWorkSenderState* client)
{
    if (client == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (client->m_client == nullptr)
    {
        return NI_OK;
    }
    const int32_t result = clientPoll(client->m_client);
    if (result < 0)
    {
        client->m_lastError.store(result, std::memory_order_relaxed);
    }
    return result;
}

int32_t NetWork::beginRequest(NetWorkSenderState* client, uint32_t product, uint32_t type, uint32_t timeoutMs, uint64_t& id)
{
    id = 0;
    const int32_t result = client == nullptr || client->m_client == nullptr ? NI_INVALID_STATE : NetWork::instance().clientBegin(client->m_client, product, type, timeoutMs, &id);
    if (client != nullptr)
    {
        client->m_lastError.store(result, std::memory_order_relaxed);
    }
    return result;
}

int32_t NetWork::postRequest(NetWorkSenderState* client, uint64_t id, const uint8_t* bytes, uint32_t size)
{
    const int32_t result = client == nullptr || client->m_client == nullptr ? NI_INVALID_STATE : NetWork::instance().clientPost(client->m_client, id, bytes, size);
    if (client != nullptr)
    {
        client->m_lastError.store(result, std::memory_order_relaxed);
    }
    return result;
}

int32_t NetWork::cancelRequest(NetWorkSenderState* client, uint64_t id)
{
    const int32_t result = client == nullptr || client->m_client == nullptr ? NI_INVALID_STATE : NetWork::instance().clientCancel(client->m_client, id);
    if (client != nullptr)
    {
        client->m_lastError.store(result, std::memory_order_relaxed);
    }
    return result;
}

int32_t NetWork::postData(NetWorkSenderState* client, const NetInterfaceFrame& frame)
{
    const int32_t result = client == nullptr || client->m_client == nullptr ? NI_INVALID_STATE : NetWork::instance().clientPostData(client->m_client, &frame);
    if (client != nullptr)
    {
        client->m_lastError.store(result, std::memory_order_relaxed);
    }
    return result;
}

void NetWork::closeGateway(NetWorkSenderState* client, int32_t reason)
{
    if (client != nullptr)
    {
        NetWork::instance().clientClose(client->m_client, reason);
    }
}

void NetWork::uninitGateway(NetWorkSenderState* client)
{
    closeGateway(client, 0);
}

int32_t NetWork::destroyClient(NetWorkSenderState*& client)
{
    if (client == nullptr)
    {
        return NI_OK;
    }
    if (client->m_preparing)
    {
        client->m_lastError.store(NI_INVALID_STATE, std::memory_order_relaxed);
        return NI_INVALID_STATE;
    }
    const int32_t result = NetWork::instance().clientDestroy(client->m_client);
    if (result != NI_OK)
    {
        client->m_lastError.store(result, std::memory_order_relaxed); return result;
    }
    delete client;
    client = nullptr;
    return NI_OK;
}

bool NetWork::gatewayReady(NetWorkSenderState* client) const
{
    uint64_t generation = 0; int32_t ready = 0;
    if (client != nullptr)
    {
        NetWork::instance().clientState(client->m_client, &generation, &ready);
    }
    return ready != 0;
}

uint64_t NetWork::gatewayGeneration(NetWorkSenderState* client) const
{
    uint64_t generation = 0; int32_t ready = 0;
    if (client != nullptr)
    {
        NetWork::instance().clientState(client->m_client, &generation, &ready);
    }
    return generation;
}

int32_t NetWork::lastGatewayError(NetWorkSenderState* client) const
{
    return client == nullptr ? NI_INVALID_STATE : client->m_lastError.load(std::memory_order_relaxed);
}

int32_t NetWork::sendRequest(NetWorkSenderState* client, uint64_t requestId, const uint8_t* bytes, uint32_t size)
{
    if (client == nullptr)
    {
        return NI_INVALID_STATE;
    }
    const int32_t result = client->m_client == nullptr ? NI_INVALID_STATE : NetWork::instance().clientSend(client->m_client, requestId, bytes, size);
    client->m_lastError.store(result, std::memory_order_relaxed);
    return result;
}

int32_t NetWork::sendData(NetWorkSenderState* client, const NetInterfaceFrame& frame)
{
    if (client == nullptr)
    {
        return NI_INVALID_STATE;
    }
    const int32_t result = client->m_client == nullptr ? NI_INVALID_STATE : NetWork::instance().clientSendData(client->m_client, &frame);
    client->m_lastError.store(result, std::memory_order_relaxed);
    return result;
}

int32_t NetWork::randomBytes(uint8_t* output, uint32_t size)
{
    return NetPeer::randomBytes(output, size);
}

int32_t NetWork::configureNativeFileIo()
{
#ifdef __EMSCRIPTEN__
    // 浏览器没有原生文件执行者；文件能力由宿主显式提供，不能伪造登记成功。
    return NI_NOT_SUPPORTED;
#else
    // 注册已经完成表示宿主自选后端；不能用原生默认实现覆盖它。
    const int32_t result = NetFileIo::configureBackend(NetNativeFileIo::create);
    if (result == NI_OK)
    {
        g_nativeFileIoConfigured = true;
    }
    return result == NI_INVALID_STATE ? NI_OK : result;
#endif
}

bool NetWork::nativeFileIoConfigured()
{
    return g_nativeFileIoConfigured;
}

std::shared_ptr<const CTaskThreadConfig> NetWork::nativeFileThreadConfig()
{
#ifdef __EMSCRIPTEN__
    return std::shared_ptr<const CTaskThreadConfig>();
#else
    return NetNativeFileIo::threadConfig();
#endif
}

int32_t NetWork::configureFilePools(const NetWorkFilePools& pools)
{
#ifdef __EMSCRIPTEN__
    (void)pools;
    return NI_NOT_SUPPORTED;
#else
    return NetNativeFileIo::configurePools(pools);
#endif
}

int32_t NetWork::configureHostPools(const NetWorkHostPools& pools)
{
    return NetWorkHostBridge::configurePools(pools);
}

int32_t NetWork::configureHost(const NetHostFunctions& functions)
{
    return configureHost(functions, nullptr);
}

int32_t NetWork::configureHost(const NetHostFunctions& functions, NetHostDialOutputPending pending)
{
    return configureHost(functions, pending, 16384U);
}

int32_t NetWork::configureHost(const NetHostFunctions& functions, NetHostDialOutputPending pending, uint32_t maxReadBytes)
{
    const int32_t result = NetWorkHostBridge::configure(&functions, pending, maxReadBytes);
    if (result != NI_OK)
    {
        return result;
    }
#ifdef __EMSCRIPTEN__
    return NI_OK;
#else
    return configureNativeFileIo();
#endif
}



/** 并发提交预留请求，由所属会话owner按FIFO组包加密，不等待远端回复
@param [in] handle 本提供方句柄
@param [in] requestId 当前预留号
@param [in] bytes size非零时不可空
@param [in] size 调用时复制的字节数
@return 本地已接纳或负数失败，不表示已发送或远端收到
*/
int32_t NetWork::clientSend(NetWorkClientHandle handle, uint64_t requestId, const uint8_t* bytes, uint32_t size)
{
    if (handle == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (handle->onOwner())
    {
        return NI_INVALID_STATE;
    }
    try
    {
        return handle->m_submission.send(requestId, bytes, size);
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

/** 并发提交流帧，由所属会话owner按FIFO组包加密，不等待远端回复
@param [in] handle 本提供方句柄
@param [in] frame 调用时复制的帧及载荷
@return 本地已接纳或负数失败，不表示已发送或远端收到
*/
int32_t NetWork::clientSendData(NetWorkClientHandle handle, const NetInterfaceFrame* frame)
{
    if (handle == nullptr || frame == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (handle->onOwner())
    {
        return NI_INVALID_STATE;
    }
    try
    {
        return handle->m_submission.data(*frame);
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}



int32_t NetWork::gatewayState(NetWorkSenderState* client, uint64_t& generation, bool& ready)
{
    generation = 0;
    ready = false;
    if (client == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (client->m_client == nullptr)
    {
        return NI_OK;
    }
    int32_t value = 0;
    const int32_t result = clientState(client->m_client, &generation, &value);
    ready = value != 0;
    return result;
}

/** 检查票据输出是否覆盖本次借用的输入，不对地址做加法。
@param [in] ticket 本次输出对象
@param [in] input 输入起始地址，可空
@param [in] size 有效输入长度
@return 两个非空范围是否相交
*/
static bool NetWorkTicketOverlaps(const uint64_t& ticket, const void* input, size_t size)
{
    if (!input || !size)
    {
        return false;
    }
    const uintptr_t out = reinterpret_cast<uintptr_t>(&ticket);
    const uintptr_t in = reinterpret_cast<uintptr_t>(input);
    return out >= in ? out - in < size : in - out < sizeof(ticket);
}

int32_t NetWork::beginSendRequest(NetWorkSenderState* client, uint64_t requestId, const uint8_t* bytes, uint32_t size, uint64_t& ticket)
{
    /** 在受保护的提交实例上接纳捕获的同步请求，回执写入捕获的 ticket
    @param [in,out] submission 当前客户端的有效提交实例
    @return sendSynchronous 的实际接纳结果
    */
    return NetWorkBeginTicket(client, NetWorkTicketOverlaps(ticket, bytes, size), ticket,
        [&](NetSenderSubmission& submission) { return submission.sendSynchronous(requestId, bytes, size, ticket); });
}

int32_t NetWork::beginSendData(NetWorkSenderState* client, const NetInterfaceFrame& frame, uint64_t& ticket)
{
    const bool overlaps = NetWorkTicketOverlaps(ticket, &frame, sizeof(frame)) ||
        NetWorkTicketOverlaps(ticket, frame.m_payload, frame.m_payloadSize);
    /** 在受保护的提交实例上接纳捕获的数据帧，回执写入捕获的 ticket
    @param [in,out] submission 当前客户端的有效提交实例
    @return dataSynchronous 的实际接纳结果
    */
    return NetWorkBeginTicket(client, overlaps, ticket,
        [&](NetSenderSubmission& submission) { return submission.dataSynchronous(frame, ticket); });
}

int32_t NetWork::sendResult(NetWorkSenderState* client, uint64_t ticket)
{
    if (client == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (client->m_client == nullptr)
    {
        return NI_INVALID_STATE;
    }
    try
    {
        return client->m_client->m_submission.synchronousResult(ticket, true);
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t NetWork::configureGateways(NetWorkSenderState* client, const char* seeds, const char* cachePath)
{
    if (client == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    const int32_t result = client->m_client == nullptr ? NI_INVALID_STATE : clientConfigureGateways(client->m_client, seeds, cachePath);
    client->m_lastError.store(result, std::memory_order_relaxed);
    return result;
}

NetFileProtocol& NetWork::fileProtocol()
{
    return NetPeer::instance().fileProtocol();
}

NetWorkBackend& NetWork::backend()
{
    static NetWorkBackend s_backend;
    return s_backend;
}

int32_t NetWork::configureWorkers(uint32_t count)
{
    return NetWorkWorker::configure(count);
}

int32_t NetWork::configureDispatch(NetWorkSenderState* client, bool parallel)
{
    if (client == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    const int32_t result = client->m_client ? clientConfigureDispatch(client->m_client, parallel) : NI_INVALID_STATE;
    client->m_lastError = result;
    return result;
}

int32_t NetWork::clientConfigureDispatch(NetWorkClientHandle client, bool parallel)
{
    if (client == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    const int32_t reaped = client->reap();
    if (reaped != NI_OK)
    {
        return reaped;
    }
    if (client->m_worker)
    {
        return NI_INVALID_STATE;
    }
    client->m_parallel = parallel;
    return NI_OK;
}

int32_t NetWork::configureWorkers(uint32_t count, const NetWorkWorkerConfig& parallel, const NetWorkWorkerConfig& serial)
{
    return NetWorkWorker::configure(count, parallel, serial);
}

CTaskThreadResult NetWork::configureTaskManager(const CTaskThreadManagerConfig& config)
{
    NetWorkThreadRegistration::collect();
    return CTaskThreadManager::instance().configure(config);
}

// #include "NetWork/NetWorkAPI.h"
// #include <cstdio>
//
// // 实际应用先填写 NetHostFunctions 并登记。options 和 listener 都有效时启动真实连接。
// static int32_t ConfigureSender(NetWork& api, NetWorkSenderState* sender,
//     const NetSenderGatewayOptions* options, NetSessionListener* listener)
// {
//     NetPeerConfig paths;
//     paths.m_direct.m_host.m_eventBudget = 32;
//     paths.m_service.m_stepBudget = 16;
//     paths.m_discovery.m_retryMs = 500;
//     paths.m_configure = [](void*, NetClientSession& session, NetSenderDispatch& dispatch) -> int32_t {
//         const int32_t result = session.configureRecovery(30000, 250, 5000);
//         return result == NI_OK ? dispatch.configurePollBudgets(256, 131072) : result;
//     };
//     int32_t result = api.backend().prepareGateway(sender, paths);
//     NetConnectionPoolConfig connection;
//     LockFreeHashMapPoolConfig requests;
//     requests.setMaximumCapacity(-1);
//     NetSenderSubmissionOptions submission;
//     submission.m_inputBatchSize = 8;
//     const uint32_t compressed[] = {7};
//     if (result == NI_OK)
//     {
//         result = api.configureConnectionPools(sender, connection);
//     }
//     if (result == NI_OK)
//     {
//         result = api.configureRequestPool(sender, requests);
//     }
//     if (result == NI_OK)
//     {
//         result = api.configureSubmissionPools(sender, NetSenderSubmissionPools(), submission);
//     }
//     if (result == NI_OK)
//     {
//         result = api.configureCompression(sender, compressed, 1);
//     }
//     if (result == NI_OK)
//     {
//         result = api.configureGateways(sender, "127.0.0.1:8000", nullptr);
//     }
//     if (result == NI_OK)
//     {
//         result = api.configureDispatch(sender, false);
//     }
//     if (result == NI_OK && options)
//     {
//         result = api.connectServiceGateway(sender, 1, *options, listener);
//     }
//     return result;
// }
//
// // 在就绪通知后由业务线程调用。提交失败则取消预留，成功后在 result 回调接收应答。
// static int32_t SendWhenReady(NetWork& api, NetWorkSenderState* sender)
// {
//     uint64_t generation = 0;
//     bool ready = false;
//     int32_t result = api.gatewayState(sender, generation, ready);
//     if (result != NI_OK || !ready)
//     {
//         return result;
//     }
//     uint64_t id = 0;
//     result = api.beginRequest(sender, 1, 7, 1000, id);
//     if (result != NI_OK)
//     {
//         return result;
//     }
//     const uint8_t body[] = {0, 1, 2};
//     result = api.postRequest(sender, id, body, sizeof(body));
//     if (result != NI_OK)
//     {
//         api.cancelRequest(sender, id);
//     }
//     return result;
// }
//
// // 句柄 API 使用复制的 v1 回调表，context 在销毁前由调用方持有。
// static int32_t RunHandle(NetWork& api)
// {
//     NetWorkClientCallbacks events = {};
//     events.structSize = sizeof(events);
//     events.version = 1;
//     events.ready = [](void*, uint64_t, uint32_t, uint32_t) {};
//     events.result = [](void*, uint64_t, uint64_t, uint32_t, uint32_t, uint32_t, const uint8_t*, uint32_t) {};
//     events.frame = [](void*, uint64_t, const NetInterfaceFrame*) -> int32_t { return 1; };
//     events.closed = [](void*, uint64_t, int32_t, int32_t) {};
//     NetWorkClientHandle client = nullptr;
//     int32_t result = api.clientCreate(&events, &client);
//     if (result != NI_OK)
//     {
//         return result;
//     }
//     result = api.clientConfigureDispatch(client, false);
//     if (result == NI_OK)
//     {
//         result = api.clientConfigureGateways(client, nullptr, nullptr);
//     }
//     if (result == NI_OK)
//     {
//         result = api.clientConfigureCompression(client, nullptr, 0);
//     }
//     if (result == NI_OK)
//     {
//         result = api.clientConfigureRequestPool(client, LockFreeHashMapPoolConfig());
//     }
//     if (result == NI_OK)
//     {
//         result = api.clientConfigureConnectionPools(client, NetConnectionPoolConfig());
//     }
//     if (result == NI_OK)
//     {
//         result = api.clientConfigureSubmissionPools(client, NetSenderSubmissionPools());
//     }
//     uint64_t generation = 0;
//     int32_t ready = 0;
//     if (result == NI_OK)
//     {
//         result = api.clientState(client, &generation, &ready);
//     }
//     if (result == NI_OK)
//     {
//         result = api.clientClose(client, 0);
//     }
//     if (result == NI_OK)
//     {
//         result = api.clientPoll(client);
//     }
//     const int32_t released = api.clientDestroy(client);
//     return result == NI_OK ? released : result;
// }
//
// int main()
// {
//     NetWork& api = NetWork::instance();
//     // 在创建第一个会话或文件任务前设置进程共享的线程管理器；默认配置也可省略此调用。
//     CTaskThreadManagerConfig manager;
//     if (api.configureTaskManager(manager).m_status != CTaskThreadOk)
//     {
//         return 1;
//     }
//     NetWorkWorkerConfig parallel, serial;
//     serial.m_commandBudget = 16;
//     // 串行执行者单独预建本地计数等待池。并行执行者沿用其默认配置。
//     serial.m_fallbackSignal.configureCountPool().initialCapacity = 1;
//     if (api.pointerBytes() != sizeof(void*) || api.configureWorkers(4, parallel, serial) != NI_OK ||
//         api.configureHostPools(NetWorkHostPools()) != NI_OK || api.configureFilePools(NetWorkFilePools()) != NI_OK ||
//         api.configureNativeFileIo() != NI_OK || RunHandle(api) != NI_OK)
//     {
//         return 1;
//     }
//     NetWorkSenderState* client = nullptr;
//     if (api.createClient(client) != NI_OK)
//     {
//         return 1;
//     }
//     int32_t result = ConfigureSender(api, client, nullptr, nullptr);
//     if (result == NI_OK)
//     {
//         result = SendWhenReady(api, client);
//     }
//     std::printf("generation %llu, ready %d, last error %d\n", static_cast<unsigned long long>(api.gatewayGeneration(client)),
//         api.gatewayReady(client) ? 1 : 0, static_cast<int>(api.lastGatewayError(client)));
//     api.closeGateway(client);
//     // 本例离线运行。已启动的连接要等 pollGateway 返回 NI_OK、业务调用及回调均退出后再销毁。
//     const int32_t stopped = api.pollGateway(client);
//     const int32_t released = api.destroyClient(client);
//     return result == NI_OK && stopped == NI_OK && released == NI_OK ? 0 : 1;
// }