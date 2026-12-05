#include "NetGatewayTask.h"
#include "NetGatewayIdentity.h"
#include "NetGatewayServer.h"
#include "NetGatewayNode.h"
#include "CSystem/CSystemAPI.h"

// 每个执行线程只借用其当前同步启动调用，析构恢复外层调用。
#ifdef _MSC_VER
static __declspec(thread) NetGatewayHostOperation* g_hostOperation = nullptr;
#else
static thread_local NetGatewayHostOperation* g_hostOperation = nullptr;
#endif

NetGatewayHostOperation::NetGatewayHostOperation(const char* address, const std::function<int32_t(void*)>& configure,
    const NetWorkHostPools* pools) :
m_address(address ? address : ""), m_configure(configure ? &configure : nullptr), m_previous(g_hostOperation), m_applied(false), m_poolScope(pools)
{
    g_hostOperation = this;
}

NetGatewayHostOperation::~NetGatewayHostOperation()
{
    g_hostOperation = m_previous;
}

const char* NetGatewayHostOperation::address() const
{
    return m_address.c_str();
}

int32_t NetGatewayHostOperation::result(int32_t status) const
{
    // 若运输以后改为复制地址或延后启动，须显式传递宿主配置，不可静默使用默认值。
    return status == NI_OK && ((m_configure && !m_applied) || !m_poolScope.applied()) ? NI_INVALID_STATE : status;
}

int32_t NetGatewayHostOperation::configure(void* host, const char* address)
{
    NetGatewayHostOperation* operation = g_hostOperation;
    if (!operation || operation->address() != address || operation->m_applied || !operation->m_configure)
    {
        return NI_OK;
    }
    operation->m_applied = true;
    const int32_t status = (*operation->m_configure)(host);
    return status > NI_OK ? NI_INVALID_STATE : status;
}

NetGatewayConfiguration::NetGatewayConfiguration() :
NetGatewayConfiguration(NetServerResourceConfig())
{

}

NetGatewayConfiguration::NetGatewayConfiguration(const NetServerResourceConfig& resources) :
m_resources(resources),
m_useHostPools(true),
m_address("0.0.0.0"),
m_port(5203),
m_peers(256),
m_protocol(3)
{

}

NetGatewayConfiguration::~NetGatewayConfiguration()
{
    if (!m_privateKey.empty())
    {
        NetInterface::wipe(reinterpret_cast<uint8_t*>(&m_privateKey[0]), static_cast<uint32_t>(m_privateKey.size()));
    }
}

NetInterfaceTlsOptions NetGatewayConfiguration::serverTls() const
{
    NetInterfaceTlsOptions tls = {};
    tls.server = 1;
    tls.certificate = reinterpret_cast<const uint8_t*>(m_certificate.c_str());
    tls.certificateSize = static_cast<uint32_t>(m_certificate.size() + 1);
    tls.privateKey = reinterpret_cast<const uint8_t*>(m_privateKey.c_str());
    tls.privateKeySize = static_cast<uint32_t>(m_privateKey.size() + 1);
    tls.handshakeTimeoutMs = m_resources.m_legacy.m_handshakeTimeoutMs;
    tls.entropy = CSystem::secureRandomBytesCallback;
    return tls;
}

NetGatewayTask::NetGatewayTask(const NetGatewayConfiguration& configuration) :
m_configuration(configuration),
m_state(kStarting),
m_done(false)
{

}

void NetGatewayTask::doTask()
{
    NetExecutionScope execution(m_execution);
    NetSenderExecutionScope senderExecution(m_execution);
    int32_t status = m_execution.status();
    if (status != NI_OK)
    {
        m_state.store(status);
        m_done.store(true);
        return;
    }
    try
    {
        if (m_configuration.m_protocol == 3)
        {
            NetGatewayNode node(m_configuration.m_nodeName, m_configuration.m_certificate, m_configuration.m_privateKey,
                m_configuration.m_resources, m_configuration.m_useHostPools);
            status = node.listen(m_configuration.m_address.c_str(), m_configuration.m_port,
                m_configuration.m_advertise, m_configuration.m_peers);
            if (status == NI_OK)
            {
                status = node.configureCache(NetGatewayIdentity::dataPath(m_configuration.m_identityDirectory, "nodes.cache"));
            }
            if (status == NI_OK)
            {
                status = node.addSeeds(m_configuration.m_seeds);
            }
            runListener(node, status, status == NI_OK ? node.localPort() : 0);
            node.shutdown();
            // 业务运输已经停止，由生命周期执行者推进缓存资源收敛
            while (node.poll())
            {
                CSystem::sleepPrecise(m_configuration.m_resources.m_shutdownPollMs);
            }
        }
        else
        {
            NetGatewayLocalServer runtime(m_configuration.m_resources.m_legacy, m_configuration.m_resources.m_receive);
            status = runtime.status();
            NetGatewayServer& gateway = runtime.gateway();
            const NetInterfaceTlsOptions tls = m_configuration.serverTls();
            if (status == NI_OK && !m_configuration.m_services.empty())
            {
                status = runtime.startLocal(tls, m_configuration.m_services);
            }
            if (status == NI_OK)
            {
                const NetServerResourceConfig& resources = m_configuration.m_resources;
                const NetWorkHostPools& pools = resources.m_listenHostPools.m_enabled ? resources.m_listenHostPools.m_pools : resources.m_hostPools;
                NetGatewayHostOperation host(m_configuration.m_address.c_str(), resources.m_configureListenHost,
                    m_configuration.m_useHostPools ? &pools : nullptr);
                status = host.result(gateway.listen(host.address(), m_configuration.m_port, tls, m_configuration.m_peers));
            }
            runListener(runtime, status, status == NI_OK ? gateway.localPort() : 0);
            runtime.shutdown();
            while (runtime.poll())
            {
                CSystem::sleepPrecise(m_configuration.m_resources.m_shutdownPollMs);
            }
        }
    }
    catch (...)
    {
        if (error() == NI_OK)
        {
            m_state.store(NI_INVALID_STATE);
        }
    }
    m_done.store(true);
}

int32_t NetGatewayTask::waitForWork()
{
    const int32_t waited = m_execution.wait(m_configuration.m_resources.m_executionWaitMs);
    if (waited == NI_NEED_MORE)
    {
        CSystem::sleepPrecise(m_execution.remainingWaitMs(m_configuration.m_resources.m_idlePollMs));
        return NI_OK;
    }
    return waited;
}

void NetGatewayTask::stopTask()
{
    int32_t current = m_state.load();
    while (current > 0 && !m_state.compare_exchange_weak(current, 0))
    {
        // 发布端口可能与停止重合。重读到错误或已停止时保留该终态。
    }
    m_execution.wake();
}

uint32_t NetGatewayTask::port() const
{
    const int32_t state = m_state.load();
    return state > 0 && state < kStarting ? static_cast<uint32_t>(state) : 0;
}

bool NetGatewayTask::done() const
{
    return m_done.load();
}

int32_t NetGatewayTask::error() const
{
    const int32_t state = m_state.load();
    return state < 0 ? state : NI_OK;
}