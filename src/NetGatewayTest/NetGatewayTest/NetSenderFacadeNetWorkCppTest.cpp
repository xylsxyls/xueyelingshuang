#include "NetWork/NetSenderAPI.h"
#include "NetSenderFacadeNetWorkCppTest.h"
#include "NetGatewaySuiteCases.h"
#include "NetFacadeTestOwner.h"
#include <cstdio>
#include <stdexcept>
#include <type_traits>

// 若业务入口重新泄漏核心主类或内部宿主，此编译期探针会发生重定义错误
typedef int NetPeer;
typedef int NetWork;
typedef int NetHostSocket;
typedef int NetPeerClientBackend;
typedef int NetWorkHostBridge;
typedef int NetFileIo;

// 三种提供方共享同一份签名检查，包含返回值、参数、static及const约束
static_assert(std::is_same<decltype(&NetSender::instance), NetSender& (*)()>::value, "NetSender instance contract");
static_assert(std::is_same<decltype(&NetSender::createClient), int32_t (NetSender::*)(NetSenderClient*&)>::value, "NetSender createClient contract");
static_assert(std::is_same<decltype(&NetSender::prepareGateway), int32_t (NetSender::*)(NetSenderClient*)>::value, "NetSender prepareGateway contract");
static_assert(std::is_same<decltype(&NetSender::connectGateway), int32_t (NetSender::*)(NetSenderClient*, const NetSenderGatewayOptions&, NetSessionListener*)>::value, "NetSender connectGateway contract");
static_assert(std::is_same<decltype(&NetSender::connectServiceGateway), int32_t (NetSender::*)(NetSenderClient*, uint32_t, const NetSenderGatewayOptions&, NetSessionListener*)>::value, "NetSender connectServiceGateway contract");
static_assert(std::is_same<decltype(&NetSender::configureRequestPool), int32_t (NetSender::*)(NetSenderClient*, const LockFreeHashMapPoolConfig&)>::value, "NetSender configureRequestPool contract");
static_assert(std::is_same<decltype(&NetSender::configureSubmissionPools), int32_t (NetSender::*)(NetSenderClient*, const NetSenderSubmissionPools&)>::value, "NetSender configureSubmissionPools contract");
static_assert(std::is_same<decltype(&NetSender::configureConnectionPools), int32_t (NetSender::*)(NetSenderClient*, const NetConnectionPoolConfig&)>::value, "NetSender configureConnectionPools contract");
static_assert(std::is_same<decltype(&NetSender::configureCompression), int32_t (NetSender::*)(NetSenderClient*, const uint32_t*, uint32_t)>::value, "NetSender configureCompression contract");
static_assert(std::is_same<decltype(&NetSender::pollGateway), int32_t (NetSender::*)(NetSenderClient*)>::value, "NetSender pollGateway contract");
static_assert(std::is_same<decltype(&NetSender::beginRequest), int32_t (NetSender::*)(NetSenderClient*, uint32_t, uint32_t, uint32_t, uint64_t&)>::value, "NetSender beginRequest contract");
static_assert(std::is_same<decltype(&NetSender::postRequest), int32_t (NetSender::*)(NetSenderClient*, uint64_t, const uint8_t*, uint32_t)>::value, "NetSender postRequest contract");
static_assert(std::is_same<decltype(&NetSender::cancelRequest), int32_t (NetSender::*)(NetSenderClient*, uint64_t)>::value, "NetSender cancelRequest contract");
static_assert(std::is_same<decltype(&NetSender::postData), int32_t (NetSender::*)(NetSenderClient*, const NetInterfaceFrame&)>::value, "NetSender postData contract");
static_assert(std::is_same<decltype(&NetSender::closeGateway), void (NetSender::*)(NetSenderClient*, int32_t)>::value, "NetSender closeGateway contract");
static_assert(std::is_same<decltype(&NetSender::uninitGateway), void (NetSender::*)(NetSenderClient*)>::value, "NetSender uninitGateway contract");
static_assert(std::is_same<decltype(&NetSender::destroyClient), int32_t (NetSender::*)(NetSenderClient*&)>::value, "NetSender destroyClient contract");
static_assert(std::is_same<decltype(&NetSender::gatewayReady), bool (NetSender::*)(NetSenderClient*) const>::value, "NetSender gatewayReady contract");
static_assert(std::is_same<decltype(&NetSender::gatewayGeneration), uint64_t (NetSender::*)(NetSenderClient*) const>::value, "NetSender gatewayGeneration contract");
static_assert(std::is_same<decltype(&NetSender::lastGatewayError), int32_t (NetSender::*)(NetSenderClient*) const>::value, "NetSender lastGatewayError contract");
static_assert(std::is_same<decltype(&NetSender::sendRequest), int32_t (NetSender::*)(NetSenderClient*, uint64_t, const uint8_t*, uint32_t)>::value, "NetSender sendRequest contract");
static_assert(std::is_same<decltype(&NetSender::sendData), int32_t (NetSender::*)(NetSenderClient*, const NetInterfaceFrame&)>::value, "NetSender sendData contract");
static_assert(std::is_same<decltype(&NetSender::gatewayState), int32_t (NetSender::*)(NetSenderClient*, uint64_t&, bool&)>::value, "NetSender gatewayState contract");
static_assert(std::is_same<decltype(&NetSender::beginSendRequest), int32_t (NetSender::*)(NetSenderClient*, uint64_t, const uint8_t*, uint32_t, uint64_t&)>::value, "NetSender beginSendRequest contract");
static_assert(std::is_same<decltype(&NetSender::beginSendData), int32_t (NetSender::*)(NetSenderClient*, const NetInterfaceFrame&, uint64_t&)>::value, "NetSender beginSendData contract");
static_assert(std::is_same<decltype(&NetSender::sendResult), int32_t (NetSender::*)(NetSenderClient*, uint64_t)>::value, "NetSender sendResult contract");
static_assert(std::is_same<decltype(&NetSender::fileProtocol), NetFileProtocol& (NetSender::*)()>::value, "NetSender fileProtocol contract");
static_assert(std::is_same<decltype(&NetSender::pointerBytes), uint32_t (*)()>::value, "NetSender pointerBytes contract");
static_assert(std::is_same<decltype(&NetSender::randomBytes), int32_t (*)(uint8_t*, uint32_t)>::value, "NetSender randomBytes contract");
static_assert(std::is_same<decltype(&NetSender::backend), NetSenderBackend& (*)()>::value, "NetSender backend contract");

/** 销毁本用例未连接的客户端，成功后清空唯一拥有变量；不执行checkpoint
@param [in,out] client 本提供方静止客户端
@return 原始销毁结果
*/
static int32_t FacadeDestroyClient(NetSenderClient*& client)
{
    return NetSender::instance().destroyClient(client);
}

/** 释放未绑定异步I/O的协议文件流并清空拥有变量
@param [in,out] flow 当前测试文件流
@return NI_OK，销毁入口无返回值
*/
static int32_t FacadeDestroyFlow(NetInterfaceFileFlowHandle& flow)
{
    NetSender::instance().fileProtocol().fileFlowDestroy(flow);
    flow = nullptr;
    return NI_OK;
}

void NetSenderFacadeNetWorkCppTest::workCpp()
{
    uint32_t checks = 0;
    #define SENDER_CHECK(value) do { netTestCheckpoint(); ++checks; if (!(value)) { std::fprintf(stderr, "facade workCpp line=%d checks=%u\n", __LINE__, checks); throw std::runtime_error("facade workCpp contract"); } } while (0)
    NetSender& sender = NetSender::instance();
    SENDER_CHECK(&sender == &NetSender::instance() && sizeof(NetSender) == 1);
    NetSenderClient* empty = nullptr;
    uint64_t generation = 19;
    bool ready = true;
    SENDER_CHECK(sender.destroyClient(empty) == NI_OK && empty == nullptr);
    SENDER_CHECK(sender.prepareGateway(nullptr) == NI_INVALID_ARGUMENT);
    SENDER_CHECK(sender.gatewayState(nullptr, generation, ready) == NI_INVALID_ARGUMENT && generation == 0 && !ready);
    uint64_t requestId = 19;
    SENDER_CHECK(sender.beginRequest(nullptr, 1, 1, 10, requestId) < 0 && requestId == 0);
    uint64_t ticket = 19;
    SENDER_CHECK(sender.beginSendRequest(nullptr, 1, nullptr, 0, ticket) < 0 && ticket == 0);
    SENDER_CHECK(sender.pollGateway(nullptr) == NI_INVALID_ARGUMENT);
    SENDER_CHECK(sender.backend().configureGateways(nullptr, nullptr, nullptr) == NI_INVALID_ARGUMENT);
    for (uint32_t iteration = 0; iteration < 64; ++iteration)
    {
        NetSenderClient* first = nullptr;
        NetSenderClient* second = nullptr;
        NetFacadeTestOwner<NetSenderClient*> firstOwner(first, FacadeDestroyClient);
        NetFacadeTestOwner<NetSenderClient*> secondOwner(second, FacadeDestroyClient);
        SENDER_CHECK(sender.createClient(first) == NI_OK && first != nullptr);
        SENDER_CHECK(sender.gatewayState(first, generation, ready) == NI_OK && generation == 0 && !ready);
        SENDER_CHECK(sender.pollGateway(first) == NI_OK);
        SENDER_CHECK(sender.configureCompression(first, nullptr, 0) == NI_INVALID_STATE);
        SENDER_CHECK(sender.configureRequestPool(first, LockFreeHashMapPoolConfig()) == NI_INVALID_STATE);
        SENDER_CHECK(sender.configureSubmissionPools(first, NetSenderSubmissionPools()) == NI_INVALID_STATE);
        SENDER_CHECK(sender.configureConnectionPools(first, NetConnectionPoolConfig()) == NI_INVALID_STATE);
        SENDER_CHECK(sender.backend().configureGateways(first, nullptr, nullptr) == NI_INVALID_STATE);
        NetSenderGatewayOptions coldOptions = {};
        SENDER_CHECK(sender.connectGateway(first, coldOptions, nullptr) == NI_INVALID_STATE);
        NetSenderClient* original = first;
        SENDER_CHECK(sender.createClient(first) == NI_INVALID_ARGUMENT && first == original);
        SENDER_CHECK(sender.createClient(second) == NI_OK && second != nullptr && second != first);
        SENDER_CHECK(sender.prepareGateway(first) == NI_OK && sender.prepareGateway(first) == NI_OK);
        LockFreeHashMapPoolConfig requestPool;
        requestPool.initialCapacity = 2;
        requestPool.maximumCapacity = 4096;
        SENDER_CHECK(sender.configureRequestPool(first, requestPool) == NI_OK);
        requestPool.maximumCapacity = 1;
        SENDER_CHECK(sender.configureRequestPool(first, requestPool) == NI_INVALID_ARGUMENT);
        SENDER_CHECK(sender.configureSubmissionPools(first, NetSenderSubmissionPools()) == NI_OK);
        SENDER_CHECK(sender.configureConnectionPools(first, NetConnectionPoolConfig()) == NI_OK);
        SENDER_CHECK(!sender.gatewayReady(first) && !sender.gatewayReady(second));
        SENDER_CHECK(sender.gatewayGeneration(first) == 0 && sender.gatewayGeneration(second) == 0);
        SENDER_CHECK(sender.configureCompression(first, nullptr, 0) == NI_OK);
        SENDER_CHECK(sender.configureCompression(first, nullptr, 1) < 0);
        SENDER_CHECK(sender.backend().configureGateways(first, "invalid", nullptr) == NI_INVALID_ARGUMENT);
        SENDER_CHECK(sender.backend().configureGateways(first, "127.0.0.1:1", nullptr) == NI_OK);
        char oversized[4098] = {};
        for (uint32_t index = 0; index < 4097; ++index)
        {
            oversized[index] = 'x';
        }
        SENDER_CHECK(sender.backend().configureGateways(first, oversized, nullptr) == NI_INVALID_ARGUMENT);
        SENDER_CHECK(sender.backend().configureGateways(first, nullptr, oversized) == NI_INVALID_ARGUMENT);
        SENDER_CHECK(sender.backend().configureGateways(first, nullptr, nullptr) == NI_OK);
        requestId = 19;
        SENDER_CHECK(sender.beginRequest(first, 1, 1, 10, requestId) < 0 && requestId == 0);
        SENDER_CHECK(sender.sendRequest(first, 1, nullptr, 0) < 0);
        SENDER_CHECK(sender.postRequest(first, 1, nullptr, 0) < 0);
        SENDER_CHECK(sender.cancelRequest(first, 1) < 0);
        SENDER_CHECK(sender.pollGateway(first) == NI_OK);
        SENDER_CHECK(sender.destroyClient(first) == NI_OK && first == nullptr);
        SENDER_CHECK(sender.prepareGateway(second) == NI_OK);
        SENDER_CHECK(sender.destroyClient(second) == NI_OK && second == nullptr);
        SENDER_CHECK(sender.destroyClient(first) == NI_OK && sender.destroyClient(second) == NI_OK);
    }
    // 在真实创建/准备之后展开与取消、期限异常相同的栈，必须恢复拥有变量。
    for (uint32_t phase = 0; phase < 2; ++phase)
    {
        NetSenderClient* unwound = nullptr;
        try
        {
            NetFacadeTestOwner<NetSenderClient*> owner(unwound, FacadeDestroyClient);
            SENDER_CHECK(sender.createClient(unwound) == NI_OK && unwound != nullptr);
            if (phase != 0) { SENDER_CHECK(sender.prepareGateway(unwound) == NI_OK); }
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
    // 从正式上层入口验证文件流创建、快照和取消，不借助私有布局或C++反调C包装。
    NetInterfaceFileInfo info = {};
    info.direction = 1;
    info.state = NI_FILE_TRANSFERRING;
    info.chunk = 1024;
    info.window = 1;
    info.total = 1;
    info.stream = 9;
    info.expiresUtc = 2000000000;
    info.transfer[0] = 1;
    info.token[0] = 2;
    info.hash[0] = 3;
    // 文件流也在下一次可抛检查前接管，异常测试失败时仍尝试回收供负例使用。
    NetInterfaceFileFlowHandle unwoundFlow = nullptr;
    try
    {
        NetFacadeTestOwner<NetInterfaceFileFlowHandle> owner(unwoundFlow, FacadeDestroyFlow);
        SENDER_CHECK(sender.fileProtocol().fileFlowCreate(&info, 101, 1, 10, 0, 1000, &unwoundFlow) == NI_OK && unwoundFlow != nullptr);
        throw 37;
    }
    catch (int marker)
    {
        if (marker != 37) { throw; }
    }
    const bool flowReleased = unwoundFlow == nullptr;
    if (unwoundFlow != nullptr) { FacadeDestroyFlow(unwoundFlow); }
    SENDER_CHECK(flowReleased);
    NetInterfaceFileFlowHandle flow = nullptr;
    NetFacadeTestOwner<NetInterfaceFileFlowHandle> flowOwner(flow, FacadeDestroyFlow);
    SENDER_CHECK(sender.fileProtocol().fileFlowCreate(nullptr, 101, 1, 10, 0, 1000, &flow) == NI_INVALID_ARGUMENT && flow == nullptr);
    SENDER_CHECK(sender.fileProtocol().fileFlowCreate(&info, 101, 1, 10, 0, 1000, &flow) == NI_OK && flow != nullptr);
    uint8_t wire[NET_INTERFACE_FILE_INFO_SIZE] = {};
    int32_t result = NI_INVALID_STATE;
    SENDER_CHECK(sender.fileProtocol().fileFlowSnapshotWire(flow, wire, sizeof(wire), &result) == NI_OK);
    NetInterfaceFileInfo decoded = {};
    SENDER_CHECK(sender.fileProtocol().fileParseInfo(wire, sizeof(wire), &decoded) == NI_OK);
    SENDER_CHECK(decoded.stream == 9 && decoded.total == 1 && decoded.transfer[0] == 1 && decoded.token[0] == 2);
    SENDER_CHECK(sender.fileProtocol().fileFlowCancel(flow, NI_CANCELLED) == NI_OK);
    SENDER_CHECK(sender.fileProtocol().fileFlowSnapshot(flow, &decoded, &result) == NI_OK && result == NI_CANCELLED);
    FacadeDestroyFlow(flow);
    sender.fileProtocol().fileFlowDestroy(nullptr);
    SENDER_CHECK(&NetSender::backend() == &NetSender::backend());
    SENDER_CHECK(NetSender::pointerBytes() == sizeof(void*));
    SENDER_CHECK(NetSender::randomBytes(nullptr, 0) == NI_OK);
    SENDER_CHECK(NetSender::randomBytes(nullptr, 1) == NI_INVALID_ARGUMENT);
    uint8_t entropy[34];
    for (uint32_t i = 0; i < 34; ++i)
    {
        entropy[i] = 0xa5;
    }
    SENDER_CHECK(NetSender::randomBytes(entropy + 1, 8193) == NI_INVALID_ARGUMENT);
    for (uint32_t i = 0; i < 34; ++i)
    {
        SENDER_CHECK(entropy[i] == 0xa5);
    }
    #undef SENDER_CHECK
}