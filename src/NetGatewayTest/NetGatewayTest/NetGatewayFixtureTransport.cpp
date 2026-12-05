#include "NetGatewayProcessSystem.h"
#include "CStringManager/CStringManagerAPI.h"

// 编译当前 SDK 实现，仅将夹具批次中的角色就绪查询映射到同批租约。
#define CSystem NetGatewayProcessSystem
#include "../../NetSender/NetSender/src/NetSenderGatewayTransport.cpp"
#undef CSystem