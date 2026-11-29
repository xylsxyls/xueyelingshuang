#include "NetSender/NetSenderAPI.h"

/** 提供未连接客户端的 v1 就绪回调
@param [in] context 本用例未设置回调上下文
@param [in] generation 连接代次
@param [in] requests 协商的最大请求数
@param [in] chunk 协商的最大数据块字节数
*/
static void ClientReady(void* context, uint64_t generation, uint32_t requests, uint32_t chunk)
{
    (void)context;
    (void)generation;
    (void)requests;
    (void)chunk;
}

/** 提供未提交请求时的 v1 结果回调
@param [in] context 本用例未设置回调上下文
@param [in] generation 连接代次
@param [in] id 请求号
@param [in] product 产品号
@param [in] type 业务类型
@param [in] status 终态码
@param [in] bytes 本次回调借用的正文字节
@param [in] size 正文字节数
*/
static void ClientResult(void* context, uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
    uint32_t status, const uint8_t* bytes, uint32_t size)
{
    (void)context;
    (void)generation;
    (void)id;
    (void)product;
    (void)type;
    (void)status;
    (void)bytes;
    (void)size;
}

/** 提供 v1 数据帧回调
@param [in] context 本用例未设置回调上下文
@param [in] generation 连接代次
@param [in] frame 本次回调借用的数据帧
@return 1 表示接纳
*/
static int32_t ClientFrame(void* context, uint64_t generation, const NetInterfaceFrame* frame)
{
    (void)context;
    (void)generation;
    (void)frame;
    return 1;
}

/** 提供 v1 关闭回调
@param [in] context 本用例未设置回调上下文
@param [in] generation 连接代次
@param [in] reason 关闭原因
@param [in] detail 附加状态
*/
static void ClientClosed(void* context, uint64_t generation, int32_t reason, int32_t detail)
{
    (void)context;
    (void)generation;
    (void)reason;
    (void)detail;
}

/** 通过统一 C 门面及完整回调表创建独立客户端
@param [out] client 输出由调用者销毁的句柄，错误时为空
@return 创建操作的实际结果
*/
static int32_t CreateClient(NetSenderClientHandle* client)
{
    NetInterfaceClientCallbacks callbacks = {0};
    callbacks.structSize = sizeof(callbacks);
    callbacks.version = 1;
    callbacks.ready = ClientReady;
    callbacks.result = ClientResult;
    callbacks.frame = ClientFrame;
    callbacks.closed = ClientClosed;
    return netSenderClientCreate(&callbacks, client);
}

#define CHECK_C(expr) \
    do \
    { \
        if (!(expr)) \
        { \
            return __LINE__; \
        } \
    } while (0)

/** 检查静止会话、两种提交的票据输出与派发模式边界
@param [in] client 已创建、未连接的有效 C 句柄
@return 0 表示成功，其他值为首个失败断言的行号
*/
static int CheckTickets(NetSenderClientHandle client)
{
    uint64_t generation = 17, ticket = 91;
    int32_t ready = 1;
    const uint8_t* payload = (const uint8_t*)&ticket;
    NetInterfaceFrame frame = {0};
    CHECK_C(netSenderClientState(client, &generation, &ready) == NI_OK && generation == 0 && ready == 0);
    CHECK_C(netSenderClientSendBegin(client, 1, payload + 1, 1, &ticket) == NI_INVALID_ARGUMENT && ticket == 91);
    frame.m_requestId = 37;
    frame.m_payload = payload;
    frame.m_payloadSize = sizeof(ticket);
    CHECK_C(netSenderClientSendDataBegin(client, &frame, &frame.m_requestId) == NI_INVALID_ARGUMENT && frame.m_requestId == 37);
    CHECK_C(netSenderClientSendDataBegin(client, &frame, &ticket) == NI_INVALID_ARGUMENT && ticket == 91);
    CHECK_C(netSenderClientSendBegin(client, 1, 0, 0, &ticket) == NI_INVALID_STATE && ticket == 0);
    frame.m_kind = NI_DATA;
    frame.m_productId = 1;
    frame.m_payload = 0;
    frame.m_payloadSize = 0;
    ticket = 91;
    CHECK_C(netSenderClientSendDataBegin(client, &frame, &ticket) == NI_INVALID_STATE && ticket == 0);
    CHECK_C(netSenderClientSendResult(client, 91) == NI_NOT_FOUND);
    CHECK_C(netSenderClientConfigureDispatch(client, -1) == NI_INVALID_ARGUMENT);
    CHECK_C(netSenderClientConfigureDispatch(client, 0) == NI_OK);
    CHECK_C(netSenderClientConfigureDispatch(client, 1) == NI_OK);
    CHECK_C(netSenderClientConfigureDispatch(client, 2) == NI_INVALID_ARGUMENT);
    return 0;
}

/** 通过真实 C 消费头检查静止句柄上的配置、服务寻址及普通业务入口
@param [in] client 有效的未连接客户端
@return 全部状态码与输出值符合接口约定为零
*/
static int CheckIdleClient(NetSenderClientHandle client)
{
    const uint32_t type = 11;
    uint64_t request = 37, generation = 19;
    int32_t ready = 1;
    NetInterfaceFrame frame = {0};
    NetInterfaceClientOptions options = {0};
    frame.m_kind = NI_DATA;
    frame.m_productId = 7;
    frame.m_requestId = 77;
    frame.m_messageType = 13;
    options.structSize = sizeof(options);
    options.version = 1;
    CHECK_C(netWorkPointerBytes() == sizeof(void*));
    CHECK_C(netWorkConfigureHost(0) == NI_INVALID_ARGUMENT);
    CHECK_C(netWorkRandomBytes(0, 1) == NI_INVALID_ARGUMENT);
#ifndef __EMSCRIPTEN__
    CHECK_C(netWorkConfigureNativeFileIo() == NI_OK);
    CHECK_C(netSenderConfigureWorkers(0) == NI_INVALID_ARGUMENT);
#else
    CHECK_C(netWorkConfigureNativeFileIo() == NI_NOT_SUPPORTED);
#endif
    CHECK_C(netSenderClientConfigureCompression(client, 0, 1) == NI_INVALID_ARGUMENT);
    CHECK_C(netSenderClientConfigureCompression(client, &type, 1) == NI_OK);
    CHECK_C(netSenderClientConfigureGateways(client, 0, 0) == NI_OK);
    CHECK_C(netSenderClientConnect(client, 0) == NI_INVALID_ARGUMENT);
    CHECK_C(netSenderClientConnectService(client, 0, 0, &options) == NI_INVALID_ARGUMENT);
    CHECK_C(netSenderClientConnectService(client, UINT32_MAX, 0, &options) == NI_INVALID_ARGUMENT);
    CHECK_C(netSenderClientConnectService(client, 7, 1, &options) == NI_INVALID_ARGUMENT);
    CHECK_C(netSenderClientState(0, &generation, &ready) == NI_INVALID_ARGUMENT && generation == 0 && ready == 0);
    CHECK_C(netSenderClientBegin(client, 7, type, 1000, &request) == NI_INVALID_STATE && request == 0);
    CHECK_C(netSenderClientBegin(client, 7, type, 1000, 0) == NI_INVALID_ARGUMENT);
    CHECK_C(netSenderClientSend(client, 1, 0, 1) == NI_INVALID_ARGUMENT);
    CHECK_C(netSenderClientPost(client, 1, 0, 1) == NI_INVALID_ARGUMENT);
    CHECK_C(netSenderClientSend(client, 1, 0, 0) == NI_INVALID_STATE);
    CHECK_C(netSenderClientPost(client, 1, 0, 0) == NI_INVALID_STATE);
    CHECK_C(netSenderClientSendData(client, 0) == NI_INVALID_ARGUMENT);
    CHECK_C(netSenderClientPostData(client, 0) == NI_INVALID_ARGUMENT);
    CHECK_C(netSenderClientSendData(client, &frame) == NI_INVALID_STATE);
    CHECK_C(netSenderClientPostData(client, &frame) == NI_INVALID_STATE);
    CHECK_C(netSenderClientCancel(client, 37) == NI_NOT_FOUND);
    CHECK_C(netSenderClientClose(client, NI_CANCELLED) == NI_OK && netSenderClientPoll(client) == NI_OK);
    return 0;
}

/** 在纯 C 翻译单元运行用例5，检查后释放本次创建的句柄
@return 0 表示成功，其他值为失败断言的行号
*/
int NetWorkTestCTickets(void)
{
    NetSenderClientHandle client = 0;
    int failure;
    CHECK_C(CreateClient(&client) == NI_OK && client);
    failure = CheckTickets(client);
    if (!failure)
    {
        failure = CheckIdleClient(client);
    }
    CHECK_C(netSenderClientDestroy(client) == NI_OK);
    CHECK_C(netSenderClientDestroy(0) == NI_OK);
    return failure;
}

#ifndef __EMSCRIPTEN__
/** 在用例14的串行工作者上提交平台号为零的连接
@param [out] retained 输出 C 句柄，创建成功后由调用者负责最终销毁
@return 返回创建、配置失败或连接操作的实际结果，预期为 NI_INVALID_ARGUMENT
*/
int32_t NetWorkTestCPrepareDestroyRetry(void** retained)
{
    NetInterfaceClientOptions options = {0};
    NetSenderClientHandle client = 0;
    int32_t result = CreateClient(&client);
    *retained = client;
    if (result != NI_OK)
    {
        return result;
    }
    result = netSenderClientConfigureDispatch(client, 0);
    if (result != NI_OK)
    {
        return result;
    }
    options.structSize = sizeof(options);
    options.version = 1;
    return netSenderClientConnect(client, &options);
}

/** 在用例14通过 C 门面尝试销毁原句柄
@param [in] client 由本用例保留的有效句柄，错误后仍归调用者所有
@return C 门面的实际销毁结果
*/
int32_t NetWorkTestCDestroy(void* client)
{
    return netSenderClientDestroy((NetSenderClientHandle)client);
}

/** 在首次拨号失败后将原 C 句柄改派至并行执行者
@param [in] client 仍由用例持有的有效句柄
@return 改派结果，旧工作者暂时无法回收时保留其资源错误
*/
int32_t NetWorkTestCReconfigureDispatch(void* client)
{
    return netSenderClientConfigureDispatch((NetSenderClientHandle)client, 1);
}
#endif