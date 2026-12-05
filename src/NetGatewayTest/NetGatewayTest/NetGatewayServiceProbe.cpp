#include "NetGatewayServiceProbe.h"
#include "NetServiceTestAccess.h"
#include "NetInterface/NetConnectionPoolConfig.h"
#include "../../NetServerManager/NetServerManager/NetServerEnrollment.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <stdexcept>

NetGatewayServiceProbe::NetGatewayServiceProbe() : m_service(nullptr), m_echoSummary(false), m_echoCount(0), m_echoBytes(0),
    m_request(0), m_sessionGeneration(0), m_sessionCloses(0), m_product(1), m_round(0),
    m_internalTest(false), m_sessionReady(false), m_sent(false), m_done(false), m_ready(false), m_serviceCloses(0), m_closeReason(0), m_failed(false)
{

}

void NetGatewayServiceProbe::onGatewayServiceReady()
{
    m_failed = m_failed || m_ready;
    m_ready = true;
    const uint32_t pid = CSystem::currentProcessPid();
    uint64_t birth = 0;
    if (!CSystem::processIdentity(pid, birth) || birth == 0)
    {
        m_failed = true;
        return;
    }
    std::printf("SERVICE_PROBE_READY pid=%u birth=%llu\n", pid, static_cast<unsigned long long>(birth));
    std::fflush(stdout);
}

void NetGatewayServiceProbe::onGatewayClientReady(uint64_t channel, uint32_t role, const NetInterfaceOrigin& origin)
{
    NetSenderServiceGatewayState* state = m_service->*netServiceTestMember(NetServiceTestGatewayState());
    const auto client = state->m_clients.find(channel);
    if (client != state->m_clients.end())
    {
        std::printf("SERVICE_PROBE_WINDOW channel=%llu bytes=%u\n", static_cast<unsigned long long>(channel),
            client->second->m_credit.capacity());
        std::fflush(stdout);
    }
    if (channel == 0 || (m_product == 0 ? role != NI_LINK_SERVICE : role != NI_LINK_CLIENT) ||
        origin.m_endpoint == 0 || origin.m_platform == 0)
    {
        std::fprintf(stderr, "SERVICE_PROBE_REJECT line=%d channel=%llu role=%u\n", __LINE__, static_cast<unsigned long long>(channel), role);
        m_failed = true;
        m_service->close(channel, NI_PROTOCOL_ERROR);
    }
}

bool NetGatewayServiceProbe::onGatewayClientFrame(uint64_t channel, uint32_t role, const NetInterfaceFrame& frame,
    const NetInterfaceOrigin& origin)
{
    (void)origin;
    if (m_oneWay.enabled() && frame.m_kind != NI_REQUEST)
    {
        if (role != NI_LINK_CLIENT || !m_oneWay.receive(frame))
        {
            std::fprintf(stderr, "ONEWAY_REJECT channel=%llu id=%llu\n",
                static_cast<unsigned long long>(channel), static_cast<unsigned long long>(frame.m_requestId));
            m_failed = true;
            m_service->close(channel, NI_PROTOCOL_ERROR);
        }
        else if (m_oneWay.complete())
        {
            m_oneWay.report();
        }
        return true;
    }
    NetInterfaceRpcView rpc = {};
    if ((m_product == 0 ? role != NI_LINK_SERVICE : role != NI_LINK_CLIENT) || frame.m_kind != NI_REQUEST || frame.m_productId != 1 ||
        NetInterfaceRpc::parse(frame, rpc) != NI_OK || rpc.m_parent != 0)
    {
        std::fprintf(stderr, "SERVICE_PROBE_REJECT line=%d channel=%llu role=%u\n", __LINE__, static_cast<unsigned long long>(channel), role);
        m_failed = true;
        m_service->close(channel, NI_PROTOCOL_ERROR);
        return true;
    }
    if (frame.m_messageType == 0x7350)
    {
        if (m_stalled.insert(channel).second)
        {
            std::printf("SERVICE_PROBE_STALLED channel=%llu\n", static_cast<unsigned long long>(channel));
            std::fflush(stdout);
        }
        return false;
    }
    uint32_t required = 0;
    if (NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_SUCCESS, 0, rpc.m_data, rpc.m_size, nullptr, 0, required) != NI_BUFFER_TOO_SMALL)
    {
        m_failed = true;
        return true;
    }
    std::vector<uint8_t> bytes(required);
    if (NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_SUCCESS, 0, rpc.m_data, rpc.m_size, bytes.data(), required, required) != NI_OK)
    {
        m_failed = true;
        return true;
    }
    NetInterfaceFrame reply = frame;
    reply.m_kind = NI_RESPONSE;
    reply.m_payload = bytes.data();
    reply.m_payloadSize = required;
    const int32_t sent = m_service->send(channel, reply);
    if (sent == NI_LIMIT_EXCEEDED) { return false; }
    if (sent != NI_OK)
    {
        std::fprintf(stderr, "SERVICE_PROBE_SEND_FAILED channel=%llu result=%d\n", static_cast<unsigned long long>(channel), sent);
        m_failed = true;
        return true;
    }
    ++m_echoCount;
    m_echoBytes += rpc.m_size;
    if (!m_echoSummary)
    {
        uint32_t operation = 0;
        if (rpc.m_size <= 1 && frame.m_messageType > 0x40000000U && frame.m_messageType < 0x80000000U)
        {
            operation = frame.m_messageType - 0x40000000U;
        }
        else if (frame.m_messageType == 0x7345 && rpc.m_size >= 8 && std::memcmp(rpc.m_data, "GWT1", 4) == 0)
        {
            for (uint32_t index = 4; index < 8; ++index) { operation = (operation << 8) | rpc.m_data[index]; }
        }
        if (operation != 0 && !m_oneWay.enabled())
        {
            std::printf("SERVICE_PROBE_ECHO pid=%u size=%u op=%u\n", static_cast<uint32_t>(CSystem::currentProcessPid()),
                rpc.m_size, operation);
        }
        else
        {
            std::printf("%s pid=%u size=%u\n", m_oneWay.enabled() ? "ONEWAY_WARMUP_ECHO" : "SERVICE_PROBE_ECHO",
                static_cast<uint32_t>(CSystem::currentProcessPid()), rpc.m_size);
        }
        std::fflush(stdout);
    }
    return true;
}

void NetGatewayServiceProbe::onGatewayClientClosed(uint64_t channel, int32_t reason)
{
    std::printf("SERVICE_PROBE_CLIENT_CLOSED channel=%llu reason=%d\n", static_cast<unsigned long long>(channel), reason);
    std::fflush(stdout);
    if (m_stalled.erase(channel) != 0)
    {
        std::printf("SERVICE_PROBE_STALL_CLOSED reason=%d\n", reason);
        std::fflush(stdout);
    }
}

void NetGatewayServiceProbe::onGatewayServiceClosed(int32_t reason)
{
    if (++m_serviceCloses != 1) { m_failed = true; return; }
    m_closeReason = reason;
    if (reason != 0) { std::fprintf(stderr, "SERVICE_PROBE_CLOSED reason=%d\n", reason); }
}

void NetGatewayServiceProbe::onSessionReady(uint64_t generation, uint32_t maxRequests, uint32_t maxChunk)
{
    if (generation == 0 || maxRequests == 0 || maxChunk < 1024 || m_sessionReady ||
        m_session->beginRequest(1, 0x7346, 5000, m_request) != NI_OK) { m_failed = true; return; }
    m_sessionGeneration = generation;
    m_sessionReady = true;
}

void NetGatewayServiceProbe::onSessionResult(uint64_t generation, uint64_t requestId, uint32_t product, uint32_t type,
    uint32_t status, const uint8_t* bytes, uint32_t size)
{
    if (generation == 0 || generation != m_sessionGeneration || !m_sessionReady || m_sessionCloses != 0 ||
        requestId != m_request || product != 1 || type != 0x7346 || status != NI_RPC_SUCCESS ||
        m_done || bytes == nullptr || size != m_payload.size() || std::memcmp(bytes, m_payload.data(), size) != 0)
    {
        m_failed = true;
    }
    m_done = true;
}

bool NetGatewayServiceProbe::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    (void)generation;
    (void)frame;
    m_failed = true;
    return true;
}

void NetGatewayServiceProbe::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    if (++m_sessionCloses != 1 || generation == 0 || generation != m_sessionGeneration || !m_done || reason != 0)
    {
        m_failed = true;
        std::fprintf(stderr, "Internal service client failed: reason=%d detail=%d round=%u\n", reason, detail, m_round);
    }
}

void NetGatewayServiceProbe::pollInternal()
{
    if (!m_internalTest || !m_ready || m_failed || m_round >= 2) { return; }
    if (!m_session)
    {
        m_payload.resize(65537 + m_round * 13107);
        for (uint32_t index = 0; index < m_payload.size(); ++index) { m_payload[index] = static_cast<uint8_t>(index * 29 + m_round); }
        m_transport.reset(new NetSenderServiceOutgoingTransport(*m_service));
        m_channel.reset(new NetGatewayClientChannel(0, m_transport.get()));
        m_session.reset(new NetSession());
        NetInterfaceTlsOptions tls = {};
        tls.entropy = CSystem::secureRandomBytesCallback;
        tls.handshakeTimeoutMs = 5000;
        NetInterfaceHandshakeOptions hello = {};
        hello.m_platform = 1;
        hello.m_capabilities = 7;
        hello.m_maxRequests = 8;
        hello.m_maxChunk = 65536;
        hello.m_timeoutMs = 5000;
        if (NetInterface::entropyBytes(CSystem::secureRandomBytesCallback, nullptr, hello.m_device, sizeof(hello.m_device)) != NI_OK ||
            m_session->bindChannel(m_channel.get()) != NI_OK || m_session->connect("local", 1, tls, hello, this) != NI_OK)
        {
            m_failed = true;
            return;
        }
    }
    m_session->poll();
    if (m_sessionReady && !m_sent && !m_failed)
    {
        const int32_t result = m_session->sendRequest(m_request, m_payload.data(), static_cast<uint32_t>(m_payload.size()));
        if (result == NI_OK) { m_sent = true; }
        else if (result != NI_LIMIT_EXCEEDED) { m_failed = true; }
    }
    if (m_done && !m_failed)
    {
        m_session->shutdown();
        if (!internalClosed()) { m_failed = true; }
        m_session.reset();
        m_channel.reset();
        m_transport.reset();
        m_sessionReady = false;
        m_sent = false;
        m_done = false;
        m_sessionGeneration = 0;
        m_sessionCloses = 0;
        if (!m_failed) { ++m_round; }
        if (m_round == 2 && !m_failed) { std::puts("SERVICE_PROBE_INTERNAL_PASS rounds=2"); std::fflush(stdout); }
    }
}

int NetGatewayServiceProbe::run(int32_t pid, const std::string& stopFile, uint32_t duration, uint32_t product, bool internalTest)
{
    if (pid <= 0 || duration == 0 || duration > MaximumDurationMs || stopFile.empty() ||
        CSystem::fileExists(CStringManager::Utf8ToUnicode(stopFile)))
    {
        return 2;
    }
    NetExecution execution;
    if (execution.status() != NI_OK)
    {
        std::fprintf(stderr, "SERVICE_PROBE_EXECUTION result=%d\n", execution.status());
        return 1;
    }
    NetExecutionScope scope(execution);
    NetSenderLocalInbox inbox;
    NetGatewayServiceProbe probe;
    const char* oneWay = std::getenv("NET_GATEWAY_ONEWAY");
    const char* summary = std::getenv("NET_GATEWAY_RPC_SUMMARY");
    if (summary != nullptr)
    {
        if (std::strcmp(summary, "1") != 0 || oneWay != nullptr || product != 1 || internalTest)
        {
            return 2;
        }
        probe.m_echoSummary = true;
    }
    if (oneWay != nullptr)
    {
        uint32_t count = 0;
        uint32_t size = 0;
        uint32_t producers = 0;
        char trailing = 0;
        try
        {
            if (product != 1 || internalTest || std::sscanf(oneWay, "%9u,%9u,%1u%c", &count, &size, &producers, &trailing) != 3 ||
                !probe.m_oneWay.configure(count, size, producers))
            {
                return 2;
            }
        }
        catch (...)
        {
            return 2;
        }
    }
    NetSenderServiceGateway service(inbox);
    const char* fixed = std::getenv("NET_GATEWAY_TEST_FIXED_HEADERS");
    if (fixed != nullptr && std::strcmp(fixed, "1") == 0)
    {
        NetConnectionPoolConfig pools;
        pools.fixedUseFrameHeaders();
        if (service.configureConnectionPools(pools) != NI_OK) { return 2; }
    }
    uint32_t channels = 128;
    const char* channelSetting = std::getenv("NET_GATEWAY_TEST_CHANNELS");
    const char* windowSetting = std::getenv("NET_GATEWAY_TEST_WINDOW_BYTES");
    uint32_t window = 1048576;
    char trailing = 0;
    if ((channelSetting != nullptr && (std::sscanf(channelSetting, "%9u%c", &channels, &trailing) != 1 || channels == 0 || channels > 512)) ||
        (windowSetting != nullptr && std::sscanf(windowSetting, "%9u%c", &window, &trailing) != 1) ||
        service.configureReceiveWindow(window) != NI_OK)
    {
        return 2;
    }
    probe.m_service = &service;
    probe.m_product = product;
    probe.m_internalTest = internalTest;
    if (!ProcessWork::instance().addProcessReceiveCallback(&inbox)) { return 1; }
    if (!ProcessWork::instance().initReceive(16452, 64))
    {
        std::fputs("SERVICE_PROBE_INIT_RECEIVE_FAILED\n", stderr);
        ProcessWork::instance().uninitReceive();
        return 1;
    }
    int result = 1;
    try
    {
        const uint32_t publicType = 0x7345;
        const int32_t configured = service.configureCompression(&publicType, 1);
        const int32_t connected = configured == NI_OK ?
            service.connect(pid, product, NetServerEnrollment::proof, nullptr, &probe, 128, 1, channels) : configured;
        if (connected != NI_OK)
        {
            std::fprintf(stderr, "SERVICE_PROBE_CONNECT result=%d\n", connected);
        }
        if (connected == NI_OK)
        {
            const uint64_t started = CSystem::monotonicMilliseconds();
            const std::wstring stopPath = CStringManager::Utf8ToUnicode(stopFile);
            const std::wstring pausePath = CStringManager::Utf8ToUnicode(stopFile + ".pause");
            uint64_t nextControlCheck = 0;
            bool pause = false;
            while (!probe.m_failed && probe.m_serviceCloses == 0)
            {
                execution.begin();
                const uint64_t elapsed = CSystem::monotonicMilliseconds() - started;
                if (elapsed >= duration)
                {
                    break;
                }
                if (elapsed >= nextControlCheck)
                {
                    // 测试控制文件最多每100ms检查一次；不能每收发一块数据就查询磁盘。
                    if (CSystem::fileExists(stopPath))
                    {
                        break;
                    }
                    const bool requested = CSystem::fileExists(pausePath);
                    if (requested && !pause)
                    {
                        std::puts("SERVICE_PROBE_PAUSED");
                        std::fflush(stdout);
                    }
                    pause = requested;
                    nextControlCheck = elapsed + 100;
                }
                NetExecution::deadline(nextControlCheck, elapsed);
                if (pause) { CSystem::sleepPrecise(1); continue; }
                if (!service.poll())
                {
                    if (probe.m_serviceCloses != 1) { probe.m_failed = true; }
                    break;
                }
                probe.pollInternal();
                const int32_t waited = execution.wait(100);
                if (waited == NI_NEED_MORE) { CSystem::sleepPrecise(1); }
                else if (waited < 0) { probe.m_failed = true; break; }
            }
            result = probe.m_ready && !probe.m_failed && (!internalTest || probe.m_round == 2) &&
                (!probe.m_oneWay.enabled() || probe.m_oneWay.complete()) ? 0 : 1;
        }
    }
    catch (const std::exception& error) { std::fprintf(stderr, "SERVICE_PROBE_EXCEPTION %s\n", error.what()); }
    catch (...) { std::fputs("SERVICE_PROBE_EXCEPTION unexpected\n", stderr); }
    const uint32_t remoteCloses = probe.m_serviceCloses;
    if (probe.m_session) { probe.m_session->shutdown(); }
    probe.m_session.reset();
    probe.m_channel.reset();
    probe.m_transport.reset();
    service.shutdown();
    ProcessWork::instance().uninitReceive();
    if (probe.m_echoSummary)
    {
        std::printf("SERVICE_PROBE_SUMMARY {\"responses\":%llu,\"bodyBytes\":%llu}\n",
            static_cast<unsigned long long>(probe.m_echoCount), static_cast<unsigned long long>(probe.m_echoBytes));
        std::fflush(stdout);
    }
    std::printf("SERVICE_PROBE_TERMINAL remote=%u total=%u reason=%d business=%u\n",
        remoteCloses, probe.m_serviceCloses, probe.m_closeReason, result == 0 && !probe.m_failed ? 1U : 0U);
    return probe.finalResult(result);
}
int NetGatewayServiceProbe::finalResult(int businessResult) const
{
    return businessResult == 0 && !m_failed && m_serviceCloses == 1 && m_closeReason == 0 ? 0 : 1;
}

bool NetGatewayServiceProbe::internalClosed() const
{
    return m_done && !m_failed && m_sessionGeneration != 0 && m_sessionCloses == 1;
}

void NetGatewayServiceProbe::observerContract()
{
    for (uint32_t scenario = 0; scenario < 6; ++scenario)
    {
        NetGatewayServiceProbe probe;
        int businessResult = 0;
        if (scenario != 0)
        {
            probe.onGatewayServiceClosed(scenario == 2 ? NI_TIMEOUT : NI_OK);
        }
        if (scenario == 3) { probe.onGatewayServiceClosed(NI_OK); }
        if (scenario == 4) { businessResult = 1; }
        if (scenario == 5) { probe.m_failed = true; }
        const int expected = scenario == 1 ? 0 : 1;
        if (probe.finalResult(businessResult) != expected)
        {
            throw std::runtime_error("service observer accepted missing duplicate failed or nonzero terminal");
        }
    }
    // 各轮单独构造观察器，不借用外部网络；只注入已完成业务所需的独立观察状态。
    for (uint32_t scenario = 0; scenario < 7; ++scenario)
    {
        NetGatewayServiceProbe probe;
        probe.m_done = scenario != 6;
        probe.m_sessionReady = true;
        probe.m_sessionGeneration = 7;
        if (scenario != 0)
        {
            const uint64_t generation = scenario == 2 ? 0 : scenario == 3 ? 8 : 7;
            probe.onSessionClosed(generation, scenario == 5 ? NI_TIMEOUT : NI_OK, 0);
        }
        if (scenario == 4) { probe.onSessionClosed(7, NI_OK, 0); }
        if (probe.internalClosed() != (scenario == 1))
        {
            throw std::runtime_error("internal service observer accepted missing duplicate stale or failed terminal");
        }
    }
}