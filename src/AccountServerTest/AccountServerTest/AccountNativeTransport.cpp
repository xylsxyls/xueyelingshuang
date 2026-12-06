#include "AccountNetworkTransport.h"
#define NET_SENDER_USE_C
#include "NetWork/NetSenderAPI.h"
#include <NetWork/NetWorkAPI.h>
#include <LibuvTcp/LibuvTcpAPI.h>
#include "CSystem/CSystemAPI.h"

/** 在创建任何NetWork客户端前登记真实字节宿主和强随机
@return NI结果，失败不创建客户端
*/
static int32_t ConfigureAccountNativeHost()
{
    NetHostFunctions host = {};
    host.structSize = sizeof(host);
    host.version = 1;
    host.create = LibuvTcp::hostCreate;
    host.listen = LibuvTcp::hostListen;
    host.connect = LibuvTcp::hostConnect;
    host.poll = LibuvTcp::hostPoll;
    host.write = LibuvTcp::post;
    host.pauseRead = LibuvTcp::hostPauseRead;
    host.close = LibuvTcp::hostClose;
    host.shutdown = LibuvTcp::hostShutdown;
    host.destroy = LibuvTcp::hostDestroy;
    host.localPort = LibuvTcp::hostLocalPort;
    host.peerCount = LibuvTcp::hostPeerCount;
    host.entropy = CSystem::secureRandomBytesCallback;
    host.execution.create = LibuvTcp::hostLoopCreate;
    host.execution.exchange = LibuvTcp::hostLoopExchange;
    host.execution.begin = LibuvTcp::hostLoopBegin;
    host.execution.wait = LibuvTcp::hostLoopWait;
    host.execution.wake = LibuvTcp::hostLoopWake;
    host.execution.destroy = LibuvTcp::hostLoopDestroy;
    return NetWork::configureHost(host, LibuvTcp::hostDialOutputPending, 16U * 1024U * 1024U);
}

#include "AccountProviderTransport.inl"

const AccountNetworkFunctions& AccountNativeFunctions()
{
    static const AccountNetworkFunctions functions = {
        ConfigureAccountNativeHost, ProviderCreate, ProviderConnect, ProviderPoll,
        ProviderBegin, ProviderPost, ProviderSend, ProviderCancel, ProviderClose,
        ProviderState, ProviderDestroy, nullptr};
    return functions;
}

/** 创建NetWork并行分派句柄，Account回调仍由测试owner收集 */
static int32_t ProviderParallelCreate(const NetInterfaceClientCallbacks* callbacks, AccountNetworkHandle* handle)
{
    return ProviderCreateMode(callbacks, handle, 1);
}

const AccountNetworkFunctions& AccountNativeParallelFunctions()
{
    static const AccountNetworkFunctions functions = {
        ConfigureAccountNativeHost, ProviderParallelCreate, ProviderConnect, ProviderPoll,
        ProviderBegin, ProviderSend, ProviderSend, ProviderCancel, ProviderClose,
        ProviderState, ProviderDestroy, nullptr};
    return functions;
}