#include "NetSenderMacro.h"
#include "NetSenderDesktopBackend.h"
#include "NetSenderLocalPacket.h"
#include "NetSenderGatewayState.h"
#include "NetSenderLocalHub.h"
#include <algorithm>
#include <mutex>

NetSenderExecutionScope::NetSenderExecutionScope(NetExecution& execution) :
m_scope(execution)
{

}

NetSenderExecutionScope::~NetSenderExecutionScope()
{

}

NetSenderReceiverConfig::NetSenderReceiverConfig() :
m_bytes(kNetSenderLocalReceiveBytes),
m_initial(64),
m_threshold(0),
m_increment(64),
m_idleSeconds(600),
m_rounds(-1)
{

}

int32_t NetSenderDesktopBackend::configureClientMemory()
{
    static const bool low = ProcessWorkMemory::needsLowMemory(ProcessWorkMemory::Role::Client);
    if (!low) { return NI_OK; }
    static std::mutex lock;
    const std::lock_guard<std::mutex> guard(lock);
    static bool configured = false;
    if (configured && processWork().lowMemoryMode()) { return NI_OK; }
    NetSenderReceiverConfig receiver;
    receiver.useLowMemory();
    const int32_t status = configureReceiver(receiver);
    if (status != NI_OK) { return status; }
    ProcessWorkConfig config;
    config.useLowMemory();
    if (!processWork().lowMemoryMode() && !processWork().configure(config)) { return NI_INVALID_STATE; }
    configured = true;
    return NI_OK;
}

void NetSenderReceiverConfig::useLowMemory()
{
    const int32_t blocks = ProcessWorkMemory::LowMemoryBlocks;
    const int32_t rounds = ProcessWorkMemory::LowMemoryGrowthRounds;
    m_initial = (std::min)(m_initial, blocks);
    m_increment = (std::min)(m_increment, blocks);
    m_idleSeconds = m_idleSeconds == 0 ? 60 : (std::min)(m_idleSeconds, int32_t(60));
    m_rounds = m_rounds < 0 ? rounds : (std::min)(m_rounds, rounds);
}

int32_t NetSenderDesktopBackend::configureReceiver(const NetSenderReceiverConfig& config)
{
    return NetSenderLocalHub::instance().configureReceiver(config);
}

ProcessWork& NetSenderDesktopBackend::processWork()
{
    return ProcessWork::instance();
}

NetSenderDesktopConfig::NetSenderDesktopConfig() :
m_context(nullptr),
m_configure(nullptr),
m_configureDirect(nullptr),
m_configureService(nullptr)
{

}

int32_t NetSenderDesktopBackend::createClient(NetSenderGatewayState*& client, const NetSenderDesktopConfig& config)
{
    if (client != nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        std::unique_ptr<NetSenderGatewayState> state(new NetSenderGatewayState());
        state->m_config = config;
        if (config.m_configure != nullptr)
        {
            const int32_t result = config.m_configure(config.m_context, state->m_session, state->m_dispatch, state->m_inbox);
            if (result != NI_OK)
            {
                return result < NI_OK ? result : NI_INVALID_STATE;
            }
        }
        client = state.release();
        return NI_OK;
    }
    catch (const std::bad_alloc&)
    {
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

int32_t NetSenderDesktopBackend::configureGateway(NetSenderGatewayState* client, int32_t pid)
{
    if (client == nullptr)
    {
        return pid < 0 ? NI_INVALID_ARGUMENT : NI_INVALID_STATE;
    }
    if (pid < 0)
    {
        client->m_lastError = NI_INVALID_ARGUMENT;
    }
    else if (!client->m_registered || !client->m_dispatch.quiescent())
    {
        client->m_lastError = NI_INVALID_STATE;
    }
    else
    {
        client->m_backendPid = pid;
        client->m_lastError = NI_OK;
    }
    return client->m_lastError;
}

bool NetSenderDesktopBackend::quiescent(const NetSenderGatewayState* client)
{
    return client == nullptr || client->m_dispatch.quiescent();
}

int32_t NetSenderDesktopBackend::prepareExternalReceiver()
{
    return NetSenderLocalHub::instance().prepareExternal();
}

int32_t NetSenderDesktopBackend::externalReceiverStopped()
{
    return NetSenderLocalHub::instance().externalStopped();
}

int32_t NetSenderDesktopBackend::configureReceiverPool(const LockFreeHashMapPoolConfig& config)
{
    return NetSenderLocalHub::instance().configurePool(config);
}