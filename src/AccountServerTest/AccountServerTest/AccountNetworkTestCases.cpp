#include "AccountTestPlatform.h"
#include "AccountNetworkTestCases.h"
#include "AccountNetworkMetrics.h"
#include "Config.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "Cini/CiniAPI.h"
#include "MysqlCpp/MysqlCppAPI.h"
#include <sstream>
#include <set>

/** 从独立只读SQL连接核对持久副作用，不调用服务端账号算法
@param [in] path 隔离INI
@param [in] sql 固定只读计数SQL
@param [in] expected 独立预期
@return 真实查询结果一致
*/
static bool AccountNetworkScalar(const std::string& path, const char* sql, int64_t expected)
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
    options.m_connectTimeoutSeconds = 2;
    options.m_readTimeoutSeconds = 2;
    options.m_writeTimeoutSeconds = 2;
    MysqlCpp connection;
    if (!connection.init() || !connection.connect(options))
    {
        return false;
    }
    const auto statement = connection.prepare(sql);
    const auto rows = connection.query(statement);
    return rows && rows->isValid() && rows->next() && rows->getInt64(0) == expected && !rows->next();
}

bool AccountNetworkTestCases::scalar(const std::string& path, const char* sql, int64_t expected)
{
    return AccountNetworkScalar(path, sql, expected);
}

std::vector<uint8_t> AccountNetworkTestCases::credentials(const std::string& login, const std::string& password)
{
    AccountTestMessage parameters;
    parameters.text(ACCOUNT_FIELD_LOGIN, login);
    parameters.text(ACCOUNT_FIELD_PASSWORD, password);
    return parameters.encode();
}

bool AccountNetworkTestCases::exchange(AccountNetworkFixture& fixture, AccountNetworkClient& client, uint32_t operation,
    const std::vector<uint8_t>& parameters, int32_t expected, std::vector<uint8_t>* response, std::string& error, bool synchronous)
{
    const auto request = client.request(operation, parameters, g_config.m_requestTimeoutMs, synchronous);
    if (!fixture.wait({&client}, request) || request->m_transport != NI_RPC_SUCCESS || request->m_result != expected)
    {
        error = !fixture.error().empty() ? fixture.error() : CStringManager::Format(
            "real operation=%u transport=%u sdk=%d expected=%d submission=%d prepared=%u", operation, request->m_transport,
            request->m_result, expected, request->m_submission, request->m_prepared ? 1 : 0);
        return false;
    }
    AccountTestMessage message;
    if (!message.parse(request->m_response) || message.number(ACCOUNT_FIELD_RESULT) != expected || !message.good())
    {
        error = "SDK and actual server result disagree";
        return false;
    }
    if (response != nullptr)
    {
        *response = request->m_response;
    }
    return true;
}

bool AccountNetworkTestCases::identity(AccountNetworkClient& client, std::string& uid)
{
    AccountTestMessage state;
    if (!state.parse(client.state()) || state.number(ACCOUNT_FIELD_AUTHENTICATED) != 1)
    {
        return false;
    }
    uid = state.text(ACCOUNT_FIELD_USER_ID);
    return state.good() && !uid.empty();
}

bool AccountNetworkTestCases::solve(const std::string& question, int32_t& answer)
{
    int32_t left = 0;
    int32_t right = 0;
    char operation = 0;
    char equals = 0;
    char unknown = 0;
    std::istringstream stream(question);
    stream >> left >> operation >> right >> equals >> unknown;
    stream >> std::ws;
    if (!stream.eof() || left < 1 || left > 20 || right < 1 || right > 20 || equals != '=' || unknown != '?')
    {
        return false;
    }
    if (operation == '+') { answer = left + right; }
    else if (operation == '-') { answer = left - right; }
    else if (operation == '*') { answer = left * right; }
    else { return false; }
    return true;
}

bool AccountNetworkTestCases::functional(const std::string& path, const AccountNetworkFunctions& functions,
    bool pureC, std::string& error)
{
    AccountNetworkFixture fixture(path);
    AccountNetworkClient client(functions, pureC);
    if (!fixture.start({101}, functions.desktop != nullptr) || !fixture.connect(client, 101, 0x31))
    {
        error = fixture.error();
        return false;
    }
    const std::string login = CSystem::GetName(path, 3);
    const std::vector<uint8_t> password = credentials(login);
    std::vector<uint8_t> response;
    if (!exchange(fixture, client, ACCOUNT_REGISTER_PASSWORD, password, ACCOUNT_OK, nullptr, error)) { return false; }
    std::string uid;
    if (!identity(client, uid)) { error = "registration did not authenticate actual Account state"; return false; }
    if (!exchange(fixture, client, ACCOUNT_QUERY_STATE, {}, ACCOUNT_OK, nullptr, error) ||
        !exchange(fixture, client, ACCOUNT_REQUIRE_VIP, {}, ACCOUNT_VIP_REQUIRED, nullptr, error)) { return false; }
    AccountTestMessage orderParameters;
    orderParameters.text(ACCOUNT_FIELD_IDEMPOTENCY_KEY, "0123456789abcdef0123456789abcdef");
    const auto orderBytes = orderParameters.encode();
    if (!exchange(fixture, client, ACCOUNT_CREATE_MATH_ORDER, orderBytes, ACCOUNT_OK, &response, error)) { return false; }
    AccountTestMessage order;
    order.parse(response);
    const std::string orderId = order.text(ACCOUNT_FIELD_ORDER_ID);
    const std::string questionId = order.text(ACCOUNT_FIELD_QUESTION_ID);
    const std::string question = order.text(ACCOUNT_FIELD_QUESTION);
    int32_t answer = 0;
    if (!order.good() || !solve(question, answer)) { error = "invalid actual public math question"; return false; }
    AccountTestMessage answerParameters;
    answerParameters.text(ACCOUNT_FIELD_ORDER_ID, orderId);
    answerParameters.text(ACCOUNT_FIELD_QUESTION_ID, questionId);
    answerParameters.number(ACCOUNT_FIELD_ANSWER, answer);
    const auto answerBytes = answerParameters.encode();
    if (!exchange(fixture, client, ACCOUNT_ANSWER_QUESTION, answerBytes, ACCOUNT_OK, &response, error)) { return false; }
    AccountTestMessage fulfilled;
    fulfilled.parse(response);
    const uint64_t until = fulfilled.time(ACCOUNT_FIELD_FULFILLED_UNTIL);
    if (!fulfilled.good() || until == 0) { error = "fulfillment has no authoritative expiry"; return false; }
    if (!exchange(fixture, client, ACCOUNT_ANSWER_QUESTION, answerBytes, ACCOUNT_OK, &response, error)) { return false; }
    AccountTestMessage replay;
    replay.parse(response);
    if (replay.time(ACCOUNT_FIELD_FULFILLED_UNTIL) != until || !replay.good())
    {
        error = "repeated fulfillment extended VIP twice";
        return false;
    }
    if (!exchange(fixture, client, ACCOUNT_REQUIRE_VIP, {}, ACCOUNT_OK, nullptr, error) ||
        !exchange(fixture, client, ACCOUNT_REFRESH_SESSION, {}, ACCOUNT_OK, nullptr, error) ||
        !exchange(fixture, client, ACCOUNT_LOGOUT, {}, ACCOUNT_OK, nullptr, error) ||
        !exchange(fixture, client, ACCOUNT_LOGIN_PASSWORD, password, ACCOUNT_OK, nullptr, error)) { return false; }
    std::string restored;
    if (!identity(client, restored) || restored != uid ||
        !AccountNetworkScalar(path, "SELECT COUNT(*) FROM account_users", 1) ||
        !AccountNetworkScalar(path, "SELECT COUNT(*) FROM account_orders WHERE state=1", 1) ||
        !AccountNetworkScalar(path, "SELECT COUNT(*) FROM account_sessions", 1))
    {
        error = "independent persisted user/order/session assertions failed";
        return false;
    }
    if (!client.close() || !fixture.stop()) { error = client.error().empty() ? fixture.error() : client.error(); return false; }
    return AccountNetworkFixture::write(fixture.directory() + "/functional.txt",
        "PASS real Account client / gateway / product101 / AccountServer / isolated MySQL; persisted identity and exactly-once fulfillment\n");
}

bool AccountNetworkTestCases::native(const std::string& path, std::string& error)
{
    return functional(path, AccountNativeFunctions(), false, error);
}

bool AccountNetworkTestCases::latency(const std::string& path, std::string& error)
{
    AccountNetworkFixture fixture(path);
    AccountNetworkClient client(AccountNativeFunctions());
    if (!fixture.start({101}) || !fixture.connect(client, 101, 0x7d)) { error = fixture.error(); return false; }
    const auto password = credentials(CSystem::GetName(path, 3));
    if (!exchange(fixture, client, ACCOUNT_REGISTER_PASSWORD, password, ACCOUNT_OK, nullptr, error)) return false;
    std::string uid;
    if (!identity(client, uid)) { error = "latency registration identity missing"; return false; }
    std::ostringstream report;
    report << "operation,sample,elapsed_ms\n";
    const uint32_t operations[] = {ACCOUNT_LOGIN_PASSWORD, ACCOUNT_QUERY_STATE, ACCOUNT_REFRESH_SESSION};
    for (uint32_t operation : operations)
    {
        const uint32_t samples = operation == ACCOUNT_LOGIN_PASSWORD ? 2 : 20;
        for (uint32_t sample = 0; sample < samples; ++sample)
        {
            const auto request = client.request(operation, operation == ACCOUNT_LOGIN_PASSWORD ? password : std::vector<uint8_t>(), 10000);
            if (!fixture.wait({&client}, request) || request->m_transport != NI_RPC_SUCCESS || request->m_result != ACCOUNT_OK)
            { error = "latency sample lost a successful terminal: " + fixture.error(); return false; }
            std::string actual;
            if (!identity(client, actual) || actual != uid) { error = "latency sample changed account identity"; return false; }
            report << operation << ',' << sample + 1 << ',' << request->m_finished - request->m_started << '\n';
        }
    }
    if (!client.close() || !fixture.stop()) { error = client.error() + fixture.error(); return false; }
    if (!AccountNetworkFixture::write(fixture.directory() + "/single-client-latency.csv", report.str()))
    { error = "latency report missing"; return false; }
    return true;
}

bool AccountNetworkTestCases::desktop(const std::string& path, std::string& error)
{
    return functional(path, AccountDesktopFunctions(), true, error);
}

bool AccountNetworkTestCases::peer(const std::string& path, std::string& error)
{
    return functional(path, AccountPeerFunctions(), false, error);
}

bool AccountNetworkTestCases::products(const std::string& path, std::string& error)
{
    AccountNetworkFixture fixture(path);
    if (!fixture.start({100, 101, 102, 103})) { error = fixture.error(); return false; }
    std::vector<std::unique_ptr<AccountNetworkClient>> owners;
    std::vector<AccountNetworkClient*> clients;
    std::set<std::string> tokens;
    std::string uid;
    const auto password = credentials(CSystem::GetName(path, 3));
    for (uint32_t index = 0; index != 4; ++index)
    {
        owners.emplace_back(new AccountNetworkClient(AccountNativeFunctions()));
        AccountNetworkClient& client = *owners.back();
        clients.push_back(&client);
        if (!fixture.connect(client, 100 + index, static_cast<uint8_t>(0x40 + index))) { error = fixture.error(); return false; }
        std::vector<uint8_t> response;
        if (!exchange(fixture, client, index == 0 ? ACCOUNT_REGISTER_PASSWORD : ACCOUNT_LOGIN_PASSWORD,
            password, ACCOUNT_OK, &response, error)) { return false; }
        std::string actual;
        AccountTestMessage message;
        message.parse(response);
        const std::string token = message.text(ACCOUNT_FIELD_TOKEN);
        if (!identity(client, actual) || (!uid.empty() && actual != uid) || !message.good() || token.empty() ||
            !tokens.insert(token).second) { error = "four-product UID/token isolation failed"; return false; }
        uid = actual;
    }
    std::vector<std::shared_ptr<AccountNetworkRequest>> requests;
    for (auto* client : clients) { requests.push_back(client->request(ACCOUNT_QUERY_STATE, {}, 10000)); }
    for (const auto& request : requests)
    {
        if (!fixture.wait(clients, request) || request->m_result != ACCOUNT_OK || request->m_transport != NI_RPC_SUCCESS)
        { error = "overlapping four-product queries failed: " + fixture.error(); return false; }
    }
    std::vector<uint8_t> response;
    AccountTestMessage key;
    key.text(ACCOUNT_FIELD_IDEMPOTENCY_KEY, "1123456789abcdef0123456789abcdef");
    if (!exchange(fixture, *clients[0], ACCOUNT_CREATE_MATH_ORDER, key.encode(), ACCOUNT_OK, &response, error)) { return false; }
    AccountTestMessage order;
    order.parse(response);
    int32_t answer = 0;
    const std::string question = order.text(ACCOUNT_FIELD_QUESTION);
    if (!solve(question, answer)) { error = "product100 question is invalid"; return false; }
    AccountTestMessage input;
    input.text(ACCOUNT_FIELD_ORDER_ID, order.text(ACCOUNT_FIELD_ORDER_ID));
    input.text(ACCOUNT_FIELD_QUESTION_ID, order.text(ACCOUNT_FIELD_QUESTION_ID));
    input.number(ACCOUNT_FIELD_ANSWER, answer);
    if (!order.good() || !exchange(fixture, *clients[0], ACCOUNT_ANSWER_QUESTION, input.encode(), ACCOUNT_OK, nullptr, error) ||
        !exchange(fixture, *clients[0], ACCOUNT_REQUIRE_VIP, {}, ACCOUNT_OK, nullptr, error)) { return false; }
    if (!clients[0]->close()) { error = clients[0]->error(); return false; }
    for (size_t index = 1; index != clients.size(); ++index)
    {
        if (!exchange(fixture, *clients[index], ACCOUNT_QUERY_STATE, {}, ACCOUNT_OK, &response, error)) { return false; }
        AccountTestMessage isolated;
        if (!isolated.parse(response) || isolated.time(ACCOUNT_FIELD_VIP_UNTIL) != 0 || !isolated.good() || !clients[index]->close())
        { error = "product100 entitlement leaked into another product"; return false; }
    }
    if (!AccountNetworkScalar(path, "SELECT COUNT(*) FROM account_users", 1) ||
        !AccountNetworkScalar(path, "SELECT COUNT(DISTINCT product) FROM account_sessions", 4))
    { error = "four-product persisted identity/session count failed"; return false; }
    if (!fixture.stop()) { error = fixture.error(); return false; }
    return true;
}

bool AccountNetworkTestCases::negative(const std::string& path, std::string& error)
{
    AccountNetworkFixture fixture(path);
    AccountNetworkClient client(AccountNativeFunctions());
    if (!fixture.start({101}) || !fixture.connect(client, 101, 0x51)) { error = fixture.error(); return false; }
    const std::string login = CSystem::GetName(path, 3);
    if (!exchange(fixture, client, ACCOUNT_REGISTER_PASSWORD, credentials(login), ACCOUNT_OK, nullptr, error) ||
        !exchange(fixture, client, ACCOUNT_LOGIN_PASSWORD, credentials(login, "incorrect-password"), ACCOUNT_UNAUTHORIZED, nullptr, error))
    { return false; }
    AccountTestMessage wrong;
    wrong.number(ACCOUNT_FIELD_LOGIN, 123);
    wrong.text(ACCOUNT_FIELD_PASSWORD, "fixture-password-2026");
    const auto invalid = client.request(ACCOUNT_LOGIN_PASSWORD, wrong.encode(), 10000);
    if (!fixture.wait({&client}, invalid) || invalid->m_result != ACCOUNT_INVALID)
    { error = CStringManager::Format("wrong input type not rejected: prepared=%u transport=%u result=%d", invalid->m_prepared ? 1 : 0, invalid->m_transport, invalid->m_result); return false; }
    const auto broken = client.request(ACCOUNT_LOGIN_PASSWORD, {0xff, 0xff, 0xff}, 10000);
    if (!fixture.wait({&client}, broken) || broken->m_prepared || broken->m_result != ACCOUNT_INVALID)
    { error = "damaged parameter message was accepted"; return false; }
    if (!exchange(fixture, client, ACCOUNT_LOGIN_PASSWORD, credentials(login), ACCOUNT_OK, nullptr, error)) { return false; }
    const auto pending = client.prepare(ACCOUNT_QUERY_STATE, {}, 10000);
    if (!pending->m_prepared || client.cancel(pending->m_id) != NI_OK || !fixture.wait({&client}, pending) ||
        pending->m_transport != NI_RPC_CANCELLED || pending->m_result != ACCOUNT_CANCELLED || client.pending() != 0)
    { error = "reserved cancellation has no unique cancellation terminal"; return false; }
    if (!exchange(fixture, client, ACCOUNT_QUERY_STATE, {}, ACCOUNT_OK, nullptr, error) || !client.close() || !fixture.stop())
    { if (error.empty()) { error = client.error() + fixture.error(); } return false; }
    return true;
}

bool AccountNetworkTestCases::delivery(const std::string& path, std::string& error)
{
    AccountNetworkFixture fixture(path);
    AccountNetworkClient client(AccountNativeFunctions());
    if (!fixture.start({101}) || !fixture.connect(client, 101, 0x52)) { error = fixture.error(); return false; }
    const auto password = credentials(CSystem::GetName(path, 3));
    if (!exchange(fixture, client, ACCOUNT_REGISTER_PASSWORD, password, ACCOUNT_OK, nullptr, error)) { return false; }
    const auto a = client.prepare(ACCOUNT_QUERY_STATE, {}, 10000);
    const auto b = client.prepare(ACCOUNT_LOGOUT, {}, 10000);
    if (!a->m_prepared || !b->m_prepared || a->m_id == b->m_id || client.submit(b) != NI_OK || client.submit(a) != NI_OK ||
        !fixture.wait({&client}, b) || !fixture.wait({&client}, a) || b->m_transport != NI_RPC_SUCCESS ||
        a->m_transport != NI_RPC_SUCCESS || b->m_result != ACCOUNT_OK || a->m_result != ACCOUNT_CANCELLED || client.pending() != 0)
    { error = CStringManager::Format("B-logout/A-query: A prepared=%u id=%llu tx=%u result=%d submit=%d; B prepared=%u id=%llu tx=%u result=%d submit=%d; ",
        a->m_prepared ? 1 : 0, a->m_id, a->m_transport, a->m_result, a->m_submission,
        b->m_prepared ? 1 : 0, b->m_id, b->m_transport, b->m_result, b->m_submission) + fixture.error(); return false; }
    AccountTestMessage actual;
    if (!actual.parse(a->m_response) || actual.number(ACCOUNT_FIELD_RESULT) != ACCOUNT_UNAUTHORIZED || !actual.good())
    { error = "query body did not observe previously submitted logout"; return false; }
    if (!exchange(fixture, client, ACCOUNT_LOGIN_PASSWORD, password, ACCOUNT_OK, nullptr, error) || !client.close() || !fixture.stop())
    { if (error.empty()) { error = client.error() + fixture.error(); } return false; }
    return true;
}

bool AccountNetworkTestCases::recovery(const std::string& path, std::string& error)
{
    AccountNetworkFixture fixture(path);
    AccountNetworkClient client(AccountNativeFunctions());
    if (!fixture.start({101}) || !fixture.connect(client, 101, 0x53)) { error = fixture.error(); return false; }
    if (!exchange(fixture, client, ACCOUNT_REGISTER_PASSWORD, credentials(CSystem::GetName(path, 3)), ACCOUNT_OK, nullptr, error)) { return false; }
    std::string uid;
    if (!identity(client, uid) || !fixture.restartAccount()) { error = fixture.error(); return false; }
    // 只读查询可在明确不可用后重试，任何写请求都不自动重放。
    const uint64_t deadline = AccountNetworkClient::now() + 15000;
    bool restored = false;
    while (AccountNetworkClient::now() < deadline)
    {
        const auto request = client.request(ACCOUNT_QUERY_STATE, {}, 2000);
        if (!fixture.wait({&client}, request)) { error = fixture.error(); return false; }
        if (request->m_transport == NI_RPC_SUCCESS && request->m_result == ACCOUNT_OK) { restored = true; break; }
        if (request->m_transport != NI_RPC_UNAVAILABLE && request->m_transport != NI_RPC_BUSY && request->m_transport != NI_RPC_TIMEOUT)
        { error = "unexpected read recovery failure"; return false; }
        CSystem::sleepPrecise(20);
    }
    std::string actual;
    if (!restored || !identity(client, actual) || actual != uid || !AccountNetworkScalar(path, "SELECT COUNT(*) FROM account_users", 1) ||
        !client.close() || !fixture.stop()) { error = "persistent session recovery failed: " + fixture.error(); return false; }
    return true;
}

bool AccountNetworkTestCases::facilities(const std::string& path, std::string& error)
{
    const std::string log = path + ".capture.log";
    uint32_t pid = 0;
    uint64_t monitor = 0;
    if (AccountTestPlatform::startCapturedProcess(g_config.m_testExecutable, {"--test-fixture-exit=17"}, log, pid, monitor) != 0 || pid == 0 || monitor == 0)
    { error = "owned capture fixture did not start"; return false; }
    int32_t code = 0;
    const uint64_t deadline = AccountNetworkClient::now() + 5000;
    int32_t observed = 0;
    while ((observed = CSystem::pollProcessMonitor(monitor, code)) == 0 && AccountNetworkClient::now() < deadline) { CSystem::sleepPrecise(2); }
    if (observed != 1 || code != 17) { CSystem::killProcess(pid); CSystem::closeProcessMonitor(monitor); error = "captured child exit mismatch"; return false; }
    CSystem::closeProcessMonitor(monitor);
    uint32_t refusedPid = 0;
    uint64_t refusedMonitor = 0;
    std::vector<uint8_t> bytes;
    if (!CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(log), 4096, bytes) ||
        std::string(bytes.begin(), bytes.end()).find("ACCOUNT_TEST_FIXTURE_READY") == std::string::npos ||
        AccountTestPlatform::startCapturedProcess(g_config.m_testExecutable, {"--test-fixture-exit=0"}, log, refusedPid, refusedMonitor) == 0 || refusedPid != 0 || refusedMonitor != 0)
    { error = "capture content or exclusive output refusal failed"; return false; }
    uint64_t privateBytes = 0, workingSet = 0, cpu = 0;
    uint32_t handles = 0, threads = 0;
    if (!AccountTestPlatform::queryProcessResources(0, privateBytes, workingSet, cpu, handles, threads) || privateBytes == 0 || workingSet == 0 || handles == 0 || threads == 0)
    { error = "current process resource observation failed"; return false; }
    intptr_t output = AccountTestPlatform::createObservedOutputFile((path + ".live.csv").c_str());
    if (output == -1) { error = "live report creation failed"; return false; }
    const char row[] = "id,status\n113,RUNNING\n";
    const bool written = CSystem::writeFileHandle(output, 0, reinterpret_cast<const uint8_t*>(row), sizeof(row) - 1) &&
        CSystem::flushFileHandle(output) && CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(path + ".live.csv"), 4096, bytes);
    CSystem::closeFileHandle(&output);
    if (!written || bytes.size() != sizeof(row) - 1) { error = "report is not readable while being written"; return false; }
    return true;
}

bool AccountNetworkTestCases::parallel(const std::string& path, std::string& error)
{
    return functional(path, AccountNativeParallelFunctions(), false, error);
}