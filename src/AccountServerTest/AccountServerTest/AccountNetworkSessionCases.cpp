#include "AccountNetworkSessionCases.h"
#include "AccountServerTest.h"
#include "AccountDatabaseTestCases.h"
#include "Config.h"
#include "Cini/CiniAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "MysqlCpp/MysqlCppAPI.h"
#include <sstream>

bool AccountNetworkSessionCases::state(AccountNetworkFixture& fixture, AccountNetworkClient& client,
    int32_t expected, const char* label, std::string& error)
{
    if (!AccountNetworkTestCases::exchange(fixture, client, ACCOUNT_QUERY_STATE, {}, expected, nullptr, error))
    {
        error = std::string(label) + ": " + error;
        return false;
    }
    return true;
}

bool AccountNetworkSessionCases::serverResult(AccountNetworkFixture& fixture,
    const std::vector<AccountNetworkClient*>& clients, const std::shared_ptr<AccountNetworkRequest>& request,
    int32_t expected, std::string& error)
{
    if (!request || !request->m_prepared || request->m_submission != NI_OK ||
        !fixture.wait(clients, request) || request->m_transport != NI_RPC_SUCCESS)
    {
        error = "session request did not reach a real successful RPC terminal: " + fixture.error();
        return false;
    }
    AccountTestMessage response;
    if (!response.parse(request->m_response) || response.number(ACCOUNT_FIELD_RESULT) != expected || !response.good())
    {
        error = CStringManager::Format("session operation=%u server result differs from expected=%d sdk=%d",
            request->m_operation, expected, request->m_result);
        return false;
    }
    return true;
}

bool AccountNetworkSessionCases::setEnabled(const std::string& path, const std::string& uid, int32_t enabled)
{
    Cini ini(path, true);
    MysqlCppConfig options;
    options.m_ip = ini.readIni("Host", "MySQL");
    options.m_port = std::stoi(ini.readIni("Port", "MySQL"));
    options.m_account = ini.readIni("User", "MySQL");
    options.m_password = ini.readIni("Password", "MySQL");
    options.m_dbName = ini.readIni("Database", "MySQL");
    options.m_autoCommit = true;
    options.m_autoReconnect = false;
    options.m_connectTimeoutSeconds = options.m_readTimeoutSeconds = options.m_writeTimeoutSeconds = 2;
    if (options.m_ip != "127.0.0.1" || options.m_port == 3306 || options.m_port <= 0 ||
        options.m_dbName.compare(0, 13, "account_test_") != 0 || uid.empty() || (enabled != 0 && enabled != 1))
    {
        return false;
    }
    MysqlCpp database;
    if (!database.connect(options))
    {
        return false;
    }
    const auto statement = database.prepare("UPDATE account_users SET enabled=? WHERE user_id=?");
    if (!statement)
    {
        return false;
    }
    statement->setInt(0, enabled);
    statement->setString(1, uid);
    const MysqlCppExecuteResult result = database.executeUpdate(statement);
    return result.m_success && result.m_affectedRows == 1;
}

bool AccountNetworkSessionCases::disabled(const std::string& path, std::string& error)
{
    AccountNetworkFixture fixture(path);
    AccountNetworkClient owner(AccountNativeFunctions());
    AccountNetworkClient sibling(AccountNativeFunctions(), true);
    AccountNetworkClient product(AccountNativeFunctions());
    AccountNetworkClient control(AccountNativeFunctions());
    const std::vector<AccountNetworkClient*> clients = {&owner, &sibling, &product, &control};
    if (!fixture.start({101, 103}) || !fixture.connect(owner, 101, 0x91) ||
        !fixture.connect(sibling, 101, 0x91) || !fixture.connect(product, 103, 0x92) ||
        !fixture.connect(control, 101, 0x93))
    {
        error = fixture.error();
        return false;
    }
    const auto credentials = AccountNetworkTestCases::credentials(CSystem::GetName(path, 3));
    if (!AccountNetworkTestCases::exchange(fixture, owner, ACCOUNT_REGISTER_PASSWORD, credentials, ACCOUNT_OK, nullptr, error) ||
        !AccountNetworkTestCases::exchange(fixture, sibling, ACCOUNT_LOGIN_PASSWORD, credentials, ACCOUNT_OK, nullptr, error) ||
        !AccountNetworkTestCases::exchange(fixture, product, ACCOUNT_LOGIN_PASSWORD, credentials, ACCOUNT_OK, nullptr, error) ||
        !AccountNetworkTestCases::exchange(fixture, control, ACCOUNT_REGISTER_PASSWORD,
            AccountNetworkTestCases::credentials(CSystem::GetName(path, 3) + "_control"), ACCOUNT_OK, nullptr, error))
    {
        return false;
    }
    std::string uid;
    if (!AccountNetworkTestCases::identity(owner, uid))
    {
        error = "disabled fixture has no real UID";
        return false;
    }
    const auto query = owner.prepare(ACCOUNT_QUERY_STATE, {}, 10000);
    const auto vip = owner.prepare(ACCOUNT_REQUIRE_VIP, {}, 10000);
    const auto refresh = owner.prepare(ACCOUNT_REFRESH_SESSION, {}, 10000);
    const auto otherProduct = product.prepare(ACCOUNT_QUERY_STATE, {}, 10000);
    const auto logout = sibling.prepare(ACCOUNT_LOGOUT, {}, 10000);
    const auto oldQuery = sibling.prepare(ACCOUNT_QUERY_STATE, {}, 10000);
    if (!setEnabled(path, uid, 0) || !AccountNetworkTestCases::scalar(path, "SELECT COUNT(*) FROM account_users WHERE enabled=0", 1))
    {
        error = "isolated disable fixture did not commit exactly one account";
        return false;
    }
    const std::shared_ptr<AccountNetworkRequest> requests[] = {query, vip, refresh};
    for (const auto& request : requests)
    {
        if (owner.submit(request) != NI_OK || !serverResult(fixture, clients, request, ACCOUNT_UNAUTHORIZED, error))
        {
            return false;
        }
    }
    if (product.submit(otherProduct) != NI_OK || !serverResult(fixture, clients, otherProduct, ACCOUNT_UNAUTHORIZED, error) ||
        !AccountNetworkTestCases::exchange(fixture, owner, ACCOUNT_LOGIN_PASSWORD, credentials, ACCOUNT_UNAUTHORIZED, nullptr, error) ||
        !AccountNetworkTestCases::exchange(fixture, control, ACCOUNT_QUERY_STATE, {}, ACCOUNT_OK, nullptr, error) ||
        sibling.submit(logout) != NI_OK || !serverResult(fixture, clients, logout, ACCOUNT_OK, error))
    {
        return false;
    }
    if (!setEnabled(path, uid, 1) || sibling.submit(oldQuery) != NI_OK ||
        !serverResult(fixture, clients, oldQuery, ACCOUNT_UNAUTHORIZED, error) ||
        !AccountNetworkTestCases::exchange(fixture, owner, ACCOUNT_LOGIN_PASSWORD, credentials, ACCOUNT_OK, nullptr, error))
    {
        if (error.empty())
        {
            error = "enable did not preserve the committed logout boundary";
        }
        return false;
    }
    std::string restored;
    if (!AccountNetworkTestCases::identity(owner, restored) || restored != uid)
    {
        error = "re-enabled account changed UID";
        return false;
    }
    for (auto* client : clients)
    {
        if (!client->close())
        {
            error = client->error();
            return false;
        }
    }
    return fixture.stop() && AccountNetworkFixture::write(fixture.directory() + "/disabled.txt",
        "PASS real query/VIP/refresh/login rejected while disabled; other account unaffected; committed logout not revived.\n"
        "SQL fixture only; no administrator API or SQL-generated notification claimed.\n");
}

bool AccountNetworkSessionCases::instances(const std::string& path, std::string& error)
{
    AccountNetworkFixture first(path, "first");
    AccountNetworkFixture second(path, "second");
    AccountNetworkClient a(AccountNativeFunctions());
    AccountNetworkClient b(AccountNativeFunctions(), true);
    AccountNetworkClient phone(AccountNativeFunctions());
    AccountNetworkClient product(AccountNativeFunctions());
    const std::vector<AccountNetworkClient*> clients = {&a, &b, &phone, &product};
    if (!first.start({101}) || !second.start({101, 103}) || !first.connect(a, 101, 0xa1) ||
        !second.connect(b, 101, 0xa1) || !first.connect(phone, 101, 0xa2, 2) || !second.connect(product, 103, 0xa3))
    {
        error = first.error() + second.error();
        return false;
    }
    const auto credentials = AccountNetworkTestCases::credentials(CSystem::GetName(path, 3));
    if (!AccountNetworkTestCases::exchange(first, a, ACCOUNT_REGISTER_PASSWORD, credentials, ACCOUNT_OK, nullptr, error) ||
        !AccountNetworkTestCases::exchange(first, phone, ACCOUNT_LOGIN_PASSWORD, credentials, ACCOUNT_OK, nullptr, error) ||
        !AccountNetworkTestCases::exchange(second, product, ACCOUNT_LOGIN_PASSWORD, credentials, ACCOUNT_OK, nullptr, error))
    {
        return false;
    }
    if (!a.close() || !second.connect(a, 101, 0xa1) || !state(second, a, ACCOUNT_OK, "original-credential-on-B", error))
    {
        if (error.empty())
        {
            error = second.error();
        }
        return false;
    }
    const auto beforeRefresh = a.prepare(ACCOUNT_QUERY_STATE, {}, 10000);
    if (!AccountNetworkTestCases::exchange(second, a, ACCOUNT_REFRESH_SESSION, {}, ACCOUNT_OK, nullptr, error) ||
        a.submit(beforeRefresh) != NI_OK || !serverResult(second, clients, beforeRefresh, ACCOUNT_UNAUTHORIZED, error) ||
        !state(second, a, ACCOUNT_OK, "refreshed-on-B", error) || !a.close() || !first.connect(a, 101, 0xa1) ||
        !state(first, a, ACCOUNT_OK, "B-refreshed-credential-on-A", error))
    {
        return false;
    }
    const auto afterLogout = a.prepare(ACCOUNT_QUERY_STATE, {}, 10000);
    const auto lateLogout = a.prepare(ACCOUNT_LOGOUT, {}, 10000);
    if (!AccountNetworkTestCases::exchange(second, b, ACCOUNT_LOGIN_PASSWORD, credentials, ACCOUNT_OK, nullptr, error) ||
        !AccountNetworkTestCases::exchange(second, b, ACCOUNT_LOGOUT, {}, ACCOUNT_OK, nullptr, error) ||
        !AccountNetworkTestCases::scalar(path, "SELECT COUNT(*) FROM account_sessions WHERE product=101 AND slot=1", 0) ||
        a.submit(afterLogout) != NI_OK || !serverResult(first, clients, afterLogout, ACCOUNT_UNAUTHORIZED, error) ||
        !AccountNetworkTestCases::exchange(second, b, ACCOUNT_LOGIN_PASSWORD, credentials, ACCOUNT_OK, nullptr, error) ||
        a.submit(lateLogout) != NI_OK || !serverResult(first, clients, lateLogout, ACCOUNT_OK, error) ||
        !state(second, b, ACCOUNT_OK, "new-B-after-late-logout", error) ||
        !state(first, phone, ACCOUNT_OK, "phone-after-PC-logout", error) ||
        !state(second, product, ACCOUNT_OK, "product103-after-PC-logout", error))
    {
        return false;
    }
    if (!first.restartAccount())
    {
        error = first.error();
        return false;
    }
    bool routeReady = false;
    const uint64_t deadline = AccountNetworkClient::now() + 15000;
    while (AccountNetworkClient::now() < deadline)
    {
        const auto probe = phone.request(ACCOUNT_QUERY_CHANNELS, {}, 2000);
        if (!first.wait(clients, probe))
        {
            error = first.error();
            return false;
        }
        if (probe->m_transport == NI_RPC_SUCCESS && probe->m_result == ACCOUNT_OK)
        {
            routeReady = true;
            break;
        }
        if (probe->m_transport != NI_RPC_UNAVAILABLE && probe->m_transport != NI_RPC_BUSY && probe->m_transport != NI_RPC_TIMEOUT)
        {
            error = "unexpected multi-process restart readiness failure";
            return false;
        }
        CSystem::sleepPrecise(10);
    }
    if (!routeReady || !state(first, a, ACCOUNT_UNAUTHORIZED, "old-A-after-restart", error) ||
        !state(first, phone, ACCOUNT_OK, "phone-after-restart", error) ||
        !state(second, b, ACCOUNT_OK, "B-after-A-restart", error) ||
        !state(second, product, ACCOUNT_OK, "product103-after-A-restart", error) ||
        !AccountNetworkTestCases::scalar(path, "SELECT COUNT(*) FROM account_users", 1) ||
        !AccountNetworkTestCases::scalar(path, "SELECT COUNT(*) FROM account_sessions", 3))
    {
        if (error.empty())
        {
            error = "multi-process restart lost authoritative session isolation";
        }
        return false;
    }
    for (auto* client : clients)
    {
        if (!client->close())
        {
            error = client->error();
            return false;
        }
    }
    return first.stop() && second.stop() && AccountNetworkFixture::write(path + ".instances.txt",
        "PASS two real AccountServer processes / two independent loopback gateway paths / one isolated MySQL.\n"
        "Committed refresh/logout visible; late old logout preserves new session; phone/product isolated; old instance restarted.\n"
        "Same host only: not real cross-machine or database HA; no cross-process notification bus claimed.\n");
}

bool AccountNetworkSessionCases::competition(const std::string& path, std::string& error)
{
    AccountNetworkFixture fixture(path);
    std::vector<std::unique_ptr<AccountNetworkClient>> owners;
    std::vector<AccountNetworkClient*> clients;
    std::vector<std::vector<uint8_t>> credentials;
    if (!fixture.start({101, 103}))
    {
        error = fixture.error();
        return false;
    }
    for (uint32_t group = 0; group != 4; ++group)
    {
        credentials.push_back(AccountNetworkTestCases::credentials(CSystem::GetName(path, 3) + CStringManager::Format("_%u", group)));
        for (uint32_t member = 0; member != 3; ++member)
        {
            owners.emplace_back(new AccountNetworkClient(AccountNativeFunctions(), member == 1));
            clients.push_back(owners.back().get());
            if (!fixture.connect(*clients.back(), 101, static_cast<uint8_t>(0xb0 + group * 2 + (member == 2 ? 1 : 0))))
            {
                error = fixture.error();
                return false;
            }
        }
    }
    AccountNetworkClient phone(AccountNativeFunctions());
    AccountNetworkClient product(AccountNativeFunctions());
    if (!fixture.connect(phone, 101, 0xc0, 2) || !fixture.connect(product, 103, 0xc1))
    {
        error = fixture.error();
        return false;
    }
    clients.push_back(&phone);
    clients.push_back(&product);
    std::ostringstream trace;
    trace << "round,group,operation,transport,sdk_result,server_result,latency_ms\n";
    const uint32_t rounds = g_config.m_development ? 2 : 4;
    for (uint32_t round = 0; round != rounds; ++round)
    {
        accountTestCheckpoint();
        for (uint32_t group = 0; group != 4; ++group)
        {
            if (!AccountNetworkTestCases::exchange(fixture, *clients[group * 3], round == 0 ? ACCOUNT_REGISTER_PASSWORD : ACCOUNT_LOGIN_PASSWORD,
                    credentials[group], ACCOUNT_OK, nullptr, error) ||
                !AccountNetworkTestCases::exchange(fixture, *clients[group * 3 + 1], ACCOUNT_LOGIN_PASSWORD,
                    credentials[group], ACCOUNT_OK, nullptr, error))
            {
                return false;
            }
        }
        if (round == 0 &&
            (!AccountNetworkTestCases::exchange(fixture, phone, ACCOUNT_LOGIN_PASSWORD, credentials[0], ACCOUNT_OK, nullptr, error) ||
             !AccountNetworkTestCases::exchange(fixture, product, ACCOUNT_LOGIN_PASSWORD, credentials[0], ACCOUNT_OK, nullptr, error)))
        {
            return false;
        }
        std::vector<std::shared_ptr<AccountNetworkRequest>> mutations;
        std::vector<std::shared_ptr<AccountNetworkRequest>> stale;
        for (uint32_t group = 0; group != 4; ++group)
        {
            mutations.push_back(clients[group * 3]->prepare(ACCOUNT_REFRESH_SESSION, {}, 10000));
            mutations.push_back(clients[group * 3 + 1]->prepare(ACCOUNT_LOGOUT, {}, 10000));
            mutations.push_back(clients[group * 3 + 2]->prepare(ACCOUNT_LOGIN_PASSWORD, credentials[group], 10000));
            stale.push_back(clients[group * 3]->prepare(ACCOUNT_QUERY_STATE, {}, 10000));
            stale.push_back(clients[group * 3 + 1]->prepare(ACCOUNT_QUERY_STATE, {}, 10000));
        }
        for (uint32_t step = 0; step != 3; ++step)
        {
            const uint32_t member = (step + round) % 3;
            for (uint32_t group = 0; group != 4; ++group)
            {
                if (clients[group * 3 + member]->submit(mutations[group * 3 + member]) != NI_OK)
                {
                    error = "session race was rejected locally instead of reaching the server";
                    return false;
                }
            }
        }
        for (uint32_t group = 0; group != 4; ++group)
        {
            for (uint32_t member = 0; member != 3; ++member)
            {
                const auto request = mutations[group * 3 + member];
                if (!fixture.wait(clients, request))
                {
                    error = fixture.error();
                    return false;
                }
                AccountTestMessage response;
                if (!response.parse(request->m_response))
                {
                    error = "session race missing actual response";
                    return false;
                }
                const int32_t actual = response.number(ACCOUNT_FIELD_RESULT);
                if (!response.good() || (actual != ACCOUNT_OK && !(member == 0 && actual == ACCOUNT_UNAUTHORIZED)) ||
                    !serverResult(fixture, clients, request, actual, error))
                {
                    if (error.empty())
                    {
                        error = "unexpected server rejection in refresh/logout/login race";
                    }
                    return false;
                }
                trace << round << ',' << group << ',' << request->m_operation << ',' << request->m_transport << ',' <<
                    request->m_result << ',' << actual << ',' << (request->m_finished - request->m_started) << '\n';
            }
            if (!AccountNetworkFixture::write(fixture.directory() + CStringManager::Format("/race-mutations-%u-%u.csv", round, group), trace.str()))
            {
                error = "cannot persist session race terminals";
                return false;
            }
            if (!state(fixture, *clients[group * 3 + 2], ACCOUNT_OK, "race-new-device", error))
            {
                return false;
            }
            for (uint32_t member = 0; member != 2; ++member)
            {
                const auto request = stale[group * 2 + member];
                if (clients[group * 3 + member]->submit(request) != NI_OK ||
                    !serverResult(fixture, clients, request, ACCOUNT_UNAUTHORIZED, error))
                {
                    return false;
                }
            }
        }
        if (!state(fixture, phone, ACCOUNT_OK, "race-phone-control", error) ||
            !state(fixture, product, ACCOUNT_OK, "race-product-control", error) ||
            !AccountNetworkFixture::write(fixture.directory() + CStringManager::Format("/race-round-%u.csv", round), trace.str()))
        {
            return false;
        }
    }
    for (auto* client : clients)
    {
        if (client->pending() != 0 || !client->close())
        {
            error = "session race did not settle or close: " + client->error();
            return false;
        }
    }
    if (!AccountNetworkTestCases::scalar(path, "SELECT COUNT(*) FROM account_users", 4) ||
        !AccountNetworkTestCases::scalar(path, "SELECT COUNT(*) FROM account_sessions", 6) || !fixture.stop())
    {
        error = "session race final SQL or owned process shutdown failed: " + fixture.error();
        return false;
    }
    return AccountNetworkFixture::write(fixture.directory() + "/race-summary.txt",
        CStringManager::Format("PASS groups=4 rounds=%u concurrent_mutations=12 controls=phone,product; production authentication limits unchanged.\n", rounds));
}

bool AccountNetworkSessionCases::localFailover(const std::string& path, std::string& error)
{
    AccountNetworkFixture first(path, "outgoing");
    AccountNetworkFixture second(path, "survivor");
    AccountNetworkFixture returned(path, "returned");
    AccountNetworkClient client(AccountNativeFunctions());
    AccountNetworkClient product(AccountNativeFunctions(), true);
    const auto credentials = AccountNetworkTestCases::credentials(CSystem::GetName(path, 3));
    if (!first.start({101}) || !second.start({101, 103}) || !first.connect(client, 101, 0xd1) ||
        !second.connect(product, 103, 0xd2))
    {
        error = first.error() + second.error();
        return false;
    }
    if (!AccountNetworkTestCases::exchange(first, client, ACCOUNT_REGISTER_PASSWORD, credentials, ACCOUNT_OK, nullptr, error) ||
        !AccountNetworkTestCases::exchange(second, product, ACCOUNT_LOGIN_PASSWORD, credentials, ACCOUNT_OK, nullptr, error))
    {
        return false;
    }
    std::string uid;
    if (!AccountNetworkTestCases::identity(client, uid) || !first.stop() || !client.close() ||
        !second.connect(client, 101, 0xd1) || !state(second, client, ACCOUNT_OK, "local-survivor-original-credential", error))
    {
        if (error.empty())
        {
            error = "local group shutdown/reconnect failed: " + first.error() + second.error() + client.error();
        }
        return false;
    }
    std::string restored;
    if (!AccountNetworkTestCases::identity(client, restored) || restored != uid ||
        !AccountNetworkTestCases::scalar(path, "SELECT COUNT(*) FROM account_users", 1) ||
        !AccountNetworkTestCases::scalar(path, "SELECT COUNT(*) FROM account_sessions", 2) ||
        !AccountNetworkTestCases::exchange(second, client, ACCOUNT_REFRESH_SESSION, {}, ACCOUNT_OK, nullptr, error) ||
        !AccountNetworkTestCases::exchange(second, client, ACCOUNT_LOGOUT, {}, ACCOUNT_OK, nullptr, error) ||
        !state(second, product, ACCOUNT_OK, "other-product-after-group-switch", error) ||
        !client.close() || !second.connect(client, 101, 0xd1) ||
        !state(second, client, ACCOUNT_UNAUTHORIZED, "logged-out-local-reconnect", error))
    {
        if (error.empty())
        {
            error = "local switch replayed registration or revived a committed logout";
        }
        return false;
    }
    if (!returned.start({101, 103}) || !product.close() || !returned.connect(product, 103, 0xd2) ||
        !state(returned, product, ACCOUNT_OK, "returning-group-other-product", error) ||
        !AccountNetworkTestCases::scalar(path, "SELECT COUNT(*) FROM account_users", 1) ||
        !AccountNetworkTestCases::scalar(path, "SELECT COUNT(*) FROM account_sessions", 1))
    {
        if (error.empty())
        {
            error = "returning local group lost authoritative state: " + returned.error();
        }
        return false;
    }
    if (!client.close() || !product.close() || !returned.stop() || !second.stop())
    {
        error = "local failover owned process shutdown failed: " + returned.error() + second.error();
        return false;
    }
    return AccountNetworkFixture::write(path + ".local-failover.txt",
        "PASS local outgoing group stopped (AccountServer/product/gateway); same Account reconnected to survivor; UID/users/session counts preserved.\n"
        "Committed logout not revived; other product survived and returned group used current shared authority.\n"
        "Explicit loopback endpoint switch only; not physical-machine failure, automatic discovery, or database HA.\n");
}