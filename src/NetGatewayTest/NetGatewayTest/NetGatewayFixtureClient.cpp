#include "NetGatewayProcessSystem.h"
#include "CStringManager/CStringManagerAPI.h"
#include "ProcessWork/ProcessWorkAPI.h"
#include <cstdio>
#include <cstring>

// 直接编译当前管理器控制流；仅系统租约和登录命令落点采用测试适配器。
#define CSystem NetGatewayProcessSystem
#include "../../NetSender/NetSender/src/NetSenderGatewayCoordinator.cpp"
#define main NetGatewayFixtureClientEntry
#include "../../NetClientManager/NetClientManager/NetClientGatewayConfiguration.cpp"
#include "../../NetClientManager/NetClientManager/NetClientGatewayChild.cpp"
#include "../../NetClientManager/NetClientManager/NetClientManager.cpp"
#undef main
#undef CSystem

/** 独占测试宿主入口；没有本批次作用域时拒绝运行
@param [in] argc 命令行参数数目，包含程序名
@param [in] argv 生命周期覆盖本次入口调用的参数数组
@return 自检成功为0，隔离配置失败为2，其余返回正式入口退出码
*/
int main(int argc, char** argv)
{
    if (NetGatewayProcessSystem::scope().empty())
    {
        return 2;
    }
    if (argc == 2 && std::strcmp(argv[1], "--fixture-selfcheck") == 0)
    {
        std::puts("NET_GATEWAY_ISOLATED_FIXTURE Client");
        return 0;
    }
    if (!ProcessWork::instance().setReceiveName(NetGatewayProcessSystem::role("NetClientManager")))
    {
        return 2;
    }
    // 只在隔离包装器阻挡实际入口；正式Manager没有任何测试开关。
    const std::string barrier = CSystem::joinPath(NetGatewayProcessSystem::sharedApplicationDataDirectory(), "hold-started");
    const uint64_t until = CSystem::monotonicMilliseconds() + 15000;
    while (CSystem::pathEntryStateUtf8(barrier) == 1 && CSystem::monotonicMilliseconds() < until)
    {
        CSystem::Sleep(1);
    }
    if (CSystem::pathEntryStateUtf8(barrier) != 0) { return 2; }
    return NetGatewayFixtureClientEntry(argc, argv);
}