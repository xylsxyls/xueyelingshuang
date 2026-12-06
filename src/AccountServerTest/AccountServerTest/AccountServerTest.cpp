#include "AccountTestPlatform.h"
#include "MysqlCpp/MysqlCppAPI.h"
#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "AccountServerTest.h"
#include "AccountDatabaseTestCases.h"
#include "AccountApiTestCases.h"
#include "AccountRequestTestCases.h"
#include "AccountNetworkTestCases.h"
#include "AccountNetworkStressCases.h"
#include "AccountNetworkSessionCases.h"
#include "Config.h"
#include "AccountExecutionTest.h"
#include "AccountGatewayRelay.h"
#ifdef ACCOUNT_GATEWAY_FIXTURES
#include "../../NetGatewayTest/NetGatewayTest/NetGatewayClientStackTest.h"
#include "../../NetGatewayTest/NetGatewayTest/NetGatewayProcessSystem.h"
#endif
#include "../../AccountServer/AccountServer/AccountServerExecution.h"
#include "CDump/CDumpAPI.h"
#include "Cini/CiniAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <chrono>
#include <csignal>
#include <cstdio>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
#endif

static volatile sig_atomic_t g_accountCancel = 0;
static std::chrono::steady_clock::time_point g_accountDeadline;
static const std::map<int32_t, AccountTestEntry> g_accountTests = {
    {131, {131, "状态查询已提交快照、时钟与撤权可见性", &AccountDatabaseTestCases::committedState, false, 60000, nullptr}},
    {130, {130, "统一十万轮密码注册登录与重置", &AccountDatabaseTestCases::passwordPolicy, false, 60000, nullptr}},
    {1, {1, "Crypto and isolated MySQL schema", &AccountDatabaseTestCases::cryptoAndSchema, false, 60000, nullptr}},
    {2, {2, "Registration and persistent account", &AccountDatabaseTestCases::registration, false, 60000, nullptr}},
    {3, {3, "Desktop and shared mobile session slots", &AccountDatabaseTestCases::sessions, false, 60000, nullptr}},
    {10, {10, "Verified providers and phone identity basics", &AccountDatabaseTestCases::providers, false, 60000, nullptr}},
    {4, {4, "Three minute VIP orders and idempotency", &AccountDatabaseTestCases::orders, false, 60000, nullptr}},
    {5, {5, "Atomic fulfillment rollback and restart", &AccountDatabaseTestCases::transactionRollback, false, 60000, nullptr}},
    {6, {6, "Concurrent MySQL fulfillment once only", &AccountDatabaseTestCases::concurrentFulfillment, false, 60000, nullptr}},
    {7, {7, "Public account SDK and service ABI", &AccountApiTestCases::publicApi, false, 60000, nullptr}},
    {8, {8, "Cancelled registration rolls back before commit", &AccountApiTestCases::cancellation, false, 60000, nullptr}},
    {9, {9, "Pure C public account API", &AccountApiTestCases::pureC, false, 60000, nullptr}},
    // 11为已退役的旧密码迁移用例，不复用编号。
    {12, {12, "Password verification and reset security boundaries", &AccountDatabaseTestCases::passwordRecovery, false, 60000, nullptr}},
    {13, {13, "Schema4 upgrade preserves users and resumes DDL", &AccountDatabaseTestCases::schemaUpgrade, false, 60000, nullptr}},
    {14, {14, "Public SDK SMS verification and password reset", &AccountApiTestCases::passwordRecovery, false, 60000, nullptr}},
    {15, {15, "SMS WeChat QQ adapter contracts and account hints", &AccountApiTestCases::loginChannels, false, 60000, nullptr}},
    {16, {16, "高等级VIP续时与到期等级隔离", &AccountRequestTestCases::vipLevels, false, 60000, nullptr}},
    {17, {17, "按产品演示渠道与执行者策略", &AccountRequestTestCases::productChannels, false, 60000, nullptr}},
    {18, {18, "服务池共享来源与总认证限额", &AccountRequestTestCases::sharedBudget, false, 60000, nullptr}},
    {19, {19, "独立慢请求隔离与同来源保序", &AccountRequestTestCases::workerIsolation, false, 60000, nullptr}},
    {20, {20, "有限入口任务与原总期限", &AccountRequestTestCases::frameTasks, false, 60000, nullptr}},
    {21, {21, "排队同根写入与保留查询FIFO", &AccountRequestTestCases::queuedRootFifo, false, 60000, nullptr}},
    {22, {22, "短信发送阻塞与真实跨产品查询", &AccountRequestTestCases::smsIsolation, false, 60000, nullptr}},
    {23, {23, "短信发送取消期限停止及预留限流", &AccountRequestTestCases::smsLifecycle, false, 60000, nullptr}},
    {24, {24, "全部账号连接空闲过期与公开接口恢复", &AccountRequestTestCases::idleRecovery, false, 60000, nullptr}},
    {25, {25, "动态ProtoMessage往返与字段契约", &AccountApiTestCases::dynamicMessage, false, 60000, nullptr}},
    {26, {26, "不同产品独立会话与多实例身份恢复", &AccountDatabaseTestCases::productSessions, false, 60000, nullptr}},
    {27, {27, "MySQL旧共享槽按产品升级及DDL中断恢复", &AccountDatabaseTestCases::productSchemaUpgrade, false, 60000, nullptr}},
    {100, {100, "Real 180 second server VIP expiry", &AccountDatabaseTestCases::realExpiry, true, 210000, nullptr}},
    {101, {101, "真实Account客户端与独立账号服务", nullptr, false, 180000, &AccountNetworkTestCases::native}},
    {102, {102, "纯C Account与真实桌面IPC", nullptr, false, 180000, &AccountNetworkTestCases::desktop}},
    {103, {103, "四业务真实并发与账号产品隔离", nullptr, false, 180000, &AccountNetworkTestCases::products}},
    {104, {104, "真实客户端负向输入与取消", nullptr, false, 180000, &AccountNetworkTestCases::negative}},
    {105, {105, "串行post与反向预留提交", nullptr, false, 180000, &AccountNetworkTestCases::delivery}},
    {106, {106, "真实账号查询阶梯压力", nullptr, true, 2700000, &AccountNetworkStressCases::queries}},
    {107, {107, "四业务真实混合读写压力", nullptr, true, 240000, &AccountNetworkStressCases::mixed}},
    {108, {108, "生产认证共享限流压力", nullptr, true, 180000, &AccountNetworkStressCases::authentication}},
    {109, {109, "在途容量取消与撤压恢复", nullptr, true, 180000, &AccountNetworkStressCases::overload}},
    {110, {110, "持续有效混合负载与资源", nullptr, true, 3780000, &AccountNetworkStressCases::soak}},
    {111, {111, "账号客户端反复生命周期压力", nullptr, true, 180000, &AccountNetworkStressCases::lifecycle}},
    {112, {112, "账号独立服务重启与会话恢复", nullptr, false, 180000, &AccountNetworkTestCases::recovery}},
    {113, {113, "进程捕获资源与可观察报告设施", nullptr, false, 180000, &AccountNetworkTestCases::facilities}},
    {114, {114, "原生Peer单执行者账号功能", nullptr, false, 180000, &AccountNetworkTestCases::peer}},
    {115, {115, "账号禁用后的真实核验与隔离", nullptr, false, 180000, &AccountNetworkSessionCases::disabled}},
    {116, {116, "双账号进程提交可见性与旧实例恢复", nullptr, false, 180000, &AccountNetworkSessionCases::instances}},
    {117, {117, "独立会话刷新压力与资源", nullptr, true, 2700000, &AccountNetworkStressCases::refreshes}},
    {118, {118, "多来源刷新退出和新设备登录竞争", nullptr, true, 240000, &AccountNetworkSessionCases::competition}},
    {119, {119, "旧会话通知不吞新登录及迟到旧响应", &AccountApiTestCases::lateLoginEvent, false, 60000, nullptr}},
    {120, {120, "本机整组服务退出与回环切换恢复", nullptr, false, 180000, &AccountNetworkSessionCases::localFailover}},
    {121, {121, "跨产品撤权通知不清除当前账号", &AccountApiTestCases::eventProduct, false, 60000, nullptr}},
    {122, {122, "跨产品拒绝响应不清除当前账号", &AccountApiTestCases::responseProduct, false, 60000, nullptr}},
    {123, {123, "答题五次尝试的精确耗尽边界", &AccountDatabaseTestCases::answerBudget, false, 60000, nullptr}},
    {124, {124, "SQL预热成本与跨账号参数隔离", &AccountDatabaseTestCases::sqlCost, false, 60000, nullptr}},
    {125, {125, "刷新原子回滚及预热语句断连恢复", &AccountDatabaseTestCases::refreshFailure, false, 60000, nullptr}},
    {129, {129, "NetWork并行send与Account单owner完整链路", nullptr, false, 180000, &AccountNetworkTestCases::parallel}},
    {128, {128, "四产品数据库工作池四千请求压力与恢复", &AccountRequestTestCases::queryPressure, true, 90000, nullptr}},
    {127, {127, "事件等待与八生产者八万次交付", &RunAccountExecutionTest, true, 30000, nullptr}},
    {126, {126, "真实单客户端登录状态刷新分项耗时", nullptr, false, 180000, &AccountNetworkTestCases::latency}}
};

/** 信号只置位
@param [in] signal 系统信号
*/
static void AccountTestSignal(int signal)
{
    (void)signal;
    g_accountCancel = 1;
}

void accountTestCheckpoint()
{
    if (g_accountCancel != 0) throw std::runtime_error("test cancelled");
    if (std::chrono::steady_clock::now() >= g_accountDeadline) throw std::runtime_error("test deadline exceeded");
}

/** 参数统一为UTF8
@param [in] argc 参数数
@param [in] argv 参数
@return 不包含程序名的参数
*/
static std::vector<std::string> AccountTestArguments(int argc, char** argv)
{
    std::vector<std::string> result;
#ifdef _WIN32
    (void)argc;
    (void)argv;
    int count = 0;
    wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (arguments == nullptr) throw std::runtime_error("cannot read test arguments");
    try
    {
        for (int index = 1; index < count; ++index)
        {
            const int size = WideCharToMultiByte(CP_UTF8, 0, arguments[index], -1, nullptr, 0, nullptr, nullptr);
            if (size <= 0) throw std::runtime_error("invalid argument encoding");
            std::vector<char> bytes(size);
            WideCharToMultiByte(CP_UTF8, 0, arguments[index], -1, bytes.data(), size, nullptr, nullptr);
            result.push_back(bytes.data());
        }
    }
    catch (...)
    {
        LocalFree(arguments);
        throw;
    }
    LocalFree(arguments);
#else
    for (int index = 1; index < argc; ++index) result.push_back(argv[index]);
#endif
    return result;
}

/** 严格解析逗号编号，不允许未知/重复项
@param [in] selector 选择
@return 编号集合
*/
static std::set<int> AccountTestSelection(const std::string& selector)
{
    std::set<int> result;
    std::istringstream input(selector);
    std::string token;
    if (selector.empty() || selector.back() == ',') throw std::runtime_error("empty test selection");
    while (std::getline(input, token, ','))
    {
        const size_t split = token.find('-');
        const std::string firstText = token.substr(0, split);
        const std::string lastText = split == std::string::npos ? firstText : token.substr(split + 1);
        if (firstText.empty() || lastText.empty() || firstText.size() > 5 || lastText.size() > 5 ||
            firstText.find_first_not_of("0123456789") != std::string::npos || lastText.find_first_not_of("0123456789") != std::string::npos)
            throw std::runtime_error("invalid test selection syntax");
        const int first = std::stoi(firstText);
        const int last = std::stoi(lastText);
        if (first <= 0 || last < first || last - first > 10000) throw std::runtime_error("invalid test range");
        for (int identity = first; identity <= last; ++identity)
        {
            if (!g_accountTests.count(identity)) throw std::runtime_error("unknown test ID");
            result.insert(identity);
        }
    }
    if (result.empty()) throw std::runtime_error("empty test selection");
    return result;
}

/** CSV转义
@param [in] value 文本
@return 合法字段
*/
static std::string AccountTestCsv(const std::string& value)
{
    std::string result = "\"";
    for (char c : value)
    {
        if (c == '"') result += '"';
        result += c;
    }
    return result + '"';
}

/** 解析有限整数执行预算
@param [in] options 原始参数
@param [in] key 参数名
@param [in] minimum 下界
@param [in] maximum 上界
@param [in,out] value 成功替换
@return 参数合法
*/
static bool AccountTestNumber(const std::map<std::string, std::string>& options, const char* key,
    uint32_t minimum, uint32_t maximum, uint32_t& value)
{
    const auto found = options.find(key);
    if (found == options.end()) return true;
    const std::string& input = found->second;
    if (input.empty() || input.size() > 9 || input.find_first_not_of("0123456789") != std::string::npos) return false;
    const uint64_t parsed = std::stoull(input);
    if (parsed < minimum || parsed > maximum) return false;
    value = static_cast<uint32_t>(parsed);
    return true;
}

int main(int argc, char** argv)
{
    const bool dumpRegistered = CDump::declareDumpFile();
    (void)dumpRegistered;
    std::signal(SIGINT, AccountTestSignal);
    std::signal(SIGTERM, AccountTestSignal);
    intptr_t report = -1;
    try
    {
        std::vector<std::string> arguments = AccountTestArguments(argc, argv);
        g_config.m_testExecutable = CSystem::currentExecutablePathUtf8();
#ifdef ACCOUNT_GATEWAY_FIXTURES
        if (arguments.size() == 1 && arguments[0] == "--fixture-selfcheck")
        {
            if (NetGatewayProcessSystem::scope().empty()) { return 2; }
            std::puts("NET_GATEWAY_ISOLATED_FIXTURE Test");
            return 0;
        }
        if (!arguments.empty() && arguments[0] == "--client-stack-host")
        {
            return NetGatewayClientStackTest::run(std::vector<std::string>(arguments.begin() + 1, arguments.end()));
        }
#endif
        if (!arguments.empty() && arguments[0].compare(0, 21, "--account-test-relay=") == 0)
        {
            return AccountGatewayRelay::run(arguments);
        }
        if (arguments.size() == 1 && arguments[0].compare(0, 20, "--test-fixture-exit=") == 0)
        {
            std::puts("ACCOUNT_TEST_FIXTURE_READY");
            std::fflush(stdout);
            return std::stoi(arguments[0].substr(20));
        }
        for (size_t index = 0; index + 1 < arguments.size(); ++index)
        {
            if (arguments[index] == "--cases")
            {
                arguments[index] += "=" + arguments[index + 1];
                arguments.erase(arguments.begin() + index + 1);
            }
        }
        if (arguments.empty() || (arguments.size() == 1 && (arguments[0] == "--list" || arguments[0] == "--help")))
        {
            for (const auto& item : g_accountTests)
            {
                const AccountTestEntry& entry = item.second;
                std::cout << entry.m_id << ' ' << entry.m_name << ' ' << (entry.m_stress ? "STRESS" : "INSTANT") << std::endl;
            }
            std::cout << "Use --cases 1,3,8-12 / --instant / --stress / --all, explicit --mysql-config, --data and --report."
                " Network cases require isolated --gateway and --account-server fixtures;"
                " product relays and desktop stack host default to this test executable. --stress-profile=development records a smaller load." << std::endl;
            return 0;
        }
        std::map<std::string, std::string> options;
        const std::set<std::string> allowed = {"--cases", "--data", "--report", "--mysql-config", "--gateway", "--client-gateway",
            "--account-server", "--cook-service", "--luma-service", "--split-service", "--pdf-service", "--stress-profile",
            "--duration-ms", "--stage-ms", "--clients", "--cycles", "--rate", "--min-query-rps", "--max-p95-ms", "--max-p99-ms"};
        std::string mode;
        for (const std::string& argument : arguments)
        {
            if (argument == "--instant" || argument == "--stress" || argument == "--all")
            {
                if (!mode.empty()) throw std::runtime_error("repeated mode");
                mode = argument;
                continue;
            }
            const size_t split = argument.find('=');
            const std::string key = argument.substr(0, split);
            if (split == std::string::npos || split + 1 == argument.size() || !allowed.count(key) || options.count(key))
                throw std::runtime_error("unknown, empty or repeated argument");
            options[key] = argument.substr(split + 1);
        }
        if (!options.count("--mysql-config") || !options.count("--data") || !options.count("--report") ||
            (!mode.empty()) == (options.count("--cases") != 0)) throw std::runtime_error("select one mode and explicit test paths");
        std::set<int> selected;
        if (mode.empty()) selected = AccountTestSelection(options["--cases"]);
        else
        {
            for (const auto& item : g_accountTests)
                if (mode == "--all" || (mode == "--stress") == item.second.m_stress) selected.insert(item.first);
        }
        if (selected.empty()) throw std::runtime_error("no tests selected");
        if (options.count("--stress-profile"))
        {
            if (options["--stress-profile"] != "development" && options["--stress-profile"] != "formal")
                throw std::runtime_error("invalid stress profile");
            g_config.m_development = options["--stress-profile"] == "development";
        }
        if (g_config.m_development)
        {
            g_config.m_durationMs = 10000;
            g_config.m_stageMs = 10000;
            g_config.m_clients = 8;
            g_config.m_cycles = 4;
        }
        if (!AccountTestNumber(options, "--duration-ms", 1000, 3600000, g_config.m_durationMs) ||
            !AccountTestNumber(options, "--stage-ms", 1000, 600000, g_config.m_stageMs) ||
            !AccountTestNumber(options, "--clients", 1, 16, g_config.m_clients) ||
            !AccountTestNumber(options, "--cycles", 1, 1000, g_config.m_cycles) ||
            !AccountTestNumber(options, "--rate", 0, 100000, g_config.m_ratePerSecond) ||
            !AccountTestNumber(options, "--max-p95-ms", 1, 10000, g_config.m_maxP95Ms) ||
            !AccountTestNumber(options, "--max-p99-ms", 1, 10000, g_config.m_maxP99Ms))
            throw std::runtime_error("invalid finite stress budget");
        if (options.count("--min-query-rps"))
        {
            const std::string& input = options["--min-query-rps"];
            size_t used = 0;
            g_config.m_minQueryRps = std::stod(input, &used);
            if (used != input.size() || !(g_config.m_minQueryRps > 0 && g_config.m_minQueryRps <= 100000))
                throw std::runtime_error("invalid useful throughput target");
        }
        g_config.m_reportDirectory = CSystem::GetName(options["--report"], 4);
        g_config.m_gateway = options["--gateway"];
        g_config.m_clientGateway = options["--client-gateway"];
        g_config.m_accountServer = options["--account-server"];
        const char* serviceKeys[] = {"--cook-service", "--luma-service", "--split-service", "--pdf-service"};
        for (uint32_t index = 0; index < 4; ++index) g_config.m_services[index] = options[serviceKeys[index]];
        bool network = false;
        for (int identity : selected) network = network || g_accountTests.at(identity).m_network != nullptr;
        if (!network && AccountServerExecution::configure() != NI_OK)
            throw std::runtime_error("cannot configure account execution host");
        if (network)
        {
#ifndef _WIN32
            throw std::runtime_error("process capture/resource cases require Windows; use SQL and worker cases on this platform");
#endif
#ifndef ACCOUNT_GATEWAY_FIXTURES
            throw std::runtime_error("network cases require AccountGatewayFixtures and matching isolated hosts");
#else
            if (g_config.m_clientGateway.empty()) g_config.m_clientGateway = g_config.m_testExecutable;
            for (uint32_t index = 0; index < 4; ++index)
                if (g_config.m_services[index].empty()) g_config.m_services[index] = g_config.m_testExecutable;
#endif
            if (!CSystem::plainFileUtf8(g_config.m_gateway) || !CSystem::plainFileUtf8(g_config.m_accountServer) ||
                !CSystem::plainFileUtf8(g_config.m_services[1]) ||
                (selected.count(102) && !CSystem::plainFileUtf8(g_config.m_clientGateway)))
                throw std::runtime_error("missing explicit isolated gateway / AccountServer / product relay fixtures");
            // NetWork已向本模块底层Peer登记宿主，不能再次登记。
            if (AccountNativeFunctions().configure() != NI_OK)
                throw std::runtime_error("cannot configure production raw-byte hosts");
            if (selected.count(103) || selected.count(107) || selected.count(110))
                for (uint32_t index = 0; index != 4; ++index)
                    if (!CSystem::plainFileUtf8(g_config.m_services[index])) throw std::runtime_error("missing four-product service fixture");
            if ((selected.count(115) || selected.count(116) || selected.count(118) || selected.count(120)) && !CSystem::plainFileUtf8(g_config.m_services[3]))
                throw std::runtime_error("session isolation cases require the real product103 service fixture");
        }
        if (CSystem::canonicalPathUtf8(options["--data"], true).empty() ||
            CSystem::canonicalPathUtf8(options["--report"], false).empty() ||
            (options["--data"][0] != '/' && (options["--data"].size() < 3 || options["--data"][1] != ':')) ||
            (options["--report"][0] != '/' && (options["--report"].size() < 3 || options["--report"][1] != ':')))
            throw std::runtime_error("explicit absolute owned data/report paths required");
        std::vector<uint8_t> source;
        Cini mysql("", true);
        if (!CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(options["--mysql-config"]), 16384, source) ||
            !mysql.loadData(std::string(source.begin(), source.end()))) throw std::runtime_error("invalid explicit MySQL fixture INI");
        const std::string host = mysql.readIni("Host", "MySQL");
        const std::string port = mysql.readIni("Port", "MySQL");
        if ((host != "127.0.0.1" && host != "localhost" && host != "::1") || port.empty() || port.size() > 5 ||
            port.find_first_not_of("0123456789") != std::string::npos || std::stoi(port) <= 0 || std::stoi(port) > 65535 ||
            std::stoi(port) == 3306 || mysql.readIni("User", "MySQL").empty())
            throw std::runtime_error("isolated loopback MySQL on non-production port required");
        if (!MysqlCpp::initializeDriver()) throw std::runtime_error("cannot initialize MySQL driver");
        report = AccountTestPlatform::createObservedOutputFile(options["--report"].c_str());
        if (report == -1) return 3;
        uint64_t offset = 0;
        const std::string header = "id,name,status,elapsed_ms,detail,database,type,layer,profile\n";
        if (!CSystem::writeFileHandle(report, offset, reinterpret_cast<const uint8_t*>(header.data()), static_cast<uint32_t>(header.size())))
        {
            CSystem::closeFileHandle(&report);
            return 3;
        }
        offset += header.size();
        uint32_t passed = 0, failed = 0, cancelled = 0, notRun = 0, instant = 0, stress = 0;
        std::vector<const AccountTestEntry*> execution;
        for (uint32_t phase = 0; phase < (mode == "--all" ? 2u : 1u); ++phase)
            for (const auto& item : g_accountTests)
                if (selected.count(item.first) && (mode != "--all" || item.second.m_stress == (phase == 1)))
                    execution.push_back(&item.second);
        for (const AccountTestEntry* selectedEntry : execution)
        {
            const AccountTestEntry& entry = *selectedEntry;
            std::string status = "PASS", detail, path;
            const auto start = std::chrono::steady_clock::now();
            const uint32_t timeoutMs = entry.m_timeoutMs ? entry.m_timeoutMs : 60000;
            g_accountDeadline = start + std::chrono::milliseconds(timeoutMs);
            if (g_accountCancel != 0) { status = "NOT_RUN"; ++notRun; }
            else
            {
                if (entry.m_stress) ++stress; else ++instant;
                try
                {
                    const std::string unique = "account_test_" + AccountCrypto::randomHex(12);
                    path = options["--data"] + "/" + unique + ".ini";
                    std::ostringstream configuration;
                    configuration << "[MySQL]\n";
                    for (const std::string& key : std::vector<std::string>{"Host", "Port", "User", "Password"})
                        configuration << key << '=' << mysql.readIni(key, "MySQL") << '\n';
                    configuration << "Database=" << unique << '\n';
                    if (!AccountNetworkFixture::write(path, configuration.str())) throw std::runtime_error("cannot create exclusive isolated MySQL config");
                    std::cout << "RUN " << entry.m_id << ' ' << entry.m_name << std::endl;
                    if (entry.m_network != nullptr)
                    {
                        if (!entry.m_network(path, detail)) status = "FAIL";
                    }
                    else entry.m_run(path);
                    accountTestCheckpoint();
                }
                catch (const std::exception& error)
                {
                    status = g_accountCancel ? "CANCELLED" : "FAIL";
                    detail = error.what();
                }
                catch (...) { status = "FAIL"; detail = "unexpected test boundary exception"; }
                if (status == "PASS") ++passed;
                else if (status == "CANCELLED") ++cancelled;
                else ++failed;
            }
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
            std::ostringstream line;
            line << entry.m_id << ',' << AccountTestCsv(entry.m_name) << ',' << status << ',' << elapsed << ',' << AccountTestCsv(detail) << ',' <<
                AccountTestCsv(path) << ',' << (entry.m_stress ? "STRESS" : "INSTANT") << ',' << (entry.m_network ? "NETWORK" : "WHITEBOX") << ',' <<
                (g_config.m_development ? "development" : "formal") << '\n';
            const std::string bytes = line.str();
            if (!CSystem::writeFileHandle(report, offset, reinterpret_cast<const uint8_t*>(bytes.data()), static_cast<uint32_t>(bytes.size())) ||
                !CSystem::flushFileHandle(report))
            {
                CSystem::closeFileHandle(&report);
                return 3;
            }
            offset += bytes.size();
            std::cout << entry.m_id << ' ' << status << ' ' << elapsed << "ms " << detail << std::endl;
        }
        const bool closed = CSystem::closeFileHandle(&report);
        std::cout << "TOTAL=" << passed + failed + cancelled << " INSTANT=" << instant << " STRESS=" << stress << " PASS=" << passed <<
            " FAIL=" << failed << " CANCELLED=" << cancelled << " NOT_RUN=" << notRun << std::endl;
        return !closed ? 3 : failed || cancelled || notRun ? 1 : 0;
    }
    catch (const std::exception& error)
    {
        if (report != -1) CSystem::closeFileHandle(&report);
        std::cerr << error.what() << std::endl;
        return 2;
    }
}