#include "NetSenderLinkOrderCase.h"
#include "NetSenderPreparedLinkCase.h"
#include "PlatformTest/PlatformTestAPI.h"
#include "NetGatewayIdentity.h"
#include "CStringManager/CStringManagerAPI.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#endif
#include "NetGatewayReceiveTest.h"
#include "NetLinkTestCases.h"
#include "NetSenderServiceGatewayTest.h"
#include "NetSenderServiceOutgoingTest.h"
#include "NetSenderServiceProxyTest.h"
#include "NetSenderServiceQueueTest.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

/** 检查本测试进程的单调时钟期限，供网关断言循环调用
*/
void netTestCheckpoint()
{
    static const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
    if (std::chrono::steady_clock::now() >= deadline)
    {
        throw std::runtime_error("sender gateway module deadline");
    }
}

/** 使用测试节点身份执行管理链路、队列、出站和入站回归
@param [in] argc 含程序名的参数数量
@param [in] argv 主进程接收测试身份文件路径或--output=全新目录；后者用本目标独立测试根签发身份。
    保序子进程接收标记、父进程号及相同身份路径；--isolated-allocation=service-registration只运行独立登记故障审计
@return 全部通过返回0，测试失败返回1，参数错误返回2
*/
int main(int argc, char** argv)
{
    try
    {
        netTestCheckpoint();
        std::vector<std::string> args;
        if (!CSystem::commandArguments(argc, argv, args)) { return 2; }
        if (args.size() == 1 && args[0] == "--isolated-allocation=service-registration")
        {
            return NetSenderServiceQueueTest::registrationAudit();
        }
        if (args.size() == 4 && args[0] == "--sender-prepared-child")
        {
            const char* pidText = args[1].c_str();
            const char* modeText = args[3].c_str();
            unsigned pid = 0, mode = 0;
            if (!PlatformTest::caseNumber(pidText, INT32_MAX, pid) || *pidText != 0 ||
                !PlatformTest::caseNumber(modeText, 6, mode) || *modeText != 0)
            {
                return 2;
            }
            return SenderPreparedLinkCase::child(static_cast<int32_t>(pid), args[2], mode - 1);
        }
        if (args.size() == 3 && args[0] == "--sender-order-child")
        {
            const std::string& pid = args[1];
            if (pid.empty() || pid.find_first_not_of("0123456789") != std::string::npos)
            {
                return 2;
            }
            const unsigned long parent = std::strtoul(pid.c_str(), nullptr, 10);
            if (!parent || parent > INT32_MAX)
            {
                return 2;
            }
            return NetSenderLinkOrderCase::child(static_cast<int32_t>(parent), args[2]);
        }
        if (args.size() != 1)
        {
            std::fputs("Usage: NetGatewayTest-sender <test-node-identity.dat | --output=new-directory>\n", stderr);
            return 2;
        }
        NetGatewayIdentity identity;
        if (args[0].compare(0, 9, "--output=") == 0)
        {
            const std::string directory = CSystem::canonicalPathUtf8(args[0].substr(9), false, true);
            if (directory.empty())
            {
                return 2;
            }
#ifdef _WIN32
            if (!CreateDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str(), nullptr))
            {
                return 2;
            }
#else
            if (mkdir(directory.c_str(), 0700) != 0)
            {
                return 2;
            }
#endif
            if (identity.loadOrCreate(directory) != NI_OK)
            {
                return 1;
            }
            args[0] = NetGatewayIdentity::dataPath(directory, "identity.dat");
        }
        if (NetLinkTestCases::senderDrainAudit(args[0].c_str()) != 0)
        {
            return 1;
        }
        NetGatewayReceiveTest::run();
        NetSenderServiceQueueTest::run();
        NetSenderServiceQueueTest::reentrant();
        NetSenderServiceQueueTest::registration();
        if (!NetSenderServiceProxyTest::run(false) || !NetSenderServiceGatewayTest::run() ||
            !NetSenderServiceGatewayTest::clockBoundary() || !NetSenderServiceOutgoingTest::run())
        {
            return 1;
        }
        std::puts("NetGatewayTest-sender PASS");
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "NetGatewayTest-sender: %s\n", error.what());
        return 1;
    }
}