#include "AccountServer.h"
#include "MysqlCpp/MysqlCppAPI.h"
#include "AccountDatabaseTask.h"
#include "AccountNetworkTask.h"
#include "AccountServerExecution.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <chrono>
#include <csignal>
#include <cstdio>
#include <memory>

static volatile sig_atomic_t g_accountServerSignal = 0;
#ifdef _WIN32
static std::atomic<bool> g_accountServerConsole(false);

/** 控制台只置原子位，主线程收敛工作执行者
@param [in] event 系统事件
@return 是否接纳
*/
static BOOL WINAPI AccountConsoleSignal(DWORD event)
{
    if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT || event == CTRL_CLOSE_EVENT || event == CTRL_LOGOFF_EVENT ||
        event == CTRL_SHUTDOWN_EVENT)
    {
        g_accountServerConsole.store(true);
        return TRUE;
    }
    return FALSE;
}
#endif

/** 标准信号只置位
@param [in] signal 系统信号
*/
static void AccountServerSignal(int signal)
{
    (void)signal;
    g_accountServerSignal = 1;
}

/** 严格有界数值解析，拒绝符号/垃圾/溢出
@param [in] text 数字
@param [in] maximum 上限
@param [out] value 成功数值
@return 是否成功
*/
static bool AccountServerNumber(const std::string& text, uint32_t maximum, uint32_t& value)
{
    if (text.empty() || text.size() > 10 || text.find_first_not_of("0123456789") != std::string::npos)
    {
        return false;
    }
    uint64_t number = 0;
    for (char character : text)
    {
        number = number * 10 + static_cast<uint32_t>(character - '0');
    }
    if (number > maximum)
    {
        return false;
    }
    value = static_cast<uint32_t>(number);
    return true;
}

/** 服务秘密只从文件读取，内容不写入日志
@param [in] path UTF8配置路径
@param [out] secret 固定32字节
@return 是否精确非零十六进制
*/
static bool ReadAccountSecret(const std::string& path, uint8_t* secret)
{
    std::vector<uint8_t> bytes;
    if (!CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(path), 66, bytes))
    {
        return false;
    }
    while (!bytes.empty() && (bytes.back() == '\r' || bytes.back() == '\n'))
    {
        bytes.pop_back();
    }
    if (bytes.size() != 64)
    {
        NetInterface::wipe(bytes.empty() ? nullptr : bytes.data(), static_cast<uint32_t>(bytes.size()));
        return false;
    }
    uint8_t combined = 0;
    bool valid = true;
    for (uint32_t index = 0; index < 64; ++index)
    {
        const uint8_t byte = bytes[index];
        const uint32_t number = byte >= '0' && byte <= '9'   ? byte - '0'
                                : byte >= 'a' && byte <= 'f' ? byte - 'a' + 10
                                : byte >= 'A' && byte <= 'F' ? byte - 'A' + 10
                                                             : 16;
        if (number > 15)
        {
            valid = false;
        }
        secret[index / 2] = static_cast<uint8_t>((index % 2 == 0 ? 0 : secret[index / 2] << 4) | (number & 15));
        combined |= secret[index / 2];
    }
    NetInterface::wipe(bytes.data(), static_cast<uint32_t>(bytes.size()));
    return valid && combined != 0;
}

/** 根据明确CLI创建配置；不连接正式数据库或读取默认秘密
@param [in] arguments UTF8参数
@param [out] configuration 配置
@param [out] stopFile 专属停止文件
@return 是否合法
*/
static bool ParseAccountConfiguration(const std::vector<std::string>& arguments, AccountServerConfiguration& configuration,
                                      std::string& stopFile)
{
    std::map<std::string, std::string> options;
    for (const std::string& argument : arguments)
    {
        const size_t separator = argument.find('=');
        const std::string key = argument.substr(0, separator);
        if (separator == std::string::npos || separator + 1 == argument.size() || options.count(key) != 0 ||
            (key != "--database" && key != "--authority" && key != "--hostname" && key != "--secret-file" && key != "--gateway-pid" &&
             key != "--workers" && key != "--math-vip-disabled" && key != "--gateway-process" && key != "--run-for-ms" && key != "--stop-file" && key != "--math-vip" && key != "--protocol"))
        {
            return false;
        }
        options[key] = argument.substr(separator + 1);
    }
    if (options.count("--protocol") != 0)
    {
        if (options["--protocol"] != "2" && options["--protocol"] != "3") { return false; }
        configuration.m_protocol = options["--protocol"] == "3" ? 3 : 2;
    }
    if ((configuration.m_protocol == 2 && (options.count("--database") == 0 || options.count("--authority") == 0 || options.count("--secret-file") == 0)) ||
        (configuration.m_protocol == 3 && (options.count("--authority") != 0 || options.count("--secret-file") != 0 || options.count("--hostname") != 0)) ||
        (options.count("--gateway-pid") != 0 && options.count("--gateway-process") != 0))
    {
        return false;
    }
    const std::string database = options.count("--database") ? options["--database"] :
        CSystem::joinPath(CSystem::GetName(CSystem::currentExecutablePathUtf8(), 4), "AccountServer.ini");
    configuration.m_databasePath = CSystem::canonicalPathUtf8(database, false);
    if (configuration.m_databasePath.empty())
    {
        return false;
    }
    if (configuration.m_protocol == 2)
    {
        std::vector<uint8_t> authority;
        if (!ReadAccountSecret(options["--secret-file"], configuration.m_secret) ||
            !CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(options["--authority"]), 131071, authority) || authority.empty()) { return false; }
        configuration.m_authority.assign(reinterpret_cast<const char*>(authority.data()), authority.size());
    }
    if (options.count("--hostname") != 0)
    {
        configuration.m_hostname = options["--hostname"];
    }
    if (configuration.m_hostname.empty() || configuration.m_hostname.size() > 253 ||
        configuration.m_hostname.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") != std::string::npos)
    {
        return false;
    }
    if (options.count("--gateway-pid") != 0 &&
        (!AccountServerNumber(options["--gateway-pid"], INT32_MAX, configuration.m_gatewayPid) || configuration.m_gatewayPid == 0))
    {
        return false;
    }
    if (options.count("--gateway-process") != 0)
    {
        configuration.m_gatewayProcess = options["--gateway-process"];
        if (configuration.m_gatewayProcess.size() > 128 || configuration.m_gatewayProcess.find_first_of("/\\") != std::string::npos)
        {
            return false;
        }
    }
    if (options.count("--run-for-ms") != 0 && !AccountServerNumber(options["--run-for-ms"], 86400000, configuration.m_runForMs))
    {
        return false;
    }
    if (options.count("--math-vip") != 0)
    {
        if (options["--math-vip"] != "0" && options["--math-vip"] != "1")
        {
            return false;
        }
        configuration.m_mathEnabled = options["--math-vip"] == "1";
    }
    if (options.count("--workers") != 0 &&
        (!AccountServerNumber(options["--workers"], 8, configuration.m_workers) || configuration.m_workers == 0))
    {
        return false;
    }
    if (options.count("--math-vip-disabled") != 0)
    {
        const std::string values = options["--math-vip-disabled"];
        size_t begin = 0;
        std::set<uint32_t> products;
        while (begin < values.size())
        {
            const size_t end = values.find(',', begin);
            uint32_t product = 0;
            if (!AccountServerNumber(values.substr(begin, end == std::string::npos ? end : end - begin), INT32_MAX, product) ||
                product == 0 || !products.insert(product).second || products.size() > 64)
            {
                return false;
            }
            if (end == std::string::npos)
            {
                break;
            }
            begin = end + 1;
            if (begin == values.size())
            {
                return false;
            }
        }
        configuration.m_mathDisabledProducts.assign(products.begin(), products.end());
    }
    if (options.count("--stop-file") != 0)
    {
        stopFile = options["--stop-file"];
        if (CSystem::fileExists(CStringManager::Utf8ToUnicode(stopFile)))
        {
            return false;
        }
    }
    return true;
}

/** 停止并回收本进程拥有的任务线程，不丢弃仍借用共享状态的执行者
@param [in] threadId 本服务创建的线程号
*/
static void JoinAccountThread(uint32_t threadId)
{
    bool reported = false;
    for (;;)
    {
        const CTaskThreadResult result = CTaskThreadManager::instance().uninit(threadId);
        if (result.m_status == CTaskThreadOk || result.m_status == CTaskThreadNotFound)
        {
            return;
        }
        if (!reported)
        {
            std::fprintf(stderr, "ACCOUNT_THREAD_JOIN thread=%u status=%d; retaining borrowed resources\n",
                threadId, static_cast<int32_t>(result.m_status));
            reported = true;
        }
        CSystem::sleepPrecise(10);
    }
}

int32_t main(int32_t argc, char** argv)
{
    // 初始资源构造也可能失败；此时尚未创建任何任务线程。
    std::unique_ptr<AccountServerConfiguration> configurationOwner;
    std::unique_ptr<AccountServerState> stateOwner;
    try
    {
        configurationOwner.reset(new AccountServerConfiguration);
        stateOwner.reset(new AccountServerState);
    }
    catch (...)
    {
        std::fputs("cannot initialize account service resources\n", stderr);
        return 1;
    }
    // 两个owner都位于后续try之外，借用任务全部回收后才按反序析构。
    AccountServerConfiguration& configuration = *configurationOwner;
    AccountServerState& state = *stateOwner;
    std::vector<uint32_t> databaseThreads;
    uint32_t networkThread = 0;
    int32_t result = 1;
    try
    {
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments))
        {
            std::fputs("cannot read account service arguments\n", stderr);
            return 2;
        }
        if (arguments.size() == 1 && arguments[0] == "--help")
        {
            std::puts("Initialize MySQL only: AccountServer1.1 --initialize-only --database=<absolute-mysql-ini>");
            std::puts("NTW3: AccountServer1.1 --protocol=3 --database=<absolute-mysql-ini> [--gateway-pid=<pid>] [--math-vip=0|1] [--math-vip-disabled=101,103] [--workers=1..8]");
            std::puts("Compatibility: AccountServer1.1 --database=<absolute-mysql-ini> --authority=<CA-PEM> --secret-file=<32-byte-hex-file> "
                      "[--hostname=localhost] [--gateway-pid=<pid>|--gateway-process=NetServerManager1.2] "
                      "[--math-vip=0|1] [--run-for-ms=0..86400000] [--stop-file=<fresh-owned-path>]");
            return 0;
        }
        bool initializeOnly = false;
        for (std::vector<std::string>::iterator it = arguments.begin(); it != arguments.end();)
        {
            if (*it == "--initialize-only")
            {
                if (initializeOnly) return 2;
                initializeOnly = true;
                it = arguments.erase(it);
            }
            else ++it;
        }
        std::string stopFile;
        if (!ParseAccountConfiguration(arguments, configuration, stopFile))
        {
            std::fputs("invalid account service configuration; use --help\n", stderr);
            return 2;
        }
        // 先在主线程取得驱动，数据库工作线程随后各自建立连接。
        if (!MysqlCpp::initializeDriver())
        {
            std::fputs("cannot initialize MySQL driver\n", stderr);
            return 1;
        }
        if (initializeOnly)
        {
            AccountServiceHandle service = nullptr;
            const int32_t opened = accountServiceOpen(reinterpret_cast<const uint8_t*>(configuration.m_databasePath.data()),
                static_cast<uint32_t>(configuration.m_databasePath.size()), 0, &service);
            accountServiceClose(service);
            if (opened != ACCOUNT_OK)
            {
                std::fprintf(stderr, "ACCOUNT_DATABASE_ERROR code=%d; verify MySQL INI and innodb_flush_log_at_trx_commit=1\n", opened);
                return 1;
            }
            std::puts("ACCOUNT_DATABASE_READY backend=mysql schema=6");
            return 0;
        }
        std::signal(SIGINT, AccountServerSignal);
        std::signal(SIGTERM, AccountServerSignal);
#ifdef _WIN32
        SetConsoleCtrlHandler(AccountConsoleSignal, TRUE);
#endif
        // 本服务使用入口、网络、数据库及ProcessWork读/接收线程，启动前核对实际预算。
        if (AccountServerExecution::configure() != NI_OK ||
            !CTaskThreadManager::instance().canStartThreads(configuration.m_workers + 4, true) ||
            !state.initialize(configuration.m_workers))
        {
            std::fputs("cannot initialize account worker mailboxes\n", stderr);
            return 1;
        }
        databaseThreads.reserve(configuration.m_workers);
        state.m_ingressThread = CTaskThreadManager::instance().init();
        bool ready = state.m_ingressThread != 0;
        for (uint32_t index = 0; index < configuration.m_workers; ++index)
        {
            const uint32_t threadId = CTaskThreadManager::instance().init();
            databaseThreads.push_back(threadId);
            auto executor = CTaskThreadManager::instance().getThreadInterface(threadId);
            if (!executor)
            {
                ready = false;
                break;
            }
            const std::shared_ptr<CTask> task(new AccountDatabaseTask(configuration, state, index));
            const CTaskThreadResult posted = executor->tryPostTaskResult(task, 1, true, false);
            if (!posted.m_committed || posted.m_status != CTaskThreadOk)
            {
                ready = false;
                break;
            }
        }
        networkThread = CTaskThreadManager::instance().init();
        auto networkExecutor = CTaskThreadManager::instance().getThreadInterface(networkThread);
        if (!ready || !networkExecutor)
        {
            state.fail(ACCOUNT_UNAVAILABLE);
        }
        else
        {
            const std::shared_ptr<CTask> network(new AccountNetworkTask(configuration, state));
            const CTaskThreadResult posted = networkExecutor->tryPostTaskResult(network, 1, true, false);
            const bool networkPosted = posted.m_committed && posted.m_status == CTaskThreadOk;
            if (!networkPosted)
            {
                state.fail(ACCOUNT_UNAVAILABLE);
            }
            networkExecutor.reset();
            const auto began = std::chrono::steady_clock::now();
            uint64_t announced = 0;
            while (networkPosted && (!state.m_networkDone.load() || !state.m_databaseDone.load()))
            {
                const uint64_t endpoint = state.m_endpoint.load();
                if (endpoint != 0 && endpoint != announced && state.m_databaseReady.load())
                {
                    std::printf("ACCOUNT_READY endpoint=%llu pid=%u\n", static_cast<unsigned long long>(endpoint),
                                CSystem::currentProcessPid());
                    std::fflush(stdout);
                    announced = endpoint;
                }
                const uint64_t elapsed = static_cast<uint64_t>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count());
                bool stop = g_accountServerSignal != 0 || (configuration.m_runForMs != 0 && elapsed >= configuration.m_runForMs) ||
                            (!stopFile.empty() && CSystem::fileExists(CStringManager::Utf8ToUnicode(stopFile)));
#ifdef _WIN32
                stop = stop || g_accountServerConsole.load();
#endif
                if (stop)
                {
                    state.stop();
                }
                CSystem::Sleep(10);
            }
            result = state.m_error.load() == 0 ? 0 : 1;
        }
    }
    catch (...)
    {
        state.fail(ACCOUNT_UNAVAILABLE);
    }
    state.stop();
    if (networkThread != 0)
    {
        JoinAccountThread(networkThread);
    }
    if (state.m_ingressThread != 0)
    {
        JoinAccountThread(state.m_ingressThread);
    }
    for (uint32_t threadId : databaseThreads)
    {
        if (threadId != 0)
        {
            JoinAccountThread(threadId);
        }
    }
    state.m_serviceRoot.reset();
    if (result == 0)
    {
        std::puts("ACCOUNT_STOPPED");
    }
    else
    {
        std::fprintf(stderr, "ACCOUNT_ERROR code=%d\n", state.m_error.load());
    }
    return result;
}