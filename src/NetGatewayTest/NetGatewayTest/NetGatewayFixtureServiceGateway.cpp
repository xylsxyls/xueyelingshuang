#include "NetGatewayFixtureServerLease.h"
#include "NetGatewayProcessSystem.h"
#include "CStringManager/CStringManagerAPI.h"

// 编译当前 SDK 实现，仅将夹具批次中的角色就绪查询映射到同批租约。
#define NetSenderServerLease NetGatewayServerLeaseView
#define CSystem NetGatewayProcessSystem
#include "../../NetSender/NetSender/src/NetSenderServiceGateway.cpp"
#undef CSystem
#undef NetSenderServerLease