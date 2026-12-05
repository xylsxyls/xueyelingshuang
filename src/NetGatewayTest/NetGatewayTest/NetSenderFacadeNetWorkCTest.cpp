#define NET_SENDER_USE_C
#include "NetWork/NetSenderAPI.h"
#include "NetSenderFacadeNetWorkCTest.h"
#include "NetGatewaySuiteCases.h"
#include "NetFacadeTestOwner.h"
#include <cstdio>
#include <stdexcept>

// 若业务入口重新泄漏核心主类或内部宿主，此编译期探针会发生重定义错误
typedef int NetPeer;
typedef int NetWork;
typedef int NetHostSocket;
typedef int NetPeerClientBackend;
typedef int NetWorkHostBridge;
typedef int NetFileIo;


/** 记录测试就绪回调
@param [in] context 四项计数数组
@param [in] generation 本用例不建立真实连接
@param [in] requests 未使用
@param [in] chunk 未使用
*/
static void SenderUnitReady(void* context, uint64_t generation, uint32_t requests, uint32_t chunk)
{
    (void)generation; (void)requests; (void)chunk;
    ++static_cast<uint32_t*>(context)[0];
}

/** 记录测试结果回调
@param [in] context 四项计数数组
@param [in] generation 未使用
@param [in] requestId 未使用
@param [in] product 未使用
@param [in] type 未使用
@param [in] status 未使用
@param [in] bytes 未使用
@param [in] size 未使用
*/
static void SenderUnitResult(void* context, uint64_t generation, uint64_t requestId, uint32_t product,
    uint32_t type, uint32_t status, const uint8_t* bytes, uint32_t size)
{
    (void)generation; (void)requestId; (void)product; (void)type; (void)status; (void)bytes; (void)size;
    ++static_cast<uint32_t*>(context)[1];
}

/** 记录帧回调且声明已消费
@param [in] context 四项计数数组
@param [in] generation 未使用
@param [in] frame 未使用
@return 1已消费
*/
static int32_t SenderUnitFrame(void* context, uint64_t generation, const NetInterfaceFrame* frame)
{
    (void)generation; (void)frame;
    ++static_cast<uint32_t*>(context)[2];
    return 1;
}

/** 记录关闭回调
@param [in] context 四项计数数组
@param [in] generation 未使用
@param [in] reason 未使用
@param [in] detail 未使用
*/
static void SenderUnitClosed(void* context, uint64_t generation, int32_t reason, int32_t detail)
{
    (void)generation; (void)reason; (void)detail;
    ++static_cast<uint32_t*>(context)[3];
}

/** 销毁本用例未连接的客户端，成功后清空唯一拥有变量；不执行checkpoint
@param [in,out] client 本提供方静止客户端
@return 原始销毁结果
*/
static int32_t FacadeDestroyClient(NetSenderClientHandle& client)
{
    const int32_t result = netSenderClientDestroy(client);
    if (result == NI_OK) { client = nullptr; }
    return result;
}

void NetSenderFacadeNetWorkCTest::workC()
{
    uint32_t checks = 0;
    #define SENDER_CHECK(value) do { netTestCheckpoint(); ++checks; if (!(value)) { std::fprintf(stderr, "facade workC line=%d checks=%u\n", __LINE__, checks); throw std::runtime_error("facade workC contract"); } } while (0)
    uint64_t generation = 0;
    uint64_t requestId = 0;
    uint64_t ticket = 0;
    uint32_t events[4] = {};
    NetInterfaceClientCallbacks callbacks = {};
    callbacks.structSize = sizeof(callbacks);
    callbacks.version = 1;
    callbacks.context = events;
    callbacks.ready = SenderUnitReady;
    callbacks.result = SenderUnitResult;
    callbacks.frame = SenderUnitFrame;
    callbacks.closed = SenderUnitClosed;
    NetSenderClientHandle invalid = nullptr;
    NetFacadeTestOwner<NetSenderClientHandle> invalidOwner(invalid, FacadeDestroyClient);
    SENDER_CHECK(netSenderClientCreate(nullptr, &invalid) == NI_INVALID_ARGUMENT && invalid == nullptr);
    SENDER_CHECK(netSenderClientCreate(&callbacks, nullptr) == NI_INVALID_ARGUMENT);
    callbacks.version = 0;
    SENDER_CHECK(netSenderClientCreate(&callbacks, &invalid) == NI_INVALID_ARGUMENT && invalid == nullptr);
    callbacks.version = 1;
    SENDER_CHECK(netSenderClientDestroy(nullptr) == NI_OK);
    SENDER_CHECK(netSenderClientPoll(nullptr) == NI_INVALID_ARGUMENT);
    requestId = 19;
    SENDER_CHECK(netSenderClientBegin(nullptr, 1, 1, 10, &requestId) == NI_INVALID_ARGUMENT && requestId == 0);
    SENDER_CHECK(netSenderClientConfigureGateways(nullptr, nullptr, nullptr) == NI_INVALID_ARGUMENT);
    for (uint32_t iteration = 0; iteration < 64; ++iteration)
    {
        NetSenderClientHandle first = nullptr;
        NetSenderClientHandle second = nullptr;
        NetFacadeTestOwner<NetSenderClientHandle> firstOwner(first, FacadeDestroyClient);
        NetFacadeTestOwner<NetSenderClientHandle> secondOwner(second, FacadeDestroyClient);
        SENDER_CHECK(netSenderClientCreate(&callbacks, &first) == NI_OK && first != nullptr);
        SENDER_CHECK(netSenderClientCreate(&callbacks, &second) == NI_OK && second != first);
        int32_t value = 1;
        generation = 19;
        SENDER_CHECK(netSenderClientState(first, &generation, &value) == NI_OK && generation == 0 && value == 0);
        SENDER_CHECK(netSenderClientConfigureCompression(first, nullptr, 0) == NI_OK);
        SENDER_CHECK(netSenderClientConfigureCompression(first, nullptr, 1) < 0);
        SENDER_CHECK(netSenderClientConfigureGateways(first, "invalid", nullptr) == NI_INVALID_ARGUMENT);
        SENDER_CHECK(netSenderClientConfigureGateways(first, "127.0.0.1:1", nullptr) == NI_OK);
        char oversized[4098] = {};
        for (uint32_t index = 0; index < 4097; ++index)
        {
            oversized[index] = 'x';
        }
        SENDER_CHECK(netSenderClientConfigureGateways(first, oversized, nullptr) == NI_INVALID_ARGUMENT);
        SENDER_CHECK(netSenderClientConfigureGateways(first, nullptr, oversized) == NI_INVALID_ARGUMENT);
        SENDER_CHECK(netSenderClientConfigureGateways(first, nullptr, nullptr) == NI_OK);
        SENDER_CHECK(netSenderClientConnect(first, nullptr) == NI_INVALID_ARGUMENT);
        SENDER_CHECK(netSenderClientConnectService(first, 1, 1, nullptr) == NI_INVALID_ARGUMENT);
        requestId = 19;
        SENDER_CHECK(netSenderClientBegin(first, 1, 1, 10, &requestId) < 0 && requestId == 0);
        ticket = 19;
        SENDER_CHECK(netSenderClientSendBegin(first, 1, nullptr, 0, &ticket) < 0 && ticket == 0);
        SENDER_CHECK(netSenderClientSendResult(first, 1) < 0);
        SENDER_CHECK(netSenderClientPostData(first, nullptr) == NI_INVALID_ARGUMENT);
        SENDER_CHECK(netSenderClientSendData(first, nullptr) == NI_INVALID_ARGUMENT);
        SENDER_CHECK(netSenderClientPoll(first) == NI_OK);
        SENDER_CHECK(FacadeDestroyClient(first) == NI_OK);
        SENDER_CHECK(netSenderClientState(second, &generation, &value) == NI_OK && generation == 0 && value == 0);
        SENDER_CHECK(FacadeDestroyClient(second) == NI_OK);
    }
    // 在真实创建/准备之后展开与取消、期限异常相同的栈，必须恢复拥有变量。
    for (uint32_t phase = 0; phase < 2; ++phase)
    {
        NetSenderClientHandle unwound = nullptr;
        try
        {
            NetFacadeTestOwner<NetSenderClientHandle> owner(unwound, FacadeDestroyClient);
            SENDER_CHECK(netSenderClientCreate(&callbacks, &unwound) == NI_OK && unwound != nullptr);
            if (phase != 0) { SENDER_CHECK(netSenderClientConfigureGateways(unwound, "127.0.0.1:1", nullptr) == NI_OK); }
            throw 37;
        }
        catch (int marker)
        {
            if (marker != 37) { throw; }
        }
        const bool released = unwound == nullptr;
        if (unwound != nullptr) { FacadeDestroyClient(unwound); }
        SENDER_CHECK(released);
    }
    SENDER_CHECK(events[0] == 0 && events[1] == 0 && events[2] == 0 && events[3] == 0);
    #undef SENDER_CHECK
}