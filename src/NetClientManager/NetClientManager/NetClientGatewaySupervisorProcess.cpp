#include "NetClientGatewaySupervisorProcess.h"
#include "NetClientGatewayConfiguration.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstdio>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#endif

NetClientGatewaySupervisorProcess::NetClientGatewaySupervisorProcess() :
m_commandPid(0),
m_commandBirth(0),
m_pid(0),
m_birth(0),
m_launch(0),
m_childPid(0),
m_childBirth(0),
m_monitor(0),
m_claimed(false),
m_stopping(false),
m_failed(false)
{

}

NetClientGatewaySupervisorProcess::~NetClientGatewaySupervisorProcess()
{
    if (m_monitor != 0)
    {
        drain();
    }
}

int NetClientGatewaySupervisorProcess::run(const std::string& executable,
    const std::vector<std::string>& arguments, bool replace, uint64_t epoch, const std::atomic<bool>& signal,
    uint32_t commandPid, uint64_t commandBirth, const std::function<bool()>& mayClaim, uint64_t startRevision)
{
    if (m_claimed || m_monitor != 0 || epoch == 0 || ((commandPid == 0) != (commandBirth == 0)))
    {
        return 2;
    }
    int result = 1;
    try
    {
        m_executable = CSystem::canonicalPathUtf8(executable, false, true);
        m_arguments = arguments;
        m_commandPid = commandPid;
        m_commandBirth = commandBirth;
        NetClientGatewayConfiguration configuration;
        std::string stopFile;
        if (m_executable.empty() || m_arguments.size() > 61 ||
            !NetClientGatewayConfiguration::parseArguments(m_arguments, configuration, stopFile) ||
            configuration.validateTls() != NI_OK)
        {
            return 2;
        }
        m_pid = CSystem::currentProcessPid();
        if (m_pid == 0 || !CSystem::processIdentity(m_pid, m_birth) || m_birth == 0 ||
            m_supervisor.open(false) != NI_OK)
        {
            return 1;
        }
        /** 系统会话结束先停止恢复并等待本Guard子进程正常收尾
        */
        const auto stop = [this]() {
            m_stopping = true;
            drain();
        };
        if (!m_lifetime.init(stop))
        {
            return 1;
        }
        result = supervise(replace, epoch, signal, mayClaim, startRevision);
    }
    catch (...)
    {
        m_failed = true;
        CSystem::writeTextOutput("CLIENT_GATEWAY_GUARD_FAILED\n", stderr);
    }
    if (m_claimed)
    {
        drain(result != 0 || m_failed ? m_launch : 0);
        if (m_supervisor.finished() != NI_OK)
        {
            m_failed = true;
        }
    }
    return m_failed || m_lifetime.failed() ? 1 : result;
}

int32_t NetClientGatewaySupervisorProcess::current(NetSenderGatewayRuntime& runtime)
{
    NetSenderGatewayRuntime observed = {};
    const int32_t result = m_supervisor.query(observed);
    if (result != NI_OK)
    {
        return result;
    }
    if (observed.m_guardPid != m_pid || observed.m_guardBirth != m_birth)
    {
        return NI_CANCELLED;
    }
    runtime = observed;
    return NI_OK;
}

int32_t NetClientGatewaySupervisorProcess::spawn()
{
    NetSenderGatewayRuntime runtime = {};
    if (m_monitor != 0)
    {
        return NI_INVALID_STATE;
    }
    const int32_t queried = current(runtime);
    if (queried != NI_OK)
    {
        return queried;
    }
    if (runtime.m_phase == 3 || (runtime.m_flags & 16) != 0)
    {
        return NI_CANCELLED;
    }
    if (runtime.m_phase != 1 || (runtime.m_flags & 17) != 1 || runtime.m_managerPid != 0)
    {
        return NI_INVALID_STATE;
    }
    m_launch = runtime.m_launch;
    std::vector<std::string> options;
    options.reserve(m_arguments.size() + 3);
    options.push_back("--guard-pid=" + std::to_string(m_pid));
    options.push_back("--guard-birth=" + std::to_string(m_birth));
    options.push_back("--launch=" + std::to_string(m_launch));
    options.insert(options.end(), m_arguments.begin(), m_arguments.end());
    // 输出直接写入本对象；OS创建之后的身份查询或grant失败不能遗失监视。
    const uint32_t error = CSystem::startChildProcess(m_executable, options, m_childPid, m_monitor);
    if (error != 0)
    {
        // 资源暂时耗尽时保留带退避的启动；路径、映像、权限等故障归还本次资格。
#ifdef _WIN32
        const bool retry = error == ERROR_NOT_ENOUGH_MEMORY || error == ERROR_OUTOFMEMORY ||
            error == ERROR_NO_SYSTEM_RESOURCES || error == ERROR_NOT_ENOUGH_QUOTA ||
            error == ERROR_COMMITMENT_LIMIT || error == ERROR_SHARING_VIOLATION || error == ERROR_RETRY;
#else
        const bool retry = error == EAGAIN || error == EINTR || error == ENOMEM ||
            error == EMFILE || error == ENFILE || error == ETXTBSY;
#endif
        return m_monitor == 0 && retry ? NI_READY : NI_INVALID_STATE;
    }
    m_childBirth = 0;
    int32_t granted = NI_INVALID_STATE;
    if (CSystem::processIdentity(m_childPid, m_childBirth) && m_childBirth != 0)
    {
        granted = m_supervisor.grant(m_childPid, m_childBirth, m_launch);
    }
    if (granted != NI_INVALID_STATE) { return granted; }
    // 子进程可能在授权前就已退出。按同一退出码策略处理，并在退避之前归还唯一监视。
    int32_t code = 0;
    if (CSystem::pollProcessMonitor(m_monitor, code) == 1 && closeChild())
    {
        return code == 0 || code == 2 ? NI_CANCELLED : NI_READY;
    }
    return NI_INVALID_STATE;
}

bool NetClientGatewaySupervisorProcess::closeChild()
{
    CSystem::closeProcessMonitor(m_monitor);
    if (m_monitor != 0)
    {
        return false;
    }
    m_childPid = 0;
    m_childBirth = 0;
    return true;
}

void NetClientGatewaySupervisorProcess::drain(uint64_t failedLaunch)
{
    if (!m_claimed || m_monitor == 0)
    {
        return;
    }
    m_stopping = true;
    int32_t stopped = m_supervisor.shutdown(failedLaunch);
    if (stopped != NI_OK && stopped != NI_CANCELLED)
    {
        m_failed = true;
    }
    while (m_monitor != 0)
    {
        int32_t code = 0;
        const int32_t observed = CSystem::pollProcessMonitor(m_monitor, code);
        if (observed == 1)
        {
            if (!closeChild())
            {
                m_failed = true;
            }
            continue;
        }
        if (observed < 0)
        {
            m_failed = true;
        }
        // 控制存储暂时失败时仍保留回收责任并重试关闭事务，不把期限当退出证明。
        if (stopped != NI_OK && stopped != NI_CANCELLED)
        {
            stopped = m_supervisor.shutdown(failedLaunch);
        }
        CSystem::Sleep(1);
    }
}

int NetClientGatewaySupervisorProcess::supervise(bool replace, uint64_t epoch, const std::atomic<bool>& signal,
    const std::function<bool()>& mayClaim, uint64_t startRevision)
{
    for (;;)
    {
        if (signal.load(std::memory_order_relaxed) || m_stopping || !m_lifetime.poll() || (mayClaim && !mayClaim()))
        {
            return 0;
        }
        if (m_supervisor.reconcile() != NI_OK)
        {
            return 1;
        }
        const int32_t claimed = m_supervisor.claim(replace, epoch, m_commandPid, m_commandBirth, startRevision);
        if (claimed == NI_CANCELLED)
        {
            return 0;
        }
        if (claimed != NI_OK && claimed != NI_READY)
        {
            return 1;
        }
        // 成功提交可能授予Guard或覆盖预留；后续查询失败、destroy或异常也必须归还本身份。
        if (claimed == NI_OK)
        {
            m_claimed = true;
        }
        NetSenderGatewayRuntime runtime = {};
        if (m_supervisor.query(runtime) != NI_OK)
        {
            return 1;
        }
        if (runtime.m_guardPid == m_pid && runtime.m_guardBirth == m_birth && runtime.m_phase == 1)
        {
            m_launch = runtime.m_launch;
            break;
        }
        if (!replace)
        {
            return 0;
        }
        CSystem::Sleep(1);
    }
    std::vector<const char*> raw;
    raw.reserve(m_arguments.size());
    for (const std::string& argument : m_arguments)
    {
        raw.push_back(argument.c_str());
    }
    if (m_supervisor.configure(raw.empty() ? nullptr : raw.data(), static_cast<uint32_t>(raw.size())) != NI_OK)
    {
        return 1;
    }
    uint32_t backoff = 1000;
    uint64_t started = CSystem::monotonicMilliseconds();
    uint64_t retry = 0;
    for (;;)
    {
        if (signal.load(std::memory_order_relaxed) || m_stopping || !m_lifetime.poll())
        {
            return 0;
        }
        NetSenderGatewayRuntime runtime = {};
        const int32_t queried = current(runtime);
        if (queried != NI_OK)
        {
            return queried == NI_CANCELLED ? 0 : 1;
        }
        if (runtime.m_phase == 3 || (runtime.m_flags & 16) != 0)
        {
            return 0;
        }
        const uint64_t now = CSystem::monotonicMilliseconds();
        if (m_monitor == 0)
        {
            if (retry != 0 && now < retry)
            {
                CSystem::Sleep(1);
                continue;
            }
            const int32_t spawned = spawn();
            if (spawned == NI_OK) { started = CSystem::monotonicMilliseconds(); }
            else if (spawned != NI_READY) { return spawned == NI_CANCELLED ? 0 : 1; }
        }
        if (m_monitor != 0)
        {
            int32_t code = 0;
            const int32_t observed = CSystem::pollProcessMonitor(m_monitor, code);
            if (observed < 0) { return 1; }
            if (observed == 0)
            {
                CSystem::Sleep(10);
                continue;
            }
            if (!closeChild()) { return 1; }
            // 只有内核观察的正常退出0/2才停止恢复；日志中的STOPPED不能替代实际退出。
            if (code == 0 || code == 2) { return 0; }
            if (CSystem::monotonicMilliseconds() - started >= 60000) { backoff = 1000; }
        }
        // 退避只延后新子进程的创建，立即发布恢复代并撤销旧 Manager 的就绪状态。
        const int32_t restarted = m_supervisor.restart(m_launch);
        if (restarted != NI_OK) { return restarted == NI_CANCELLED ? 0 : 1; }
        retry = CSystem::monotonicMilliseconds() + backoff;
        backoff = backoff >= 16000 ? 30000 : backoff * 2;
    }
}