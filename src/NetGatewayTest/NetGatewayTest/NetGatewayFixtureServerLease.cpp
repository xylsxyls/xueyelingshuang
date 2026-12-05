#include "NetGatewayFixtureServerLease.h"

uint32_t NetGatewayServerLeaseSystem::m_slot = 0;
std::string NetGatewayServerLeaseSystem::m_override;

std::string NetGatewayServerLeaseSystem::sharedApplicationDataDirectory()
{
    const std::string base = m_override.empty() ? NetGatewayProcessSystem::sharedApplicationDataDirectory() : m_override;
    if (base.empty())
    {
        return std::string();
    }
    return m_slot == 0 ? base : CSystem::joinPath(base, "server-node-" + std::to_string(m_slot));
}

// 此翻译单元只用于隔离测试目标，正式SDK无作用域开关。
#define CSystem NetGatewayServerLeaseSystem
#include "../../NetSender/NetSender/src/NetSenderServerLease.cpp"
#undef CSystem

int32_t NetGatewayOwnedServerLease::acquire(bool replace, uint32_t timeoutMs)
{
    bool existing = false;
    return acquire(replace, timeoutMs, existing);
}

int32_t NetGatewayOwnedServerLease::acquire(bool replace, uint32_t timeoutMs, bool& existing)
{
    const uint32_t previous = NetGatewayServerLeaseSystem::m_slot;
    NetGatewayServerLeaseSystem::m_slot = CSystem::currentProcessPid();
    const int32_t result = NetSenderServerLease::acquire(replace, timeoutMs, existing);
    NetGatewayServerLeaseSystem::m_slot = previous;
    return result;
}

int32_t NetGatewayServerLeaseView::findReady(int32_t specified, int32_t& pid)
{
    const uint32_t previous = NetGatewayServerLeaseSystem::m_slot;
    NetGatewayServerLeaseSystem::m_slot = specified > 0 ? static_cast<uint32_t>(specified) : 0;
    int32_t result = NetSenderServerLease::findReady(specified, pid);
    if (specified > 0 && result == NI_NOT_FOUND)
    {
        NetGatewayServerLeaseSystem::m_slot = 0;
        result = NetSenderServerLease::findReady(specified, pid);
    }
    NetGatewayServerLeaseSystem::m_slot = previous;
    return result;
}