#include "AccountGatewayRelay.h"
#include "../../AccountServer/AccountServer/AccountServerExecution.h"
#include <CSystem/CSystemAPI.h>
#include <CStringManager/CStringManagerAPI.h>
#include <cstdio>
#include <map>
#ifdef ACCOUNT_GATEWAY_FIXTURES
#include "../../NetGatewayTest/NetGatewayTest/NetGatewayProcessSystem.h"
#include "../../NetServerManager/NetServerManager/NetServerEnrollment.h"
#endif

AccountGatewayRelay::AccountGatewayRelay(NetSenderService& service) : m_service(service), m_proxy(service), m_closed(false)
{
}

AccountGatewayRelay::~AccountGatewayRelay()
{
    m_service.shutdown();
}

void AccountGatewayRelay::onServiceReady(uint64_t endpoint)
{
    std::printf("ACCOUNT_RELAY_READY endpoint=%llu pid=%u\n", static_cast<unsigned long long>(endpoint), CSystem::currentProcessPid());
    std::fflush(stdout);
}

bool AccountGatewayRelay::onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    return m_proxy.accept(frame, origin);
}

void AccountGatewayRelay::onServiceClosed(int32_t reason)
{
    (void)reason;
    m_closed = true;
}

int AccountGatewayRelay::run(const std::vector<std::string>& arguments)
{
#ifndef ACCOUNT_GATEWAY_FIXTURES
    (void)arguments;
    std::fputs("Rebuild AccountServerTest with isolated gateway fixtures enabled\n", stderr);
    return 2;
#else
    if (NetGatewayProcessSystem::scope().empty())
    {
        return 2;
    }
    std::map<std::string, std::string> options;
    for (const auto& item : arguments)
    {
        const size_t split = item.find('=');
        if (split == std::string::npos || !options.emplace(item.substr(0, split), item.substr(split + 1)).second)
        {
            return 2;
        }
    }
    if (options.size() != 4 || !options.count("--account-test-relay") || !options.count("--gateway-pid") ||
        !options.count("--run-for-ms") || !options.count("--stop-file"))
        {
            return 2;
        }
    for (const char* key : {"--account-test-relay", "--gateway-pid", "--run-for-ms"})
        if (options[key].empty() || options[key].size() > 10 || options[key].find_first_not_of("0123456789") != std::string::npos)
        {
            return 2;
        }
    const uint64_t product = std::stoull(options["--account-test-relay"]);
    const uint64_t pid = std::stoull(options["--gateway-pid"]);
    const uint64_t duration = std::stoull(options["--run-for-ms"]);
    if (product < 100 || product > 103 || pid == 0 || pid > INT32_MAX || duration == 0 || duration > 86400000 ||
        options["--stop-file"].empty())
        {
            return 2;
        }
    if (AccountServerExecution::configure() != NI_OK)
    {
        return 3;
    }
    NetExecution execution;
    if (execution.status() != NI_OK)
    {
        return 3;
    }
    NetExecutionScope hostScope(execution);
    NetSenderExecutionScope senderScope(execution);
    NetSenderLocalInbox inbox;
    ProcessWork& work = NetSenderDesktopBackend::processWork();
    if (!work.canStartExclusiveReceive() || !work.addProcessReceiveCallback(&inbox))
    {
        return 3;
    }
    int result = 0;
    try
    {
        if (!work.initReceive(16452, 64))
        {
            result = 3;
        }
        else
        {
            NetSenderService service(inbox);
            AccountGatewayRelay relay(service);
            result = service.connectManaged(static_cast<int32_t>(pid), static_cast<uint32_t>(product),
                NetServerEnrollment::proof, nullptr, &relay, 64, 1, 256);
            const uint64_t started = NetInterface::monotonicMilliseconds();
            while (result == NI_OK && NetInterface::monotonicMilliseconds() - started < duration &&
                !CSystem::fileExists(CStringManager::Utf8ToUnicode(options["--stop-file"])))
            {
                execution.begin();
                if (!service.poll() || relay.m_closed)
                {
                    result = NI_TRUNCATED; break;
                }
                relay.m_proxy.poll();
                if (!relay.m_proxy.valid())
                {
                    result = NI_PROTOCOL_ERROR; break;
                }
                if (execution.wait(10) != NI_OK)
                {
                    result = NI_INVALID_STATE; break;
                }
            }
            service.shutdown();
        }
    }
    catch (...)
    {
        result = NI_INVALID_STATE;
    }
    while (!work.uninitReceiveCallback(&inbox))
    {
        CSystem::sleepPrecise(1);
    }
    return result == NI_OK ? 0 : 3;
#endif
}