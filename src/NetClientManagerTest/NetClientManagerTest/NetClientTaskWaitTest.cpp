#include "NetClientManagerTest.h"
#include "NetClientTaskWaitTest.h"
#include <cstdio>

// 仅用例 18 在当前线程借用栈上的观察值。
#ifdef _MSC_VER
static __declspec(thread) ClientWaitObservation* g_waitObservation = nullptr;
#else
static thread_local ClientWaitObservation* g_waitObservation = nullptr;
#endif

ClientWaitingRelay::ClientWaitingRelay(const NetClientRelayConfig& config, const NetWorkHostPools* common) :
NetClientOpaqueGateway(config, common)
{

}

int32_t ClientWaitingRelay::init(const std::vector<NetClientGatewayAddress>& seeds, const std::string& cache)
{
    if (g_waitObservation)
    {
        ++g_waitObservation->m_initializations;
        return NI_OK;
    }
    return NetClientOpaqueGateway::init(seeds, cache);
}

bool ClientWaitingRelay::poll()
{
    if (!g_waitObservation)
    {
        return NetClientOpaqueGateway::poll();
    }
    if (g_waitObservation->m_stopping)
    {
        return ++g_waitObservation->m_drains == 1;
    }
    return ++g_waitObservation->m_polls == 1;
}

void ClientWaitingRelay::shutdown()
{
    if (g_waitObservation)
    {
        g_waitObservation->m_stopping = true;
    }
    else
    {
        NetClientOpaqueGateway::shutdown();
    }
}

ClientWaitingSession::ClientWaitingSession(const NetClientSessionConfig& config, const NetWorkHostPools* common) :
NetClientGateway(config, common)
{

}

int32_t ClientWaitingSession::init(const NetInterfaceTlsOptions& local, const NetWorkClientOptions& remote)
{
    if (!g_waitObservation)
    {
        return NetClientGateway::init(local, remote);
    }
    ++g_waitObservation->m_initializations;
    g_waitObservation->m_localTls = local.handshakeTimeoutMs;
    g_waitObservation->m_remoteTls = remote.tls.handshakeTimeoutMs;
    g_waitObservation->m_handshake = remote.handshakeTimeoutMs;
    g_waitObservation->m_capabilities = remote.capabilities;
    g_waitObservation->m_requests = remote.maxRequests;
    g_waitObservation->m_chunk = remote.maxChunk;
    return NI_TIMEOUT;
}

void ClientWaitingSystem::sleepPrecise(uint32_t delay)
{
    if (!g_waitObservation)
    {
        CSystem::sleepPrecise(delay);
        return;
    }
    if (g_waitObservation->m_sleepCount < 2)
    {
        g_waitObservation->m_sleeps[g_waitObservation->m_sleepCount] = delay;
    }
    ++g_waitObservation->m_sleepCount;
}

ClientWaitingExecution::ClientWaitingExecution(NetExecution& execution) :
m_execution(&execution)
{

}

ClientWaitingExecution::operator NetExecution&()
{
    return *m_execution;
}

int32_t ClientWaitingExecution::status() const
{
    return m_execution->status();
}

void ClientWaitingExecution::wake()
{
    m_execution->wake();
}

void ClientWaitingExecution::begin()
{
    m_execution->begin();
}

uint32_t ClientWaitingExecution::remainingWaitMs(uint32_t maximum) const
{
    return m_execution->remainingWaitMs(maximum);
}

int32_t ClientWaitingExecution::wait(uint32_t maximum)
{
    if (!g_waitObservation)
    {
        return m_execution->wait(maximum);
    }
    g_waitObservation->m_wait = maximum;
    return NI_NEED_MORE;
}

// 测试副本注入可控的线程等待结果，生产实现仍负责退出与资源收敛。
#define NetClientGateway ClientWaitingSession
#define NetClientOpaqueGateway ClientWaitingRelay
#define CSystem ClientWaitingSystem
#define m_execution (ClientWaitingExecution(m_execution))
#include "../../NetClientManager/NetClientManager/NetClientGatewayTask.cpp"
#undef m_execution
#undef CSystem
#undef NetClientOpaqueGateway
#undef NetClientGateway

int TestClientTaskWait()
{
    NetClientResourceConfig config;
    config.m_waitMs = 321;
    config.m_idleMs = 9;
    config.m_shutdownMs = 12;
    config.m_session.m_localTlsMs = 430;
    config.m_session.m_remoteTlsMs = 540;
    config.m_session.m_remoteHandshakeMs = 670;
    config.m_session.m_capabilities = 3;
    config.m_session.m_requestsPerPeer = 17;
    config.m_session.m_chunkBytes = 8192;
    const auto saved = ClientTestConfiguredResources(config);
    if (!saved)
    {
        return 1;
    }
    ClientWaitObservation observed = {};
    NetClientGatewayConfiguration run(*saved);
    run.m_protocol = 3;
    run.m_address = "127.0.0.1";
    run.m_port = 1;
    NetClientGatewayTask relay(run);
    run.m_protocol = 2;
    NetClientGatewayTask session(run);
    g_waitObservation = &observed;
    relay.doTask();
    session.doTask();
    g_waitObservation = nullptr;
    return relay.done() && relay.error() == NI_INVALID_STATE && session.done() && session.error() == NI_TIMEOUT &&
        observed.m_wait == 321 && observed.m_polls == 2 && observed.m_drains == 2 && observed.m_sleepCount == 2 &&
        observed.m_sleeps[0] == 9 && observed.m_sleeps[1] == 12 && observed.m_localTls == 430 && observed.m_remoteTls == 540 &&
        observed.m_handshake == 670 && observed.m_capabilities == 3 && observed.m_requests == 17 && observed.m_chunk == 8192 ? 0 : 1;
}

int TestClientPreStoppedTask()
{
    bool passed = true;
    for (uint32_t protocol = 2; protocol <= 3; ++protocol)
    {
        NetClientResourceConfig resources;
        NetClientGatewayConfiguration configuration(resources);
        configuration.m_protocol = protocol;
        configuration.m_address = "127.0.0.1";
        configuration.m_port = 1;
        NetClientGatewayTask task(configuration);
        ClientWaitObservation observed = {};
        task.stopTask();
        g_waitObservation = &observed;
        task.doTask();
        g_waitObservation = nullptr;
        const bool current = task.done() && !task.ready() && task.error() == NI_OK &&
            observed.m_initializations == 0 && observed.m_polls == 0 && observed.m_drains == 0 &&
            observed.m_sleepCount == 0 && observed.m_wait == 0;
        if (!current)
        {
            std::fprintf(stderr, "pre-stopped task protocol=%u init=%u polls=%u drains=%u error=%d\n",
                protocol, observed.m_initializations, observed.m_polls, observed.m_drains, task.error());
        }
        passed = current && passed;
    }
    return passed ? 0 : 1;
}