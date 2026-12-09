
#include "LumaPlayerServerTest.h"
#include "CSystem/CSystemAPI.h"
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

LumaGatewayRpcProbe::LumaGatewayRpcProbe() :
m_ready(false),
m_failed(false),
m_stopping(false),
m_generation(0),
m_results(0)
{

}

void LumaGatewayRpcProbe::onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk)
{
    m_ready = true;
    m_generation = generation;
    if (generation == 0 || requests == 0 || chunk < 1024)
    {
        m_failed = true;
    }
}

void LumaGatewayRpcProbe::onSessionResult(uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
    uint32_t status, const uint8_t* data, uint32_t size)
{
    (void)data;
    const auto found = m_expected.find(id);
    if (generation != m_generation || product != LUMA_PLAYER_PRODUCT || found == m_expected.end() ||
        found->second.first != type || found->second.second != status || size != 0)
    {
        std::fprintf(stderr, "Unexpected gateway reply: product=%u type=%u status=%u bytes=%u\n",
            product, type, status, size);
        m_failed = true;
        return;
    }
    m_expected.erase(found);
    ++m_results;
}

bool LumaGatewayRpcProbe::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    (void)generation;
    (void)frame;
    m_failed = true;
    return true;
}

void LumaGatewayRpcProbe::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    (void)generation;
    if (!m_stopping)
    {
        std::printf("Unexpected close reason=%d detail=%d\n", reason, detail);
        m_failed = true;
    }
}

bool LumaGatewayRpcProbe::run(int32_t gatewayPid)
{
    NetSender& sender = NetSender::instance();
    NetSenderClient* client = nullptr;
    NetExecution execution;
    NetExecutionScope hostScope(execution);
    NetSenderExecutionScope scope(execution);
    int32_t result = execution.status();
    if (result == NI_OK)
    {
        result = sender.configureWorkers(1);
    }
    if (result == NI_OK)
    {
        result = sender.createClient(client);
    }
    if (result == NI_OK)
    {
        result = sender.prepareGateway(client);
    }
    NetSenderGatewayOptions options = {};
    options.m_localGatewayPid = 0;
    if (result == NI_OK)
    {
        result = sender.backend().configureGateway(client, gatewayPid);
    }
    options.m_network.structSize = sizeof(options.m_network);
    options.m_network.version = 1;
    options.m_network.platform = 1;
    options.m_network.capabilities = 7;
    options.m_network.maxRequests = 8;
    options.m_network.maxChunk = 65536;
    options.m_network.handshakeTimeoutMs = 5000;
    options.m_network.tls.handshakeTimeoutMs = 5000;
    if (result == NI_OK)
    {
        result = CSystem::secureRandomBytesCallback(nullptr, options.m_network.device, sizeof(options.m_network.device));
    }
    if (result == NI_OK)
    {
        result = sender.connectServiceGateway(client, LUMA_PLAYER_PRODUCT, options, this);
    }
    const auto started = std::chrono::steady_clock::now();
    bool submitted = false;
    while (result == NI_OK && !m_failed && m_results < 3 &&
        std::chrono::steady_clock::now() - started < std::chrono::seconds(10))
    {
        execution.begin();
        if (sender.pollGateway(client) != NI_READY)
        {
            m_failed = true;
            break;
        }
        if (m_ready && !submitted)
        {
            submitted = true;
            uint64_t otherProductRequest = 0;
            if (sender.beginRequest(client, PROJECT_PDF_READER, ACCOUNT_QUERY_STATE, 3000, otherProductRequest) !=
                NI_INVALID_ARGUMENT || otherProductRequest != 0)
            {
                m_failed = true;
                break;
            }
            // 两个未知业务请求应分别失败；取消的预留号不得破坏另外两个请求。
            for (uint32_t index = 0; index < 3 && result == NI_OK; ++index)
            {
                uint64_t id = 0;
                const uint32_t type = 12345 + index;
                result = sender.beginRequest(client, LUMA_PLAYER_PRODUCT, type, 3000, id);
                if (result == NI_OK)
                {
                    m_expected[id] = std::make_pair(type, static_cast<uint32_t>(index == 2 ? NI_RPC_CANCELLED : NI_RPC_FAILED));
                    result = index == 2 ? sender.cancelRequest(client, id) : sender.postRequest(client, id, nullptr, 0);
                }
            }
        }
        CSystem::sleepPrecise(2);
    }
    uint64_t generation = 0;
    bool ready = false;
    if (result == NI_OK)
    {
        result = sender.gatewayState(client, generation, ready);
    }
    const bool passed = result == NI_OK && !m_failed && m_results == 3 && m_expected.empty() && ready && generation == m_generation;
    m_stopping = true;
    if (client)
    {
        sender.uninitGateway(client);
        for (;;)
        {
            execution.begin();
            if (sender.pollGateway(client) == NI_OK && sender.destroyClient(client) == NI_OK)
            {
                break;
            }
            CSystem::sleepPrecise(1);
        }
    }
    int32_t previous = NI_OK;
    for (;;)
    {
        const int32_t control = sender.pollGatewayControl();
        if (control == NI_OK)
        {
            break;
        }
        if (control < NI_OK && control != previous)
        {
            std::fprintf(stderr, "Gateway cleanup pending, result=%d\n", control);
        }
        previous = control;
        CSystem::sleepPrecise(control == NI_READY ? 1 : 20);
    }

    std::printf("%s desktop IPC -> gateway -> LumaPlayerServer: product isolation, failures/cancel=%u/3\n",
        passed && !m_failed ? "PASS" : "FAIL", m_results);
    return passed && !m_failed;
}

int main(int argc, char** argv)
{
    int32_t gatewayPid = 0;
    if (argc != 1)
    {
        const char* prefix = "--gateway-pid=";
        if (argc != 2 || std::strncmp(argv[1], prefix, std::strlen(prefix)) != 0)
        {
            std::fputs("Usage: LumaPlayerServerTest [--gateway-pid=POSITIVE_PID]\n", stderr);
            return 2;
        }
        const char* number = argv[1] + std::strlen(prefix);
        errno = 0;
        char* end = nullptr;
        const long parsed = std::strtol(number, &end, 10);
        if (*number == 0 || std::strspn(number, "0123456789") != std::strlen(number) ||
            errno != 0 || *end != 0 || parsed <= 0 || parsed > INT32_MAX)
        {
            return 2;
        }
        gatewayPid = static_cast<int32_t>(parsed);
    }
    // 账号协议保留区独立给定期望，事件、越界操作禁止转交账号服务。
    for (uint32_t type = 39999; type <= 40020; ++type)
    {
        const bool expected = type >= 40000 && type <= 40019 && type != 40017;
        if (LumaPlayerServiceTask::isAccountRequest(type) != expected)
        {
            std::fprintf(stderr, "FAIL account route %u\n", type);
            return 1;
        }
    }
    std::puts("PASS account routing 22/22");
    if (gatewayPid != 0)
    {
        LumaGatewayRpcProbe probe;
        return probe.run(gatewayPid) ? 0 : 1;
    }
    return 0;
}
