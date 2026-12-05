#include "NetGatewayClientStackTest.h"
#include "NetGatewayVerifiedLaunch.h"
#include "NetTestProcess.h"
#include "NetSender/NetSenderGatewaySupervisor.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <atomic>
#include <csignal>
#include <cstdio>
#ifndef _WIN32
#include <unistd.h>
#endif

// 独立夹具进程的停止位，只由信号处理器写入。
static std::atomic<bool> g_stackTestStop(false);

/** 信号只通知当前夹具所有者执行协作收尾
@param [in] signal 系统信号编号，本处理器不区分具体来源
*/
static void StackTestSignal(int signal)
{
    (void)signal;
    g_stackTestStop.store(true, std::memory_order_relaxed);
}

/** 在本次拥有的树中检查实际Manager与Guard，不根据日志断言进程归属
@param [in] root 本次实际创建的短命Guard命令，持有整树所有权
@param [in] runtime 当前完整运行状态
@param [in] directory 配套夹具程序目录
@return 1两者均归本树，0两者均不归本树，-1异常或只有部分归属
*/
static int StackTestOwned(const NetTestProcess& root, const NetSenderGatewayRuntime& runtime,
    const std::string& directory)
{
#ifdef _WIN32
    std::vector<uint32_t> managers, guards;
    if (!root.ownedProcesses(CSystem::joinPath(directory, "NetClientManager1.2.exe"), managers) ||
        !root.ownedProcesses(CSystem::joinPath(directory, "NetClientManagerGuard1.2.exe"), guards))
    {
        return -1;
    }
    if (managers.empty() && guards.empty())
    {
        return 0;
    }
    return managers.size() == 1 && guards.size() == 1 &&
        managers[0] == runtime.m_managerPid && guards[0] == runtime.m_guardPid ? 1 : -1;
#else
    (void)directory;
    const pid_t managerGroup = getpgid(static_cast<pid_t>(runtime.m_managerPid));
    const pid_t guardGroup = getpgid(static_cast<pid_t>(runtime.m_guardPid));
    if (managerGroup < 0 || guardGroup < 0)
    {
        return -1;
    }
    const pid_t owner = static_cast<pid_t>(root.pid());
    if (managerGroup != owner && guardGroup != owner)
    {
        return 0;
    }
    return managerGroup == owner && guardGroup == owner ? 1 : -1;
#endif
}

int NetGatewayClientStackTest::run(const std::vector<std::string>& arguments)
{
    const std::string rootPath = NetGatewayProcessSystem::sharedApplicationDataDirectory();
    const std::string directory = CSystem::GetName(CSystem::currentExecutablePathUtf8(), 4);
    const std::string token = CSystem::uuid(0);
#ifdef _WIN32
    const std::string guard = CSystem::joinPath(directory, "NetClientManagerGuard1.2.exe");
#else
    const std::string guard = CSystem::joinPath(directory, "NetClientManagerGuard1.2");
#endif
    uint64_t birth = 0;
    const uint32_t self = CSystem::currentProcessPid();
    if (rootPath.empty() || token.empty() || !NetGatewayVerifiedLaunch::verifyClientPair(guard, rootPath) || !CSystem::processIdentity(self, birth))
    {
        return 1;
    }
    g_stackTestStop.store(false, std::memory_order_relaxed);
    const auto previousInterrupt = std::signal(SIGINT, StackTestSignal);
    const auto previousTerminate = std::signal(SIGTERM, StackTestSignal);
    if (previousInterrupt == SIG_ERR || previousTerminate == SIG_ERR)
    {
        if (previousInterrupt != SIG_ERR)
        {
            std::signal(SIGINT, previousInterrupt);
        }
        if (previousTerminate != SIG_ERR)
        {
            std::signal(SIGTERM, previousTerminate);
        }
        return 1;
    }
    NetTestProcess command;
    NetSenderGatewaySupervisor observer;
    bool owned = false;
    int result = 1;
    const std::string log = CSystem::joinPath(rootPath, "stack-command-" + token + ".log");
    try
    {
        std::vector<std::string> forwarded(arguments);
        forwarded.push_back("--business-pid=" + std::to_string(self));
        forwarded.push_back("--business-identity=" + std::to_string(birth));
        forwarded.push_back("--request-id=" + token);
        if (command.start(guard, forwarded, log))
        {
            int32_t code = -1;
            std::string output;
            const int32_t completed = command.wait(15000, code);
            if (command.output(output) && !output.empty())
            {
                CSystem::writeTextOutput(output.c_str(), stdout);
            }
            if (completed == 1 && code == 2 && command.waitTree(1000) == 1)
            {
                result = 2;
            }
            else if (completed == 1 && code == 0 && observer.open(false) == NI_OK)
            {
                NetSenderGatewayRuntime runtime = {};
                uint64_t ticket = 0;
                if (observer.query(runtime) == NI_OK && observer.ticket(self, birth, ticket) == NI_OK &&
                    observer.queryBound(self, birth, runtime.m_epoch, ticket, runtime) == NI_OK &&
                    runtime.m_phase == 2 && (runtime.m_flags & 4U) != 0 &&
                    NetSenderGatewaySupervisor::alive(runtime.m_guardPid, runtime.m_guardBirth) == 1 &&
                    NetSenderGatewaySupervisor::alive(runtime.m_managerPid, runtime.m_managerBirth) == 1)
                {
                    const int ownership = StackTestOwned(command, runtime, directory);
                    owned = ownership == 1;
                    if (ownership >= 0)
                    {
                        const std::string state = "CLIENT_STACK_STATE {\"pid\":" + std::to_string(runtime.m_managerPid) +
                            ",\"birth\":\"" + std::to_string(runtime.m_managerBirth) + "\",\"guard\":" +
                            std::to_string(runtime.m_guardPid) + ",\"guardBirth\":\"" + std::to_string(runtime.m_guardBirth) +
                            "\",\"launch\":\"" + std::to_string(runtime.m_launch) + "\",\"epoch\":\"" +
                            std::to_string(runtime.m_epoch) + "\",\"owned\":" + (owned ? "true" : "false") + "}\n";
                        const std::string started = "CLIENT_STACK_STARTED pid=" + std::to_string(runtime.m_managerPid) + "\n";
                        if (CSystem::writeTextOutput(state.c_str(), stdout) && CSystem::writeTextOutput(started.c_str(), stdout))
                        {
                            if (!owned)
                            {
                                result = observer.release(self, birth, ticket, false) == NI_OK &&
                                    command.waitTree(1000) == 1 &&
                                    CSystem::writeTextOutput("CLIENT_STACK_REUSED\n", stdout) ? 0 : 1;
                            }
                            else
                            {
                                const uint64_t begin = CSystem::monotonicMilliseconds();
                                bool stopped = false;
                                while (CSystem::monotonicMilliseconds() - begin < 120000)
                                {
                                    if (g_stackTestStop.load(std::memory_order_relaxed) && !stopped)
                                    {
                                        if (observer.destroy() != NI_OK)
                                        {
                                            break;
                                        }
                                        stopped = true;
                                    }
                                    const int32_t tree = command.waitTree(0);
                                    if (tree != 0)
                                    {
                                        result = tree == 1 && observer.query(runtime) == NI_OK &&
                                            runtime.m_phase == 0 && runtime.m_guardPid == 0 &&
                                            runtime.m_managerPid == 0 ? 0 : 1;
                                        break;
                                    }
                                    CSystem::Sleep(1);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    catch (...)
    {
        result = 1;
    }
    // 异常和超时仍先请求本次拥有栈协作退出，之后才由自有树兜底；兜底不改失败结果。
    if (owned && result != 0)
    {
        observer.destroy();
        command.waitTree(5000);
    }
    const bool cleaned = command.terminateTree();
    std::signal(SIGINT, previousInterrupt);
    std::signal(SIGTERM, previousTerminate);
    if (!cleaned || !CSystem::deleteFile(CStringManager::Utf8ToUnicode(log)))
    {
        return 1;
    }
    return result;
}