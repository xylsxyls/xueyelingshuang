#include "NetGatewayProcessSystem.h"
#include <cstdio>
#include <cstring>

// 复用当前账号服务入口；所有网络依赖由本测试夹具的独立凭据提供。
#define main NetGatewayFixtureAccountEntry
#include "../../AccountServer/AccountServer/AccountServer.cpp"
#undef main

/** 只允许在有效测试作用域中启动当前账号服务。
@param [in] argc 参数数量。
@param [in] argv 独立测试配置；数据库必须由测试脚本创建。
@return 0自检或服务正常结束，2无作用域，否则返回服务状态。
*/
int main(int argc, char** argv)
{
    if (NetGatewayProcessSystem::scope().empty())
    {
        return 2;
    }
    if (argc == 2 && std::strcmp(argv[1], "--fixture-selfcheck") == 0)
    {
        std::puts("NET_GATEWAY_ISOLATED_FIXTURE Account");
        return 0;
    }
    return NetGatewayFixtureAccountEntry(argc, argv);
}