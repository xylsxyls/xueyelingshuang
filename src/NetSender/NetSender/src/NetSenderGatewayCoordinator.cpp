#include "NetSenderGatewayCoordinator.h"
#include "NetSenderGatewaySupervisor.h"
#include <algorithm>
#include "CSystem/CSystemAPI.h"
#include "NetInterface/NetInterfaceAPI.h"

NetSenderGatewayCoordinator::NetSenderGatewayCoordinator() :
m_head(0),
m_open(false),
m_loaded(false)
{

}

int32_t NetSenderGatewayCoordinator::open(bool create)
{
    if (m_open)
    {
        return m_self.m_pid == CSystem::currentProcessPid() ? NI_OK : NI_INVALID_STATE;
    }
    std::string boot;
    const std::string base = CSystem::sharedApplicationDataDirectory();
    if (base.empty() || !CSystem::systemBootIdentity(boot))
    {
        return NI_INVALID_STATE;
    }
    const std::string root = CSystem::joinPath(base, "xueyelingshuang/NetClientManager");
    const std::string directory = CSystem::joinPath(root, boot);
    if (!create)
    {
        const int32_t entry = CSystem::pathEntryStateUtf8(CSystem::joinPath(directory, "coordinator.bin"));
        if (entry != 1)
        {
            return entry == 0 ? NI_NOT_FOUND : NI_INVALID_STATE;
        }
    }
    if (create && !CSystem::createDirectoriesUtf8(directory))
    {
        return NI_INVALID_STATE;
    }
    m_self.m_pid = CSystem::currentProcessPid();
    if (m_self.m_pid == 0 || !CSystem::processIdentity(m_self.m_pid, m_self.m_birth) ||
        m_self.m_birth == 0 || !m_registry.open(directory, create))
    {
        return NI_INVALID_STATE;
    }
    m_open = true;
    return load();
}

int32_t NetSenderGatewayCoordinator::load()
{
    if (!m_open || m_self.m_pid != CSystem::currentProcessPid())
    {
        return NI_INVALID_STATE;
    }
    uint64_t current = 0;
    if (!m_registry.head(current))
    {
        return NI_INVALID_STATE;
    }
    if (m_loaded && current == m_head)
    {
        return NI_OK;
    }
    NetSenderGatewayRegistryState state;
    if (!m_registry.read(current, state))
    {
        return NI_INVALID_STATE;
    }
    m_state.swap(state);
    m_head = current;
    m_loaded = true;
    return NI_OK;
}

int32_t NetSenderGatewayCoordinator::update(
    const std::function<int32_t(NetSenderGatewayRegistryState& state)>& action)
{
    for (;;)
    {
        const int32_t loaded = load();
        if (loaded != NI_OK)
        {
            return loaded;
        }
        NetSenderGatewayRegistryState candidate(m_state);
        const int32_t changed = action(candidate);
        if (changed <= 0)
        {
            return changed;
        }
        uint64_t published = 0;
        const int32_t committed = m_registry.publish(m_head, candidate, published);
        if (committed < 0)
        {
            return NI_INVALID_STATE;
        }
        if (committed == 1)
        {
            m_state.swap(candidate);
            m_head = published;
            return 1;
        }
        CSystem::Sleep(1);
    }
}

bool NetSenderGatewayCoordinator::pruneBusinesses(NetSenderGatewayRegistryState& state)
{
    const size_t count = state.m_bindings.size();
    /** 系统不确定时保留资格，不能把权限或资源错误当退出
    @param [in] binding 候选业务记录
    @return 只有完整实例已被确认退出时true
    */
    const auto dead = [](const NetSenderGatewayBinding& binding) -> bool {
        return NetSenderGatewaySupervisor::alive(binding.m_process.m_pid, binding.m_process.m_birth) == 0;
    };
    state.m_bindings.erase(std::remove_if(state.m_bindings.begin(), state.m_bindings.end(), dead),
        state.m_bindings.end());
    return state.m_bindings.size() != count;
}