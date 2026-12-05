#include "NetClientGuardCommand.h"
#include "CSystem/CSystemAPI.h"
#include <csignal>
#include <cstdio>
#ifdef _WIN32
#include "CDump/CDumpAPI.h"
#endif

#if ATOMIC_BOOL_LOCK_FREE != 2
#error NetClientManagerGuard requires an always lock-free signal flag
#endif
// 入口仅由操作系统信号回调写停止位，实际清理仍由主线程执行。
static std::atomic<bool> g_clientGuardStop(false);

/** 标准信号只请求主线程协作收尾
@param [in] signal 操作系统信号编号
*/
static void ClientGuardSignal(int signal)
{
    (void)signal;
    g_clientGuardStop.store(true, std::memory_order_relaxed);
}

/** 客户端网关唯一命令入口；默认常驻，显式覆盖/解绑/停止
@param [in] argc 原平台参数数量
@param [in] argv 原参数；Windows通过CSystem取得Unicode命令行
@return 正常0、运行错误1、参数错误2
*/
int main(int argc, char** argv)
{
#ifdef _WIN32
    if (!CSystem::bindInheritedOutput()) { return 1; }
    if (!CDump::declareDumpFile())
    {
        std::fputs("Cannot install gateway crash diagnostics\n", stderr);
    }
#endif
    try
    {
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments)) { return 2; }
        if (std::signal(SIGINT, ClientGuardSignal) == SIG_ERR || std::signal(SIGTERM, ClientGuardSignal) == SIG_ERR)
        {
            return 1;
        }
        NetClientGuardCommand command;
        return command.run(arguments, g_clientGuardStop);
    }
    catch (...)
    {
        CSystem::writeTextOutput("CLIENT_GATEWAY_GUARD_FAILED: command exception\n", stderr);
        return 1;
    }
}