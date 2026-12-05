#include "NetClientGatewayChild.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstring>

NetClientGatewayChild::NetClientGatewayChild() :
m_guardPid(0),
m_guardBirth(0),
m_pid(0),
m_birth(0),
m_launch(0),
m_authorized(false),
m_started(false),
m_ready(false)
{

}

bool NetClientGatewayChild::parse(const std::vector<std::string>& input, uint32_t& guardPid,
    uint64_t& guardBirth, uint64_t& launch, std::vector<std::string>& arguments)
{
    const char* prefixes[] = {"--guard-pid=", "--guard-birth=", "--launch="};
    uint64_t values[3] = {};
    std::vector<std::string> configuration;
    for (const std::string& argument : input)
    {
        size_t index = 0;
        for (; index < 3; ++index)
        {
            const size_t length = std::strlen(prefixes[index]);
            if (argument.compare(0, length, prefixes[index]) == 0)
            {
                if (values[index] != 0 || !CStringManager::parseUnsigned64(argument.substr(length), values[index]) ||
                    values[index] == 0 || (index == 0 && values[index] > UINT32_MAX))
                {
                    return false;
                }
                break;
            }
        }
        if (index == 3)
        {
            configuration.push_back(argument);
        }
    }
    if (values[0] == 0 || values[1] == 0 || values[2] == 0)
    {
        return false;
    }
    arguments.swap(configuration);
    guardPid = static_cast<uint32_t>(values[0]);
    guardBirth = values[1];
    launch = values[2];
    return true;
}

int32_t NetClientGatewayChild::authorize(uint32_t guardPid, uint64_t guardBirth, uint64_t launch,
    uint32_t waitMs, const std::atomic<bool>& stop, const std::atomic<bool>* signal)
{
    if (m_authorized || guardPid == 0 || guardBirth == 0 || launch == 0)
    {
        return NI_INVALID_ARGUMENT;
    }
    const uint64_t begin = CSystem::monotonicMilliseconds();
    m_pid = CSystem::currentProcessPid();
    if (m_pid == 0 || !CSystem::processIdentity(m_pid, m_birth) || m_birth == 0)
    {
        return NI_INVALID_STATE;
    }
    const int32_t opened = m_supervisor.open(false);
    if (opened != NI_OK)
    {
        return opened;
    }
    for (;;)
    {
        NetSenderGatewayRuntime runtime = {};
        const int32_t queried = m_supervisor.query(runtime);
        if (queried != NI_OK)
        {
            return queried;
        }
        if (stop.load() || (signal && signal->load(std::memory_order_relaxed)) || runtime.m_guardPid != guardPid || runtime.m_guardBirth != guardBirth ||
            runtime.m_launch != launch || runtime.m_phase != 1 || (runtime.m_flags & 16) != 0)
        {
            return NI_CANCELLED;
        }
        const int32_t alive = NetSenderGatewaySupervisor::alive(guardPid, guardBirth);
        if (alive != 1)
        {
            return alive == 0 ? NI_CANCELLED : NI_INVALID_STATE;
        }
        // 身份读取和检查授权的时间都占用同一预算。0仍允许一次立即观察。
        if (waitMs != 0 && CSystem::monotonicMilliseconds() - begin >= waitMs) { return NI_INVALID_STATE; }
        if ((runtime.m_flags & 2) != 0)
        {
            if (runtime.m_managerPid != m_pid || runtime.m_managerBirth != m_birth)
            {
                return NI_CANCELLED;
            }
            m_guardPid = guardPid;
            m_guardBirth = guardBirth;
            m_launch = launch;
            m_authorized = true;
            return NI_OK;
        }
        if (waitMs == 0)
        {
            return NI_INVALID_STATE;
        }
        CSystem::Sleep(1);
    }
}

int32_t NetClientGatewayChild::stopping()
{
    if (!m_authorized)
    {
        return NI_INVALID_STATE;
    }
    NetSenderGatewayRuntime runtime = {};
    const int32_t queried = m_supervisor.query(runtime);
    if (queried != NI_OK)
    {
        return queried;
    }
    if (runtime.m_guardPid != m_guardPid || runtime.m_guardBirth != m_guardBirth ||
        runtime.m_managerPid != m_pid || runtime.m_managerBirth != m_birth || runtime.m_launch != m_launch ||
        runtime.m_phase == 0 || runtime.m_phase == 3 || (runtime.m_flags & 16) != 0)
    {
        return 1;
    }
    const int32_t alive = NetSenderGatewaySupervisor::alive(m_guardPid, m_guardBirth);
    return alive == 1 ? 0 : (alive == 0 ? 1 : NI_INVALID_STATE);
}

int32_t NetClientGatewayChild::publish(bool started, bool ready)
{
    if (!m_authorized)
    {
        return NI_INVALID_STATE;
    }
    if (started && !m_started)
    {
        const int32_t published = m_supervisor.started(m_launch);
        if (published != NI_OK)
        {
            return published;
        }
        m_started = true;
    }
    if (m_started && m_ready != ready)
    {
        const int32_t published = m_supervisor.ready(m_launch, ready);
        if (published != NI_OK)
        {
            return published;
        }
        m_ready = ready;
    }
    return NI_OK;
}

int32_t NetClientGatewayChild::revoke()
{
    if (!m_ready)
    {
        return NI_OK;
    }
    const int32_t published = m_supervisor.ready(m_launch, false);
    if (published != NI_OK && published != NI_CANCELLED)
    {
        return published;
    }
    m_ready = false;
    return NI_OK;
}