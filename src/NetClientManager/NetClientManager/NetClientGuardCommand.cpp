#include "NetClientGuardCommand.h"
#include "NetClientGatewayConfiguration.h"
#include "NetClientGatewaySupervisorProcess.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstdio>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#include <sys/wait.h>
#include <signal.h>
#include <cerrno>
#endif

/** 校验控制命令随首次登记和重放使用的 ASCII 请求号。
@param [in] value 完整请求号
@return 1到128个允许的字节时为true
*/
static bool NetClientGuardRequestValid(const std::string& value)
{
    return !value.empty() && value.size() <= 128 &&
        value.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-_") == std::string::npos;
}

NetClientGuardCommand::NetClientGuardCommand() :
m_action(NET_SENDER_GATEWAY_START),
m_queryTicket(false),
m_internal(0),
m_business(0),
m_birth(0),
m_ticket(0),
m_epoch(0),
m_startRevision(UINT64_MAX),
m_hasStartBinding(false),
m_automatic(false),
m_commandPid(0),
m_commandBirth(0),
m_monitor(0),
#ifndef _WIN32
m_cancelBootstrap(true),
#endif
m_childPid(0),
m_childCode(0)
{

}

NetClientGuardCommand::~NetClientGuardCommand()
{
#ifndef _WIN32
    // 这是全新的单线程命令进程，不是业务进程中的NetSender入口。
    if (m_cancelBootstrap && m_monitor != 0 && m_childPid != 0 && pollChild() == 0)
    {
        // 单线程命令仍持有尚未 wait 的直接子进程，PID 不会在这里被重用。
        kill(static_cast<pid_t>(m_childPid), SIGTERM);
    }
    while (m_monitor != 0 && pollChild() == 0)
    {
        CSystem::Sleep(1);
    }
#endif
    CSystem::closeProcessMonitor(m_monitor);
}

bool NetClientGuardCommand::parse(const std::vector<std::string>& arguments)
{
    bool selected = false;
    for (const std::string& argument : arguments)
    {
        if (argument == "--ticket")
        {
            if (selected) { return false; }
            selected = true;
            m_queryTicket = true;
            continue;
        }
        if (argument == "--replace" || argument == "--stop" || argument == "--detach" || argument == "--destroy")
        {
            if (selected) { return false; }
            selected = true;
            m_action = argument == "--replace" ? NET_SENDER_GATEWAY_REPLACE :
                argument == "--stop" ? NET_SENDER_GATEWAY_STOP :
                argument == "--detach" ? NET_SENDER_GATEWAY_DETACH : NET_SENDER_GATEWAY_DESTROY;
            continue;
        }
        if (argument == "--daemon" || argument == "--bootstrap")
        {
            if (m_internal != 0) { return false; }
            m_internal = argument == "--daemon" ? 1 : 2;
            continue;
        }
        const size_t equal = argument.find('=');
        const std::string key = argument.substr(0, equal);
        if (key == "--startup-command")
        {
            if (equal == std::string::npos || m_commandPid != 0) { return false; }
            const std::string value = argument.substr(equal + 1);
            const size_t colon = value.find(':');
            uint64_t pid = 0, birth = 0;
            if (colon == std::string::npos || !CStringManager::parseUnsigned64(value.substr(0, colon), pid) ||
                !CStringManager::parseUnsigned64(value.substr(colon + 1), birth) ||
                pid == 0 || pid > INT32_MAX || birth == 0)
            {
                return false;
            }
            m_commandPid = static_cast<uint32_t>(pid);
            m_commandBirth = birth;
            continue;
        }
        if (key == "--epoch" || key == "--business-pid" || key == "--business-identity" ||
            key == "--registration" || key == "--request-id")
        {
            if (equal == std::string::npos) { return false; }
            const std::string value = argument.substr(equal + 1);
            if (key == "--request-id")
            {
                if (!m_request.empty() || !NetClientGuardRequestValid(value)) { return false; }
                m_request = value;
                continue;
            }
            if (key == "--epoch" && value.find(':') != std::string::npos)
            {
                if (m_epoch != 0 || m_business != 0 || m_birth != 0 || !m_request.empty()) { return false; }
                std::vector<std::string> fields;
                CStringManager::split(fields, value, ':');
                if (fields.size() == 2 && value.find(':') == value.rfind(':'))
                {
                    if (!CStringManager::parseUnsigned64(fields[0], m_epoch) || m_epoch == 0 ||
                        !CStringManager::parseUnsigned64(fields[1], m_startRevision)) { return false; }
                    continue;
                }
                uint64_t pid = 0;
                if (fields.size() != 6 || value.front() == ':' || value.find("::") != std::string::npos || value.back() == ':' ||
                    !CStringManager::parseUnsigned64(fields[0], m_epoch) || m_epoch == 0 ||
                    !CStringManager::parseUnsigned64(fields[1], pid) || pid == 0 || pid > INT32_MAX ||
                    !CStringManager::parseUnsigned64(fields[2], m_birth) || m_birth == 0 ||
                    !CStringManager::parseUnsigned64(fields[3], m_startRevision) ||
                    (fields[4] != "0" && fields[4] != "1") || !NetClientGuardRequestValid(fields[5]))
                {
                    return false;
                }
                m_business = static_cast<uint32_t>(pid);
                m_automatic = fields[4] == "1";
                m_request.swap(fields[5]);
                m_hasStartBinding = true;
                continue;
            }
            uint64_t number = 0;
            if (!CStringManager::parseUnsigned64(value, number) || number == 0) { return false; }
            if (key == "--business-pid")
            {
                if (m_business != 0 || number > INT32_MAX) { return false; }
                m_business = static_cast<uint32_t>(number);
            }
            else
            {
                uint64_t* target = key == "--epoch" ? &m_epoch : key == "--business-identity" ? &m_birth : &m_ticket;
                if (*target != 0) { return false; }
                *target = number;
            }
            continue;
        }
        m_arguments.push_back(argument);
    }
    if (m_queryTicket)
    {
        return m_internal == 0 && m_epoch == 0 && m_commandPid == 0 && m_business != 0 &&
            m_birth != 0 && m_ticket == 0 && m_request.empty() && m_arguments.empty();
    }
    if (m_internal != 0)
    {
        if (m_epoch == 0 || m_ticket != 0 || (!m_hasStartBinding && (m_business != 0 || m_birth != 0 || !m_request.empty())) ||
            (m_action != NET_SENDER_GATEWAY_START && m_action != NET_SENDER_GATEWAY_REPLACE))
        {
            return false;
        }
#ifdef _WIN32
        return m_internal == 1;
#else
        return m_internal == 2;
#endif
    }
    if (m_epoch != 0 || m_commandPid != 0 || m_commandBirth != 0) { return false; }
    if (m_action == NET_SENDER_GATEWAY_DESTROY)
    {
        return m_business == 0 && m_birth == 0 && m_ticket == 0 && m_request.empty() && m_arguments.empty();
    }
    if (m_action == NET_SENDER_GATEWAY_STOP || m_action == NET_SENDER_GATEWAY_DETACH)
    {
        return m_business != 0 && m_birth != 0 && m_ticket != 0 && m_request.empty() && m_arguments.empty();
    }
    if (m_ticket != 0) { return false; }
    if (m_business == 0 && m_birth == 0 && m_request.empty())
    {
        // 手工命令不是业务使用者，不能让短命命令影响最后一个真实业务的STOP。
        return true;
    }
    return m_business != 0 && m_birth != 0 && !m_request.empty();
}

int NetClientGuardCommand::run(const std::vector<std::string>& arguments, const std::atomic<bool>& signal)
{
    if (arguments.size() == 1 && arguments[0] == "--help")
    {
        return CSystem::writeTextOutput(
            "NetClientManagerGuard: default resident start; --replace waits and replaces.\n"
            "Manual startup does not register a business; PRESENT reports an existing instance, not readiness.\n"
            "Business start: --business-pid=PID --business-identity=BIRTH --request-id=ID [Manager options]\n"
            "Recover an active registration: --ticket --business-pid=PID --business-identity=BIRTH\n"
            "Release: --stop|--detach --business-pid=PID --business-identity=BIRTH --registration=TICKET\n"
            "--destroy: gracefully stop the client gateway stack; does not stop business or Server processes.\n"
            "Manager options include --protocol=3 --address=HOST --port=PORT --seeds=HOST:PORT and --cache-file=PATH.\n"
            "Applications normally use NetSender::controlGateway and its connection readiness notifications.\n"
#ifdef _WIN32
            "Login startup: --install-autostart or --uninstall-autostart; each is a standalone command.\n"
#endif
            , stdout) ? 0 : 1;
    }
#ifdef _WIN32
    if (arguments.size() == 1 &&
        (arguments[0] == "--install-autostart" || arguments[0] == "--uninstall-autostart"))
    {
        // 登录项仅调用统一Guard入口，安装/卸载本身不登记业务、不创建控制页或Manager。
        std::string command;
        if (arguments[0] == "--install-autostart")
        {
            const std::string executable = CSystem::currentExecutablePathUtf8();
            if (executable.empty() || executable.find('"') != std::string::npos ||
                !CSystem::plainFileUtf8(CSystem::joinPath(CSystem::parentDirectoryUtf8(executable), "NetClientManager1.2.exe")))
            {
                return 1;
            }
            command = "\"" + executable + "\"";
        }
        return CSystem::setUserLoginStartup("NetClientManager", command) == 0 ? 0 : 1;
    }
#endif
    if (!parse(arguments)) { return 2; }
    if (m_queryTicket)
    {
        if (m_control.open(false) != NI_OK || m_control.ticket(m_business, m_birth, m_ticket) != NI_OK)
        {
            return 1;
        }
        const std::string receipt = "CLIENT_GATEWAY_TICKET ticket=" + std::to_string(m_ticket) + "\n";
        return CSystem::writeTextOutput(receipt.c_str(), stdout) ? 0 : 1;
    }
    if (m_action == NET_SENDER_GATEWAY_STOP || m_action == NET_SENDER_GATEWAY_DETACH ||
        m_action == NET_SENDER_GATEWAY_DESTROY)
    {
        return control(signal);
    }
    NetClientGatewayConfiguration configuration;
    std::string stopFile;
    // daemon/bootstrap、epoch、可选replace和命令身份最多占四项，系统创建上限为64项。
    if (m_arguments.size() > 60 ||
        !NetClientGatewayConfiguration::parseArguments(m_arguments, configuration, stopFile) ||
        configuration.validateTls() != NI_OK)
    {
        return 2;
    }
    m_executable = CSystem::currentExecutablePathUtf8();
#ifdef _WIN32
    const char* name = "NetClientManager1.2.exe";
#else
    const char* name = "NetClientManager1.2";
#endif
    m_manager = CSystem::joinPath(CSystem::parentDirectoryUtf8(m_executable), name);
#if defined(__linux__) && defined(__aarch64__)
    const std::string armManager = m_manager + "_arm64";
    if (CSystem::plainFileUtf8(armManager)) { m_manager = armManager; }
#endif
    if (m_executable.empty() || !CSystem::plainFileUtf8(m_manager))
    {
        return 1;
    }
    if (m_internal == 0)
    {
        const int result = control(signal);
#ifndef _WIN32
        if (result == 0) { m_cancelBootstrap = false; }
#endif
        return result;
    }
    std::function<bool()> mayClaim;
#ifndef _WIN32
    // 仅在此全新、尚无线程的bootstrap进程fork；绝不从业务SDK进程fork。
    const pid_t bootstrapPid = getpid();
    const pid_t child = fork();
    if (child < 0) { return 1; }
    if (child > 0) { return waitBootstrap(static_cast<uint32_t>(child), signal); }
    if (setsid() < 0) { return 1; }
    if (m_commandPid != 0)
    {
        // 排队者只在直接 bootstrap 仍是父进程时参与竞争；已获资格的 Guard 独立监督 Manager。
        mayClaim = [bootstrapPid]() { return getppid() == bootstrapPid; };
    }
#endif
    if (m_hasStartBinding)
    {
        // 与调用方共用原始资格；任一方先提交都得到同一票据，过期请求不能借手工启动重入。
        if (m_control.open(false) != NI_OK || m_control.bind(m_business, m_birth, m_request.c_str(),
            m_automatic, m_epoch, m_startRevision, m_ticket) != NI_OK) { return 1; }
    }
    NetClientGatewaySupervisorProcess supervisor;
    return supervisor.run(m_manager, m_arguments, m_action == NET_SENDER_GATEWAY_REPLACE, m_epoch, signal,
        m_commandPid, m_commandBirth, mayClaim, m_startRevision);
}

bool NetClientGuardCommand::spawn(uint64_t epoch)
{
    std::vector<std::string> arguments;
#ifdef _WIN32
    arguments.push_back("--daemon");
#else
    arguments.push_back("--bootstrap");
#endif
    std::string startup = "--epoch=" + std::to_string(epoch);
    if (m_business != 0)
    {
        startup += ":" + std::to_string(m_business) + ":" + std::to_string(m_birth) + ":" +
            std::to_string(m_startRevision) + ":0:" + m_request;
    }
    else if (m_action == NET_SENDER_GATEWAY_START)
    {
        startup += ":" + std::to_string(m_startRevision);
    }
    arguments.push_back(startup);
    arguments.push_back("--startup-command=" + std::to_string(m_commandPid) + ":" + std::to_string(m_commandBirth));
    if (m_action == NET_SENDER_GATEWAY_REPLACE) { arguments.push_back("--replace"); }
    arguments.insert(arguments.end(), m_arguments.begin(), m_arguments.end());
#ifdef _WIN32
    const uint32_t error = CSystem::startChildProcess(m_executable, arguments, m_childPid, m_monitor, true);
    if (error == ERROR_ACCESS_DENIED)
    {
        // 宿主拒绝脱离时按普通方式创建同一个 Guard，由 Windows 继续管理作业。
        return CSystem::startChildProcess(m_executable, arguments, m_childPid, m_monitor) == 0;
    }
    return error == 0;
#else
    return CSystem::startChildProcess(m_executable, arguments, m_childPid, m_monitor) == 0;
#endif
}

int32_t NetClientGuardCommand::pollChild()
{
    if (m_monitor == 0) { return 1; }
    const int32_t result = CSystem::pollProcessMonitor(m_monitor, m_childCode);
    if (result != 0) { CSystem::closeProcessMonitor(m_monitor); }
    return result;
}

int NetClientGuardCommand::present(const NetSenderGatewayRuntime& runtime, const std::atomic<bool>& signal)
{
    if (signal.load(std::memory_order_relaxed) ||
        NetSenderGatewaySupervisor::alive(runtime.m_guardPid, runtime.m_guardBirth) != 1) { return 1; }
    // 手工常驻复用立即退出，不因当前实例尚在启动或收尾而登记临时业务并继续等待。
    const std::string receipt = "CLIENT_GATEWAY_PRESENT guard=" + std::to_string(runtime.m_guardPid) +
        " manager=" + std::to_string(runtime.m_managerPid) + " phase=" + std::to_string(runtime.m_phase) + "\n";
    return CSystem::writeTextOutput(receipt.c_str(), stdout) ? 0 : 1;
}

int NetClientGuardCommand::control(const std::atomic<bool>& signal)
{
    const bool start = m_action == NET_SENDER_GATEWAY_START || m_action == NET_SENDER_GATEWAY_REPLACE;
    const int32_t opened = m_control.open(start);
    if (!start && opened == NI_NOT_FOUND) { return 0; }
    if (opened != NI_OK) { return 1; }
    if (m_action == NET_SENDER_GATEWAY_DESTROY)
    {
        return m_control.destroy() == NI_OK ? 0 : 1;
    }
    if (!start)
    {
        return m_control.release(m_business, m_birth, m_ticket, m_action == NET_SENDER_GATEWAY_STOP) == NI_OK ? 0 : 1;
    }
    NetSenderGatewayRuntime runtime = {};
    if (m_control.reconcile() != NI_OK || m_control.query(runtime) != NI_OK) { return 1; }
    const uint64_t epoch = runtime.m_epoch;
    const bool business = m_business != 0;
    m_startRevision = runtime.m_revision;
    const bool manualStart = !business && m_action == NET_SENDER_GATEWAY_START;
    if (manualStart)
    {
        if (runtime.m_guardPid != 0) { return present(runtime, signal); }
        if (runtime.m_replacerPid != 0) { return 1; }
    }
    m_commandPid = CSystem::currentProcessPid();
    if (m_commandPid == 0 || !CSystem::processIdentity(m_commandPid, m_commandBirth) || m_commandBirth == 0)
    {
        return 1;
    }
    const bool replace = m_action == NET_SENDER_GATEWAY_REPLACE;
    const int32_t admitted = business ? m_control.prepareStart(m_business, m_birth, m_request.c_str(), false,
        epoch, m_startRevision, replace, m_ticket, runtime) : NI_READY;
    if (admitted != NI_OK)
    {
        if (admitted != NI_READY || !spawn(epoch)) { return 1; }
        if (business && m_control.bind(m_business, m_birth, m_request.c_str(), false,
            epoch, m_startRevision, m_ticket) != NI_OK) { return 1; }
    }
    while (!signal.load(std::memory_order_relaxed))
    {
        const int32_t queried = business ? m_control.queryBound(m_business, m_birth, epoch, m_ticket, runtime) :
            m_control.query(runtime);
        if (queried != NI_OK || runtime.m_epoch != epoch) { return 1; }
        // 没有自有启动进程继续推进时，仍须保留同代合法覆盖者的交接窗口。
        // POSIX的bootstrap也可能已正常退出；其后不能永久等候已经死亡的Guard。
        if (m_monitor == 0 &&
            (runtime.m_guardPid == 0 || NetSenderGatewaySupervisor::alive(runtime.m_guardPid, runtime.m_guardBirth) != 1) &&
            (runtime.m_replacerPid == 0 || NetSenderGatewaySupervisor::alive(runtime.m_replacerPid, runtime.m_replacerBirth) != 1))
        {
            return 1;
        }
        const bool ownStartup = runtime.m_commandPid == m_commandPid && runtime.m_commandBirth == m_commandBirth;
        if (manualStart && !ownStartup)
        {
            if (runtime.m_guardPid != 0) { return present(runtime, signal); }
            if (runtime.m_replacerPid != 0) { return 1; }
        }
        const bool replaced = m_action != NET_SENDER_GATEWAY_REPLACE || ownStartup;
        if (replaced && runtime.m_phase == 2 && (runtime.m_flags & 4) != 0 &&
            NetSenderGatewaySupervisor::alive(runtime.m_guardPid, runtime.m_guardBirth) == 1 &&
            NetSenderGatewaySupervisor::alive(runtime.m_managerPid, runtime.m_managerBirth) == 1)
        {
            if (ownStartup)
            {
                const int32_t confirmed = m_control.acknowledge(epoch, runtime.m_launch);
                if (confirmed == NI_CANCELLED)
                {
                    // 确认期间同一 Guard 可能已恢复 Manager。只重读本命令的新代，再核对存活并确认。
                    NetSenderGatewayRuntime next = {};
                    if (m_control.query(next) == NI_OK && next.m_epoch == epoch &&
                        next.m_guardPid == runtime.m_guardPid && next.m_guardBirth == runtime.m_guardBirth &&
                        next.m_commandPid == m_commandPid && next.m_commandBirth == m_commandBirth &&
                        next.m_launch > runtime.m_launch && (next.m_phase == 1 || next.m_phase == 2))
                    {
                        continue;
                    }
                }
                if (confirmed != NI_OK) { return 1; }
            }
#ifndef _WIN32
            if (ownStartup) { m_cancelBootstrap = false; }
#endif
            const std::string prefix = business ? "CLIENT_GATEWAY_BOUND business=" + std::to_string(m_business) +
                " identity=" + std::to_string(m_birth) + " ticket=" + std::to_string(m_ticket) : "CLIENT_GATEWAY_STARTED";
            const std::string receipt = prefix + " guard=" + std::to_string(runtime.m_guardPid) +
                " manager=" + std::to_string(runtime.m_managerPid) + " launch=" + std::to_string(runtime.m_launch) + "\n";
            return CSystem::writeTextOutput(receipt.c_str(), stdout) ? 0 : 1;
        }
        if (m_monitor != 0)
        {
            const int32_t completed = pollChild();
            if (completed < 0 || (completed == 1 && m_childCode != 0)) { return 1; }
        }
        // 覆盖命令必须由自己的启动者交付回执；该启动者已退出就不能转等另外一代。
        if (replace && m_monitor == 0) { return 1; }
        CSystem::Sleep(1);
    }
    return 1;
}
    
#ifndef _WIN32
int NetClientGuardCommand::waitBootstrap(uint32_t child, const std::atomic<bool>& signal)
{
    NetSenderGatewaySupervisor observer;
    if (observer.open(false) != NI_OK)
    {
        if (m_commandPid != 0) { return 1; }
        // SDK 内部启动没有公开命令监视，通知自己的直接子进程并等待其退出。
        kill(static_cast<pid_t>(child), SIGTERM);
    }
    bool signalled = false;
    for (;;)
    {
        int status = 0;
        const pid_t waited = waitpid(static_cast<pid_t>(child), &status, WNOHANG);
        if (waited == static_cast<pid_t>(child))
        {
            return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : 1;
        }
        if (waited < 0 && errno != EINTR)
        {
            return 1;
        }
        if (!signalled && signal.load(std::memory_order_relaxed))
        {
            // 公开命令的取消只结束启动委托；子进程若已取得资格，其他业务仍由它服务。
            if (m_commandPid != 0) { return 1; }
            signalled = kill(static_cast<pid_t>(child), SIGTERM) == 0;
        }
        if (!signalled)
        {
            NetSenderGatewayRuntime runtime = {};
            uint64_t birth = 0;
            if (observer.query(runtime) == NI_OK && CSystem::processIdentity(child, birth))
            {
                const bool owner = runtime.m_guardPid == child && runtime.m_guardBirth == birth;
                const bool reserved = runtime.m_replacerPid == child && runtime.m_replacerBirth == birth;
                // 公开覆盖保留直接监视直到本命令确认，避免把此前退出误认成另一代成功。
                const bool receiptPending = m_commandPid != 0 && m_action == NET_SENDER_GATEWAY_REPLACE;
                if ((owner && (!receiptPending || runtime.m_commandPid == 0 ||
                        NetSenderGatewaySupervisor::alive(m_commandPid, m_commandBirth) == 0)) ||
                    (reserved && !receiptPending))
                {
                    return 0;
                }
            }
        }
        CSystem::Sleep(1);
    }
}
#endif