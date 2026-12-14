#include "NetSenderMacro.h"
#include "NetSenderGatewayLaunch.h"
#include "NetSenderGatewaySupervisor.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#ifdef _WIN32
#include <windows.h>
#endif

std::string NetSenderGatewayLaunch::find(const std::string& businessExecutable)
{
    const std::string base = CSystem::parentDirectoryUtf8(businessExecutable);
    if (base.empty()) { return ""; }
#ifdef _WIN32
    const char* names[] = { "NetClientManagerGuard1.2.exe" };
#elif defined(__linux__) && defined(__aarch64__)
    const char* names[] = { "NetClientManagerGuard1.2_arm64", "NetClientManagerGuard1.2" };
#else
    const char* names[] = { "NetClientManagerGuard1.2" };
#endif
    const std::string directories[] = { base + "../NetClientManager/", base };
    for (const char* name : names)
    {
        for (const auto& directory : directories)
        {
            const std::string path = directory + name;
            if (CSystem::fileExists(CStringManager::Utf8ToUnicode(path))) { return path; }
        }
    }
    return "";
}

int32_t NetSenderGatewayLaunch::ready(uint32_t& pid)
try
{
    pid = 0;
    NetSenderGatewaySupervisor control;
    const int32_t opened = control.open(false);
    if (opened != NI_OK)
    {
        return opened;
    }
    NetSenderGatewayRuntime runtime = {};
    const int32_t queried = control.query(runtime);
    if (queried != NI_OK)
    {
        return queried;
    }
    if (runtime.m_phase != 2 || (runtime.m_flags & 4) == 0 ||
        NetSenderGatewaySupervisor::alive(runtime.m_guardPid, runtime.m_guardBirth) != 1 ||
        NetSenderGatewaySupervisor::alive(runtime.m_managerPid, runtime.m_managerBirth) != 1)
    {
        return NI_NOT_FOUND;
    }
    pid = runtime.m_managerPid;
    return NI_OK;
}
catch (...)
{
    pid = 0;
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewayLaunch::ensure(uint32_t& pid)
{
    return start(true, false, pid);
}

int32_t NetSenderGatewayLaunch::acquire(std::shared_ptr<NetSenderGatewayPermit>& permit)
{
    uint32_t ignored = 0;
    return start(true, false, ignored, &permit);
}

int32_t NetSenderGatewayLaunch::start(bool automatic, bool replace, uint32_t& pid,
    std::shared_ptr<NetSenderGatewayPermit>* permit)
try
{
    pid = 0;
    // 仅生命周期入口推进，不在逐包发送中回收进程。
    advance();
    std::shared_ptr<NetSenderGatewayPermit> candidate(new NetSenderGatewayPermit);
    candidate->m_pid = CSystem::currentProcessPid();
    if (candidate->m_pid == 0 || !CSystem::processIdentity(candidate->m_pid, candidate->m_birth) ||
        candidate->m_birth == 0)
    {
        return NI_INVALID_STATE;
    }
    NetSenderGatewaySupervisor& control = candidate->m_control;
    int32_t result = control.open();
    if (result != NI_OK) { return result; }
    result = control.reconcile();
    if (result != NI_OK) { return result; }
    NetSenderGatewayRuntime runtime = {};
    result = control.query(runtime);
    if (result != NI_OK) { return result; }
    candidate->m_epoch = runtime.m_epoch;
    const uint64_t revision = runtime.m_revision;
    const std::string request = automatic ? std::string("automatic") : CSystem::uuid(0);
    if (request.empty()) { return NI_INVALID_STATE; }
    result = control.prepareStart(candidate->m_pid, candidate->m_birth, request.c_str(), automatic,
        candidate->m_epoch, revision, replace, candidate->m_ticket, runtime);
    if (result == NI_OK)
    {
        pid = runtime.m_phase == 2 && (runtime.m_flags & 4) != 0 ? runtime.m_managerPid : runtime.m_guardPid;
        if (permit) { permit->swap(candidate); }
        return NI_OK;
    }
    if (result != NI_READY) { return result; }
    if (!replace)
    {
        for (const std::shared_ptr<NetSenderGatewayPendingProcess>& pending : m_processes)
        {
            if (!pending->m_replace && pending->m_ticket != 0 && pending->m_epoch == candidate->m_epoch && pending->m_result == NI_READY)
            {
                result = control.queryBound(candidate->m_pid, candidate->m_birth, candidate->m_epoch,
                    pending->m_ticket, runtime);
                if (result == NI_CANCELLED) { continue; }
                if (result != NI_OK) { return result; }
                result = control.bind(candidate->m_pid, candidate->m_birth, request.c_str(), automatic,
                    candidate->m_epoch, revision, candidate->m_ticket);
                if (result != NI_OK) { return result; }
                candidate->m_process = pending;
                if (permit) { permit->swap(candidate); }
                return NI_OK;
            }
        }
    }
    const std::string executable = find(CSystem::currentExecutablePathUtf8());
    if (executable.empty()) { return NI_NOT_FOUND; }
    std::vector<std::string> arguments;
#ifdef _WIN32
    arguments.push_back("--daemon");
#else
    arguments.push_back("--bootstrap");
#endif
    arguments.push_back("--epoch=" + std::to_string(candidate->m_epoch) + ":" + std::to_string(candidate->m_pid) +
        ":" + std::to_string(candidate->m_birth) + ":" + std::to_string(revision) + (automatic ? ":1:" : ":0:") + request);
    if (replace) { arguments.push_back("--replace"); }
    std::shared_ptr<NetSenderGatewayPendingProcess> pending(new NetSenderGatewayPendingProcess);
    pending->m_epoch = candidate->m_epoch;
    pending->m_replace = replace;
    result = pending->m_control.open(false);
    if (result != NI_OK) { return result; }
    // 分配和登记先于OS创建，创建后的任何错误都不能丢掉实际监视。
    m_processes.push_back(pending);
    candidate->m_process = pending;
#ifdef _WIN32
    uint32_t error = CSystem::startChildProcess(executable, arguments, pending->m_pid, pending->m_monitor, true);
    if (error == ERROR_ACCESS_DENIED)
    {
        // 宿主可以禁止脱离作业；沿用同一登记请求，在宿主作业内创建 Guard。
        error = CSystem::startChildProcess(executable, arguments, pending->m_pid, pending->m_monitor, false);
    }
#else
    const uint32_t error = CSystem::startChildProcess(executable, arguments, pending->m_pid, pending->m_monitor);
#endif
    if (error != 0)
    {
        pending->m_result = NI_INVALID_STATE;
        return NI_INVALID_STATE;
    }
    result = control.bind(candidate->m_pid, candidate->m_birth, request.c_str(), automatic,
        candidate->m_epoch, revision, candidate->m_ticket);
    if (result != NI_OK) { return result; }
    pending->m_ticket = candidate->m_ticket;
    if (permit) { permit->swap(candidate); }
    return NI_OK;
}
catch (const std::bad_alloc&)
{
    pid = 0;
    return NI_NO_MEMORY;
}
catch (...)
{
    pid = 0;
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewayLaunch::control(NetSenderGatewayControl action)
try
{
    if (action < NET_SENDER_GATEWAY_START || action > NET_SENDER_GATEWAY_DESTROY)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (action == NET_SENDER_GATEWAY_START || action == NET_SENDER_GATEWAY_REPLACE)
    {
        uint32_t ignored = 0;
        return start(false, action == NET_SENDER_GATEWAY_REPLACE, ignored);
    }
    NetSenderGatewaySupervisor control;
    const int32_t opened = control.open(false);
    if (opened == NI_NOT_FOUND)
    {
        return NI_OK;
    }
    if (opened != NI_OK)
    {
        return opened;
    }
    if (action == NET_SENDER_GATEWAY_DESTROY)
    {
        return control.destroy();
    }
    const uint32_t self = CSystem::currentProcessPid();
    uint64_t birth = 0, ticket = 0;
    if (self == 0 || !CSystem::processIdentity(self, birth) || birth == 0)
    {
        return NI_INVALID_STATE;
    }
    const int32_t found = control.ticket(self, birth, ticket);
    if (found == NI_NOT_FOUND)
    {
        return NI_OK;
    }
    return found == NI_OK ? control.release(self, birth, ticket, action == NET_SENDER_GATEWAY_STOP) : found;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}
    
std::vector<std::shared_ptr<NetSenderGatewayPendingProcess>> NetSenderGatewayLaunch::m_processes;

NetSenderGatewayPendingProcess::NetSenderGatewayPendingProcess() :
m_epoch(0), m_ticket(0), m_monitor(0), m_pid(0), m_result(NI_READY), m_replace(false)
{

}

NetSenderGatewayPendingProcess::~NetSenderGatewayPendingProcess()
{
    CSystem::closeProcessMonitor(m_monitor);
}

NetSenderGatewayPermit::NetSenderGatewayPermit() :
m_pid(0), m_birth(0), m_epoch(0), m_ticket(0)
{

}

int32_t NetSenderGatewayPermit::ready(uint32_t& pid)
{
    pid = 0;
    NetSenderGatewayRuntime runtime = {};
    const int32_t queried = m_control.queryBound(m_pid, m_birth, m_epoch, m_ticket, runtime);
    if (queried != NI_OK) { return queried; }
    if (runtime.m_phase == 2 && (runtime.m_flags & 4) != 0 &&
        NetSenderGatewaySupervisor::alive(runtime.m_guardPid, runtime.m_guardBirth) == 1 &&
        NetSenderGatewaySupervisor::alive(runtime.m_managerPid, runtime.m_managerBirth) == 1)
    {
        pid = runtime.m_managerPid;
        return NI_OK;
    }
    if (m_process && m_process->m_result < NI_OK) { return m_process->m_result; }
    return NI_READY;
}

int32_t NetSenderGatewayLaunch::m_controlError = NI_OK;

void NetSenderGatewayLaunch::advance()
{
    const int32_t status = pollPending();
    if (status < NI_OK && m_controlError == NI_OK) { m_controlError = status; }
}

int32_t NetSenderGatewayLaunch::poll()
{
    const int32_t status = pollPending();
    if (m_controlError == NI_OK) { return status; }
    const int32_t reported = m_controlError;
    m_controlError = status < NI_OK && status != reported ? status : NI_OK;
    return reported;
}

int32_t NetSenderGatewayLaunch::pollPending()
try
{
    int32_t result = NI_OK;
    size_t index = 0;
    while (index < m_processes.size())
    {
        NetSenderGatewayPendingProcess& pending = *m_processes[index];
        if (pending.m_result == NI_READY)
        {
            int32_t code = 0;
            const int32_t observed = CSystem::pollProcessMonitor(pending.m_monitor, code);
            if (observed != 0)
            {
                pending.m_result = observed == 1 && code == 0 ? NI_OK : NI_INVALID_STATE;
            }
#ifdef _WIN32
            else
            {
                NetSenderGatewayRuntime runtime = {};
                uint64_t birth = 0;
                if (pending.m_control.query(runtime) == NI_OK && runtime.m_epoch == pending.m_epoch &&
                    CSystem::processIdentity(pending.m_pid, birth) &&
                    ((runtime.m_guardPid == pending.m_pid && runtime.m_guardBirth == birth) ||
                        (runtime.m_replacerPid == pending.m_pid && runtime.m_replacerBirth == birth)))
                {
                    // Windows不需要waitpid；Guard已认领监督责任，关闭本方句柄不停止它。
                    pending.m_result = NI_OK;
                }
            }
#endif
        }
        // 结果已经确定时仍须推进回收。POSIX子进程暂不可回收时，系统保留监视供下次轮询。
        if (pending.m_result != NI_READY && pending.m_monitor != 0)
        {
            CSystem::closeProcessMonitor(pending.m_monitor);
        }
        if (pending.m_result < NI_OK) { result = pending.m_result; }
        if (pending.m_result != NI_READY && pending.m_monitor == 0)
        {
            m_processes.erase(m_processes.begin() + index);
        }
        else
        {
            ++index;
        }
    }
    return result < NI_OK ? result : m_processes.empty() ? NI_OK : NI_READY;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}