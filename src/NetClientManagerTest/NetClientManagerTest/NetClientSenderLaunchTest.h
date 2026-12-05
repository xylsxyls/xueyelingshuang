#pragma once
#include "../../NetGatewayTest/NetGatewayTest/NetGatewayVerifiedLaunch.h"

// 只在ClientTest重编译桌面启动单元，隔离查找路径，不改业务公开NetSender入口
class NetClientSenderLaunchSystem : public NetGatewayVerifiedLaunch
{
public:
    /** 查询安装的公开SDK是否将启动模块链接进测试进程。静态SDK返回true。 */
    static bool staticSdk();
    /** 在父测试已核验的夹具目录查找真实Guard
    @return 夹具目录中的模拟业务路径；作用域或目录缺失时空串，禁止退回正式部署
    */
    static std::string currentExecutablePathUtf8();
    /** 查询子监视；本用例的受控监视第一次观察失败，其他监视走真实夹具。 */
    static int32_t pollProcessMonitor(uint64_t monitor, int32_t& exitCode);
    /** 受控监视第二次关闭时清零，模拟暂不能回收的直接子进程。 */
    static void closeProcessMonitor(uint64_t& monitor);
    /** 验证观察失败及启动失败交回的监视都能由后续公开轮询回收。成功返回0。 */
    static int deferredMonitorCleanup();
};