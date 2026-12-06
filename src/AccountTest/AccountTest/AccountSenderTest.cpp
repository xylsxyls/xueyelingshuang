#include "AccountSenderTest.h"
#include "AccountTestMessage.h"
#include <Account/AccountAPI.h>
#include <stdexcept>
#ifndef __EMSCRIPTEN__
#include <thread>
#endif

AccountPostOnlyProbe::AccountPostOnlyProbe(Account& account, uint32_t product) :
m_account(account), m_product(product), m_client(7), m_next(0), m_cancelled(0), m_posts(0), m_mode(0), m_applied(ACCOUNT_INVALID)
{
    AccountTestMessage response;
    response.writeResult(ACCOUNT_OK);
    response.writeInt(ACCOUNT_FIELD_PRODUCT, product);
    if (!response.encode(m_response))
    {
        throw std::runtime_error("response fixture encoding failed");
    }
}

int32_t AccountPostOnlyProbe::beginRequest(int* client, uint32_t product, uint32_t operation, uint32_t timeout, uint64_t& id)
{
    if (client != &m_client || product != m_product || operation != ACCOUNT_QUERY_CHANNELS || timeout != 1234)
    {
        return NI_INVALID_ARGUMENT;
    }
    id = ++m_next;
    return NI_OK;
}

int32_t AccountPostOnlyProbe::postRequest(int* client, uint64_t id, const uint8_t* bytes, uint32_t size)
{
    ++m_posts;
    if (client != &m_client || !bytes || !size || id != m_next)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (m_mode == 1)
    {
        return NI_LIMIT_EXCEEDED;
    }
    if (m_mode == 2)
    {
        throw std::runtime_error("injected submit exception");
    }
    if (m_mode == 3)
    {
        return NI_OK;
    }
    m_applied = m_account.applyResponse(1, id, ACCOUNT_QUERY_CHANNELS, true, m_response.data(), static_cast<uint32_t>(m_response.size()));
    return NI_OK;
}

int32_t AccountPostOnlyProbe::cancelRequest(int* client, uint64_t id)
{
    if (client != &m_client || id != m_next)
    {
        return NI_INVALID_ARGUMENT;
    }
    m_cancelled = id;
    return NI_OK;
}

AccountSendProbe::AccountSendProbe(Account& account, uint32_t product) : AccountPostOnlyProbe(account, product), m_sends(0)
{
}

int32_t AccountSendProbe::sendRequest(int* client, uint64_t id, const uint8_t* bytes, uint32_t size)
{
    ++m_sends;
    return postRequest(client, id, bytes, size);
}

int RunAccountSenderContract()
{
    Account account;
    if (account.init(101) != ACCOUNT_OK || account.setConnection(1) != ACCOUNT_OK)
    {
        return 1;
    }
    AccountPostOnlyProbe post(account, 101);
    AccountNetSenderAdapter<AccountPostOnlyProbe, int> binding(post, &post.m_client);
    if (binding.bind(account) != NI_OK)
    {
        return 2;
    }
    uint64_t id = 0;
    if (account.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) != NI_OK || id != 1 || post.m_posts != 1 ||
        post.m_applied != ACCOUNT_OK || post.m_cancelled != 0 || account.cancel(id) != ACCOUNT_NOT_FOUND)
        {
            return 3;
        }
    if (account.bindSender(nullptr) != NI_OK || account.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) != NI_INVALID_STATE || id != 0)
    {
        return 4;
    }
    AccountSendProbe send(account, 101);
    send.m_next = 1;
    AccountNetSenderAdapter<AccountSendProbe, int> parallel(send, &send.m_client, true);
    if (parallel.bind(account) != NI_OK || account.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) != NI_OK ||
        id != 2 || send.m_sends != 1 || send.m_applied != ACCOUNT_OK)
        {
            return 5;
        }
    AccountNetSenderAdapter<AccountSendProbe, int> serial(send, &send.m_client, false);
    if (serial.bind(account) != NI_OK || account.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) != NI_OK ||
        id != 3 || send.m_sends != 1 || send.m_posts != 2)
        {
            return 6;
        }
    AccountNetSenderAdapter<AccountPostOnlyProbe, int> invalid(post, nullptr);
    if (invalid.bind(account) != NI_INVALID_ARGUMENT || account.bindSender(nullptr) != NI_OK)
    {
        return 7;
    }
    return 0;
}

int RunAccountSenderFailures()
{
    Account account;
    if (account.init(101) != ACCOUNT_OK || account.setConnection(1) != ACCOUNT_OK)
    {
        return 1;
    }
    AccountPostOnlyProbe probe(account, 101);
    AccountNetSenderAdapter<AccountPostOnlyProbe, int> binding(probe, &probe.m_client);
    if (binding.bind(account) != NI_OK)
    {
        return 2;
    }
    for (uint32_t index = 0; index < 64; ++index)
    {
        probe.m_mode = index % 2 + 1;
        uint64_t id = 0;
        const int32_t expected = probe.m_mode == 1 ? NI_LIMIT_EXCEEDED : NI_NO_MEMORY;
        if (account.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) != expected || id != index + 1 ||
            probe.m_cancelled != id || probe.m_posts != index + 1 || account.cancel(id) != ACCOUNT_NOT_FOUND)
            {
                return 3;
            }
    }
    probe.m_mode = 3;
    uint64_t id = 0;
    if (account.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) != NI_OK || account.bindSender(nullptr) != NI_INVALID_STATE)
    {
        return 4;
    }
    if (account.cancel(id) != ACCOUNT_OK || account.bindSender(nullptr) != NI_OK || probe.m_cancelled != 64)
    {
        return 5;
    }
    if (binding.bind(account) != NI_OK)
    {
        return 6;
    }
    probe.m_mode = 0;
    if (account.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) != NI_OK || probe.m_applied != ACCOUNT_OK)
    {
        return 7;
    }
    if (account.bindSender(nullptr) != NI_OK)
    {
        return 8;
    }
    return 0;
}

/** 在自己的实例上重复提交并立即结算；参数指定隔离产品与结果位置 */
static void StressAccountOwner(uint32_t product, int* result)
{
    *result = 1;
    try
    {
        Account account;
        if (account.init(product) != ACCOUNT_OK || account.setConnection(1) != ACCOUNT_OK)
        {
            return;
        }
        AccountPostOnlyProbe probe(account, product);
        AccountNetSenderAdapter<AccountPostOnlyProbe, int> binding(probe, &probe.m_client);
        if (binding.bind(account) != NI_OK)
        {
            return;
        }
        for (uint64_t index = 1; index <= 10000; ++index)
        {
            uint64_t id = 0;
            if (account.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) != NI_OK || id != index || probe.m_applied != ACCOUNT_OK)
            {
                return;
            }
        }
        if (account.bindSender(nullptr) != NI_OK)
        {
            return;
        }
        *result = 0;
    }
    catch (...)
    {
        *result = 2;
    }
}

int RunAccountIndependentStress()
{
    int results[8] = {};
#ifndef __EMSCRIPTEN__
    std::vector<std::thread> threads;
    threads.reserve(8);
    try
    {
        for (uint32_t index = 0; index < 8; ++index)
        {
            threads.emplace_back(StressAccountOwner, 100 + index, &results[index]);
        }
    }
    catch (...)
    {
        for (auto& thread : threads)
        {
            thread.join();
        }
        return 9;
    }
    for (auto& thread : threads)
    {
        thread.join();
    }
#else
    for (uint32_t index = 0; index < 8; ++index)
    {
        StressAccountOwner(100 + index, &results[index]);
    }
#endif
    for (uint32_t index = 0; index < 8; ++index)
    {
        if (results[index])
        {
            return index + 1;
        }
    }
    return 0;
}