#include "NetGatewayProcessSystem.h"
#include <cstdlib>
#include "NetGatewayProcessSuite.h"
#include "NetGatewayWindowsProbe.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#endif

/** 写入本次测试文件，并把写入或关闭失败报告给测试，而非默认成功
@param [in] path 本次独占目录内路径
@param [in] text 完整UTF8文本
@return 完整写入且关闭成功返回true
*/
static bool ProcessSuiteWrite(const std::string& path, const std::string& text)
{
    intptr_t handle = CSystem::openFileHandle(path.c_str(), 2);
    if (handle == -1)
    {
        return false;
    }
    const bool written = CSystem::writeFileHandle(handle, 0, reinterpret_cast<const uint8_t*>(text.data()),
        static_cast<uint32_t>(text.size()));
    const bool closed = CSystem::closeFileHandle(&handle);
    return written && closed;
}

NetGatewayProcessSuite::NetGatewayProcessSuite(const std::string& binaries, const std::string& output) :
m_binaries(binaries),
m_output(output), m_finishAttempted(false), m_finishPassed(false)
{

}

NetGatewayProcessSuite::~NetGatewayProcessSuite()
{
    // 正常路径在run标记PASS之前完成检查；异常路径只回收本夹具自有资源。
    finish(5000);
}

bool NetGatewayProcessSuite::finish(uint32_t timeoutMs)
{
    if (m_finishAttempted) { return m_finishPassed; }
    m_finishAttempted = true;
    try
    {
        const uint64_t end = CSystem::monotonicMilliseconds() + timeoutMs;
        for (size_t index = 0; index < m_residents.size(); ++index)
        {
            if (!ProcessSuiteWrite(m_output + "/" + m_residents[index] + ".stop", "stop")) { return false; }
        }
        for (size_t index = m_children.size(); index != 0; --index)
        {
            const uint64_t now = CSystem::monotonicMilliseconds();
            if (timeoutMs != 0 && now >= end) { return false; }
            const uint32_t remaining = now < end ? static_cast<uint32_t>(end - now) : 0;
            if (m_children[index - 1]->waitTree(remaining) != 1 ||
                (timeoutMs != 0 && CSystem::monotonicMilliseconds() >= end)) { return false; }
        }
        m_finishPassed = timeoutMs == 0 || CSystem::monotonicMilliseconds() < end;
    }
    catch (...)
    {
        // unique_ptr析构负责最终终止自有作业；这里固定失败结果，不掩盖超时。
    }
    return m_finishPassed;
}

bool NetGatewayProcessSuite::finalizationProbe(const std::string& executable, const std::string& output)
{
#ifdef _WIN32
    uint64_t monitor = 0;
    bool rejected = false;
    {
        NetGatewayProcessSuite fixture("", output);
        std::unique_ptr<NetTestProcess> orphan(new NetTestProcess);
        if (!orphan->start(executable, { "--test-process-probe", "orphan", output + "/905-descendant.log" }, output + "/905.log"))
        { return false; }
        int32_t code = -1;
        std::vector<uint32_t> owned;
        if (orphan->wait(5000, code) != 1 || code != 0 || !orphan->ownedProcesses(executable, owned) || owned.size() != 1)
        { return false; }
        monitor = CSystem::openProcessMonitor(owned[0]);
        fixture.m_children.push_back(std::move(orphan));
        rejected = monitor != 0 && !fixture.finish(20) && fixture.m_children[0]->waitTree(0) == 0 && !fixture.finish(1000);
    }
    int32_t code = 0, state = 0;
    const uint64_t end = CSystem::monotonicMilliseconds() + 3000;
    while (monitor != 0 && (state = CSystem::pollProcessMonitor(monitor, code)) == 0 && CSystem::monotonicMilliseconds() < end)
    { CSystem::Sleep(1); }
    const bool collected = monitor != 0 && state == 1 && CSystem::monotonicMilliseconds() < end;
    CSystem::closeProcessMonitor(monitor);
    return rejected && collected;
#else
    (void)executable; (void)output;
    return false;
#endif
}

ProcessSuiteScope::ProcessSuiteScope(const std::string& output) :
m_previous(CSystem::GetEnvironment("NET_GATEWAY_TEST_SCOPE")),
m_port(CSystem::GetEnvironment("NET_GATEWAY_TEST_PORT")),
m_root(CSystem::GetEnvironment("NET_GATEWAY_TEST_CONTROL_ROOT"))
{
    m_token = CSystem::uuid(0);
    const std::string root = CSystem::canonicalPathUtf8(CSystem::joinPath(output, "control"), false, true);
#ifdef _WIN32
    const bool rooted = !root.empty() && _putenv_s("NET_GATEWAY_TEST_CONTROL_ROOT", root.c_str()) == 0;
#else
    const bool rooted = !root.empty() && setenv("NET_GATEWAY_TEST_CONTROL_ROOT", root.c_str(), 1) == 0;
#endif
    if (!rooted || m_token.size() != 32 || m_token.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos ||
        !set(m_token))
    {
#ifdef _WIN32
        _putenv_s("NET_GATEWAY_TEST_CONTROL_ROOT", m_root.c_str());
#else
        if (m_root.empty()) { unsetenv("NET_GATEWAY_TEST_CONTROL_ROOT"); }
        else { setenv("NET_GATEWAY_TEST_CONTROL_ROOT", m_root.c_str(), 1); }
#endif
        set(m_previous);
        throw std::runtime_error("Cannot create isolated process suite scope");
    }
}

bool ProcessSuiteScope::cleanup()
{
    return NetGatewayProcessSystem::cleanupScope(m_token);
}

ProcessSuiteScope::~ProcessSuiteScope()
{
    if (!set(m_previous))
    {
        std::fputs("Cannot restore fixture scope environment\n", stderr);
    }
#ifdef _WIN32
    if (_putenv_s("NET_GATEWAY_TEST_PORT", m_port.c_str()) != 0)
#else
    if ((m_port.empty() ? unsetenv("NET_GATEWAY_TEST_PORT") : setenv("NET_GATEWAY_TEST_PORT", m_port.c_str(), 1)) != 0)
#endif
    { std::fputs("Cannot restore fixture port environment\n", stderr); }
#ifdef _WIN32
    const bool restored = _putenv_s("NET_GATEWAY_TEST_CONTROL_ROOT", m_root.c_str()) == 0;
#else
    const bool restored = (m_root.empty() ? unsetenv("NET_GATEWAY_TEST_CONTROL_ROOT") :
        setenv("NET_GATEWAY_TEST_CONTROL_ROOT", m_root.c_str(), 1)) == 0;
#endif
    if (!restored)
    {
        std::fputs("Cannot restore fixture control root environment\n", stderr);
    }
}

bool ProcessSuiteScope::set(const std::string& value)
{
#ifdef _WIN32
    return _putenv_s("NET_GATEWAY_TEST_SCOPE", value.c_str()) == 0;
#else
    return value.empty() ? unsetenv("NET_GATEWAY_TEST_SCOPE") == 0 :
        setenv("NET_GATEWAY_TEST_SCOPE", value.c_str(), 1) == 0;
#endif
}

void NetGatewayProcessSuite::verifyHosts()
{
    const char* files[] = { "NetClientManager1.1.exe", "NetServerManager1.1.exe", "NetClientManagerGuard1.1.exe" };
    const char* roles[] = { "Client", "Server", "Guard" };
    for (unsigned index = 0; index < 3; ++index)
    {
        NetTestProcess& process = launch(std::string("verify-") + roles[index], files[index], { "--fixture-selfcheck" }, false);
        exited(process, 5000);
        if (finalLine(process, "NET_GATEWAY_ISOLATED_FIXTURE ") != std::string("NET_GATEWAY_ISOLATED_FIXTURE ") + roles[index])
        {
            throw std::runtime_error("Process suite requires isolated fixture executables");
        }
    }
}

NetTestProcess& NetGatewayProcessSuite::launch(const std::string& name, const std::string& filename,
    const std::vector<std::string>& arguments, bool resident, bool normalStartup)
{
    std::vector<std::string> values(arguments);
    if (resident)
    {
        values.push_back("--stop-file=" + m_output + "/" + name + ".stop");
        values.push_back("--run-for-ms=90000");
        m_residents.push_back(name);
    }
    return launchPath(name, m_binaries + "/" + filename, values, normalStartup);
}

NetTestProcess& NetGatewayProcessSuite::launchPath(const std::string& name, const std::string& executable,
    const std::vector<std::string>& arguments, bool normalStartup)
{
    std::unique_ptr<NetTestProcess> process(new NetTestProcess());
    if (!process->start(executable, arguments, m_output + "/" + name + ".log", normalStartup, m_output))
    {
        throw std::runtime_error("Cannot start owned fixture: " + name);
    }
    NetTestProcess& reference = *process;
    m_children.push_back(std::move(process));
    return reference;
}

/** 从当前日志快照中读取指定前缀的第一条完整行
@param [in,out] process 本批次拥有的进程
@param [in] prefix 非空行首前缀
@return 匹配行，尚无完整行时为空，读取失败抛出异常
*/
static std::string ProcessSuiteMarker(NetTestProcess& process, const std::string& prefix)
{
    std::string text;
    if (!process.output(text))
    {
        throw std::runtime_error("Cannot read owned process output");
    }
    size_t begin = 0;
    for (size_t end = text.find('\n'); end != std::string::npos; end = text.find('\n', begin))
    {
        if (end - begin >= prefix.size() && text.compare(begin, prefix.size(), prefix) == 0)
        {
            const size_t stop = end > begin && text[end - 1] == '\r' ? end - 1 : end;
            return text.substr(begin, stop - begin);
        }
        begin = end + 1;
    }
    return {};
}

std::string NetGatewayProcessSuite::finalLine(NetTestProcess& process, const std::string& prefix)
{
    const std::string line = ProcessSuiteMarker(process, prefix);
    if (line.empty()) { throw std::runtime_error("Missing final marker: " + prefix + " pid=" + std::to_string(process.pid())); }
    return line;
}

std::string NetGatewayProcessSuite::waitLine(NetTestProcess& process, const std::string& prefix, uint32_t timeoutMs, bool allowCompleted)
{
    const uint64_t end = CSystem::monotonicMilliseconds() + timeoutMs;
    do
    {
        int32_t code = 0;
        const int32_t status = process.poll(code);
        const std::string line = ProcessSuiteMarker(process, prefix);
        if ((status == 0 || (allowCompleted && status == 1 && code == 0)) &&
            !line.empty() && CSystem::monotonicMilliseconds() < end)
        {
            return line;
        }
        if (status != 0)
        {
            throw std::runtime_error("Process stopped before marker: " + prefix + " pid=" +
                std::to_string(process.pid()) + " exit=" + std::to_string(code));
        }
        CSystem::Sleep(1);
    } while (CSystem::monotonicMilliseconds() < end);
    throw std::runtime_error("Process marker deadline: " + prefix);
}

uint32_t NetGatewayProcessSuite::number(const std::string& line, const std::string& key)
{
    const uint64_t value = number64(line, key);
    if (value > UINT32_MAX)
    {
        throw std::runtime_error("Marker exceeds uint32: " + key);
    }
    return static_cast<uint32_t>(value);
}

uint64_t NetGatewayProcessSuite::number64(const std::string& line, const std::string& key)
{
    std::istringstream fields(line);
    std::string field;
    uint64_t value = 0;
    bool found = false;
    while (fields >> field)
    {
        if (field.compare(0, key.size(), key) != 0)
        {
            continue;
        }
        if (found || !CStringManager::parseUnsigned64(field.substr(key.size()), value) || value == 0)
        {
            throw std::runtime_error("Invalid or duplicate numeric marker: " + key);
        }
        found = true;
    }
    if (!found)
    {
        throw std::runtime_error("Absent numeric marker: " + key);
    }
    return value;
}

void NetGatewayProcessSuite::exited(NetTestProcess& process, uint32_t timeoutMs)
{
    int32_t code = 0;
    const int32_t state = process.wait(timeoutMs, code);
    if (state != 1 || code != 0)
    {
        throw std::runtime_error("Owned process did not exit normally: pid=" + std::to_string(process.pid()) +
            " state=" + std::to_string(state) + " exit=" + std::to_string(code));
    }
}

void NetGatewayProcessSuite::stop(const std::string& name)
{
    const std::vector<std::string>::iterator resident = std::find(m_residents.begin(), m_residents.end(), name);
    if (resident == m_residents.end() || !ProcessSuiteWrite(m_output + "/" + name + ".stop", "stop"))
    {
        throw std::runtime_error("Cannot stop owned resident: " + name);
    }
    // 已成功发布的停止文件不能排他新建第二次；进程树仍由m_children完整观察。
    m_residents.erase(resident);
}

NetTestProcess& NetGatewayProcessSuite::server(const std::string& name, uint32_t& port)
{
    NetTestProcess& process = launch(name, "NetServerManager1.1.exe", {
        "--listen=127.0.0.1", "--advertise=127.0.0.1", "--port=" + std::to_string(port),
        "--identity-directory=" + m_output + "/identity", "--seeds=127.0.0.1:1" }, true);
    const std::string line = waitLine(process, "GATEWAY_READY ", 12000);
    if (number(line, "pid=") != process.pid())
    {
        throw std::runtime_error("Server readiness belongs to a different process");
    }
    const uint32_t actual = number(line, "port=");
    if (actual > 65535 || (port != 0 && port != actual))
    {
        throw std::runtime_error("Replacement server did not bind the requested port");
    }
    port = actual;
#ifdef _WIN32
    if (_putenv_s("NET_GATEWAY_TEST_PORT", std::to_string(port).c_str()) != 0)
#else
    if (setenv("NET_GATEWAY_TEST_PORT", std::to_string(port).c_str(), 1) != 0)
#endif
    { throw std::runtime_error("Cannot publish isolated upstream port"); }
    return process;
}

NetTestProcess& NetGatewayProcessSuite::service(const std::string& name, uint32_t gateway)
{
    NetTestProcess& process = launch(name, "NetGatewayTest1.0.exe", { "--self-test-service=" + std::to_string(gateway) }, true);
    if (number(waitLine(process, "SERVICE_PROBE_READY ", 12000), "pid=") != process.pid())
    {
        throw std::runtime_error("Service readiness belongs to a different process");
    }
    return process;
}

std::vector<std::string> NetGatewayProcessSuite::clientArguments(const std::string& request)
{
    uint64_t birth = 0;
    const uint32_t self = CSystem::currentProcessPid();
    if (request.empty() || !CSystem::processIdentity(self, birth) || birth == 0)
    {
        throw std::runtime_error("Cannot identify fixture business process");
    }
    return {"--business-pid=" + std::to_string(self), "--business-identity=" + std::to_string(birth),
        "--request-id=" + request};
}

NetSenderGatewayRuntime NetGatewayProcessSuite::clientRuntime(NetTestProcess& root,
    const NetSenderGatewayRuntime* previous)
{
    NetSenderGatewaySupervisor observer;
    const uint64_t begin = CSystem::monotonicMilliseconds();
    while (CSystem::monotonicMilliseconds() - begin < 12000)
    {
        const int32_t opened = observer.open(false);
        NetSenderGatewayRuntime runtime = {};
        if (opened == NI_OK && observer.query(runtime) == NI_OK &&
            runtime.m_phase == 2 && (runtime.m_flags & 4U) != 0 &&
            NetSenderGatewaySupervisor::alive(runtime.m_guardPid, runtime.m_guardBirth) == 1 &&
            NetSenderGatewaySupervisor::alive(runtime.m_managerPid, runtime.m_managerBirth) == 1 &&
            (previous == nullptr || ((runtime.m_managerPid != previous->m_managerPid ||
                runtime.m_managerBirth != previous->m_managerBirth) && runtime.m_launch > previous->m_launch)))
        {
            std::vector<uint32_t> managers, guards;
            if (!root.ownedProcesses(m_binaries + "/NetClientManager1.1.exe", managers) ||
                !root.ownedProcesses(m_binaries + "/NetClientManagerGuard1.1.exe", guards))
            {
                throw std::runtime_error("Cannot inspect owned Guard and Manager processes");
            }
            if (managers.size() == 1 && managers[0] == runtime.m_managerPid &&
                guards.size() == 1 && guards[0] == runtime.m_guardPid &&
                CSystem::monotonicMilliseconds() - begin < 12000)
            {
                return runtime;
            }
        }
        else if (opened != NI_OK && opened != NI_NOT_FOUND)
        {
            throw std::runtime_error("Cannot read isolated gateway control");
        }
        CSystem::Sleep(1);
    }
    throw std::runtime_error("Owned client gateway STARTED deadline");
}

void NetGatewayProcessSuite::clientReceipt(NetTestProcess& command,
    const NetSenderGatewayRuntime& runtime, uint32_t business)
{
    const std::string line = finalLine(command, "CLIENT_GATEWAY_BOUND ");
    const uint64_t birth = number64(line, "identity=");
    const uint64_t ticket = number64(line, "ticket=");
    uint64_t actualBirth = 0;
    NetSenderGatewaySupervisor observer;
    NetSenderGatewayRuntime bound = {};
    if (!CSystem::processIdentity(business, actualBirth) ||
        birth != actualBirth || number(line, "business=") != business ||
        number(line, "guard=") != runtime.m_guardPid || number(line, "manager=") != runtime.m_managerPid ||
        number64(line, "launch=") != runtime.m_launch || observer.open(false) != NI_OK)
    {
        throw std::runtime_error("Guard receipt identity does not match the actual business process");
    }
    if (observer.queryBound(business, birth, runtime.m_epoch, ticket, bound) != NI_OK)
    {
        throw std::runtime_error("Guard receipt binding is not valid");
    }
    if (bound.m_guardPid != runtime.m_guardPid || bound.m_guardBirth != runtime.m_guardBirth ||
        bound.m_managerPid != runtime.m_managerPid || bound.m_managerBirth != runtime.m_managerBirth ||
        bound.m_launch != runtime.m_launch)
    {
        throw std::runtime_error("Guard receipt runtime changed unexpectedly");
    }
}

void NetGatewayProcessSuite::clientManualReceipt(NetTestProcess& command,
    const NetSenderGatewayRuntime& runtime)
{
    const std::string line = finalLine(command, "CLIENT_GATEWAY_PRESENT ");
    std::string output;
    uint64_t birth = 0, ticket = 0;
    NetSenderGatewaySupervisor observer;
    if (!command.output(output) || output.find("CLIENT_GATEWAY_BOUND ") != std::string::npos ||
        number(line, "guard=") != runtime.m_guardPid || number(line, "manager=") != runtime.m_managerPid ||
        number(line, "phase=") != 2 || !command.identity(birth) || observer.open(false) != NI_OK ||
        observer.ticket(command.pid(), birth, ticket) != NI_NOT_FOUND)
    {
        throw std::runtime_error("Manual Guard startup must not register a temporary business");
    }
}

NetTestProcess& NetGatewayProcessSuite::client(const std::string& name, uint32_t port,
    bool replace, bool normalStartup)
{
    std::vector<std::string> arguments = clientArguments(name);
    arguments.push_back("--protocol=3");
    arguments.push_back("--address=127.0.0.1");
    arguments.push_back("--port=" + std::to_string(port));
    arguments.push_back("--seeds=127.0.0.1:" + std::to_string(port));
    arguments.push_back("--cache-file=" + m_output + "/client-nodes.cache");
    if (replace)
    {
        arguments.push_back("--replace");
    }
    NetTestProcess& process = launch(name, "NetClientManagerGuard1.1.exe", arguments, true, normalStartup);
    exited(process, 12000);
    clientReceipt(process, clientRuntime(process), CSystem::currentProcessPid());
    return process;
}

void NetGatewayProcessSuite::destroyClient(NetTestProcess& root, const std::string& name)
{
    NetTestProcess& command = launch(name, "NetClientManagerGuard1.1.exe", {"--destroy"}, false);
    exited(command, 5000);
    if (root.waitTree(10000) != 1)
    {
        throw std::runtime_error("Client stack did not finish cooperative shutdown");
    }
    NetSenderGatewaySupervisor observer;
    NetSenderGatewayRuntime runtime = {};
    if (observer.open(false) != NI_OK || observer.query(runtime) != NI_OK ||
        runtime.m_phase != 0 || runtime.m_guardPid != 0 || runtime.m_managerPid != 0)
    {
        throw std::runtime_error("Exited client stack retained runtime ownership");
    }
}

void NetGatewayProcessSuite::replacement()
{
    uint32_t port = 0;
    NetTestProcess& firstServer = server("server-a", port);
    NetTestProcess& firstService = service("service-a", firstServer.pid());
    NetTestProcess& firstClient = client("desktop-a", port);
    NetTestProcess& desktop = launch("desktop-endpoint", "NetGatewayTest1.0.exe", { "--recovery-desktop=0" }, false);
    const uint32_t desktopGeneration = number(waitLine(desktop, "RECOVERY_ROUND count=1 ", 12000), "generation=");
    const NetSenderGatewayRuntime firstRuntime = clientRuntime(firstClient);
    NetTestProcess& nextClient = client("desktop-b", port, true);
    if (firstClient.waitTree(10000) != 1)
    {
        throw std::runtime_error("Replacement did not finish the old client stack");
    }
    const NetSenderGatewayRuntime nextRuntime = clientRuntime(nextClient, &firstRuntime);
    if (nextRuntime.m_guardPid == firstRuntime.m_guardPid &&
        nextRuntime.m_guardBirth == firstRuntime.m_guardBirth)
    {
        throw std::runtime_error("Replacement retained the previous Guard owner");
    }
    stop("desktop-a");
    exited(desktop, 15000);
    finalLine(desktop, "RECOVERY_CLIENT_PASS desktop=1 ");
    if (number(finalLine(desktop, "RECOVERY_ROUND count=2 "), "generation=") <= desktopGeneration)
    {
        throw std::runtime_error("Desktop replacement did not complete a new generation");
    }
    NetTestProcess& native = launch("native-endpoint", "NetGatewayTest1.0.exe",
        { "--recovery-native=127.0.0.1:" + std::to_string(port) }, false);
    const uint32_t nativeGeneration = number(waitLine(native, "RECOVERY_ROUND count=1 ", 12000), "generation=");
    stop("server-a");
    exited(firstServer, 5000);
    // Link结束输入归一为TRUNCATED，IPC死亡探测可给INVALID_STATE；只接受这两种断连终态。
    int32_t serviceCode = 0;
    if (firstService.wait(7000, serviceCode) != 1 || serviceCode != 1)
    {
        throw std::runtime_error("Service did not report gateway loss after its gateway stopped");
    }
    const std::string terminal = finalLine(firstService, "SERVICE_PROBE_TERMINAL ");
    if (terminal != "SERVICE_PROBE_TERMINAL remote=1 total=1 reason=-7 business=1" &&
        terminal != "SERVICE_PROBE_TERMINAL remote=1 total=1 reason=-6 business=1")
    {
        throw std::runtime_error("Service exited without exactly one gateway-loss callback: " + terminal);
    }
    NetTestProcess& nextServer = server("server-b", port);
    NetTestProcess& nextService = service("service-b", nextServer.pid());
    exited(native, 15000);
    finalLine(native, "RECOVERY_CLIENT_PASS desktop=0 ");
    if (number(finalLine(native, "RECOVERY_ROUND count=2 "), "generation=") <= nativeGeneration)
    {
        throw std::runtime_error("Native replacement did not complete a new generation");
    }
    destroyClient(nextClient, "desktop-final-destroy");
    stop("desktop-b");
    // 业务先有序退出，再关其网关；同时置停止文件会把收尾变成一次未声明的断链注入。
    stop("service-b");
    exited(nextService, 5000);
    stop("server-b");
    exited(nextServer, 5000);
}

uint32_t NetGatewayProcessSuite::recovered(NetTestProcess& root, const NetSenderGatewayRuntime& previous)
{
    const NetSenderGatewayRuntime next = clientRuntime(root, &previous);
    if (next.m_guardPid != previous.m_guardPid || next.m_guardBirth != previous.m_guardBirth)
    {
        throw std::runtime_error("Recovery changed the owning Guard");
    }
    return next.m_managerPid;
}

void NetGatewayProcessSuite::descendantsStopped(NetTestProcess& root, const std::string& filename, uint32_t timeoutMs)
{
    const uint64_t end = CSystem::monotonicMilliseconds() + timeoutMs;
    do
    {
        std::vector<uint32_t> processes;
        if (!root.ownedProcesses(m_binaries + "/" + filename, processes))
        {
            throw std::runtime_error("Cannot inspect owned process tree: " + filename);
        }
        if (processes.empty() && CSystem::monotonicMilliseconds() < end) { return; }
        CSystem::Sleep(10);
    } while (CSystem::monotonicMilliseconds() < end);
    throw std::runtime_error("Owned descendant did not stop: " + filename);
}

void NetGatewayProcessSuite::manualClientStartup(uint32_t port)
{
    NetTestProcess* previous = nullptr;
    NetSenderGatewayRuntime previousRuntime = {};
    for (uint32_t index = 0; index < 3; ++index)
    {
        const std::string name = "manual-client-" + std::to_string(index);
        std::vector<std::string> arguments = {"--protocol=3", "--address=127.0.0.1",
            "--port=" + std::to_string(port), "--seeds=127.0.0.1:" + std::to_string(port),
            "--cache-file=" + m_output + "/" + name + ".cache"};
        if (index == 1) { arguments.push_back("--replace"); }
        NetTestProcess& command = launch(name, "NetClientManagerGuard1.1.exe", arguments, true);
        exited(command, 12000);
        const NetSenderGatewayRuntime runtime = clientRuntime(command, previous ? &previousRuntime : nullptr);
        const std::string line = finalLine(command, "CLIENT_GATEWAY_STARTED ");
        std::string output;
        uint64_t birth = 0, ticket = 0;
        NetSenderGatewaySupervisor observer;
        if (!command.output(output) || output.find("CLIENT_GATEWAY_BOUND ") != std::string::npos ||
            !command.identity(birth) || observer.open(false) != NI_OK ||
            observer.ticket(command.pid(), birth, ticket) != NI_NOT_FOUND ||
            number(line, "guard=") != runtime.m_guardPid || number(line, "manager=") != runtime.m_managerPid)
        {
            throw std::runtime_error("Manual fresh/replace startup invented a business binding");
        }
        if (previous)
        {
            if (previous->waitTree(10000) != 1 ||
                (runtime.m_guardPid == previousRuntime.m_guardPid && runtime.m_guardBirth == previousRuntime.m_guardBirth))
            {
                throw std::runtime_error("Manual replace did not complete the old generation");
            }
            stop("manual-client-0");
        }
        if (index == 0)
        {
            previous = &command;
            previousRuntime = runtime;
        }
        else
        {
            destroyClient(command, name + "-destroy");
            stop(name);
            previous = nullptr;
        }
    }
    std::puts("MANUAL_CLIENT startup=verified replace=verified after_destroy=verified unbound=verified PASS");
}

void NetGatewayProcessSuite::clientSingleton()
{
    uint32_t port = 0;
    NetTestProcess& upstream = server("singleton-upstream", port);
    manualClientStartup(port);
    NetTestProcess& first = client("singleton-client-old", port);
    const NetSenderGatewayRuntime original = clientRuntime(first);
    std::vector<NetTestProcess*> reuse;
    for (uint32_t index = 0; index < 8; ++index)
    {
        const std::string request = "singleton-client-reuse-" + std::to_string(index);
        reuse.push_back(&launch(request, "NetClientManagerGuard1.1.exe", clientArguments(request), false));
    }
    for (NetTestProcess* command : reuse)
    {
        exited(*command, 5000);
        clientReceipt(*command, original, CSystem::currentProcessPid());
    }
    NetTestProcess& plain = launch("singleton-client-default", "NetClientManagerGuard1.1.exe", {}, false);
    exited(plain, 5000);
    clientManualReceipt(plain, original);
    const NetSenderGatewayRuntime reused = clientRuntime(first);
    if (reused.m_launch != original.m_launch || reused.m_guardBirth != original.m_guardBirth ||
        reused.m_managerBirth != original.m_managerBirth)
    {
        throw std::runtime_error("Concurrent or default startup replaced the current client stack");
    }
    NetTestProcess& next = client("singleton-client-replacement", port, true);
    if (first.waitTree(10000) != 1)
    {
        throw std::runtime_error("Client replacement left old owned processes");
    }
    const NetSenderGatewayRuntime replacement = clientRuntime(next, &original);
    if (replacement.m_guardPid == original.m_guardPid && replacement.m_guardBirth == original.m_guardBirth)
    {
        throw std::runtime_error("Client replacement retained the old Guard");
    }
    // 父业务的既有资格跨覆盖仍有效，不通过重新读取ticket掩盖绑定丢失。
    const std::string oldReceipt = finalLine(first, "CLIENT_GATEWAY_BOUND ");
    NetSenderGatewaySupervisor observer;
    NetSenderGatewayRuntime retained = {};
    if (observer.open(false) != NI_OK ||
        observer.queryBound(CSystem::currentProcessPid(), number64(oldReceipt, "identity="),
            original.m_epoch, number64(oldReceipt, "ticket="), retained) != NI_OK ||
        retained.m_launch != replacement.m_launch)
    {
        throw std::runtime_error("Replacement discarded the existing business binding");
    }
    if (!next.terminateOwned(replacement.m_managerPid, m_binaries + "/NetClientManager1.1.exe",
        replacement.m_managerBirth))
    {
        throw std::runtime_error("Cannot inject owned Manager crash");
    }
    NetTestProcess& backoff = launch("singleton-client-backoff", "NetClientManagerGuard1.1.exe",
        clientArguments("singleton-client-backoff"), false);
    exited(backoff, 12000);
    const NetSenderGatewayRuntime restarted = clientRuntime(next, &replacement);
    if (restarted.m_guardPid != replacement.m_guardPid || restarted.m_guardBirth != replacement.m_guardBirth)
    {
        throw std::runtime_error("Resident startup during backoff replaced Guard");
    }
    clientReceipt(backoff, restarted, CSystem::currentProcessPid());
    destroyClient(next, "singleton-client-destroy");
    stop("singleton-client-old");
    stop("singleton-client-replacement");
    stop("singleton-upstream");
    exited(upstream, 5000);
    std::puts("SINGLETON_ROLE name=NetClientManager parallelReuses=8 defaultStartup=verified replacement=verified crash=verified stop=verified PASS");
}

void NetGatewayProcessSuite::singleton()
{
#ifdef _WIN32
    const std::string executable = "NetServerManager1.1.exe";
    const std::vector<std::string> options = {"--listen=127.0.0.1", "--advertise=127.0.0.1", "--port=0",
        "--identity-directory=" + m_output + "/singleton-identity", "--seeds=127.0.0.1:1"};
    NetTestProcess& first = launch("NetServerManager-old", executable, options, true);
    if (number(waitLine(first, "GATEWAY_READY ", 12000), "pid=") != first.pid())
    {
        throw std::runtime_error("Singleton server readiness PID mismatch");
    }
    std::vector<NetTestProcess*> reuse;
    for (uint32_t index = 0; index < 8; ++index)
    {
        reuse.push_back(&launch("NetServerManager-reuse-" + std::to_string(index), executable, {"--port=0"}, false));
    }
    for (NetTestProcess* command : reuse)
    {
        exited(*command, 5000);
        finalLine(*command, "NetServerManager_REUSED");
    }
    int32_t code = 0;
    if (first.poll(code) != 0 || !NetGatewayProcessSystem::isServerReady(first.pid()))
    {
        throw std::runtime_error("Concurrent reuse replaced or stopped the server");
    }
    NetTestProcess& plain = launch("NetServerManager-no-argument", executable, {}, false);
    exited(plain, 5000);
    finalLine(plain, "NetServerManager_REUSED");
    if (first.poll(code) != 0)
    {
        throw std::runtime_error("No-argument invocation stopped the server");
    }
    const std::string directory = m_output + "/singleton-server";
    const std::string path = directory + "/" + executable;
    if (!CSystem::createDirectoriesUtf8(directory) ||
        !CopyFileW(CStringManager::Utf8ToUnicode(m_binaries + "/" + executable).c_str(),
            CStringManager::Utf8ToUnicode(path).c_str(), TRUE))
    {
        throw std::runtime_error("Cannot prepare isolated default server executable");
    }
    NetTestProcess& next = launchPath("NetServerManager-replacement", path,
        {"--listen=127.0.0.1", "--advertise=127.0.0.1", "--port=0", "--seeds=127.0.0.1:1", "--replace"});
    exited(first, 12000);
    if (number(waitLine(next, "GATEWAY_READY ", 12000), "pid=") != next.pid() || next.pid() == first.pid() ||
        !CSystem::fileExists(CStringManager::Utf8ToUnicode(directory + "/gateway/identity.dat")) ||
        CSystem::fileExists(CStringManager::Utf8ToUnicode(m_output + "/gateway/identity.dat")))
    {
        throw std::runtime_error("Server replacement identity or default directory mismatch");
    }
    if (!next.terminate())
    {
        throw std::runtime_error("Cannot inject owned server crash");
    }
    NetTestProcess& restarted = launch("NetServerManager-restart", executable, options, true);
    if (number(waitLine(restarted, "GATEWAY_READY ", 12000), "pid=") != restarted.pid())
    {
        throw std::runtime_error("Server crash retained a stale singleton");
    }
    stop("NetServerManager-restart");
    exited(restarted, 5000);
    stop("NetServerManager-old");
    std::puts("SINGLETON_ROLE name=NetServerManager parallelReuses=8 defaultStartup=verified replacement=verified crash=verified stop=verified PASS");
    clientSingleton();
#else
    throw std::runtime_error("Singleton Windows fixture unavailable on this platform");
#endif
}

void NetGatewayProcessSuite::background()
{
#ifdef _WIN32
    const std::string executable = m_binaries + "/NetClientManager1.1.exe";
    const std::string guardExecutable = m_binaries + "/NetClientManagerGuard1.1.exe";
    NetGatewayWindowsProbe windows;
    uint32_t port = 0;
    NetTestProcess& gatewayServer = server("background-server", port);
    NetTestProcess& businessService = service("background-service", gatewayServer.pid());
    NetTestProcess& gateway = client("background-client", port, false, true);
    const NetSenderGatewayRuntime original = clientRuntime(gateway);
    windows.window(gateway, executable, original.m_managerPid);
    windows.window(gateway, guardExecutable, original.m_guardPid);
    if (NetGatewayWindowsProbe::receiver() != original.m_managerPid)
    {
        throw std::runtime_error("IPC receiver is not owned by STARTED Manager");
    }
    for (uint32_t pid : {original.m_managerPid, original.m_guardPid})
    {
        NetTestProcess& console = launch("background-console-" + std::to_string(pid), "NetGatewayTest1.0.exe",
            {"--test-process-probe", "console", std::to_string(pid)}, false);
        exited(console, 5000);
    }
    std::vector<NetTestProcess*> reuse;
    for (uint32_t index = 0; index < 8; ++index)
    {
        const std::string request = "background-reuse-" + std::to_string(index);
        reuse.push_back(&launch(request, "NetClientManagerGuard1.1.exe",
            index % 2 == 0 ? std::vector<std::string>() : clientArguments(request), false, true));
    }
    for (uint32_t index = 0; index < reuse.size(); ++index)
    {
        exited(*reuse[index], 5000);
        if (index % 2 == 0) { clientManualReceipt(*reuse[index], original); }
        else { clientReceipt(*reuse[index], original, CSystem::currentProcessPid()); }
    }
    for (uint32_t index = 0; index < 2; ++index)
    {
        NetTestProcess& business = launch("background-business-" + std::to_string(index), "NetGatewayTest1.0.exe",
            {"--facade-service-client=0"}, false);
        exited(business, 12000);
        finalLine(business, "CPP_SENDER_CLIENT_PASS");
        const NetSenderGatewayRuntime current = clientRuntime(gateway);
        if (current.m_managerBirth != original.m_managerBirth || current.m_guardBirth != original.m_guardBirth ||
            current.m_launch != original.m_launch)
        {
            throw std::runtime_error("Business exit changed the resident generation");
        }
    }
    std::puts("BACKGROUND ipc=verified parallelReuse=8 independentBusiness=2 PASS");
    NetTestProcess& endpoint = launch("background-recovery", "NetGatewayTest1.0.exe", {"--recovery-desktop=0"}, false);
    const uint32_t generation = number(waitLine(endpoint, "RECOVERY_ROUND count=1 ", 12000), "generation=");
    if (!gateway.terminateOwned(original.m_managerPid, executable, original.m_managerBirth))
    {
        throw std::runtime_error("Cannot inject first owned Manager crash");
    }
    NetTestProcess& backoff = launch("background-backoff", "NetGatewayTest1.0.exe", {"--client-launch-probe"}, false);
    exited(backoff, 12000);
    const std::string accepted = finalLine(backoff, "CLIENT_LAUNCH ");
    if (accepted.compare(0, std::strlen("CLIENT_LAUNCH result=0 "), "CLIENT_LAUNCH result=0 ") != 0)
    {
        throw std::runtime_error("SDK launch was not accepted during recovery");
    }
    const std::string ready = finalLine(backoff, "CLIENT_LAUNCH_READY ");
    waitLine(endpoint, "RECOVERY_CLOSED ", 7000, true);
    const uint32_t newerGeneration = number(waitLine(endpoint, "RECOVERY_ROUND count=2 ", 15000, true), "generation=");
    exited(endpoint, 5000);
    finalLine(endpoint, "RECOVERY_CLIENT_PASS desktop=1 ");
    const NetSenderGatewayRuntime next = clientRuntime(gateway, &original);
    if (newerGeneration <= generation || next.m_guardPid != original.m_guardPid ||
        next.m_guardBirth != original.m_guardBirth || number(ready, "pid=") != next.m_managerPid ||
        number64(ready, "birth=") != next.m_managerBirth || number64(ready, "launch=") != next.m_launch ||
        NetGatewayWindowsProbe::receiver() != next.m_managerPid)
    {
        throw std::runtime_error("Recovery identity, request generation or SDK selection mismatch");
    }
    if (!gateway.terminateOwned(next.m_managerPid, executable, next.m_managerBirth))
    {
        throw std::runtime_error("Cannot inject second owned Manager crash");
    }
    const uint32_t againPid = recovered(gateway, next);
    NetTestProcess& again = launch("background-business-again", "NetGatewayTest1.0.exe",
        {"--facade-service-client=0"}, false);
    exited(again, 12000);
    finalLine(again, "CPP_SENDER_CLIENT_PASS");
    std::puts("BACKGROUND crashes=2 recovered65537ByteRoundTrip=verified PASS");
    HWND window = windows.window(gateway, executable, againPid);
    if (NetGatewayWindowsProbe::message(window, againPid, WM_QUERYENDSESSION) != TRUE)
    {
        throw std::runtime_error("Manager rejected session end query");
    }
    NetGatewayWindowsProbe::message(window, againPid, WM_ENDSESSION, FALSE);
    const NetSenderGatewayRuntime canceled = clientRuntime(gateway);
    if (canceled.m_managerPid != againPid)
    {
        throw std::runtime_error("Canceled session end changed Manager");
    }
    HWND guardWindow = windows.window(gateway, guardExecutable, canceled.m_guardPid);
    if (NetGatewayWindowsProbe::message(guardWindow, canceled.m_guardPid, WM_QUERYENDSESSION) != TRUE)
    {
        throw std::runtime_error("Guard rejected session end query");
    }
    NetGatewayWindowsProbe::message(guardWindow, canceled.m_guardPid, WM_ENDSESSION, FALSE);
    if (clientRuntime(gateway).m_guardBirth != canceled.m_guardBirth)
    {
        throw std::runtime_error("Canceled session end changed Guard");
    }
    NetGatewayWindowsProbe::message(window, againPid, WM_ENDSESSION, TRUE);
    descendantsStopped(gateway, "NetClientManager1.1.exe", 7000);
    descendantsStopped(gateway, "NetClientManagerGuard1.1.exe", 7000);
    CSystem::Sleep(1200);
    descendantsStopped(gateway, "NetClientManager1.1.exe", 1);
    descendantsStopped(gateway, "NetClientManagerGuard1.1.exe", 1);
    deployments(port);
    startup();
    stop("background-client");
    stop("background-service");
    exited(businessService, 5000);
    stop("background-server");
    exited(gatewayServer, 5000);
    std::puts("BACKGROUND sessionEnd=verified deploymentLayouts=4 startup=verified PASS");
#else
    throw std::runtime_error("Background Windows fixture unavailable on this platform");
#endif
}

void NetGatewayProcessSuite::deployments(uint32_t port)
{
#ifdef _WIN32
    const std::string executable = m_binaries + "/NetClientManager1.1.exe";
    const std::string guardExecutable = m_binaries + "/NetClientManagerGuard1.1.exe";
    NetGatewayWindowsProbe windows;
    for (uint32_t layout = 0; layout < 4; ++layout)
    {
        // UTF8字节常量不受VS2013执行字符集影响，路径含中文和真实空格。
        const std::string root = m_output + "/deployment-" + std::to_string(layout) +
            "-\xe4\xb8\xad\xe6\x96\x87 \xe7\xa9\xba\xe6\xa0\xbc";
        const std::string base = layout == 0 ? root + "/Business" : root;
        const std::string targetDirectory = layout == 0 ? root + "/NetClientManager" : root;
        const std::string target = targetDirectory + "/NetClientManager1.1.exe";
        const std::string targetGuard = targetDirectory + "/NetClientManagerGuard1.1.exe";
        const std::string businessPath = base + "/Business.exe";
        if (!CSystem::createDirectoriesUtf8(base) ||
            !CopyFileW(CStringManager::Utf8ToUnicode(m_binaries + "/NetGatewayTest1.0.exe").c_str(),
                CStringManager::Utf8ToUnicode(businessPath).c_str(), TRUE))
        {
            throw std::runtime_error("Cannot prepare the fresh business deployment");
        }
        if (layout != 2)
        {
            if (!CSystem::createDirectoriesUtf8(targetDirectory) ||
                (layout != 3 && !CopyFileW(CStringManager::Utf8ToUnicode(executable).c_str(),
                    CStringManager::Utf8ToUnicode(target).c_str(), TRUE)) ||
                !CopyFileW(CStringManager::Utf8ToUnicode(guardExecutable).c_str(), CStringManager::Utf8ToUnicode(targetGuard).c_str(), TRUE))
            {
                throw std::runtime_error("Cannot prepare candidate gateway deployment");
            }
            if (layout == 0 && !ProcessSuiteWrite(base + "/NetClientManagerGuard1.1.exe", "invalid stale private image"))
            {
                throw std::runtime_error("Cannot prepare sibling-precedence negative fixture");
            }
        }
        NetTestProcess& business = launchPath("background-layout-" + std::to_string(layout), businessPath, { "--client-launch-probe" });
        if (layout == 3)
        {
            int32_t code = 0;
            if (business.wait(12000, code) != 1 || code != 1 || business.waitTree(5000) != 1 ||
                !ProcessSuiteMarker(business, "CLIENT_LAUNCH_READY ").empty())
            {
                throw std::runtime_error("Missing companion Manager must fail without a ready process");
            }
            continue;
        }
        exited(business, 12000);
        const std::string line = finalLine(business, "CLIENT_LAUNCH ");
        if (layout == 2)
        {
            if (line != "CLIENT_LAUNCH result=" + std::to_string(NI_NOT_FOUND) + " pid=0")
            {
                throw std::runtime_error("Missing deployment did not report NOT_FOUND without a PID");
            }
        }
        else
        {
            const std::string prefix = "CLIENT_LAUNCH result=0 pid=";
            if (line.compare(0, prefix.size(), prefix) != 0)
            {
                throw std::runtime_error("Valid Unicode deployment startup was not accepted");
            }
            const std::string ready = finalLine(business, "CLIENT_LAUNCH_READY ");
            const uint32_t pid = number(ready, "pid=");
            NetSenderGatewaySupervisor observer;
            NetSenderGatewayRuntime runtime = {};
            if (observer.open(false) != NI_OK || observer.query(runtime) != NI_OK ||
                runtime.m_managerPid != pid || runtime.m_managerBirth != number64(ready, "birth=") ||
                runtime.m_guardPid != number(ready, "guard=") ||
                runtime.m_guardBirth != number64(ready, "guardBirth=") ||
                runtime.m_launch != number64(ready, "launch=") || runtime.m_phase != 2 ||
                (runtime.m_flags & 4U) == 0 ||
                NetSenderGatewaySupervisor::alive(pid, runtime.m_managerBirth) != 1)
            {
                throw std::runtime_error("Selected deployment did not publish a complete current identity");
            }
            std::vector<uint32_t> guards;
            if (!business.ownedProcesses(targetGuard, guards) || guards.size() != 1)
            {
                throw std::runtime_error("Deployment did not start exactly one sibling guard");
            }
            windows.window(business, targetGuard, guards[0]);
            NetGatewayWindowsProbe::message(windows.window(business, target, pid), pid, WM_CLOSE);
            const uint64_t deadline = CSystem::monotonicMilliseconds() + 7 * 1000ULL;
            std::vector<uint32_t> remaining;
            do
            {
                if (!business.ownedProcesses(target, remaining) || !business.ownedProcesses(targetGuard, guards))
                {
                    throw std::runtime_error("Cannot observe deployment shutdown");
                }
                if (remaining.empty() && guards.empty()) { break; }
                CSystem::Sleep(10);
            } while (CSystem::monotonicMilliseconds() < deadline);
            if (!remaining.empty() || !guards.empty() || CSystem::monotonicMilliseconds() >= deadline) { throw std::runtime_error("Deployment stayed alive after close"); }
        }
    }
#else
    (void)port;
    throw std::runtime_error("Windows deployment fixture unavailable");
#endif
}

void NetGatewayProcessSuite::startup()
{
#ifdef _WIN32
    NetTestStartupEntry original(m_output + "/startup-original.bin");
    const std::string executable = m_binaries + "/NetClientManagerGuard1.1.exe";
    NetTestProcess& install = launch("background-install", "NetClientManagerGuard1.1.exe", { "--install-autostart" }, false);
    exited(install, 5000);
    const std::wstring input = CStringManager::Utf8ToUnicode(executable);
    const DWORD required = GetFullPathNameW(input.c_str(), 0, nullptr, nullptr);
    if (required == 0 || required > 32768) { throw std::runtime_error("Cannot resolve startup image"); }
    std::vector<wchar_t> full(required + 1);
    const DWORD count = GetFullPathNameW(input.c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr);
    if (count == 0 || count >= full.size() || !original.matches(L"\"" + std::wstring(full.data()) + L"\""))
    {
        throw std::runtime_error("Installed startup command does not exactly quote the gateway path");
    }
    for (uint32_t index = 0; index < 2; ++index)
    {
        NetTestProcess& remove = launch("background-uninstall-" + std::to_string(index), "NetClientManagerGuard1.1.exe",
            { "--uninstall-autostart" }, false);
        exited(remove, 5000);
        if (!original.absent()) { throw std::runtime_error("Uninstall left the startup value"); }
    }
    if (!original.restore()) { throw std::runtime_error("Cannot restore original startup state"); }
    // 仅在本批私有键下创建阻止父键删除的子键，确定性覆盖系统拒绝删除。
    const std::wstring keyName = NetGatewayProcessSystem::startupKey();
    const std::wstring childName = keyName + L"\\CleanupRefusal";
    HKEY child = nullptr;
    DWORD disposition = 0;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, childName.c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE,
        KEY_QUERY_VALUE, nullptr, &child, &disposition) != ERROR_SUCCESS || disposition != REG_CREATED_NEW_KEY)
    {
        if (child != nullptr) { RegCloseKey(child); }
        throw std::runtime_error("Cannot create owned registry cleanup refusal fixture");
    }
    const LONG childClosed = RegCloseKey(child);
    const bool refused = !original.cleanup();
    const LONG childRemoved = RegDeleteKeyW(HKEY_CURRENT_USER, childName.c_str());
    if (childClosed != ERROR_SUCCESS || childRemoved != ERROR_SUCCESS || !refused)
    {
        throw std::runtime_error("Registry cleanup must report deletion failure before retry");
    }
    if (!original.cleanup() || !original.cleanup())
    {
        throw std::runtime_error("Cannot clean isolated startup key after removing refusal");
    }
    HKEY remaining = nullptr;
    const LONG opened = RegOpenKeyExW(HKEY_CURRENT_USER, keyName.c_str(), 0, KEY_QUERY_VALUE, &remaining);
    if (remaining != nullptr) { RegCloseKey(remaining); }
    if (opened != ERROR_FILE_NOT_FOUND)
    {
        throw std::runtime_error("Isolated startup key remains after successful cleanup");
    }

#else
    throw std::runtime_error("Windows startup fixture unavailable");
#endif
}

void NetGatewayProcessSuite::luma(const std::string& serverExecutable, const std::string& testExecutable)
{
    NetTestProcess& selection = launchPath("luma-selection", testExecutable, {});
    exited(selection, 15000);
    if (finalLine(selection, "Gateway selection ") != "Gateway selection 9/9")
    {
        throw std::runtime_error("Luma gateway selection boundary checks incomplete");
    }
    NetTestProcess& gateway = launch("luma-gateway", "NetServerManager1.1.exe", { "--protocol=3", "--listen=127.0.0.1",
        "--advertise=127.0.0.1", "--port=0", "--seeds=127.0.0.1:1", "--identity-directory=" + m_output + "/luma-identity" }, true);
    const std::string ready = waitLine(gateway, "GATEWAY_READY ", 12000);
    const uint32_t port = number(ready, "port=");
    if (number(ready, "pid=") != gateway.pid() || port > 65535) { throw std::runtime_error("Luma fixture gateway identity mismatch"); }
    m_residents.push_back("luma-service");
    NetTestProcess& service = launchPath("luma-service", serverExecutable, { "--gateway-pid=" + std::to_string(gateway.pid()),
        "--stop-file=" + m_output + "/luma-service.stop", "--run-for-ms=60000" });
    const std::string registered = waitLine(service, "LUMA_SERVICE_READY ", 12000);
    if (number(registered, "pid=") != service.pid() || number(registered, "product=") != 101 ||
        number(registered, "endpoint=") == 0) { throw std::runtime_error("Luma business registration identity mismatch"); }
    NetTestProcess& desktop = client("luma-desktop", port);
    const NetSenderGatewayRuntime desktopRuntime = clientRuntime(desktop);
    NetTestProcess& probe = launchPath("luma-rpc", testExecutable, { "--gateway-pid=" + std::to_string(desktopRuntime.m_managerPid) });
    exited(probe, 15000);
    if (finalLine(probe, "Gateway selection ") != "Gateway selection 9/9" ||
        finalLine(probe, "PASS desktop IPC ") != "PASS desktop IPC -> gateway -> LumaPlayerServer: failures/cancel=3/3")
    {
        throw std::runtime_error("Luma RPC/cancellation actual terminal checks incomplete");
    }
    int32_t code = 0;
    if (gateway.poll(code) != 0 || service.poll(code) != 0 ||
        NetSenderGatewaySupervisor::alive(desktopRuntime.m_managerPid, desktopRuntime.m_managerBirth) != 1)
    {
        throw std::runtime_error("Luma fixture resident exited during business verification");
    }
    stop("luma-service");
    exited(service, 5000);
    if (finalLine(service, "LUMA_SERVICE_STOPPED") != "LUMA_SERVICE_STOPPED")
    {
        throw std::runtime_error("Luma service did not confirm orderly shutdown");
    }
    destroyClient(desktop, "luma-client-destroy");
    stop("luma-desktop");
    stop("luma-gateway");
    exited(gateway, 5000);
}

int NetGatewayProcessSuite::run(int argc, char** argv)
{
    std::vector<std::string> arguments;
    if (!CSystem::commandArguments(argc, argv, arguments) || arguments.empty())
    {
        return 2;
    }
    if (arguments.size() == 1 && arguments[0] == "--process-fixture=parser")
    {
        try
        {
            if (number("READY port=65535 pid=17", "port=") != 65535 ||
                number("READY pid=4294967295", "pid=") != UINT32_MAX)
            {
                return 1;
            }
            const char* invalid[] = { "READY", "pid=", "pid=0", "pid=-1", "pid=+1", "pid=12x",
                "pid=4294967296", "pid=999999999999999", "pid=1 pid=2", "prefixpid=1", "pid= 1" };
            for (size_t index = 0; index < sizeof(invalid) / sizeof(invalid[0]); ++index)
            {
                bool rejected = false;
                try
                {
                    number(invalid[index], "pid=");
                }
                catch (const std::runtime_error&)
                {
                    rejected = true;
                }
                if (!rejected)
                {
                    return 1;
                }
            }
            std::puts("PROCESS_FIXTURE_PARSER checks=13 PASS");
            return 0;
        }
        catch (...)
        {
            return 1;
        }
    }
    const bool isStartup = arguments[0] == "--process-fixture=startup";
    const bool isSingleton = arguments[0] == "--process-fixture=singleton";
    const bool isBackground = arguments[0] == "--process-fixture=background";
    const bool isLuma = arguments[0] == "--process-fixture=luma";
    if (arguments[0] != "--process-fixture=replacement" && !isSingleton && !isBackground && !isLuma && !isStartup)
    {
        return 2;
    }
    std::string binaries;
    std::string output;
    std::string lumaServer;
    std::string lumaTest;
    for (size_t index = 1; index < arguments.size(); ++index)
    {
        const std::string& argument = arguments[index];
        if (argument.compare(0, 6, "--bin=") == 0 && binaries.empty() && argument.size() > 6)
        {
            binaries = argument.substr(6);
        }
        else if (argument.compare(0, 9, "--output=") == 0 && output.empty() && argument.size() > 9)
        {
            output = argument.substr(9);
        }
        else if (isLuma && argument.compare(0, 14, "--luma-server=") == 0 && lumaServer.empty() && argument.size() > 14)
        {
            lumaServer = CSystem::canonicalPathUtf8(argument.substr(14), true, true);
            if (lumaServer.empty()) { return 2; }
        }
        else if (isLuma && argument.compare(0, 19, "--luma-server-test=") == 0 && lumaTest.empty() && argument.size() > 19)
        {
            lumaTest = CSystem::canonicalPathUtf8(argument.substr(19), true, true);
            if (lumaTest.empty()) { return 2; }
        }
        else
        {
            return 2;
        }
    }
#ifdef _WIN32
    if (binaries.empty() || output.empty() || (isLuma && (lumaServer.empty() || lumaTest.empty())))
    {
        std::fputs("Fixture requires isolated candidates and a fresh output directory\n", stderr);
        return 2;
    }
    output = CSystem::canonicalPathUtf8(output, false, true);
    binaries = CSystem::canonicalPathUtf8(binaries, true, true);
    if (output.empty() || binaries.empty() || !CreateDirectoryW(CStringManager::Utf8ToUnicode(output).c_str(), nullptr))
    {
        return 2;
    }
    std::string state = "FAIL";
    try
    {
        ProcessSuiteScope scope(output);
        NetGatewayProcessSuite fixture(binaries, output);
        fixture.verifyHosts();
        if (isStartup) { fixture.startup(); }
        else if (isSingleton) { fixture.singleton(); }
        else if (isBackground) { fixture.background(); }
        else if (isLuma) { fixture.luma(lumaServer, lumaTest); }
        else { fixture.replacement(); }
        if (!fixture.finish(5000)) { throw std::runtime_error("Owned process tree did not finish before its deadline"); }
        if (!scope.cleanup()) { throw std::runtime_error("Owned fixture lease cleanup failed"); }
        state = "PASS";
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "Gateway process fixture failed: %s\n", error.what());
    }
    catch (...)
    {
        std::fputs("Gateway process fixture failed with an unexpected exception\n", stderr);
    }
    const std::string suite = isStartup ? "startup" : isSingleton ? "singleton" : isBackground ? "background" : isLuma ? "luma" : "replacement";
    if (!ProcessSuiteWrite(output + "/result.csv", "suite,state\n" + suite + "," + state + "\n"))
    {
        return 3;
    }
    std::printf("Gateway %s %s\n", suite.c_str(), state.c_str());
    return state == "PASS" ? 0 : 1;
#else
    (void)binaries;
    (void)output;
    std::fputs("Production Windows lifecycle fixture: NOT_RUN on this platform\n", stderr);
    return 2;
#endif
}