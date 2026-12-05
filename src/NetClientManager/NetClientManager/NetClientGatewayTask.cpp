#include "NetClientGatewayTask.h"
#include "NetClientOpaqueGateway.h"
#include "NetClientOpaqueGatewayPeer.h"
#include "CSystem/CSystemAPI.h"
#include <cstring>

NetClientGatewayTask::NetClientGatewayTask(const NetClientGatewayConfiguration& configuration, bool useHostPools) :
m_configuration(configuration),
m_useHostPools(useHostPools),
m_stop(false),
m_done(false),
m_started(false),
m_ready(false),
m_error(NI_OK)
{

}

void NetClientGatewayTask::doTask()
{
    if (m_stop.load())
    {
        m_done.store(true);
        return;
    }
    NetExecutionScope execution(m_execution);
    NetSenderExecutionScope localExecution(m_execution);
    if (m_execution.status() != NI_OK)
    {
        m_error.store(m_execution.status());
        m_done.store(true);
        return;
    }
    try
    {
        const NetWorkHostPools* common = m_useHostPools ? &m_configuration.m_resources.m_hostPools : nullptr;
        if (m_configuration.m_protocol == 3)
        {
            NetClientOpaqueGateway gateway(m_configuration.m_resources.m_relay, common);
            NetClientGatewayAddress address;
            address.m_address = m_configuration.m_address;
            address.m_port = m_configuration.m_port;
            std::vector<NetClientGatewayAddress> addresses(1, address);
            for (const auto& seed : m_configuration.m_seeds)
            {
                bool duplicate = false;
                for (const auto& point : addresses)
                {
                    if (point.m_address == seed.m_address && point.m_port == seed.m_port) { duplicate = true; break; }
                }
                if (!duplicate) { addresses.push_back(seed); }
            }
            m_error.store(gateway.init(addresses, m_configuration.m_cachePath));
            m_started.store(m_error.load() == NI_OK && !m_stop.load());
            while (m_error.load() == NI_OK && !m_stop.load())
            {
                m_execution.begin();
                if (!gateway.poll())
                {
                    m_error.store(NI_INVALID_STATE);
                    break;
                }
                m_ready.store(true);
                waitForWork();
            }
            m_ready.store(false);
            gateway.shutdown();
            // 已停止接纳业务，生命周期执行者收敛异步缓存，不在网络poll中等待磁盘
            while (gateway.poll())
            {
                CSystem::sleepPrecise(m_configuration.m_resources.m_shutdownMs);
            }
            m_done.store(true);
            return;
        }
        NetClientGateway gateway(m_configuration.m_resources.m_session, common);
        NetWorkClientOptions options = {};
        options.structSize = sizeof(options);
        options.version = 1;
        options.address = m_configuration.m_address.c_str();
        options.port = m_configuration.m_port;
        options.tls = m_configuration.tlsOptions(false);
        options.platform = 1;
        options.capabilities = m_configuration.m_resources.m_session.m_capabilities;
        options.maxRequests = m_configuration.m_resources.m_session.m_requestsPerPeer;
        options.maxChunk = m_configuration.m_resources.m_session.m_chunkBytes;
        options.handshakeTimeoutMs = m_configuration.m_resources.m_session.m_remoteHandshakeMs;
        std::memcpy(options.device, m_configuration.m_device, sizeof(options.device));
        const NetInterfaceTlsOptions local = m_configuration.tlsOptions(true);
        m_error.store(gateway.init(local, options));
        m_started.store(m_error.load() == NI_OK && !m_stop.load());
        while (m_error.load() == NI_OK && !m_stop.load())
        {
            m_execution.begin();
            if (!gateway.poll())
            {
                m_error.store(NI_INVALID_STATE);
                break;
            }
            m_ready.store(gateway.ready());
            waitForWork();
        }
        m_ready.store(false);
        gateway.shutdown();
        while (gateway.poll())
        {
            CSystem::sleepPrecise(m_configuration.m_resources.m_shutdownMs);
        }
    }
    catch (...)
    {
        m_error.store(NI_INVALID_STATE);
    }
    m_done.store(true);
}

void NetClientGatewayTask::waitForWork()
{
    if (m_stop.load())
    {
        return;
    }
    const int32_t waited = m_execution.wait(m_configuration.m_resources.m_waitMs);
    if (waited == NI_NEED_MORE)
    {
        CSystem::sleepPrecise(m_execution.remainingWaitMs(m_configuration.m_resources.m_idleMs));
    }
    else if (waited < 0)
    {
        m_error.store(waited);
    }
}

void NetClientGatewayTask::stopTask()
{
    m_stop.store(true);
    m_execution.wake();
}

bool NetClientGatewayTask::started() const
{
    return m_started.load();
}

bool NetClientGatewayTask::ready() const
{
    return m_ready.load();
}

bool NetClientGatewayTask::done() const
{
    return m_done.load();
}

int32_t NetClientGatewayTask::error() const
{
    return m_error.load();
}