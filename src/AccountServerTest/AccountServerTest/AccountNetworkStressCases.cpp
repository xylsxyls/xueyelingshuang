#include "AccountTestPlatform.h"
#include "AccountNetworkStressCases.h"
#include "Config.h"
#include "AccountServerTest.h"
#include "AccountDatabaseTestCases.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <sstream>
#include <algorithm>

AccountLoadClient::AccountLoadClient(uint32_t product) :
m_client(new AccountNetworkClient(AccountNativeFunctions())), m_product(product), m_step(0), m_order(0), m_until(0)
{
}

bool AccountNetworkStressCases::prepare(AccountNetworkFixture& fixture, uint32_t count, bool fourProducts,
    std::vector<std::unique_ptr<AccountLoadClient>>& clients, std::string& error)
{
    if (!fixture.start(fourProducts ? std::vector<uint32_t>{100, 101, 102, 103} : std::vector<uint32_t>{101}))
    { error = fixture.error(); return false; }
    for (uint32_t index = 0; index != count; ++index)
    {
        const uint32_t product = fourProducts ? 100 + index % 4 : 101;
        clients.emplace_back(new AccountLoadClient(product));
        AccountNetworkClient& client = *clients.back()->m_client;
        const std::string login = CSystem::GetName(fixture.directory(), 3) + CStringManager::Format("_%u", index);
        if (!fixture.connect(client, product, static_cast<uint8_t>(0x60 + index)) ||
            !AccountNetworkTestCases::exchange(fixture, client, ACCOUNT_REGISTER_PASSWORD,
                AccountNetworkTestCases::credentials(login), ACCOUNT_OK, nullptr, error))
        { if (error.empty()) { error = fixture.error(); } return false; }
        // 真实预热查询不计入稳定窗口。
        if (!AccountNetworkTestCases::exchange(fixture, client, ACCOUNT_QUERY_STATE, {}, ACCOUNT_OK, nullptr, error)) { return false; }
    }
    return true;
}

bool AccountNetworkStressCases::window(AccountNetworkFixture& fixture, std::vector<std::unique_ptr<AccountLoadClient>>& clients,
    uint32_t count, uint32_t duration, bool mixed, const std::string& name, std::string& error, uint32_t command)
{
    AccountNetworkMetrics metrics;
    const uint64_t start = AccountNetworkClient::now();
    const uint64_t finish = start + duration;
    const uint64_t drainDeadline = finish + 12000;
    metrics.window(start, finish);
    uint64_t issued = 0, deferred = 0, pendingPeak = 0, expectedWrites = 0, fulfilledWrites = 0, nextSample = start;
    uint64_t initialMemory = 0, initialHandles = 0, initialThreads = 0;
    uint64_t lastMemory = 0, lastHandles = 0, lastThreads = 0;
    const std::string resourcePath = fixture.directory() + "/" + name + "-resources.csv";
    intptr_t output = AccountTestPlatform::createObservedOutputFile(resourcePath.c_str());
    if (output == -1) { error = "cannot create resource report"; return false; }
    uint64_t offset = 0;
    bool valid = true;
    const auto write = [&](const std::string& text) -> bool {
        if (!CSystem::writeFileHandle(output, offset, reinterpret_cast<const uint8_t*>(text.data()), static_cast<uint32_t>(text.size())) ||
            !CSystem::flushFileHandle(output)) { return false; }
        offset += text.size(); return true;
    };
    valid = write("elapsed_ms,process,private_bytes,working_set_bytes,cpu_time_100ns,handles,threads,client_inflight\n");
    while (valid)
    {
        accountTestCheckpoint();
        const uint64_t now = AccountNetworkClient::now();
        if (now >= drainDeadline) { error = "workload drain deadline"; valid = false; break; }
        bool pending = false;
        uint64_t totalPending = 0;
        for (uint32_t index = 0; index != count; ++index)
        {
            AccountLoadClient& state = *clients[index];
            AccountNetworkClient& client = *state.m_client;
            if (!client.pump()) { error = client.error(); valid = false; break; }
            if (state.m_request && state.m_request->m_done)
            {
                const auto request = state.m_request;
                metrics.completed(state.m_product, *request);
                if (request->m_transport != NI_RPC_SUCCESS || request->m_result != ACCOUNT_OK)
                { error = CStringManager::Format("normal workload unexpected product=%u op=%u tx=%u sdk=%d", state.m_product,
                    request->m_operation, request->m_transport, request->m_result); valid = false; break; }
                if (mixed && state.m_step == 33)
                {
                    AccountTestMessage order;
                    order.parse(request->m_response);
                    const std::string question = order.text(ACCOUNT_FIELD_QUESTION);
                    int32_t answer = 0;
                    AccountTestMessage input;
                    input.text(ACCOUNT_FIELD_ORDER_ID, order.text(ACCOUNT_FIELD_ORDER_ID));
                    input.text(ACCOUNT_FIELD_QUESTION_ID, order.text(ACCOUNT_FIELD_QUESTION_ID));
                    if (!order.good() || !AccountNetworkTestCases::solve(question, answer)) { error = "invalid load math question"; valid = false; break; }
                    input.number(ACCOUNT_FIELD_ANSWER, answer);
                    state.m_answer = input.encode();
                    ++expectedWrites;
                }
                if (mixed && (state.m_step == 34 || state.m_step == 35))
                {
                    AccountTestMessage response;
                    response.parse(request->m_response);
                    const uint64_t until = response.time(ACCOUNT_FIELD_FULFILLED_UNTIL);
                    if (!response.good() || until == 0 || (state.m_step == 35 && until != state.m_until))
                    { error = "load fulfillment not exactly once"; valid = false; break; }
                    state.m_until = until;
                    if (state.m_step == 34) { ++fulfilledWrites; }
                }
                if (mixed) { state.m_step = (state.m_step + 1) % 36; }
                state.m_request.reset();
            }
            if (!state.m_request && now < finish)
            {
                if (g_config.m_ratePerSecond != 0 && issued * 1000 >= (now - start + 1) * g_config.m_ratePerSecond)
                { continue; }
                uint32_t operation = command;
                std::vector<uint8_t> parameters;
                if (mixed && state.m_step == 32) { operation = ACCOUNT_REFRESH_SESSION; }
                else if (mixed && state.m_step == 33)
                {
                    operation = ACCOUNT_CREATE_MATH_ORDER;
                    AccountTestMessage key;
                    key.text(ACCOUNT_FIELD_IDEMPOTENCY_KEY, CStringManager::Format("%016llx%016llx", static_cast<uint64_t>(index + 1), ++state.m_order));
                    parameters = key.encode();
                }
                else if (mixed && (state.m_step == 34 || state.m_step == 35))
                { operation = ACCOUNT_ANSWER_QUESTION; parameters = state.m_answer; }
                metrics.issued(state.m_product, operation);
                state.m_request = client.request(operation, parameters, 10000);
                ++issued;
            }
            pending = pending || static_cast<bool>(state.m_request);
            totalPending += client.pending();
        }
        pendingPeak = (std::max)(pendingPeak, totalPending);
        if (!valid) { break; }
        if (!fixture.healthy()) { error = fixture.error(); valid = false; break; }
        if (now >= nextSample)
        {
            nextSample = now + 1000;
            for (uint32_t process = 0; process != 2; ++process)
            {
                uint64_t memory = 0, working = 0, cpu = 0;
                uint32_t handles = 0, threads = 0;
                const bool sampled = process == 0 ? fixture.resources(memory, working, cpu, handles, threads) :
                    AccountTestPlatform::queryProcessResources(0, memory, working, cpu, handles, threads);
                if (!sampled) { error = "required actual resource sample failed"; valid = false; break; }
                if (process == 0)
                {
                    if (initialMemory == 0) { initialMemory = memory; initialHandles = handles; initialThreads = threads; }
                    lastMemory = memory; lastHandles = handles; lastThreads = threads;
                }
                std::ostringstream row;
                row << (now - start) << ',' << (process == 0 ? "account_server" : "load_generator") << ',' << memory << ',' <<
                    working << ',' << cpu << ',' << handles << ',' << threads << ',' << totalPending << '\n';
                if (!write(row.str())) { error = "resource report write failed"; valid = false; break; }
            }
        }
        if (now >= finish && !pending) { break; }
        CSystem::sleepPrecise(1);
    }
    if (!CSystem::closeFileHandle(&output)) { error = "resource report close failed"; valid = false; }
    if (g_config.m_ratePerSecond)
    { const uint64_t planned = static_cast<uint64_t>(duration) * g_config.m_ratePerSecond / 1000; deferred = planned > issued ? planned - issued : 0; }
    std::ostringstream schedule;
    schedule << "window_ms=" << duration << "\nclients=" << count << "\nper_client_inflight_limit=1\nrate_per_second=" <<
        g_config.m_ratePerSecond << "\nactual_issued=" << issued << "\nplanned_not_issued=" << deferred <<
        "\nlatency_population=all_terminal_results_including_drain\nserver_queue_depth=not_publicly_observable\n";
    if (!metrics.save(fixture.directory() + "/" + name + ".csv", duration, pendingPeak) ||
        !AccountNetworkFixture::write(fixture.directory() + "/" + name + "-schedule.txt", schedule.str()))
    { error = "workload report missing"; valid = false; }
    // 预先确定的宽资源边界；长测结尾不得持续增加线程/句柄或积累无界内存。
    if (lastMemory > initialMemory + 64 * 1024 * 1024 || lastHandles > initialHandles + 32 || lastThreads > initialThreads + 4)
    { error = "account process resource growth exceeded fixed budget"; valid = false; }
    if (!valid || !metrics.validate(duration, false, error, count)) { return false; }
    if (mixed && expectedWrites == 0) { error = "mixed window produced no actual order writes"; return false; }
    if (mixed)
    {
        const std::string database = fixture.directory().substr(0, fixture.directory().size() - 8);
        if (!AccountNetworkTestCases::scalar(database, "SELECT COUNT(*) FROM account_orders", static_cast<int64_t>(expectedWrites)) ||
            !AccountNetworkTestCases::scalar(database, "SELECT COUNT(*) FROM account_orders WHERE state=1", static_cast<int64_t>(fulfilledWrites)))
        { error = "independent mixed order/fulfillment SQL counts disagree"; return false; }
        for (uint32_t product = 100; product != 104; ++product)
        {
            const auto query = metrics.values().find(static_cast<uint64_t>(product) << 32 | ACCOUNT_QUERY_STATE);
            const auto answer = metrics.values().find(static_cast<uint64_t>(product) << 32 | ACCOUNT_ANSWER_QUESTION);
            if (query == metrics.values().end() || answer == metrics.values().end() || query->second.m_windowSuccess == 0 || answer->second.m_windowSuccess == 0)
            { error = "one product made no useful read/write progress"; return false; }
        }
    }
    return true;
}

bool AccountNetworkStressCases::queries(const std::string& path, std::string& error)
{
    AccountNetworkFixture fixture(path);
    std::vector<std::unique_ptr<AccountLoadClient>> clients;
    if (!prepare(fixture, g_config.m_clients, false, clients, error)) { return false; }
    const uint32_t stages[] = {1, 4, 8, 16};
    for (uint32_t count : stages)
    {
        if (count <= g_config.m_clients && !window(fixture, clients, count, g_config.m_stageMs, false,
            CStringManager::Format("queries-%u", count), error)) { return false; }
    }
    for (const auto& state : clients) { if (!state->m_client->close()) { error = state->m_client->error(); return false; } }
    if (!fixture.stop()) { error = fixture.error(); return false; }
    return true;
}

bool AccountNetworkStressCases::refreshes(const std::string& path, std::string& error)
{
    AccountNetworkFixture fixture(path);
    std::vector<std::unique_ptr<AccountLoadClient>> clients;
    if (!prepare(fixture, g_config.m_clients, false, clients, error) ||
        !window(fixture, clients, g_config.m_clients, g_config.m_stageMs, false, "refresh", error, ACCOUNT_REFRESH_SESSION))
    {
        return false;
    }
    for (const auto& state : clients)
    {
        if (!AccountNetworkTestCases::exchange(fixture, *state->m_client, ACCOUNT_QUERY_STATE, {}, ACCOUNT_OK, nullptr, error) ||
            !state->m_client->close())
        {
            if (error.empty())
            {
                error = state->m_client->error();
            }
            return false;
        }
    }
    if (!fixture.stop())
    {
        error = fixture.error();
        return false;
    }
    return true;
}

bool AccountNetworkStressCases::mixed(const std::string& path, std::string& error)
{
    AccountNetworkFixture fixture(path);
    std::vector<std::unique_ptr<AccountLoadClient>> clients;
    if (!prepare(fixture, (std::max)(4u, g_config.m_clients), true, clients, error) ||
        !window(fixture, clients, static_cast<uint32_t>(clients.size()), g_config.m_development ? 10000 : 90000, true, "mixed", error)) { return false; }
    for (const auto& state : clients) { if (!state->m_client->close()) { error = state->m_client->error(); return false; } }
    if (!fixture.stop()) { error = fixture.error(); return false; }
    return true;
}

bool AccountNetworkStressCases::soak(const std::string& path, std::string& error)
{
    AccountNetworkFixture fixture(path);
    std::vector<std::unique_ptr<AccountLoadClient>> clients;
    if (!prepare(fixture, (std::max)(4u, g_config.m_clients), true, clients, error) ||
        !window(fixture, clients, static_cast<uint32_t>(clients.size()), g_config.m_durationMs, true, "soak", error)) { return false; }
    for (const auto& state : clients) { if (!state->m_client->close()) { error = state->m_client->error(); return false; } }
    if (!fixture.stop()) { error = fixture.error(); return false; }
    return true;
}

bool AccountNetworkStressCases::authentication(const std::string& path, std::string& error)
{
    AccountNetworkFixture fixture(path);
    std::vector<std::unique_ptr<AccountLoadClient>> owners;
    if (!prepare(fixture, 3, false, owners, error)) { return false; }
    std::vector<AccountNetworkClient*> clients;
    for (const auto& owner : owners) { clients.push_back(owner->m_client.get()); }
    AccountNetworkMetrics metrics;
    const uint64_t start = AccountNetworkClient::now();
    metrics.window(start, start + 10000);
    uint32_t rejected = 0, limited = 0;
    for (uint32_t round = 0; round != 12; ++round)
    {
        std::vector<std::shared_ptr<AccountNetworkRequest>> requests;
        for (uint32_t index = 0; index != clients.size(); ++index)
        {
            const std::string login = CSystem::GetName(fixture.directory(), 3) + CStringManager::Format("_%u", index);
            metrics.issued(101, ACCOUNT_LOGIN_PASSWORD);
            requests.push_back(clients[index]->request(ACCOUNT_LOGIN_PASSWORD,
                AccountNetworkTestCases::credentials(login, "invalid-password"), 10000));
        }
        for (const auto& request : requests)
        {
            if (!fixture.wait(clients, request)) { error = fixture.error(); return false; }
            metrics.completed(101, *request);
            if (request->m_transport != NI_RPC_SUCCESS) { error = "authentication load lost business response"; return false; }
            if (request->m_result == ACCOUNT_UNAUTHORIZED) { ++rejected; }
            else if (request->m_result == ACCOUNT_BUSY) { ++limited; }
            else { error = "wrong credentials acquired unexpected authentication state"; return false; }
        }
    }
    const uint64_t elapsed = (std::max<uint64_t>)(1, AccountNetworkClient::now() - start);
    if (rejected == 0 || rejected > 12 || limited < 24 || !metrics.save(fixture.directory() + "/authentication.csv", elapsed, 3) ||
        !metrics.validate(elapsed, true, error)) { if (error.empty()) { error = "shared root authentication budget was multiplied or absent"; } return false; }
    for (auto* client : clients)
    {
        if (!AccountNetworkTestCases::exchange(fixture, *client, ACCOUNT_QUERY_STATE, {}, ACCOUNT_OK, nullptr, error) || !client->close())
        { if (error.empty()) { error = client->error() + fixture.error(); } return false; }
    }
    if (!fixture.stop()) { error = fixture.error(); return false; }
    return true;
}

bool AccountNetworkStressCases::overload(const std::string& path, std::string& error)
{
    AccountNetworkFixture fixture(path);
    AccountNetworkClient client(AccountNativeFunctions());
    if (!fixture.start({101}) || !fixture.connect(client, 101, 0x7b)) { error = fixture.error(); return false; }
    if (!AccountNetworkTestCases::exchange(fixture, client, ACCOUNT_REGISTER_PASSWORD,
        AccountNetworkTestCases::credentials(CSystem::GetName(path, 3)), ACCOUNT_OK, nullptr, error)) { return false; }
    std::vector<std::shared_ptr<AccountNetworkRequest>> requests;
    AccountNetworkMetrics metrics;
    const uint64_t start = AccountNetworkClient::now();
    metrics.window(start, start + 10000);
    uint32_t admitted = 0, refused = 0;
    for (uint32_t index = 0; index != 24; ++index)
    {
        metrics.issued(101, ACCOUNT_QUERY_STATE);
        const auto request = client.prepare(ACCOUNT_QUERY_STATE, {}, 10000);
        if (request->m_prepared) { ++admitted; }
        else if (request->m_submission == NI_LIMIT_EXCEEDED) { ++refused; }
        else { error = "capacity boundary did not explicitly refuse"; return false; }
        requests.push_back(request);
    }
    if (admitted != 16 || refused != 8) { error = "configured 16-request budget not enforced"; return false; }
    for (const auto& request : requests)
    {
        if (request->m_prepared && client.cancel(request->m_id) != NI_OK) { error = "cancel path blocked at capacity"; return false; }
    }
    for (const auto& request : requests)
    {
        if (!fixture.wait({&client}, request)) { error = fixture.error(); return false; }
        if (request->m_prepared && request->m_transport != NI_RPC_CANCELLED) { error = "capacity cancellation missing terminal"; return false; }
        metrics.completed(101, *request);
    }
    const uint64_t elapsed = (std::max<uint64_t>)(1, AccountNetworkClient::now() - start);
    if (client.pending() || !metrics.save(fixture.directory() + "/capacity.csv", elapsed, 16) || !metrics.validate(elapsed, true, error) ||
        !AccountNetworkTestCases::exchange(fixture, client, ACCOUNT_QUERY_STATE, {}, ACCOUNT_OK, nullptr, error) || !client.close() || !fixture.stop())
    { if (error.empty()) { error = client.error() + fixture.error(); } return false; }
    return true;
}

bool AccountNetworkStressCases::lifecycle(const std::string& path, std::string& error)
{
    AccountNetworkFixture fixture(path);
    AccountNetworkClient observer(AccountNativeFunctions());
    if (!fixture.start({101}) || !fixture.connect(observer, 101, 0x7c)) { error = fixture.error(); return false; }
    const std::string login = CSystem::GetName(path, 3);
    const auto password = AccountNetworkTestCases::credentials(login);
    if (!AccountNetworkTestCases::exchange(fixture, observer, ACCOUNT_REGISTER_PASSWORD, password, ACCOUNT_OK, nullptr, error)) { return false; }
    for (uint32_t cycle = 0; cycle != g_config.m_cycles; ++cycle)
    {
        accountTestCheckpoint();
        AccountNetworkClient temporary(AccountNativeFunctions());
        if (!fixture.connect(temporary, 101, static_cast<uint8_t>(0x80 + cycle % 64)) ||
            !AccountNetworkTestCases::exchange(fixture, temporary, ACCOUNT_QUERY_STATE, {}, ACCOUNT_UNAUTHORIZED, nullptr, error) ||
            !temporary.close() || !AccountNetworkTestCases::exchange(fixture, observer, ACCOUNT_QUERY_STATE, {}, ACCOUNT_OK, nullptr, error))
        { if (error.empty()) { error = temporary.error() + fixture.error(); } return false; }
    }
    if (!observer.close() || !fixture.stop()) { error = observer.error() + fixture.error(); return false; }
    return AccountNetworkFixture::write(fixture.directory() + "/lifecycle.txt", CStringManager::Format("completed_cycles=%u\n", g_config.m_cycles));
}