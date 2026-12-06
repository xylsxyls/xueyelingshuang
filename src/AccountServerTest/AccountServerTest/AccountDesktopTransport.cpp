#include "AccountDesktopTransport.h"
#include <memory>

NetSenderClientOpaque::NetSenderClientOpaque(const NetInterfaceClientCallbacks& callbacks) :
m_client(nullptr), m_callbacks(callbacks)
{
}

NetSenderClientOpaque::~NetSenderClientOpaque()
{
    NetSender::instance().destroyClient(m_client);
}

void NetSenderClientOpaque::onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk)
{
    m_callbacks.ready(m_callbacks.context, generation, requests, chunk);
}

void NetSenderClientOpaque::onSessionResult(uint64_t generation, uint64_t request, uint32_t product,
    uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size)
{
    m_callbacks.result(m_callbacks.context, generation, request, product, operation, status, bytes, size);
}

bool NetSenderClientOpaque::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    return m_callbacks.frame(m_callbacks.context, generation, &frame) != 0;
}

void NetSenderClientOpaque::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    m_callbacks.closed(m_callbacks.context, generation, reason, detail);
}

/** 创建测试持有的静止桌面客户端；不启动NetClientManager
@param [in] callbacks 借用回调目标
@param [out] handle 成功交付，失败为空
@return 正式接口结果
*/
static int32_t DesktopCreate(const NetInterfaceClientCallbacks* callbacks, AccountNetworkHandle* handle)
{
    if (!handle) { return NI_INVALID_ARGUMENT; }
    *handle = nullptr;
    if (!callbacks || callbacks->structSize != sizeof(*callbacks) || callbacks->version != 1 ||
        !callbacks->ready || !callbacks->result || !callbacks->frame || !callbacks->closed) { return NI_INVALID_ARGUMENT; }
    std::unique_ptr<NetSenderClientOpaque> client(new NetSenderClientOpaque(*callbacks));
    int32_t result = NetSender::instance().createClient(client->m_client);
    if (result == NI_OK) { result = NetSender::instance().prepareGateway(client->m_client); }
    if (result == NI_OK) { *handle = client.release(); }
    return result;
}

/** 连接上层测试已启动的隔离网关，复制v1配置；pid保留项须为0 */
static int32_t DesktopConnect(AccountNetworkHandle handle, uint32_t product, int32_t pid, const NetInterfaceClientOptions* options)
{
    if (!handle || !options || options->structSize != sizeof(*options) || options->version != 1 || pid != 0) { return NI_INVALID_ARGUMENT; }
    NetSenderGatewayOptions config = {};
    config.m_network = *options;
    return NetSender::instance().connectServiceGateway(handle->m_client, product, config, handle);
}

/** 由测试唯一owner推进，返回真实连接状态 */
static int32_t DesktopPoll(AccountNetworkHandle handle)
{
    return NetSender::instance().pollGateway(handle->m_client);
}

/** 预留请求号与原始总期限；成功填入request */
static int32_t DesktopBegin(AccountNetworkHandle handle, uint32_t product, uint32_t operation, uint32_t timeout, uint64_t* request)
{
    return NetSender::instance().beginRequest(handle->m_client, product, operation, timeout, *request);
}

/** 正文仅借用至返回，提交后由正式SDK持有副本 */
static int32_t DesktopPost(AccountNetworkHandle handle, uint64_t request, const uint8_t* bytes, uint32_t size)
{
    return NetSender::instance().postRequest(handle->m_client, request, bytes, size);
}

/** 使用桌面正式send交付边界；不等待服务端应答 */
static int32_t DesktopSend(AccountNetworkHandle handle, uint64_t request, const uint8_t* bytes, uint32_t size)
{
    return NetSender::instance().sendRequest(handle->m_client, request, bytes, size);
}

/** 取消仍由正式SDK报告唯一终态 */
static int32_t DesktopCancel(AccountNetworkHandle handle, uint64_t request)
{
    return NetSender::instance().cancelRequest(handle->m_client, request);
}

/** 请求关闭，测试继续poll至资源收敛 */
static int32_t DesktopClose(AccountNetworkHandle handle, int32_t reason)
{
    NetSender::instance().closeGateway(handle->m_client, reason);
    return NI_OK;
}

/** 观察真实代次及就绪状态 */
static int32_t DesktopState(AccountNetworkHandle handle, uint64_t* generation, int32_t* ready)
{
    *generation = NetSender::instance().gatewayGeneration(handle->m_client);
    *ready = NetSender::instance().gatewayReady(handle->m_client) ? 1 : 0;
    return NI_OK;
}

/** 收敛失败保留回调目标及句柄，成功才释放测试适配对象 */
static int32_t DesktopDestroy(AccountNetworkHandle handle)
{
    if (!handle) { return NI_OK; }
    const int32_t result = NetSender::instance().destroyClient(handle->m_client);
    if (result == NI_OK) { delete handle; }
    return result;
}

/** 仅测试上层指定其拥有的隔离客户端网关PID */
static int32_t DesktopConfigure(AccountNetworkHandle handle, int32_t pid)
{
    return NetSenderBackend::configureGateway(handle->m_client, pid);
}

const AccountNetworkFunctions& AccountDesktopFunctions()
{
    static const AccountNetworkFunctions functions = {
        nullptr, DesktopCreate, DesktopConnect, DesktopPoll, DesktopBegin, DesktopPost, DesktopSend,
        DesktopCancel, DesktopClose, DesktopState, DesktopDestroy, DesktopConfigure};
    return functions;
}