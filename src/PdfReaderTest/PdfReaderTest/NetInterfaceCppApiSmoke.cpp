#define NET_INTERFACE_NO_AUTOLINK
#include "NetInterface/NetInterfaceAPI.h"

/** 确认桌面网关唯一C++入口暴露RPC状态；Core公开C接口另由CApiSmoke验证
@return 成功RPC状态值
*/
int pdfReaderNetworkCppCompileSmoke()
{
    const NetInterfaceRpcStatus result = NI_RPC_SUCCESS;
    return static_cast<int>(result);
}