#include "BatchPrinterServerTest.h"
#include "BatchPrinterServerTests.h"
#include "../../BatchPrinterServer/BatchPrinterServer/BatchPrinterServerHelper.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <cstdio>
#include <exception>
#include <chrono>

int32_t main(int32_t argc, char** argv)
{
    std::vector<std::string> arguments;
    if (!CSystem::commandArguments(argc, argv, arguments))
    {
        return 2;
    }
    std::vector<uint32_t> ids;
    ids.push_back(23);
    ids.push_back(1);
    ids.push_back(2);
    ids.push_back(5);
    ids.push_back(9);
    ids.push_back(10);
    ids.push_back(11);
    ids.push_back(13);
    ids.push_back(15);
    ids.push_back(19);
    ids.push_back(22);
    int32_t pid = 0;
    std::string login, passwordFile, password, reportPath;
    bool registerOnly = false;
    for (const std::string& option : arguments)
    {
        uint32_t value = 0;
        if (option.compare(0, 7, "--case=") == 0)
        {
            if (!BatchPrinterServerHelper::number(option.substr(7), 23, value) || value == 0)
            {
                return 2;
            }
            ids.assign(1, value);
        }
        else if (option.compare(0, 14, "--gateway-pid=") == 0)
        {
            if (!BatchPrinterServerHelper::number(option.substr(14), INT32_MAX, value))
            {
                return 2;
            }
            pid = static_cast<int32_t>(value);
        }
        else if (option.compare(0, 8, "--login=") == 0)
        {
            login = option.substr(8);
        }
        else if (option.compare(0, 16, "--password-file=") == 0)
        {
            passwordFile = option.substr(16);
        }
        else if (option.compare(0, 9, "--report=") == 0)
        {
            reportPath = option.substr(9);
        }
        else if (option == "--register-only")
        {
            registerOnly = true;
        }
        else
        {
            return 2;
        }
    }
    if (reportPath.empty())
    {
        return 2;
    }
    FILE* report = CSystem::openBinaryOutputFile(CStringManager::Utf8ToUnicode(reportPath));
    if (!report)
    {
        return 3;
    }
    bool outputGood = true;
    uint32_t passed = 0;
    if (!passwordFile.empty())
    {
        std::vector<uint8_t> bytes;
        if (!CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(passwordFile), 128, bytes) || bytes.empty())
        {
            CSystem::closeBinaryOutputFile(report);
            return 2;
        }
        password.assign(bytes.begin(), bytes.end());
        NetInterface::wipe(bytes.data(), static_cast<uint32_t>(bytes.size()));
    }
    const std::wstring names[] = {L"",
                                  L"启动参数拒绝边界",
                                  L"异步分派与慢任务隔离",
                                  L"账号与答题180秒闭环",
                                  L"断线撤销在线身份",
                                  L"缺失网关停止回收",
                                  L"高等级答题保级及同单一次",
                                  L"本项目渠道关闭拒绝",
                                  L"在线VIP自然到期",
                                  L"回调邮箱副本与预算",
                                  L"跨执行者有限生产",
                                  L"Core新配置及提供方边界",
                                  L"无账号服务的传输与独立关闭",
                                  L"Account统一请求与失败取消",
                                  L"各账号接口真实闭环及延迟",
                                  L"服务账号命令与原期限边界",
                                  L"真实密码拒绝与独立客户端会话替换",
                                  L"产品服务重启后的身份复核与订单恢复",
                                  L"渠道首查失败后的权威恢复",
                                  L"正常系统信号停止意图",
                                  L"错误答案耗尽后撤销可答状态",
                                  L"持续查询刷新与完整终态资源负载",
                                  L"取消与根请求预算独立归还", L"并发冷启动与最后账号退出"};
    for (uint32_t id : ids)
    {
        const auto began = std::chrono::steady_clock::now();
        const std::string line = "RUN " + std::to_string(id) + " " + CStringManager::UnicodeToUtf8(names[id]) + "\n";
        outputGood = CSystem::writeBinaryOutputFile(report, line.data(), line.size()) && outputGood;
        try
        {
            BatchPrinterServerTests::run(id, pid, login, password, registerOnly);
            ++passed;
            const std::string result = "PASS " + std::to_string(id) + " " +
                                       std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                          std::chrono::steady_clock::now() - began)
                                                          .count()) +
                                       "ms\n";
            outputGood = CSystem::writeBinaryOutputFile(report, result.data(), result.size()) && outputGood;
        }
        catch (const std::exception& error)
        {
            const std::string failure = "FAIL " + std::to_string(id) + " " + error.what() + "\n";
            outputGood = CSystem::writeBinaryOutputFile(report, failure.data(), failure.size()) && outputGood;
            std::fputs(failure.c_str(), stderr);
        }
        catch (...)
        {
            const std::string failure = "FAIL " + std::to_string(id) + " unknown exception\n";
            outputGood = CSystem::writeBinaryOutputFile(report, failure.data(), failure.size()) && outputGood;
        }
    }
    if (!password.empty())
    {
        NetInterface::wipe(reinterpret_cast<uint8_t*>(&password[0]), static_cast<uint32_t>(password.size()));
    }
    const std::string total = "TOTAL=" + std::to_string(ids.size()) + " PASS=" + std::to_string(passed) +
                              " FAIL=" + std::to_string(ids.size() - passed) + "\n";
    outputGood = CSystem::writeBinaryOutputFile(report, total.data(), total.size()) && outputGood;
    outputGood = CSystem::closeBinaryOutputFile(report) && outputGood;
    std::fputs(total.c_str(), stdout);
    return !outputGood ? 3 : passed == ids.size() ? 0 : 1;
}