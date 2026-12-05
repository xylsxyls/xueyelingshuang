#include "NetGatewayProcessSystem.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstdio>
#include <cstring>

#ifndef _WIN32
#include <unistd.h>

/** 仅在隔离夹具保留祖先测试进程组，使外层监督器能完整回收全部后代
@return 当前真实PID；不验证生产setsid脱离行为，该行为需目标平台专门验证
*/
static pid_t NetGatewayFixtureOwnedSession()
{
    return getpid();
}
#define setsid NetGatewayFixtureOwnedSession
#endif

// 守护实际创建/观察测试网关子进程；控制页只能落在父测试的独占目录。
#define CSystem NetGatewayProcessSystem
#include "../../NetSender/NetSender/src/NetSenderGatewayCoordinator.cpp"
#include "../../NetClientManager/NetClientManager/NetClientGatewayConfiguration.cpp"
#include "../../NetClientManager/NetClientManager/NetClientGatewaySupervisorProcess.cpp"
#include "../../NetClientManager/NetClientManager/NetClientGuardCommand.cpp"
#define main NetGatewayFixtureGuardEntry
#include "../../NetClientManager/NetClientManager/NetClientGuardEntry.cpp"
#undef main
#undef CSystem
#ifndef _WIN32
#undef setsid
#endif

/** 隔离守护入口，拒绝脱离测试作用域的启动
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
        std::puts("NET_GATEWAY_ISOLATED_FIXTURE Guard");
        return 0;
    }
    return NetGatewayFixtureGuardEntry(argc, argv);
}