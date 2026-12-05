#include "NetGatewayVerifiedLaunch.h"
#include "CStringManager/CStringManagerAPI.h"

// 链接此测试翻译单元后，静态库中同名对象不被拉入；其余发送实现保持原实现。
#define CSystem NetGatewayVerifiedLaunch
#include "../../NetSender/NetSender/src/NetSenderGatewayCoordinator.cpp"
#include "../../NetSender/NetSender/src/NetSenderGatewayLaunch.cpp"
#undef CSystem