#include "NetSender/NetSenderAPI.h"
#include <cstdint>
#include <cstdio>
#include <type_traits>

// 交付用例1/2/3：NetSender/NetPeer/NetWork，瞬时，分别在独立输出目录执行
// 预期：同一业务TU仅经已发布统一入口编译；provider类型及公共签名一致，内部核心不泄漏
// COMPILE只证明头图及声明；LINK再证明所选SDK的符号；RUN再验证无连接的参数边界
// 不创建线程、连接、文件流或客户端；不代替网络、TLS、设备、压力或跨平台运行覆盖
// 入口：cmake -DPROVIDER=NetPeer -DSDK_ROOT=<已发布SDK> -DOUTPUT_DIR=<新目录>
//       -DGENERATOR=<生成器> [-DTOOLCHAIN=<工具链>] -P NetSenderPublicSdkTest.cmake
// 链接/运行另传MODE=LINK或RUN和LIBRARIESRELY=<SDK/lib内相对库名列表>
// EXPECTED_POINTER_BYTES=4/8由外部目标架构指定，不能用64位消费结果代替32位能力证据

static_assert(sizeof(uint32_t) == 4 && sizeof(uint64_t) == 8, "SDK fixed-width integer contract");
static_assert(sizeof(std::uintptr_t) == sizeof(void*), "SDK pointer representation contract");
#if defined(NET_PUBLIC_SDK_POINTER_BYTES)
static_assert(sizeof(void*) == NET_PUBLIC_SDK_POINTER_BYTES, "SDK requested pointer width");
#endif

#if NET_PUBLIC_SDK_PROVIDER == 1
typedef int NetSenderIpc;
static_assert(std::is_same<NetSenderBackend, NetSenderDesktopBackend>::value, "Desktop SDK provider");
#elif NET_PUBLIC_SDK_PROVIDER == 2
static_assert(std::is_same<NetSender, NetPeerNetSender>::value, "NetPeer shared SDK entry");
#elif NET_PUBLIC_SDK_PROVIDER == 3
static_assert(std::is_same<NetSender, NetWorkNetSender>::value, "NetWork shared SDK entry");
#else
#error Select exactly one public SDK provider
#endif

#if NET_PUBLIC_SDK_PROVIDER != 1
// 这些核心类不属于统一业务入口；即使SDK中残留私有头也不得经入口引入
typedef int NetPeer;
typedef int NetWork;
typedef int NetHostSocket;
typedef int NetPeerClientBackend;
typedef int NetWorkHostBridge;
typedef int NetFileIo;
#endif

static_assert(std::is_same<decltype(&NetSender::instance), NetSender& (*)()>::value, "instance contract");
static_assert(std::is_same<decltype(&NetSender::configureWorkers), int32_t (*)(uint32_t)>::value, "configureWorkers contract");
static_assert(std::is_same<decltype(&NetSender::configureDispatch), int32_t (NetSender::*)(NetSenderClient*, bool)>::value, "configureDispatch contract");
static_assert(std::is_same<decltype(&NetSender::createClient), int32_t (NetSender::*)(NetSenderClient*&)>::value, "createClient contract");
static_assert(std::is_same<decltype(&NetSender::prepareGateway), int32_t (NetSender::*)(NetSenderClient*)>::value, "prepareGateway contract");
static_assert(std::is_same<decltype(&NetSender::connectGateway), int32_t (NetSender::*)(NetSenderClient*, const NetSenderGatewayOptions&, NetSessionListener*)>::value, "connectGateway contract");
static_assert(std::is_same<decltype(&NetSender::connectServiceGateway), int32_t (NetSender::*)(NetSenderClient*, uint32_t, const NetSenderGatewayOptions&, NetSessionListener*)>::value, "connectServiceGateway contract");
static_assert(std::is_same<decltype(&NetSender::configureRequestPool), int32_t (NetSender::*)(NetSenderClient*, const LockFreeHashMapPoolConfig&)>::value, "configureRequestPool contract");
static_assert(std::is_same<decltype(&NetSender::configureSubmissionPools), int32_t (NetSender::*)(NetSenderClient*, const NetSenderSubmissionPools&)>::value, "configureSubmissionPools contract");
static_assert(std::is_same<decltype(&NetSender::configureConnectionPools), int32_t (NetSender::*)(NetSenderClient*, const NetConnectionPoolConfig&)>::value, "configureConnectionPools contract");
static_assert(std::is_same<decltype(&NetSender::configureCompression), int32_t (NetSender::*)(NetSenderClient*, const uint32_t*, uint32_t)>::value, "configureCompression contract");
static_assert(std::is_same<decltype(&NetSender::pollGateway), int32_t (NetSender::*)(NetSenderClient*)>::value, "pollGateway contract");
static_assert(std::is_same<decltype(&NetSender::beginRequest), int32_t (NetSender::*)(NetSenderClient*, uint32_t, uint32_t, uint32_t, uint64_t&)>::value, "beginRequest contract");
static_assert(std::is_same<decltype(&NetSender::postRequest), int32_t (NetSender::*)(NetSenderClient*, uint64_t, const uint8_t*, uint32_t)>::value, "postRequest contract");
static_assert(std::is_same<decltype(&NetSender::cancelRequest), int32_t (NetSender::*)(NetSenderClient*, uint64_t)>::value, "cancelRequest contract");
static_assert(std::is_same<decltype(&NetSender::postData), int32_t (NetSender::*)(NetSenderClient*, const NetInterfaceFrame&)>::value, "postData contract");
static_assert(std::is_same<decltype(&NetSender::closeGateway), void (NetSender::*)(NetSenderClient*, int32_t)>::value, "closeGateway contract");
static_assert(std::is_same<decltype(&NetSender::uninitGateway), void (NetSender::*)(NetSenderClient*)>::value, "uninitGateway contract");
static_assert(std::is_same<decltype(&NetSender::destroyClient), int32_t (NetSender::*)(NetSenderClient*&)>::value, "destroyClient contract");
static_assert(std::is_same<decltype(&NetSender::gatewayReady), bool (NetSender::*)(NetSenderClient*) const>::value, "gatewayReady contract");
static_assert(std::is_same<decltype(&NetSender::gatewayGeneration), uint64_t (NetSender::*)(NetSenderClient*) const>::value, "gatewayGeneration contract");
static_assert(std::is_same<decltype(&NetSender::lastGatewayError), int32_t (NetSender::*)(NetSenderClient*) const>::value, "lastGatewayError contract");
static_assert(std::is_same<decltype(&NetSender::sendRequest), int32_t (NetSender::*)(NetSenderClient*, uint64_t, const uint8_t*, uint32_t)>::value, "sendRequest contract");
static_assert(std::is_same<decltype(&NetSender::sendData), int32_t (NetSender::*)(NetSenderClient*, const NetInterfaceFrame&)>::value, "sendData contract");
static_assert(std::is_same<decltype(&NetSender::gatewayState), int32_t (NetSender::*)(NetSenderClient*, uint64_t&, bool&)>::value, "gatewayState contract");
static_assert(std::is_same<decltype(&NetSender::beginSendRequest), int32_t (NetSender::*)(NetSenderClient*, uint64_t, const uint8_t*, uint32_t, uint64_t&)>::value, "beginSendRequest contract");
static_assert(std::is_same<decltype(&NetSender::beginSendData), int32_t (NetSender::*)(NetSenderClient*, const NetInterfaceFrame&, uint64_t&)>::value, "beginSendData contract");
static_assert(std::is_same<decltype(&NetSender::sendResult), int32_t (NetSender::*)(NetSenderClient*, uint64_t)>::value, "sendResult contract");
static_assert(std::is_same<decltype(&NetSender::fileProtocol), NetFileProtocol& (NetSender::*)()>::value, "fileProtocol contract");
static_assert(std::is_same<decltype(&NetSender::pointerBytes), uint32_t (*)()>::value, "pointerBytes contract");
static_assert(std::is_same<decltype(&NetSender::randomBytes), int32_t (*)(uint8_t*, uint32_t)>::value, "randomBytes contract");
static_assert(std::is_same<decltype(&NetSender::backend), NetSenderBackend& (*)()>::value, "backend contract");

/** 强制优化构建保留被测函数地址，使声明存在但依赖符号缺失时在链接阶段失败。
@param [in] entry 当前 provider 的公开成员函数或静态函数地址
@return 指针对应一个公开入口时为 true
*/
template<class Function>
static bool NetPublicSdkLinked(Function entry)
{
    Function volatile linked = entry;
    return linked != nullptr;
}

/** 只经公开门面检查空客户端和空随机缓冲区的参数契约
@return 全部契约成立返回0，否则返回1
*/
int main()
{
    NetSender& sender = NetSender::instance();
    NetSenderClient* client = nullptr;
    uint64_t generation = 19;
    bool ready = true;
    const bool entriesLinked =
        NetPublicSdkLinked(&NetSender::instance) && NetPublicSdkLinked(&NetSender::configureWorkers) &&
        NetPublicSdkLinked(&NetSender::configureDispatch) && NetPublicSdkLinked(&NetSender::createClient) &&
        NetPublicSdkLinked(&NetSender::prepareGateway) && NetPublicSdkLinked(&NetSender::connectGateway) &&
        NetPublicSdkLinked(&NetSender::connectServiceGateway) && NetPublicSdkLinked(&NetSender::configureRequestPool) &&
        NetPublicSdkLinked(&NetSender::configureSubmissionPools) && NetPublicSdkLinked(&NetSender::configureConnectionPools) &&
        NetPublicSdkLinked(&NetSender::configureCompression) && NetPublicSdkLinked(&NetSender::pollGateway) &&
        NetPublicSdkLinked(&NetSender::beginRequest) && NetPublicSdkLinked(&NetSender::postRequest) &&
        NetPublicSdkLinked(&NetSender::cancelRequest) && NetPublicSdkLinked(&NetSender::postData) &&
        NetPublicSdkLinked(&NetSender::closeGateway) && NetPublicSdkLinked(&NetSender::uninitGateway) &&
        NetPublicSdkLinked(&NetSender::destroyClient) && NetPublicSdkLinked(&NetSender::gatewayReady) &&
        NetPublicSdkLinked(&NetSender::gatewayGeneration) && NetPublicSdkLinked(&NetSender::lastGatewayError) &&
        NetPublicSdkLinked(&NetSender::sendRequest) && NetPublicSdkLinked(&NetSender::sendData) &&
        NetPublicSdkLinked(&NetSender::gatewayState) && NetPublicSdkLinked(&NetSender::beginSendRequest) &&
        NetPublicSdkLinked(&NetSender::beginSendData) && NetPublicSdkLinked(&NetSender::sendResult) &&
        NetPublicSdkLinked(&NetSender::fileProtocol) && NetPublicSdkLinked(&NetSender::pointerBytes) &&
        NetPublicSdkLinked(&NetSender::randomBytes) && NetPublicSdkLinked(&NetSender::backend);
    const bool pointerValid = NetSender::pointerBytes() == sizeof(void*);
    const bool emptyRandomValid = NetSender::randomBytes(nullptr, 0) == NI_OK;
    const bool invalidRandomRejected = NetSender::randomBytes(nullptr, 1) == NI_INVALID_ARGUMENT;
    const bool emptyDestroyValid = sender.destroyClient(client) == NI_OK && client == nullptr;
    const bool invalidStateRejected = sender.gatewayState(nullptr, generation, ready) == NI_INVALID_ARGUMENT && generation == 0 && !ready;
    const bool invalidControlRejected = sender.controlGateway(static_cast<NetSenderGatewayControl>(-1)) == NI_INVALID_ARGUMENT;
    const bool idleControlReady = sender.pollGatewayControl() == NI_OK;
    if (!invalidControlRejected || !idleControlReady)
    {
        std::fprintf(stderr, "FAIL public SDK provider=%d invalidControl=%d idlePoll=%d\n",
            NET_PUBLIC_SDK_PROVIDER, invalidControlRejected, idleControlReady);
        return 1;
    }
    if (!entriesLinked || !pointerValid || !emptyRandomValid || !invalidRandomRejected || !emptyDestroyValid || !invalidStateRejected)
    {
        std::fprintf(stderr, "FAIL public SDK provider=%d pointer=%d emptyRandom=%d invalidRandom=%d emptyDestroy=%d invalidState=%d\n",
            NET_PUBLIC_SDK_PROVIDER, pointerValid, emptyRandomValid, invalidRandomRejected, emptyDestroyValid, invalidStateRejected);
        return 1;
    }
    std::printf("PASS public SDK provider=%d no-network contracts\n", NET_PUBLIC_SDK_PROVIDER);
    return 0;
}