#include "NetGatewayTestPlatform.h"
#include "NetSenderProviderCProbe.h"
#if !NET_GATEWAY_TEST_DESKTOP
#include "NetPeer/NetSenderAPI.h"
#else
#include "NetWork/NetSenderAPI.h"
#endif

/** 验证纯C消费当前平台的NetSender提供方时只选择一个公开别名
@return 0通过；非零表示公共入口参数或释放契约不符
*/
int netSenderProviderCProbe(void)
{
    NetSenderClientHandle handle = (NetSenderClientHandle)1;
    if (netSenderClientCreate(0, &handle) != NI_INVALID_ARGUMENT || handle != 0)
    {
        return 1;
    }
    return netSenderClientDestroy(0) == NI_OK ? 0 : 2;
}