#pragma once
#include "NetInterface/NetInterfaceAPI.h"

// 不透明句柄不跨提供方传递；每张表只由创建它的模块执行
typedef struct NetSenderClientOpaque* AccountNetworkHandle;

// 测试只统一三种正式门面的调用方式，不实现协议、请求分派或账号算法
struct AccountNetworkFunctions
{
    int32_t (*configure)();
    int32_t (*create)(const NetInterfaceClientCallbacks* callbacks, AccountNetworkHandle* handle);
    int32_t (*connect)(AccountNetworkHandle handle, uint32_t product, int32_t pid, const NetInterfaceClientOptions* options);
    int32_t (*poll)(AccountNetworkHandle handle);
    int32_t (*begin)(AccountNetworkHandle handle, uint32_t product, uint32_t operation, uint32_t timeoutMs, uint64_t* request);
    int32_t (*post)(AccountNetworkHandle handle, uint64_t request, const uint8_t* bytes, uint32_t size);
    int32_t (*send)(AccountNetworkHandle handle, uint64_t request, const uint8_t* bytes, uint32_t size);
    int32_t (*cancel)(AccountNetworkHandle handle, uint64_t request);
    int32_t (*close)(AccountNetworkHandle handle, int32_t reason);
    int32_t (*state)(AccountNetworkHandle handle, uint64_t* generation, int32_t* ready);
    int32_t (*destroy)(AccountNetworkHandle handle);
    int32_t (*desktop)(AccountNetworkHandle handle, int32_t pid);
};

/** 取得进程内多生产者正式门面函数表
@return 本模块静态函数表，只消费配套NetWork SDK
*/
const AccountNetworkFunctions& AccountNativeFunctions();

/** 取得默认桌面IPC门面函数表
@return 本模块静态函数表，固定PID只用于本轮拥有的隔离宿主
*/
const AccountNetworkFunctions& AccountDesktopFunctions();

/** 取得原生单执行者Peer门面函数表
@return 本模块静态函数表，不另建协议实现
*/
const AccountNetworkFunctions& AccountPeerFunctions();

/** 取得NetWork并行send门面；结果仍通过单owner邮箱交给Account
@return 本模块静态函数表
*/
const AccountNetworkFunctions& AccountNativeParallelFunctions();