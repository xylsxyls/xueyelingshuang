#include "NetSenderTestClient.h"
#include "NetGatewayClientTestProbe.h"
#include "NetGatewayServiceProbe.h"
#include "NetGatewayManagedProbe.h"
#include "NetFacadeTestOwner.h"
#include "NetPeer/NetPeerClientState.h"
#include "CSystem/CSystemAPI.h"
#include <chrono>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include "NetSender/NetSenderGatewaySupervisor.h"
#ifdef _WIN32
#include <windows.h>
#endif

/** 关闭并销毁本测试持有的Sender，调用时业务监听器必须仍存活
@param [in,out] client 唯一拥有指针，成功后清空
@return 实际销毁结果
*/
static int32_t ReleaseProbeSender(NetSenderClient*& client)
{
    if (client == nullptr) { return NI_OK; }
    NetSender::instance().uninitGateway(client);
    while (NetSender::instance().pollGateway(client) == NI_READY) { CSystem::sleepPrecise(1); }
    return NetSender::instance().destroyClient(client);
}

/** 释放共享测试包装器本次持有的Sender，退出前收敛所有回调
@param [in,out] sender 借用包装器，成功后清空
@return 实际销毁结果
*/
static int32_t ReleaseProbeSharedSender(NetSenderTestClient<NetSender, NetSenderClient>*& sender)
{
    if (sender == nullptr) { return NI_OK; }
    sender->uninitGateway();
    while (sender->pollGateway()) { CSystem::sleepPrecise(1); }
    const int32_t result = sender->releaseGateway();
    if (result == NI_OK) { sender = nullptr; }
    return result;
}

/** 关闭本测试的Peer，在观察者存活期间同步结束在途请求和发现任务
@param [in,out] handle 唯一拥有句柄，成功后清空
@return 实际销毁结果
*/
static int32_t ReleaseProbePeer(NetPeerClientHandle& handle)
{
    if (handle == nullptr) { return NI_OK; }
    handle->m_dispatch.shutdown();
    const int32_t result = NetPeer::instance().clientDestroy(handle);
    if (result == NI_OK) { handle = nullptr; }
    return result;
}

NetUnavailableServiceTestListener::NetUnavailableServiceTestListener() :
m_unexpected(false), m_timeout(false), m_closedGeneration(0)
{

}

void NetUnavailableServiceTestListener::onSessionReady(uint64_t generation, uint32_t maxRequests, uint32_t maxChunk)
{
    (void)generation;
    (void)maxRequests;
    (void)maxChunk;
    m_unexpected = true;
}

void NetUnavailableServiceTestListener::onSessionResult(uint64_t generation, uint64_t requestId, uint32_t product,
    uint32_t type, uint32_t status, const uint8_t* bytes, uint32_t size)
{
    (void)generation;
    (void)requestId;
    (void)product;
    (void)type;
    (void)status;
    (void)bytes;
    (void)size;
    m_unexpected = true;
}

bool NetUnavailableServiceTestListener::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    (void)generation;
    (void)frame;
    m_unexpected = true;
    return true;
}

void NetUnavailableServiceTestListener::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    m_unexpected = m_unexpected || generation == 0 || generation <= m_closedGeneration || m_timeout;
    if (generation > m_closedGeneration) { m_closedGeneration = generation; }
    if (reason == NI_TIMEOUT)
    {
        m_unexpected = m_unexpected || detail != 0;
        m_timeout = true;
    }
}

int NetGatewayClientTestProbe::unavailableMain(const std::string& target)
{
    NetUnavailableServiceTestListener listener;
    std::vector<NetGatewayAddress> seeds;
    if (NetGatewayDiscovery::parseSeeds(target, seeds) != NI_OK || seeds.size() != 1)
    {
        return 2;
    }
    NetWorkClientSession session;
    NetInterfaceTlsOptions tls = {};
    tls.handshakeTimeoutMs = 5000;
    NetInterfaceHandshakeOptions hello = {};
    hello.m_platform = 1; hello.m_capabilities = 7; hello.m_maxRequests = 8; hello.m_maxChunk = 65536; hello.m_timeoutMs = 5000;
    NetTransport::randomBytes(hello.m_device, sizeof(hello.m_device));
    if (session.connectService(77, seeds[0].m_address.c_str(), seeds[0].m_port, tls, hello, &listener) != NI_OK) { return 3; }
    const auto begin = std::chrono::steady_clock::now();
    int64_t elapsed = 0;
    bool running = true;
    while (running && !listener.m_unexpected && elapsed < 34000)
    {
        running = session.poll();
        CSystem::sleepPrecise(2);
        elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
    }
    session.shutdown();
    if (running || listener.m_unexpected || !listener.m_timeout || elapsed < 29500 || elapsed >= 34000) { return 4; }
    std::printf("UNAVAILABLE_SERVICE_PASS elapsed=%lld\n", static_cast<long long>(elapsed));
    return 0;
}

NetGatewayClientTestProbe::NetGatewayClientTestProbe() :
m_sender(nullptr), m_handle(nullptr), m_senderHandle(nullptr), m_payload(65537), m_generation(0), m_request(0), m_firstResultGeneration(0), m_resultGeneration(0), m_closedGeneration(0),
    m_ready(false), m_sent(false), m_done(false), m_failed(false), m_recovery(false), m_targetRounds(2), m_rounds(0), m_closedCount(0)
{
    for (uint32_t index = 0; index < m_payload.size(); ++index) { m_payload[index] = static_cast<uint8_t>(index * 31 + 19); }
}

void NetGatewayClientTestProbe::onSessionReady(uint64_t generation, uint32_t maxRequests, uint32_t maxChunk)
{
    m_failed = m_failed || m_ready || generation <= m_generation || generation <= m_closedGeneration ||
        maxRequests == 0 || maxChunk < 1024;
    if (m_failed) { return; }
    m_generation = generation;
    m_ready = true;
    m_sent = false;
    if (m_recovery)
    {
        for (uint32_t index = 0; index < m_payload.size(); ++index) { m_payload[index] = static_cast<uint8_t>(index * 31 + generation); }
    }
    uint64_t rejected = 99;
    if (m_senderHandle != nullptr)
    {
        m_failed = m_failed || NetSender::instance().destroyClient(m_senderHandle) != NI_INVALID_STATE ||
            NetSender::instance().pollGateway(m_senderHandle) != NI_INVALID_STATE;
    }
    const int32_t invalid = m_senderHandle != nullptr ? NetSender::instance().beginRequest(m_senderHandle, 2, 0x7345, 5000, rejected) :
        m_handle != nullptr ? NetPeer::instance().clientBegin(m_handle, 2, 0x7345, 5000, &rejected) :
        m_sender->beginRequest(2, 0x7345, 5000, rejected);
    const int32_t begun = m_senderHandle != nullptr ? NetSender::instance().beginRequest(m_senderHandle, 1, 0x7345, 5000, m_request) :
        m_handle != nullptr ? NetPeer::instance().clientBegin(m_handle, 1, 0x7345, 5000, &m_request) :
        m_sender->beginRequest(1, 0x7345, 5000, m_request);
    if (invalid != NI_INVALID_ARGUMENT || rejected != 0 || begun != NI_OK)
    {
        m_failed = true;
    }
}

void NetGatewayClientTestProbe::onSessionResult(uint64_t generation, uint64_t requestId, uint32_t product, uint32_t type,
    uint32_t status, const uint8_t* bytes, uint32_t size)
{
    m_failed = m_failed || m_done || !m_ready || generation <= m_resultGeneration || generation <= m_closedGeneration ||
        generation != m_generation || requestId != m_request || product != 1 || type != 0x7345 ||
        status != NI_RPC_SUCCESS || size != m_payload.size() || bytes == nullptr;
    if (!m_failed && std::memcmp(bytes, m_payload.data(), m_payload.size()) != 0)
    {
        m_failed = true;
    }
    if (m_failed) { std::fprintf(stderr, "probe result mismatch generation=%llu expected=%llu request=%llu expected=%llu product=%u type=%u status=%u bytes=%u expected=%u\n",
        static_cast<unsigned long long>(generation), static_cast<unsigned long long>(m_generation), static_cast<unsigned long long>(requestId),
        static_cast<unsigned long long>(m_request), product, type, status, size, static_cast<unsigned>(m_payload.size())); }
    if (m_failed) { return; }
    if (m_rounds == 0) { m_firstResultGeneration = generation; }
    m_resultGeneration = generation;
    ++m_rounds;
    m_done = !m_recovery || m_rounds >= m_targetRounds;
    if (m_recovery && !m_failed)
    {
        std::printf("RECOVERY_ROUND count=%u generation=%llu request=%llu\n", m_rounds,
            static_cast<unsigned long long>(generation), static_cast<unsigned long long>(requestId));
        if (m_targetRounds == 3 && m_rounds == 2)
        {
            std::printf("RECOVERY_SECOND_READY {\"generation\":%llu,\"request\":%llu}\n",
                static_cast<unsigned long long>(generation), static_cast<unsigned long long>(requestId));
        }
        std::fflush(stdout);
    }
}

bool NetGatewayClientTestProbe::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    (void)generation;
    (void)frame;
    m_failed = true;
    return true;
}

void NetGatewayClientTestProbe::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    if (generation == 0 || generation <= m_closedGeneration || generation < m_generation ||
        (m_ready && generation != m_generation))
    {
        m_failed = true;
        std::fprintf(stderr, "probe close generation mismatch actual=%llu ready=%llu lastClosed=%llu\n",
            static_cast<unsigned long long>(generation), static_cast<unsigned long long>(m_generation),
            static_cast<unsigned long long>(m_closedGeneration));
        return;
    }
    m_closedGeneration = generation;
    if (m_recovery)
    {
        if (reason != 0) { ++m_closedCount; }
        std::printf("RECOVERY_CLOSED generation=%llu reason=%d detail=%d\n",
            static_cast<unsigned long long>(generation), reason, detail);
        std::fflush(stdout);
        m_ready = false;
        if (reason == NI_NOT_SUPPORTED || reason == NI_INVALID_ARGUMENT || (reason == 0 && !m_done)) { m_failed = true; }
        return;
    }
    m_failed = m_failed || !m_done || generation != m_generation || reason != 0;
    if (m_failed) { std::fprintf(stderr, "desktop service client closed: reason=%d detail=%d ready=%u sent=%u done=%u\n",
        reason, detail, m_ready ? 1U : 0U, m_sent ? 1U : 0U, m_done ? 1U : 0U); }
}

bool NetGatewayClientTestProbe::closedSuccessfully() const
{
    return m_done && !m_failed && m_generation != 0 && m_closedGeneration == m_generation;
}

void NetGatewayClientTestProbe::observerContract()
{
    // 每条反例拥有独立探针；只设置握手已确认的本地状态，不创建网络或共享内存。
    for (uint32_t scenario = 0; scenario < 4; ++scenario)
    {
        NetGatewayClientTestProbe probe;
        probe.m_recovery = true;
        probe.m_ready = true;
        probe.m_generation = 7;
        probe.m_request = 91;
        probe.onSessionResult(7, 91, 1, 0x7345, NI_RPC_SUCCESS, probe.m_payload.data(),
            static_cast<uint32_t>(probe.m_payload.size()));
        if (probe.m_failed || probe.m_done || probe.m_rounds != 1 || probe.m_firstResultGeneration != 7)
        {
            throw std::runtime_error("recovery observer rejected its first valid terminal");
        }
        if (scenario != 0) { probe.onSessionClosed(7, NI_TRUNCATED, 0); }
        if (scenario >= 2)
        {
            probe.m_generation = 8;
            probe.m_ready = true;
            probe.m_request = 92;
        }
        // 0同代重复、1关闭后迟到、2新代就绪后旧代迟到，均不得增加完成轮数。
        if (scenario < 3)
        {
            probe.onSessionResult(7, 91, 1, 0x7345, NI_RPC_SUCCESS, probe.m_payload.data(),
                static_cast<uint32_t>(probe.m_payload.size()));
            if (!probe.m_failed || probe.m_done || probe.m_rounds != 1 || probe.m_resultGeneration != 7)
            {
                throw std::runtime_error("recovery observer accepted a duplicate or stale terminal");
            }
        }
        else
        {
            probe.onSessionResult(8, 92, 1, 0x7345, NI_RPC_SUCCESS, probe.m_payload.data(),
                static_cast<uint32_t>(probe.m_payload.size()));
            if (probe.m_failed || !probe.m_done || probe.m_rounds != 2 || probe.m_closedCount != 1 ||
                probe.m_resultGeneration <= probe.m_firstResultGeneration)
            {
                throw std::runtime_error("recovery observer rejected a valid newer generation");
            }
            probe.onSessionResult(8, 92, 1, 0x7345, NI_RPC_SUCCESS, probe.m_payload.data(),
                static_cast<uint32_t>(probe.m_payload.size()));
            if (!probe.m_failed || probe.m_rounds != 2)
            {
                throw std::runtime_error("recovery observer accepted a duplicate final terminal");
            }
        }
    }
    // 独立关闭序列：允许每个不同失败尝试关闭一次，拒绝零代、陈旧、错代和重复终态。
    for (uint32_t scenario = 0; scenario < 8; ++scenario)
    {
        NetGatewayClientTestProbe probe;
        probe.m_recovery = scenario != 6;
        probe.m_ready = true;
        probe.m_generation = 7;
        probe.m_request = 91;
        probe.onSessionResult(7, 91, 1, 0x7345, NI_RPC_SUCCESS, probe.m_payload.data(),
            static_cast<uint32_t>(probe.m_payload.size()));
        if (probe.m_failed || probe.m_rounds != 1)
        {
            throw std::runtime_error("close observer valid result fixture failed");
        }
        if (scenario == 1) { probe.onSessionClosed(0, NI_TRUNCATED, 0); }
        else if (scenario == 2) { probe.onSessionClosed(6, NI_TRUNCATED, 0); }
        else if (scenario == 3) { probe.onSessionClosed(8, NI_TRUNCATED, 0); }
        else if (scenario == 6)
        {
            probe.onSessionClosed(7, NI_OK, 0);
            if (probe.m_failed) { throw std::runtime_error("normal close observer rejected valid close"); }
            probe.onSessionClosed(7, NI_OK, 0);
        }
        else
        {
            probe.onSessionClosed(7, NI_TRUNCATED, 0);
            if (probe.m_failed) { throw std::runtime_error("recovery observer rejected old generation close"); }
            if (scenario == 0) { probe.onSessionClosed(7, NI_TRUNCATED, 0); }
            else
            {
                probe.onSessionClosed(8, NI_TRUNCATED, 0);
                if (probe.m_failed) { throw std::runtime_error("recovery observer rejected a failed unready attempt"); }
                if (scenario == 4) { probe.onSessionClosed(8, NI_TRUNCATED, 0); }
                else
                {
                    if (scenario == 5) { probe.onSessionClosed(9, NI_TRUNCATED, 0); }
                    probe.m_generation = scenario == 5 ? 10 : 8;
                    probe.m_ready = true;
                    probe.m_request = 92;
                    probe.onSessionResult(probe.m_generation, 92, 1, 0x7345, NI_RPC_SUCCESS, probe.m_payload.data(),
                        static_cast<uint32_t>(probe.m_payload.size()));
                    if (scenario == 5)
                    {
                        if (probe.m_failed || !probe.m_done || probe.m_rounds != 2 || probe.m_closedCount != 3)
                        {
                            throw std::runtime_error("recovery observer rejected distinct failed attempts and valid recovery");
                        }
                        probe.onSessionClosed(10, NI_OK, 0);
                        if (probe.m_failed) { throw std::runtime_error("recovery observer rejected final cleanup close"); }
                    }
                }
            }
        }
        if (scenario != 5 && !probe.m_failed)
        {
            throw std::runtime_error("close observer accepted a zero stale mismatched duplicate or closed generation");
        }
    }
    // 业务完成不等于资源关闭；缺失、陈旧和错代的最终关闭不能报通过。
    for (uint32_t scenario = 0; scenario < 6; ++scenario)
    {
        NetGatewayClientTestProbe probe;
        probe.m_generation = 7;
        probe.m_done = scenario != 5;
        probe.m_failed = scenario == 4;
        probe.m_closedGeneration = scenario == 1 ? 0 : scenario == 2 ? 6 : scenario == 3 ? 8 : 7;
        if (probe.closedSuccessfully() != (scenario == 0))
        {
            throw std::runtime_error("client finalization observer accepted missing stale or invalid terminal");
        }
    }
    // 恢复中的不同失败尝试是合法的；最终超时、迟到或重复终态不能被shutdown掩盖。
    for (uint32_t scenario = 0; scenario < 7; ++scenario)
    {
        NetUnavailableServiceTestListener listener;
        listener.onSessionClosed(1, NI_NOT_FOUND, 0);
        listener.onSessionClosed(2, NI_NOT_FOUND, 0);
        if (listener.m_unexpected || listener.m_timeout)
        {
            throw std::runtime_error("unavailable observer rejected distinct recovery attempts");
        }
        if (scenario == 1) { listener.onSessionClosed(0, NI_TIMEOUT, 0); }
        else if (scenario == 2) { listener.onSessionClosed(2, NI_TIMEOUT, 0); }
        else if (scenario != 6)
        {
            listener.onSessionClosed(3, NI_TIMEOUT, scenario == 5 ? 1 : 0);
            if (scenario == 3) { listener.onSessionClosed(3, NI_TIMEOUT, 0); }
            if (scenario == 4) { listener.onSessionClosed(4, NI_NOT_FOUND, 0); }
        }
        if ((!listener.m_unexpected && listener.m_timeout) != (scenario == 0))
        {
            throw std::runtime_error("unavailable observer accepted missing duplicate stale or late terminal");
        }
    }
    NetGatewayManagedProbe::observerContract();
    NetGatewayServiceProbe::observerContract();
}

int NetGatewayClientTestProbe::childMain(int32_t pid)
{
    NetGatewayClientTestProbe probe;
    NetSenderTestClient<NetSender, NetSenderClient>& sender = NetSenderTestClient<NetSender, NetSenderClient>::instance();
    probe.m_sender = &sender;
    NetFacadeTestOwner<NetSenderTestClient<NetSender, NetSenderClient>*> owner(probe.m_sender, ReleaseProbeSharedSender);
    if (sender.prepareGateway() != NI_OK) { return 61; }
    int result = 63;
    try
    {
        NetSenderGatewayOptions options = {};
        options.m_localGatewayPid = 0;
        if (NetSenderDesktopBackend::configureGateway(sender, pid) != NI_OK)
        {
            throw std::runtime_error("desktop gateway backend configuration");
        }
        options.m_network.structSize = sizeof(options.m_network);
        options.m_network.version = 1;
        options.m_network.platform = 1;
        options.m_network.capabilities = 7;
        options.m_network.maxRequests = 8;
        options.m_network.maxChunk = 65536;
        options.m_network.handshakeTimeoutMs = 5000;
        options.m_network.tls.handshakeTimeoutMs = 5000;
        if (NetTransport::randomBytes(options.m_network.device, sizeof(options.m_network.device)) == NI_OK &&
            sender.connectServiceGateway(1, options, &probe) == NI_OK)
        {
            const auto started = std::chrono::steady_clock::now();
            while (!probe.m_done && !probe.m_failed &&
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count() < 9000)
            {
                sender.pollGateway();
                if (probe.m_ready && !probe.m_sent && !probe.m_failed)
                {
                    const int32_t sent = sender.sendRequest(probe.m_request, probe.m_payload.data(), static_cast<uint32_t>(probe.m_payload.size()));
                    if (sent == NI_OK) { probe.m_sent = true; }
                    else if (sent != NI_LIMIT_EXCEEDED) { probe.m_failed = true; }
                }
                CSystem::Sleep(1);
            }
            result = probe.m_done && !probe.m_failed && std::chrono::steady_clock::now() - started < std::chrono::seconds(9) ? 0 : 64;
        }
    }
    catch (...) { }
    const int32_t released = ReleaseProbeSharedSender(probe.m_sender);

    if (released != NI_OK || probe.m_sender != nullptr) { return 65; }
    if (result == 0 && probe.closedSuccessfully()) { std::puts("DESKTOP_SERVICE_CLIENT_PASS"); return 0; }
    return result == 0 ? 65 : result;
}

int NetGatewayClientTestProbe::facadeMain(int32_t pid)
{
    NetGatewayClientTestProbe probe;
    NetSender& sender = NetSender::instance();
    NetSenderClient* second = nullptr;
    NetFacadeTestOwner<NetSenderClient*> firstOwner(probe.m_senderHandle, ReleaseProbeSender);
    NetFacadeTestOwner<NetSenderClient*> secondOwner(second, ReleaseProbeSender);
    if (sender.createClient(probe.m_senderHandle) != NI_OK) { return 67; }
    bool passed = sender.createClient(second) == NI_OK && second != nullptr;
    passed = sender.destroyClient(second) == NI_OK && passed;
    passed = sender.prepareGateway(probe.m_senderHandle) == NI_OK && passed;
    const uint32_t publicType = 0x7345;
    passed = passed && sender.configureCompression(probe.m_senderHandle, &publicType, 1) == NI_OK;
    NetSenderGatewayOptions options = {};
    options.m_network.structSize = sizeof(options.m_network);
    options.m_network.version = 1;
    options.m_network.platform = 1;
    options.m_network.capabilities = 7;
    options.m_network.maxRequests = 8;
    options.m_network.maxChunk = 65536;
    options.m_network.handshakeTimeoutMs = 5000;
    options.m_network.tls.handshakeTimeoutMs = 5000;
    const int32_t randomStatus = NetTransport::randomBytes(options.m_network.device, sizeof(options.m_network.device));
    const int32_t configured = passed && randomStatus == NI_OK ?
        NetSenderDesktopBackend::configureGateway(probe.m_senderHandle, pid) : NI_INVALID_STATE;
    const int32_t connected = configured == NI_OK ?
        sender.connectServiceGateway(probe.m_senderHandle, 1, options, &probe) : NI_INVALID_STATE;
    if (!passed || randomStatus != NI_OK || configured != NI_OK || connected != NI_OK)
    {
        std::fprintf(stderr, "C++ facade start prepared=%u random=%d configured=%d connected=%d last=%d\n",
            passed ? 1U : 0U, randomStatus, configured, connected, sender.lastGatewayError(probe.m_senderHandle));
    }
    passed = passed && randomStatus == NI_OK && configured == NI_OK && connected == NI_OK;
    if (passed)
    {
        std::printf("CPP_SENDER_CONNECT_ACCEPTED automatic=%u generation=%llu ready=%u\n",
            pid == 0 ? 1U : 0U, static_cast<unsigned long long>(sender.gatewayGeneration(probe.m_senderHandle)),
            probe.m_ready ? 1U : 0U);
        std::fflush(stdout);
    }
    const auto started = std::chrono::steady_clock::now();
    while (passed && !probe.m_done && !probe.m_failed &&
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count() < 9000)
    {
        passed = sender.pollGateway(probe.m_senderHandle) >= 0;
        if (probe.m_ready && !probe.m_sent && !probe.m_failed)
        {
            const int32_t sent = sender.postRequest(probe.m_senderHandle, probe.m_request, probe.m_payload.data(),
                static_cast<uint32_t>(probe.m_payload.size()));
            if (sent == NI_OK) { probe.m_sent = true; }
            else if (sent != NI_LIMIT_EXCEEDED) { probe.m_failed = true; }
        }
        CSystem::Sleep(1);
    }
    uint64_t generation = 0;
    bool ready = false;
    const int32_t observed = sender.gatewayState(probe.m_senderHandle, generation, ready);
    if (!passed || !probe.m_done || probe.m_failed || observed != NI_OK || ready != 1 || generation != probe.m_generation)
    { std::fprintf(stderr, "C++ facade before-close passed=%u done=%u failed=%u state=%d ready=%d generation=%llu expected=%llu\n", passed ? 1U : 0U,
        probe.m_done ? 1U : 0U, probe.m_failed ? 1U : 0U, observed, ready, static_cast<unsigned long long>(generation), static_cast<unsigned long long>(probe.m_generation)); }
    passed = passed && probe.m_done && !probe.m_failed && observed == NI_OK && ready == 1 && generation == probe.m_generation &&
        std::chrono::steady_clock::now() - started < std::chrono::seconds(9);
    sender.closeGateway(probe.m_senderHandle, 0);
    while (sender.pollGateway(probe.m_senderHandle) == NI_READY) { CSystem::sleepPrecise(1); }
    const int32_t destroyed = sender.destroyClient(probe.m_senderHandle);
    if (destroyed != NI_OK || probe.m_failed) { std::fprintf(stderr, "C++ facade destroy=%d failed=%u\n", destroyed, probe.m_failed ? 1U : 0U); }
    passed = destroyed == NI_OK && passed && probe.closedSuccessfully();
    // 远端持有的旧共享内存映射在其后续poll才释放；资源尚占用时prepareGateway明确拒绝，测试有界重试。
    int32_t recreated = sender.createClient(second) == NI_OK ? NI_INVALID_STATE : NI_NO_MEMORY;
    const auto recreateStart = std::chrono::steady_clock::now();
    while (recreated == NI_INVALID_STATE && std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - recreateStart).count() < 3000)
    {
        recreated = sender.prepareGateway(second);
        if (recreated == NI_INVALID_STATE) { CSystem::sleepPrecise(1); }
    }
    const bool recreatedInTime = recreated == NI_OK && std::chrono::steady_clock::now() - recreateStart < std::chrono::seconds(3);
    const int32_t redestroyed = sender.destroyClient(second);
    if (!recreatedInTime || redestroyed != NI_OK) { std::fprintf(stderr, "C++ facade recreate=%d destroy=%d\n", recreated, redestroyed); passed = false; }
    if (!passed) { return 68; }
    std::printf("CPP_SENDER_CLIENT_PASS automatic=%u\n", pid == 0 ? 1U : 0U);
    return 0;
}

int NetGatewayClientTestProbe::recoveryMain(const std::string& target, bool desktop, uint32_t rounds)
{
    if (rounds != 2 && rounds != 3) { return 2; }
    NetGatewayClientTestProbe probe;
    probe.m_targetRounds = rounds;
    NetFacadeTestOwner<NetSenderTestClient<NetSender, NetSenderClient>*> senderOwner(probe.m_sender, ReleaseProbeSharedSender);
    NetFacadeTestOwner<NetPeerClientHandle> peerOwner(probe.m_handle, ReleaseProbePeer);
    probe.m_recovery = true;
    NetSenderTestClient<NetSender, NetSenderClient>& sender = NetSenderTestClient<NetSender, NetSenderClient>::instance();
    int32_t started = NI_INVALID_ARGUMENT;
    if (desktop)
    {
        probe.m_sender = &sender;
        if (target.empty() || target.find_first_not_of("0123456789") != std::string::npos || target.size() > 10) { return 2; }
        uint64_t pid = 0;
        for (char digit : target) { pid = pid * 10 + digit - '0'; }
        if (pid > INT32_MAX || sender.prepareGateway() != NI_OK) { return 2; }
        {
            NetSenderGatewayOptions options = {};
            options.m_localGatewayPid = 0;
            if (NetSenderDesktopBackend::configureGateway(sender, static_cast<int32_t>(pid)) != NI_OK)
            {
                throw std::runtime_error("desktop gateway backend configuration");
            }
            options.m_network.structSize = sizeof(options.m_network); options.m_network.version = 1;
            options.m_network.platform = 1; options.m_network.capabilities = 7; options.m_network.maxRequests = 8;
            options.m_network.maxChunk = 65536; options.m_network.handshakeTimeoutMs = 5000; options.m_network.tls.handshakeTimeoutMs = 5000;
            NetTransport::randomBytes(options.m_network.device, sizeof(options.m_network.device));
            started = sender.connectServiceGateway(1, options, &probe);
        }
    }
    else
    {
        std::vector<NetGatewayAddress> seeds;
        if (NetGatewayDiscovery::parseSeeds(target, seeds) != NI_OK || seeds.size() != 1)
        {
            return 2;
        }
        NetWorkClientCallbacks callbacks = {};
        callbacks.structSize = sizeof(callbacks); callbacks.version = 1; callbacks.context = &probe;
        // 借用context指向的探针；generation为当前代次，requests/chunk为协商额度；无返回值。
        callbacks.ready = [](void* context, uint64_t generation, uint32_t requests, uint32_t chunk) {
            static_cast<NetGatewayClientTestProbe*>(context)->onSessionReady(generation, requests, chunk); };
        // 借用context及bytes至返回；generation/id/product/type/status按独立预期核对，size为正文长度；无返回值。
        callbacks.result = [](void* context, uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
            uint32_t status, const uint8_t* bytes, uint32_t size) {
            static_cast<NetGatewayClientTestProbe*>(context)->onSessionResult(generation, id, product, type, status, bytes, size); };
        // 借用context和frame至返回，generation为输入所属代次；返回1已消费、0要求保留；探针另记异常。
        callbacks.frame = [](void* context, uint64_t generation, const NetInterfaceFrame* frame) -> int32_t {
            return static_cast<NetGatewayClientTestProbe*>(context)->onSessionFrame(generation, *frame) ? 1 : 0; };
        // 借用context至返回；generation为关闭代次，reason/detail为关闭原因及底层诊断；无返回值。
        callbacks.closed = [](void* context, uint64_t generation, int32_t reason, int32_t detail) {
            static_cast<NetGatewayClientTestProbe*>(context)->onSessionClosed(generation, reason, detail); };
        if (NetPeer::instance().clientCreate(&callbacks, &probe.m_handle) == NI_OK)
        {
            NetWorkClientOptions options = {};
            options.structSize = sizeof(options); options.version = 1; options.address = seeds[0].m_address.c_str(); options.port = seeds[0].m_port;
            options.platform = 2; options.capabilities = 7; options.maxRequests = 8; options.maxChunk = 65536;
            options.handshakeTimeoutMs = 5000; options.tls.handshakeTimeoutMs = 5000;
            NetTransport::randomBytes(options.device, sizeof(options.device));
            started = NetPeer::instance().clientConnectService(probe.m_handle, 1, &options);
        }
    }
    const int64_t maximumMilliseconds = rounds == 3 ? 45000 : 25000;
    const auto begin = std::chrono::steady_clock::now();
    while (started == NI_OK && !probe.m_failed && !probe.m_done &&
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count() < maximumMilliseconds)
    {
        if (desktop) { sender.pollGateway(); } else { NetPeer::instance().clientPoll(probe.m_handle); }
        if (probe.m_ready && !probe.m_sent && !probe.m_failed)
        {
            const int32_t sent = desktop ? sender.sendRequest(probe.m_request, probe.m_payload.data(), static_cast<uint32_t>(probe.m_payload.size())) :
                NetPeer::instance().clientSend(probe.m_handle, probe.m_request, probe.m_payload.data(), static_cast<uint32_t>(probe.m_payload.size()));
            if (sent == NI_OK) { probe.m_sent = true; }
            else if (sent != NI_LIMIT_EXCEEDED) { probe.m_failed = true; }
        }
        CSystem::Sleep(1);
    }
    // 固定业务阶段结论，再回收所有者；清理回调不能使超时转为成功。
    const bool completedBeforeCleanup = started == NI_OK && !probe.m_failed && probe.m_done && probe.m_rounds == rounds &&
        probe.m_closedCount >= rounds - 1 && probe.m_resultGeneration > probe.m_firstResultGeneration &&
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count() < maximumMilliseconds;
    int32_t released = NI_OK;
    if (desktop)
    {
        released = ReleaseProbeSharedSender(probe.m_sender);
    }
    else
    {
        NetPeer::instance().clientClose(probe.m_handle, 0);
        while (NetPeer::instance().clientPoll(probe.m_handle) == NI_READY) { CSystem::sleepPrecise(1); }
        released = ReleaseProbePeer(probe.m_handle);
    }
    if (released != NI_OK || probe.m_sender != nullptr || probe.m_handle != nullptr) { return 66; }
    if (!completedBeforeCleanup || !probe.closedSuccessfully() || probe.m_rounds != rounds ||
        probe.m_closedCount < rounds - 1 || probe.m_resultGeneration <= probe.m_firstResultGeneration) { return 66; }
    std::printf("RECOVERY_CLIENT_PASS desktop=%u generations=%llu closed=%u\n", desktop ? 1U : 0U,
        static_cast<unsigned long long>(probe.m_generation), probe.m_closedCount);
    return 0;
}
#ifdef _WIN32
/** 读取Windows计时频率，调用发生在计时批次之外
@return 有效的每秒计数；失败抛普通测试异常
*/
static uint64_t SenderSmallFrequency()
{
    LARGE_INTEGER frequency = {};
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0)
    {
        throw std::runtime_error("Small benchmark QPC frequency unavailable");
    }
    return static_cast<uint64_t>(frequency.QuadPart);
}
#endif

/** 返回本进程单调纳秒时间，Windows使用QPC避免v120标准时钟分辨率不足
@return 单调纳秒值；系统计时失败抛普通测试异常
*/
static uint64_t SenderSmallNow()
{
#ifdef _WIN32
    static const uint64_t frequency = SenderSmallFrequency();
    LARGE_INTEGER counter = {};
    if (!QueryPerformanceCounter(&counter) || counter.QuadPart < 0)
    {
        throw std::runtime_error("Small benchmark QPC unavailable");
    }
    const uint64_t ticks = static_cast<uint64_t>(counter.QuadPart);
    return ticks / frequency * UINT64_C(1000000000) +
        static_cast<uint64_t>((ticks % frequency) * 1000000000.0 / frequency);
#else
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}

NetSenderSmallPerformanceTest::NetSenderSmallPerformanceTest() :
m_client(nullptr), m_generation(0), m_body(1024), m_submitted(0), m_total(0), m_active(0),
m_failed(false), m_stopping(false), m_closed(0)
{
    for (uint32_t index = 0; index < 8; ++index)
    {
        m_requests[index] = 0; m_started[index] = 0; m_posted[index] = false;
    }
    for (uint32_t index = 0; index < m_body.size(); ++index)
    {
        m_body[index] = static_cast<uint8_t>(index * 31U + 17U);
    }
    m_latency.reserve(65536);
}

void NetSenderSmallPerformanceTest::onSessionReady(uint64_t generation, uint32_t maxRequests, uint32_t maxChunk)
{
    m_failed = m_failed || m_generation != 0 || generation == 0 || maxRequests < 8 || maxChunk < 1024;
    m_generation = generation;
}

void NetSenderSmallPerformanceTest::onSessionResult(uint64_t generation, uint64_t requestId, uint32_t product,
    uint32_t type, uint32_t status, const uint8_t* bytes, uint32_t size)
{
    uint32_t slot = 8;
    for (uint32_t index = 0; index < 8; ++index)
    {
        if (m_requests[index] == requestId && requestId != 0) { slot = index; break; }
    }
    if (slot == 8 || generation != m_generation || !m_posted[slot] || product != 1 || type != 0x7353 ||
        status != NI_RPC_SUCCESS || size != m_body.size() || bytes == nullptr ||
        std::memcmp(bytes, m_body.data(), m_body.size()) != 0 || m_active == 0 || m_latency.size() >= 65536)
    {
        m_failed = true;
        return;
    }
    m_latency.push_back(SenderSmallNow() - m_started[slot]);
    m_requests[slot] = 0;
    m_posted[slot] = false;
    --m_active;
    ++m_total;
}

bool NetSenderSmallPerformanceTest::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    (void)generation; (void)frame;
    m_failed = true;
    return true;
}

void NetSenderSmallPerformanceTest::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    ++m_closed;
    m_failed = m_failed || !m_stopping || m_closed != 1 || m_active != 0 ||
        generation != m_generation || reason != 0 || detail != 0;
}

bool NetSenderSmallPerformanceTest::sample(NetExecution& execution, uint32_t window, uint32_t sampleIndex)
{
    NetSender& sender = NetSender::instance();
    m_submitted = 0;
    m_latency.clear();
    const uint64_t started = SenderSmallNow();
    const uint64_t until = started + UINT64_C(1000000000);
    const uint64_t deadline = until + UINT64_C(5000000000);
    while (!m_failed)
    {
        execution.begin();
        const uint64_t now = SenderSmallNow();
        if (now >= deadline) { m_failed = true; break; }
        if (sender.pollGateway(m_client) < NI_OK) { m_failed = true; break; }
        for (uint32_t slot = 0; slot < window && !m_failed; ++slot)
        {
            if (m_requests[slot] == 0 && now < until && m_submitted < 65536)
            {
                m_started[slot] = SenderSmallNow();
                if (sender.beginRequest(m_client, 1, 0x7353, 5000, m_requests[slot]) != NI_OK ||
                    m_requests[slot] == 0) { m_failed = true; break; }
                ++m_active;
                ++m_submitted;
            }
            if (m_requests[slot] != 0 && !m_posted[slot])
            {
                const int32_t sent = sender.postRequest(m_client, m_requests[slot], m_body.data(),
                    static_cast<uint32_t>(m_body.size()));
                if (sent == NI_OK) { m_posted[slot] = true; }
                else if (sent != NI_LIMIT_EXCEEDED) { m_failed = true; break; }
            }
        }
        if (m_submitted == 65536 && now < until)
        {
            std::fputs("SENDER_SMALL_CAPACITY measurement sample exhausted before one second\n", stderr);
            m_failed = true;
            break;
        }
        if (now >= until && m_active == 0) { break; }
        if (execution.wait(1) < NI_OK) { m_failed = true; break; }
    }
    const uint64_t elapsed = SenderSmallNow() - started;
    if (m_failed || m_active != 0 || m_submitted == 0 || m_latency.size() != m_submitted || elapsed == 0)
    {
        return false;
    }
    if (sampleIndex != 0)
    {
        std::sort(m_latency.begin(), m_latency.end());
        std::printf("SENDER_SMALL_SAMPLE {\"window\":%u,\"sample\":%u,\"bodyBytes\":1024,\"responses\":%u,"
            "\"elapsedNs\":%llu,\"rps\":%.3f,\"p50Ns\":%llu,\"p95Ns\":%llu,\"p99Ns\":%llu}\n",
            window, sampleIndex, m_submitted, static_cast<unsigned long long>(elapsed),
            1000000000.0 * m_submitted / elapsed,
            static_cast<unsigned long long>(m_latency[m_latency.size() / 2]),
            static_cast<unsigned long long>(m_latency[m_latency.size() * 95 / 100]),
            static_cast<unsigned long long>(m_latency[m_latency.size() * 99 / 100]));
    }
    return true;
}

int NetSenderSmallPerformanceTest::run(bool waitCpu)
{
    NetExecution execution;
    if (execution.status() != NI_OK) { return 1; }
    NetExecutionScope scope(execution);
    NetSenderSmallPerformanceTest test;
    NetSender& sender = NetSender::instance();
    NetFacadeTestOwner<NetSenderClient*> owner(test.m_client, ReleaseProbeSender);
    NetSenderGatewayOptions options = {};
    options.m_network.structSize = sizeof(options.m_network); options.m_network.version = 1;
    options.m_network.platform = 1; options.m_network.capabilities = 7; options.m_network.maxRequests = 8;
    options.m_network.maxChunk = 65536; options.m_network.handshakeTimeoutMs = 5000;
    options.m_network.tls.handshakeTimeoutMs = 5000;
    bool passed = NetTransport::randomBytes(options.m_network.device, sizeof(options.m_network.device)) == NI_OK &&
        sender.createClient(test.m_client) == NI_OK && sender.prepareGateway(test.m_client) == NI_OK &&
        sender.connectServiceGateway(test.m_client, 1, options, &test) == NI_OK;
    if (passed)
    {
        std::puts("SENDER_SMALL_ACCEPTED ready=0");
        std::fflush(stdout);
    }
    if (passed && waitCpu) { passed = test.waitSamples(execution); }
    const uint64_t deadline = SenderSmallNow() + UINT64_C(10000000000);
    while (passed && !test.m_failed && test.m_generation == 0 && SenderSmallNow() < deadline)
    {
        execution.begin();
        passed = sender.pollGateway(test.m_client) >= NI_OK && execution.wait(1) >= NI_OK;
    }
    passed = passed && !test.m_failed && test.m_generation != 0;
    for (uint32_t window = 1; passed && window <= (waitCpu ? 1U : 8U); window *= 8)
    {
        for (uint32_t sample = 0; passed && sample <= (waitCpu ? 0U : 9U); ++sample)
        {
            passed = test.sample(execution, window, sample);
        }
    }
    test.m_stopping = true;
    sender.closeGateway(test.m_client, 0);
    passed = ReleaseProbeSender(test.m_client) == NI_OK && passed && !test.m_failed && test.m_closed == 1;
    if (!passed)
    {
        std::fprintf(stderr, "SENDER_SMALL_FAILED generation=%llu active=%u failure=%u closed=%u\n",
            static_cast<unsigned long long>(test.m_generation), test.m_active, test.m_failed ? 1U : 0U, test.m_closed);
        return 1;
    }
    std::printf("SENDER_SMALL_TOTAL responses=%llu bytes=%llu\nSENDER_SMALL_PASS\n",
        static_cast<unsigned long long>(test.m_total), static_cast<unsigned long long>(test.m_total * 1024));
    return 0;
}
bool NetSenderSmallPerformanceTest::waitSamples(NetExecution& execution)
{
#ifndef _WIN32
    (void)execution;
    std::fputs("SENDER_WAIT_CPU_NOT_VERIFIED platform lacks this Windows observation\n", stderr);
    return false;
#else
    NetSenderGatewaySupervisor supervisor;
    NetSenderGatewayRuntime runtime = {};
    if (supervisor.open(false) != NI_OK) { return false; }
    const uint64_t started = SenderSmallNow();
    while (!m_failed && runtime.m_managerPid == 0 && SenderSmallNow() - started < UINT64_C(1500000000))
    {
        execution.begin();
        if (NetSender::instance().pollGateway(m_client) < NI_OK || m_generation != 0 ||
            supervisor.query(runtime) != NI_OK || execution.wait(1) < NI_OK) { return false; }
    }
    if (runtime.m_guardPid == 0 || runtime.m_managerPid == 0 || (runtime.m_flags & 4) != 0) { return false; }
    HANDLE handles[3] = {nullptr, nullptr, nullptr};
    const uint32_t pids[3] = {CSystem::currentProcessPid(), runtime.m_guardPid, runtime.m_managerPid};
    bool passed = true;
    for (uint32_t index = 0; index < 3; ++index)
    {
        handles[index] = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pids[index]);
        passed = handles[index] != nullptr && passed;
    }
    /** 读取已打开实例句柄的内核与用户CPU时间，不枚举进程、不修改其调度
    @param [in] process 本例持有到采样结束的进程句柄
    @param [out] value 成功写100ns单位CPU累计时间
    @return 系统采样成功
    */
    const auto cpu = [](HANDLE process, uint64_t& value) -> bool {
        FILETIME created = {}, exited = {}, kernel = {}, user = {};
        if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) { return false; }
        value = ((static_cast<uint64_t>(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime) +
            ((static_cast<uint64_t>(user.dwHighDateTime) << 32) | user.dwLowDateTime);
        return true;
    };
    uint64_t samples[5][3] = {};
    uint64_t cycles[5][3] = {};
    uint64_t wall[5] = {};
    for (uint32_t sample = 0; passed && sample <= 5; ++sample)
    {
        uint64_t before[3] = {};
        ULONG64 beforeCycles[3] = {};
        for (uint32_t index = 0; index < 3; ++index)
        {
            passed = cpu(handles[index], before[index]) &&
                QueryProcessCycleTime(handles[index], &beforeCycles[index]) != FALSE && passed;
        }
        const uint64_t begin = SenderSmallNow();
        const uint64_t duration = sample == 0 ? UINT64_C(200000000) : UINT64_C(500000000);
        while (passed && SenderSmallNow() - begin < duration)
        {
            execution.begin();
            passed = NetSender::instance().pollGateway(m_client) >= NI_OK && !m_failed &&
                m_generation == 0 && m_total == 0 && m_closed == 0 && execution.wait(1) >= NI_OK;
        }
        const uint64_t elapsed = SenderSmallNow() - begin;
        for (uint32_t index = 0; index < 3; ++index)
        {
            uint64_t after = 0;
            ULONG64 afterCycles = 0;
            passed = cpu(handles[index], after) && after >= before[index] &&
                QueryProcessCycleTime(handles[index], &afterCycles) != FALSE &&
                afterCycles >= beforeCycles[index] && passed;
            if (sample != 0)
            {
                samples[sample - 1][index] = after - before[index];
                cycles[sample - 1][index] = afterCycles - beforeCycles[index];
            }
        }
        if (sample != 0) { wall[sample - 1] = elapsed; }
    }
    for (uint32_t index = 0; index < 3; ++index)
    {
        if (handles[index] != nullptr) { passed = CloseHandle(handles[index]) != FALSE && passed; }
    }
    if (!passed) { return false; }
    for (uint32_t sample = 0; sample < 5; ++sample)
    {
        std::printf("SENDER_WAIT_CPU {\"sample\":%u,\"wallNs\":%llu,\"senderCpu100ns\":%llu,"
            "\"guardCpu100ns\":%llu,\"managerCpu100ns\":%llu,\"senderSingleCorePercent\":%.3f,"
            "\"guardSingleCorePercent\":%.3f,\"managerSingleCorePercent\":%.3f,"
            "\"senderCycles\":%llu,\"guardCycles\":%llu,\"managerCycles\":%llu}\n",
            sample + 1, static_cast<unsigned long long>(wall[sample]),
            static_cast<unsigned long long>(samples[sample][0]), static_cast<unsigned long long>(samples[sample][1]),
            static_cast<unsigned long long>(samples[sample][2]), samples[sample][0] * 10000.0 / wall[sample],
            samples[sample][1] * 10000.0 / wall[sample], samples[sample][2] * 10000.0 / wall[sample],
            static_cast<unsigned long long>(cycles[sample][0]), static_cast<unsigned long long>(cycles[sample][1]),
            static_cast<unsigned long long>(cycles[sample][2]));
    }
    std::puts("SENDER_WAIT_SAMPLES_DONE ready=0");
    std::fflush(stdout);
    return true;
#endif
}