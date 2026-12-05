#pragma once
#include "NetGatewayProcessSystem.h"
#include "NetTestProcess.h"
#include "CStringManager/CStringManagerAPI.h"

// 业务启动夹具在提交真实控制命令前核验实际选中的 Guard 及其同目录 Manager。
class NetGatewayVerifiedLaunch : public NetGatewayProcessSystem
{
public:
    /** 用只读自检命令验证两种角色，等待检查进程和后代退出。
    @param [in] guard 实际启动路径，含正式查找规则选出的目录
    @param [in] root 当前夹具独占的日志目录
    @return 两个程序均明确报告预期测试角色时为 true
    */
    static bool verifyClientPair(const std::string& guard, const std::string& root)
    {
        if (root.empty() || guard.empty() || !CSystem::createDirectoriesUtf8(root)) { return false; }
        const std::string directory = CSystem::parentDirectoryUtf8(guard);
#ifdef _WIN32
        const char* managerName = "NetClientManager1.1.exe";
#else
        const char* managerName = "NetClientManager1.1";
#endif
        const std::string programs[] = {guard, CSystem::joinPath(directory, managerName)};
        const char* roles[] = {"Guard", "Client"};
        for (size_t i = 0; i < 2; ++i)
        {
            const std::string token = CSystem::uuid(0);
            if (token.empty() || !CSystem::plainFileUtf8(programs[i])) { return false; }
            const std::string log = CSystem::joinPath(root, "verify-role-" + token + ".log");
            bool matched = false;
            {
                NetTestProcess child;
                int32_t code = -1;
                std::string proof;
                if (!child.start(programs[i], {"--fixture-selfcheck"}, log)) { return false; }
                const std::string expected = std::string("NET_GATEWAY_ISOLATED_FIXTURE ") + roles[i];
                matched = child.wait(5000, code) == 1 && code == 0 && child.waitTree(1000) == 1 &&
                    child.output(proof) && (proof == expected + "\n" || proof == expected + "\r\n");
            }
            if (!CSystem::deleteFile(CStringManager::Utf8ToUnicode(log)) || !matched) { return false; }
        }
        return true;
    }

    /** 将生产代码选择的实际 Guard 路径交给同一套自检；通过后才提交控制命令。
    @param [in] executable,arguments,breakaway 与 NetGatewayProcessSystem 启动接口一致
    @param [out] pid,monitor 交给调用方的子进程身份和监视，失败时清零
    @return 0 为启动成功，其他值为隔离校验或系统错误
    */
    static uint32_t startChildProcess(const std::string& executable, const std::vector<std::string>& arguments,
        uint32_t& pid, uint64_t& monitor, bool breakaway = false)
    {
        pid = 0;
        monitor = 0;
        if (!verifyClientPair(executable, sharedApplicationDataDirectory())) { return 87; }
        return NetGatewayProcessSystem::startChildProcess(executable, arguments, pid, monitor, breakaway);
    }
};