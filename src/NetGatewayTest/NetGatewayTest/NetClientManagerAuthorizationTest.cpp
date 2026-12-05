#include "NetClientManagerAuthorizationTest.h"
#include "NetGatewayProcessSystem.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <memory>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

/** 设置或恢复当前隔离子进程的测试环境，尚未创建网络线程
@param [in] name,value 变量名及原始值，空值表示撤销
@return 实际环境操作成功
*/
static bool ManagerUnitEnvironment(const char* name, const std::string& value)
{
#ifdef _WIN32
    return _putenv_s(name, value.c_str()) == 0;
#else
    return (value.empty() ? unsetenv(name) : setenv(name, value.c_str(), 1)) == 0;
#endif
}

/** 仅创建全新用例根，不能接管既有目录
@param [in] path 绝对路径
@return 实际创建成功
*/
static bool ManagerUnitDirectory(const std::string& path)
{
#ifdef _WIN32
    return CreateDirectoryW(CStringManager::Utf8ToUnicode(path).c_str(), nullptr) != FALSE;
#else
    return mkdir(path.c_str(), 0700) == 0;
#endif
}

/** 删除已归还全部自有文件的单层空目录，不递归删除外部路径
@param [in] path 本用例创建的绝对目录
@return 目录不存在或删除成功
*/
static bool ManagerUnitRemoveDirectory(const std::string& path)
{
#ifdef _WIN32
    if (RemoveDirectoryW(CStringManager::Utf8ToUnicode(path).c_str()) != FALSE)
    {
        return true;
    }
    return GetLastError() == ERROR_PATH_NOT_FOUND || GetLastError() == ERROR_FILE_NOT_FOUND;
#else
    return rmdir(path.c_str()) == 0 || errno == ENOENT;
#endif
}

/** 抛出可记录测试错误，不使进程主动崩溃
@param [in] condition,message 独立预期和诊断
*/
static void ManagerUnitRequire(bool condition, const char* message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

bool NetClientManagerAuthorizationTest::waitChild(const std::vector<uint64_t>& gate, NetTestProcess& process)
{
    const uint64_t begin = CSystem::monotonicMilliseconds();
    while (CSystem::monotonicMilliseconds() - begin < 10000)
    {
        uint64_t ready = 0;
        int32_t code = -1;
        if (!CSystem::readSharedAtomicFile(gate, 0, ready) || process.poll(code) != 0)
        {
            return false;
        }
        if (ready == 1)
        {
            return true;
        }
        CSystem::Sleep(1);
    }
    return false;
}

bool NetClientManagerAuthorizationTest::awaitGrant(const std::string& path, uint32_t guardPid)
{
    std::vector<uint64_t> gate;
    if (!CSystem::openSharedAtomicFile(path, 2, gate))
    {
        return false;
    }
    uint64_t expected = 0;
    bool valid = CSystem::compareExchangeSharedAtomicFile(gate, 0, expected, 1) == 1;
    const uint64_t begin = CSystem::monotonicMilliseconds();
    uint64_t allowed = 0;
    while (valid && allowed == 0 && CSystem::monotonicMilliseconds() - begin < 10000)
    {
        uint64_t identity = 0;
        valid = CSystem::processIdentity(guardPid, identity) &&
            CSystem::readSharedAtomicFile(gate, 1, allowed);
        if (allowed == 0)
        {
            CSystem::Sleep(1);
        }
    }
    return CSystem::closeSharedAtomicFile(gate) && valid && allowed == 1 && ownsGrant(false);
}

bool NetClientManagerAuthorizationTest::ownsGrant(bool started)
{
    NetSenderGatewaySupervisor observer;
    NetSenderGatewayRuntime runtime = {};
    uint64_t birth = 0;
    return CSystem::processIdentity(CSystem::currentProcessPid(), birth) &&
        observer.open(false) == NI_OK && observer.query(runtime) == NI_OK &&
        runtime.m_managerPid == CSystem::currentProcessPid() && runtime.m_managerBirth == birth &&
        runtime.m_guardPid != 0 && runtime.m_guardBirth != 0 && runtime.m_launch != 0 &&
        runtime.m_phase == (started ? 2U : 1U) && (runtime.m_flags & 2U) != 0 &&
        ((runtime.m_flags & 4U) != 0) == started && (runtime.m_flags & 8U) == 0 &&
        NetSenderGatewaySupervisor::alive(runtime.m_guardPid, runtime.m_guardBirth) == 1;
}

int NetClientManagerAuthorizationTest::run(const std::string& root)
{
    const std::string canonical = CSystem::canonicalPathUtf8(root, false, true);
    if (canonical.empty() || !ManagerUnitDirectory(canonical))
    {
        return 1;
    }
    const std::string previousScope = CSystem::GetEnvironment("NET_GATEWAY_TEST_SCOPE");
    const std::string previousRoot = CSystem::GetEnvironment("NET_GATEWAY_TEST_CONTROL_ROOT");
    const std::string token = CSystem::uuid(0);
    bool valid = !token.empty() && ManagerUnitEnvironment("NET_GATEWAY_TEST_SCOPE", token) &&
        ManagerUnitEnvironment("NET_GATEWAY_TEST_CONTROL_ROOT", canonical);
    bool exited = true;
    {
        NetSenderGatewaySupervisor guard;
        NetSenderGatewayRuntime runtime = {};
        std::vector<std::unique_ptr<NetTestProcess>> children;
        std::vector<uint64_t> gate;
        try
        {
            uint64_t birth = 0, ticket = 0;
            const uint32_t self = CSystem::currentProcessPid();
            ManagerUnitRequire(valid && CSystem::processIdentity(self, birth) &&
                guard.open() == NI_OK && guard.query(runtime) == NI_OK &&
                guard.bind(self, birth, "manager-unit", false, runtime.m_epoch, runtime.m_revision, ticket) == NI_OK &&
                guard.claim(false, runtime.m_epoch) == NI_OK && guard.query(runtime) == NI_OK,
                "manager unit claim actual Guard");
            const char* groups[] = {"warm", "cycles", "faults"};
            for (uint32_t group = 0; group < 3; ++group)
            {
                if (group != 0)
                {
                    ManagerUnitRequire(guard.restart(runtime.m_launch) == NI_OK &&
                        guard.query(runtime) == NI_OK, "manager unit new launch after actual exit");
                }
                const std::string path = CSystem::joinPath(canonical, std::string(groups[group]) + ".gate");
                const std::string log = CSystem::joinPath(canonical, std::string(groups[group]) + ".log");
                ManagerUnitRequire(CSystem::openSharedAtomicFile(path, 2, gate), "manager unit create child gate");
                const std::vector<std::string> arguments = {
                    "--manager-unit-child", groups[group], path,
                    "--protocol=3", "--address=127.0.0.1", "--port=9", "--seeds=127.0.0.1:9",
                    "--run-for-ms=40", "--cache-file=" + CSystem::joinPath(canonical, "cache.dat"),
                    "--guard-pid=" + std::to_string(self), "--guard-birth=" + std::to_string(birth),
                    "--launch=" + std::to_string(runtime.m_launch)};
                children.push_back(std::unique_ptr<NetTestProcess>(new NetTestProcess));
                NetTestProcess& child = *children.back();
                ManagerUnitRequire(child.start(CSystem::currentExecutablePathUtf8(), arguments, log),
                    "manager unit actual child start");
                uint64_t childBirth = 0, expected = 0;
                ManagerUnitRequire(waitChild(gate, child) && CSystem::processIdentity(child.pid(), childBirth) &&
                    guard.grant(child.pid(), childBirth, runtime.m_launch) == NI_OK &&
                    CSystem::compareExchangeSharedAtomicFile(gate, 1, expected, 1) == 1,
                    "manager unit actual child grant");
                int32_t code = -1;
                const int32_t waited = child.wait(45000, code);
                std::string output;
                const bool read = child.output(output);
                if (!output.empty())
                {
                    std::fputs(output.c_str(), stdout);
                }
                ManagerUnitRequire(waited == 1 && code == 0 && child.waitTree(1000) == 1 && read,
                    "manager unit group result or process cleanup");
                ManagerUnitRequire(output.find("invalid client gateway configuration; use --help") != std::string::npos &&
                    output.find("Missing or invalid Guard launch identity") == std::string::npos,
                    "manager unit invalid configuration reached current parser");
                ManagerUnitRequire(guard.query(runtime) == NI_OK &&
                    runtime.m_managerPid == child.pid() && runtime.m_managerBirth == childBirth &&
                    runtime.m_phase == 2 && (runtime.m_flags & 4U) != 0 && (runtime.m_flags & 8U) == 0,
                    "manager unit stopped child retained correct completed generation");
                std::printf("MANAGER_UNIT_GROUP name=%s pid=%u birth=%llu launch=%llu PASS\n",
                    groups[group], child.pid(), static_cast<unsigned long long>(childBirth),
                    static_cast<unsigned long long>(runtime.m_launch));
                ManagerUnitRequire(CSystem::closeSharedAtomicFile(gate), "manager unit close gate");
            }
        }
        catch (const std::exception& error)
        {
            valid = false;
            std::fprintf(stderr, "MANAGER_UNIT_FAILED authorization fixture: %s\n", error.what());
        }
        for (const auto& child : children)
        {
            exited = child->terminateTree() && exited;
        }
        valid = CSystem::closeSharedAtomicFile(gate) && valid;
        if (guard.open(false) == NI_OK)
        {
            valid = guard.destroy() == NI_OK && valid;
            if (exited)
            {
                valid = guard.finished() == NI_OK && guard.query(runtime) == NI_OK &&
                    runtime.m_phase == 0 && runtime.m_guardPid == 0 && runtime.m_managerPid == 0 && valid;
            }
        }
    }
    valid = ManagerUnitEnvironment("NET_GATEWAY_TEST_SCOPE", previousScope) && valid;
    valid = ManagerUnitEnvironment("NET_GATEWAY_TEST_CONTROL_ROOT", previousRoot) && valid;
    if (exited)
    {
        // 目录在本进程独占创建，全部子树和映射已结束后才删除自产文件。
        const std::string prefix = canonical + "/";
        for (const std::string& file : CSystem::findFilePath(canonical, 3))
        {
            const std::string full = CSystem::canonicalPathUtf8(file, true, true);
            if (full.compare(0, prefix.size(), prefix) != 0)
            {
                valid = false;
                continue;
            }
            valid = CSystem::deleteFile(CStringManager::Utf8ToUnicode(full)) && valid;
        }
        std::string boot;
        valid = CSystem::systemBootIdentity(boot) && valid;
        const std::string vendor = CSystem::joinPath(canonical, "xueyelingshuang");
        const std::string role = CSystem::joinPath(vendor, "NetClientManager");
        for (const std::string& directory : {CSystem::joinPath(role, boot), role, vendor, canonical})
        {
            valid = ManagerUnitRemoveDirectory(directory) && valid;
        }
    }
    return valid && exited ? 0 : 1;
}