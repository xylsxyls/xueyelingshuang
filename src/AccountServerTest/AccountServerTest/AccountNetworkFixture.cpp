#include "AccountTestPlatform.h"
#include "AccountNetworkFixture.h"
#include "Config.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "../../AccountServer/AccountServer/AccountCrypto.h"
#include <cstdio>
#include <sstream>
#include <set>
#include <algorithm>
#ifdef _WIN32
#include <windows.h>
#else
#include <cstdlib>
#endif

AccountFixtureProcess::AccountFixtureProcess() :
m_pid(0), m_monitor(0)
{
}

AccountNetworkFixture::AccountNetworkFixture(const std::string& database, const std::string& instance) :
m_scope(CSystem::uuid(0)), m_database(database), m_directory(database + ".network" + (instance.empty() ? "" : "-" + instance)), m_port(0), m_gatewayPid(0),
m_clientPid(0), m_accountIndex(0), m_accountRestarts(0)
{
    if (instance.size() > 32 || instance.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != std::string::npos)
    {
        fail("invalid isolated fixture instance name");
    }
}

AccountNetworkFixture::~AccountNetworkFixture()
{
    stop();
}

void AccountNetworkFixture::fail(const std::string& message)
{
    if (m_error.empty())
    {
        m_error = message;
    }
}

bool AccountNetworkFixture::write(const std::string& path, const std::string& text)
{
    intptr_t file = CSystem::openFileHandle(path.c_str(), 2);
    if (file == -1)
    {
        return false;
    }
    const bool written = CSystem::writeFileHandle(file, 0, reinterpret_cast<const uint8_t*>(text.data()),
        static_cast<uint32_t>(text.size())) && CSystem::flushFileHandle(file);
    return CSystem::closeFileHandle(&file) && written;
}

bool AccountNetworkFixture::launch(const std::string& executable, const std::vector<std::string>& arguments,
    const std::string& name, const std::string& ready, size_t& index)
{
    if (!activateScope()) { return false; }
    AccountFixtureProcess process;
    process.m_executable = executable;
    process.m_log = m_directory + "/" + name + ".log";
    process.m_stop = m_directory + "/" + name + ".stop";
    std::vector<std::string> args = arguments;
    args.push_back("--stop-file=" + process.m_stop);
    const uint32_t runForMs = (std::max)(1800000u, (std::max)(g_config.m_durationMs, g_config.m_stageMs * 4) + 120000);
    args.push_back("--run-for-ms=" + CStringManager::Format("%u", runForMs));
    const uint32_t result = AccountTestPlatform::startCapturedProcess(executable, args, process.m_log,
        process.m_pid, process.m_monitor);
    if (result != 0)
    {
        fail("cannot create owned process " + name + ": system=" + CStringManager::Format("%u", result));
        return false;
    }
    index = m_processes.size();
    m_processes.push_back(process);
    std::vector<uint8_t> executableBytes;
    if (!CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(executable), 67108864, executableBytes) ||
        !write(m_directory + "/" + name + ".identity.txt", "pid=" + CStringManager::Format("%u", process.m_pid) +
            "\nexecutable=" + executable + "\nsha256=" + AccountCrypto::digest(std::string(executableBytes.begin(), executableBytes.end())) + "\n"))
    { fail("cannot persist actual owned process identity"); return false; }
    const uint64_t deadline = AccountNetworkClient::now() + 20000;
    while (AccountNetworkClient::now() < deadline)
    {
        int32_t code = 0;
        if (CSystem::pollProcessMonitor(process.m_monitor, code) != 0)
        {
            fail("owned process exited before ready: " + name + " code=" + CStringManager::Format("%d", code));
            return false;
        }
        std::vector<uint8_t> bytes;
        if (CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(process.m_log), 1048576, bytes))
        {
            const std::string text(bytes.begin(), bytes.end());
            const size_t position = text.find(ready);
            if (position != std::string::npos)
            {
                if (name == "gateway")
                {
                    unsigned int port = 0;
                    unsigned int pid = 0;
                    if (std::sscanf(text.c_str() + position, "GATEWAY_READY port=%u pid=%u", &port, &pid) != 2 ||
                        port == 0 || port > 65535 || pid != process.m_pid)
                    {
                        fail("gateway ready identity/port mismatch");
                        return false;
                    }
                    m_port = port;
                    m_gatewayPid = pid;
                }
                if (name == "client-gateway")
                {
                    unsigned int manager = 0;
                    if (std::sscanf(text.c_str() + position, "CLIENT_STACK_STARTED pid=%u", &manager) != 1 || manager == 0 || manager > INT32_MAX)
                    { fail("invalid owned client stack manager identity"); return false; }
                    m_clientPid = manager;
                }
                return true;
            }
        }
        CSystem::sleepPrecise(2);
    }
    fail("owned process ready deadline: " + name);
    return false;
}

bool AccountNetworkFixture::start(const std::vector<uint32_t>& products, bool desktop)
{
    if (!m_error.empty() || !m_processes.empty() || products.empty() || !CSystem::createDirectoriesUtf8(m_directory))
    {
        fail("invalid or reused network fixture directory");
        return false;
    }
    if (!verify(g_config.m_gateway, "Server") || !verify(g_config.m_accountServer, "Account")) { return false; }
    size_t index = 0;
    if (!launch(g_config.m_gateway, {"--protocol=3", "--listen=127.0.0.1", "--advertise=127.0.0.1", "--port=0",
        "--identity-directory=" + m_directory + "/identity", "--seeds=127.0.0.1:1"}, "gateway", "GATEWAY_READY port=", index))
    {
        return false;
    }
    const std::string gatewayPid = CStringManager::Format("%u", m_gatewayPid);
    if (!launch(g_config.m_accountServer, {"--protocol=3", "--database=" + m_database, "--workers=4",
        "--gateway-pid=" + gatewayPid}, "account", "ACCOUNT_READY endpoint=", m_accountIndex))
    {
        return false;
    }
    const char* ready[] = {"COOK_GATEWAY_READY endpoint=", "LUMA_SERVICE_READY endpoint=",
        "SPLITVIEWER_SERVICE_READY endpoint=", "PDF_SERVICE_READY endpoint="};
    std::set<uint32_t> seen;
    for (uint32_t product : products)
    {
        if (product < 100 || product > 103 || !seen.insert(product).second || g_config.m_services[product - 100].empty())
        {
            fail("missing or duplicated real product fixture");
            return false;
        }
        std::vector<std::string> args = {"--gateway-pid=" + gatewayPid};
        if (g_config.m_services[product - 100] == g_config.m_testExecutable)
        {
            args.insert(args.begin(), "--account-test-relay=" + CStringManager::Format("%u", product));
            if (!launch(g_config.m_testExecutable, args, "product-" + CStringManager::Format("%u", product),
                "ACCOUNT_RELAY_READY endpoint=", index)) { return false; }
            continue;
        }
        if (!verify(g_config.m_services[product - 100], "Product")) { return false; }
        if (product == 100)
        {
            args.push_back("--gateway");
        }
        if (!launch(g_config.m_services[product - 100], args, "product-" + CStringManager::Format("%u", product),
            ready[product - 100], index))
        {
            return false;
        }
    }
    if (desktop)
    {
        if (!verify(g_config.m_clientGateway, "Test")) { return false; }
        if (!launch(g_config.m_clientGateway, {"--client-stack-host", "--protocol=3", "--address=127.0.0.1",
            "--port=" + CStringManager::Format("%u", m_port), "--seeds=127.0.0.1:" + CStringManager::Format("%u", m_port),
            "--cache-file=" + m_directory + "/client.cache"}, "client-gateway", "CLIENT_STACK_STARTED", index))
        {
            return false;
        }
        // 实际Manager由已验证宿主拥有，PID从其就绪消息取得。
    }
    return true;
}

bool AccountNetworkFixture::connect(AccountNetworkClient& client, uint32_t product, uint8_t device, uint32_t platform)
{
    if (!activateScope()) { return false; }
    if (!client.connect(product, m_port, m_clientPid, device, platform))
    {
        fail(client.error());
        return false;
    }
    const uint64_t deadline = AccountNetworkClient::now() + 15000;
    while (AccountNetworkClient::now() < deadline && healthy())
    {
        if (!client.pump())
        {
            fail(client.error());
            return false;
        }
        if (client.ready())
        {
            break;
        }
        CSystem::sleepPrecise(1);
    }
    if (!client.ready()) { fail("real client ready deadline"); return false; }
    // 握手ready与公共服务到内部账号服务的路由就绪是两个事实。
    // 只读渠道探针验证完整链路，明确不可用时可重试；绝不试发或重放注册等写请求。
    while (AccountNetworkClient::now() < deadline)
    {
        const auto probe = client.request(ACCOUNT_QUERY_CHANNELS, {}, 2000);
        if (!wait({&client}, probe, 3000)) { return false; }
        if (probe->m_transport == NI_RPC_SUCCESS && probe->m_result == ACCOUNT_OK) { return true; }
        if (probe->m_transport != NI_RPC_UNAVAILABLE && probe->m_transport != NI_RPC_BUSY && probe->m_transport != NI_RPC_TIMEOUT)
        { fail("public product/account readiness probe failed"); return false; }
        CSystem::sleepPrecise(10);
    }
    fail("public product/account readiness deadline");
    return false;
}

bool AccountNetworkFixture::wait(const std::vector<AccountNetworkClient*>& clients,
    const std::shared_ptr<AccountNetworkRequest>& request, uint32_t timeoutMs)
{
    const uint64_t deadline = AccountNetworkClient::now() + timeoutMs;
    while (!request->m_done && AccountNetworkClient::now() < deadline)
    {
        for (AccountNetworkClient* client : clients)
        {
            if (!client->pump())
            {
                fail(client->error());
                return false;
            }
        }
        if (!healthy())
        {
            return false;
        }
        if (!request->m_done)
        {
            CSystem::sleepPrecise(1);
        }
    }
    if (!request->m_done)
    {
        fail("real request missing terminal before observer deadline");
        return false;
    }
    return m_error.empty();
}

bool AccountNetworkFixture::healthy()
{
    for (const AccountFixtureProcess& process : m_processes)
    {
        if (process.m_monitor == 0)
        {
            continue;
        }
        int32_t code = 0;
        const int32_t state = CSystem::pollProcessMonitor(process.m_monitor, code);
        if (state != 0)
        {
            fail("owned process stopped unexpectedly: " + process.m_executable + " code=" + CStringManager::Format("%d", code));
            return false;
        }
    }
    return m_error.empty();
}

bool AccountNetworkFixture::stopOne(AccountFixtureProcess& process)
{
    if (process.m_monitor == 0)
    {
        return true;
    }
    if (!CSystem::plainFileUtf8(process.m_stop) && !write(process.m_stop, "stop"))
    {
        fail("cannot publish owned process stop request");
    }
    const uint64_t deadline = AccountNetworkClient::now() + 12000;
    int32_t code = 0;
    int32_t state = 0;
    while ((state = CSystem::pollProcessMonitor(process.m_monitor, code)) == 0 && AccountNetworkClient::now() < deadline)
    {
        CSystem::sleepPrecise(2);
    }
    if (state != 1 || code != 0)
    {
        fail("owned process failed to stop: " + process.m_executable + " code=" + CStringManager::Format("%d", code));
        if (state == 0)
        {
            // PID来自仍持有的本用例监视句柄；超时即失败，必要回收只针对所创建进程
            CSystem::killProcess(static_cast<int32_t>(process.m_pid));
            const uint64_t killedDeadline = AccountNetworkClient::now() + 3000;
            while (CSystem::pollProcessMonitor(process.m_monitor, code) == 0 && AccountNetworkClient::now() < killedDeadline)
            { CSystem::sleepPrecise(2); }
        }
    }
    CSystem::closeProcessMonitor(process.m_monitor);
    return state == 1 && code == 0;
}

bool AccountNetworkFixture::stop()
{
    bool result = true;
    for (auto process = m_processes.rbegin(); process != m_processes.rend(); ++process)
    {
        result = stopOne(*process) && result;
    }
    return result && m_error.empty();
}

bool AccountNetworkFixture::restartAccount()
{
    if (m_accountIndex >= m_processes.size() || !stopOne(m_processes[m_accountIndex]))
    {
        return false;
    }
    ++m_accountRestarts;
    return launch(g_config.m_accountServer, {"--protocol=3", "--database=" + m_database, "--workers=4",
        "--gateway-pid=" + CStringManager::Format("%u", m_gatewayPid)},
        "account-restart-" + CStringManager::Format("%u", m_accountRestarts), "ACCOUNT_READY endpoint=", m_accountIndex);
}

bool AccountNetworkFixture::resources(uint64_t& privateBytes, uint64_t& workingSet, uint64_t& cpuTime100ns,
    uint32_t& handles, uint32_t& threads)
{
    return m_accountIndex < m_processes.size() && AccountTestPlatform::queryProcessResources(m_processes[m_accountIndex].m_monitor,
        privateBytes, workingSet, cpuTime100ns, handles, threads);
}

const std::string& AccountNetworkFixture::directory() const
{
    return m_directory;
}

const std::string& AccountNetworkFixture::error() const
{
    return m_error;
}

bool AccountNetworkFixture::verify(const std::string& executable, const std::string& role)
{
    if (!activateScope()) { return false; }
    const std::string log = m_directory + "/verify-" + role + "-" + CSystem::uuid(0) + ".log";
    uint32_t pid = 0;
    uint64_t monitor = 0;
    if (AccountTestPlatform::startCapturedProcess(executable, {"--fixture-selfcheck"}, log, pid, monitor) != 0)
    { fail("cannot start isolated fixture selfcheck: " + role); return false; }
    int32_t code = 0;
    int32_t state = 0;
    const uint64_t deadline = AccountNetworkClient::now() + 5000;
    while ((state = CSystem::pollProcessMonitor(monitor, code)) == 0 && AccountNetworkClient::now() < deadline)
    { CSystem::sleepPrecise(1); }
    if (state == 0)
    {
        CSystem::killProcess(static_cast<int32_t>(pid));
        const uint64_t cleanup = AccountNetworkClient::now() + 3000;
        while (CSystem::pollProcessMonitor(monitor, code) == 0 && AccountNetworkClient::now() < cleanup) { CSystem::sleepPrecise(1); }
    }
    CSystem::closeProcessMonitor(monitor);
    std::vector<uint8_t> bytes;
    if (state != 1 || code != 0 || !CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(log), 4096, bytes) ||
        std::string(bytes.begin(), bytes.end()).find("NET_GATEWAY_ISOLATED_FIXTURE " + role) == std::string::npos)
    { fail("requires matching isolated gateway 1.2 fixture: " + role); return false; }
    return true;
}

bool AccountNetworkFixture::activateScope()
{
    const std::string control = g_config.m_reportDirectory + "/control-" + m_scope;
    if (m_scope.size() != 32 || m_scope.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos ||
        !CSystem::createDirectoriesUtf8(control)) { fail("invalid gateway group scope"); return false; }
#ifdef _WIN32
    const bool bound = _putenv_s("NET_GATEWAY_TEST_SCOPE", m_scope.c_str()) == 0 &&
        _putenv_s("NET_GATEWAY_TEST_CONTROL_ROOT", control.c_str()) == 0;
#else
    const bool bound = setenv("NET_GATEWAY_TEST_SCOPE", m_scope.c_str(), 1) == 0 &&
        setenv("NET_GATEWAY_TEST_CONTROL_ROOT", control.c_str(), 1) == 0;
#endif
    if (!bound) { fail("cannot bind gateway group scope"); }
    return bound;
}