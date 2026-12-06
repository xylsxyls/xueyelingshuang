#include "AccountDatabaseTestCases.h"
#include "AccountRaceTask.h"
#include "AccountNetworkFixture.h"
#include "Cini/CiniAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <cstring>
#include <functional>
#include <sstream>
#include <chrono>
#include <ctime>
#include <iostream>

/** 独立断言
@param [in] expected 条件
@param [in] reason 诊断
*/
static void CheckAccount(bool expected, const char* reason)
{
    accountTestCheckpoint();
    if (!expected) throw std::runtime_error(reason);
}

/** 指定操作必须失败且返回精确业务状态
@param [in] code 预期结果
@param [in] action 被测操作
*/
static void AccountError(int32_t code, const std::function<int32_t()>& action)
{
    CheckAccount(action() == code, "unexpected account error category or success");
}

/** 成功路径必须显式验证结果，失败的默认字段不能冒充成功
@param [in] value 被测身份
@return 成功的原结果
*/
static AccountIdentity VerifiedAccount(const AccountIdentity& value)
{
    CheckAccount(value.m_result == ACCOUNT_OK, "account identity operation failed");
    return value;
}

/** 成功订单必须已经提交
@param [in] value 被测订单
@return 原成功订单
*/
static AccountMathOrder VerifiedAccount(const AccountMathOrder& value)
{
    CheckAccount(value.m_result == ACCOUNT_OK, "account order operation failed");
    return value;
}

/** 测试发送适配，仅捕获本例代码，不联系任何真实号码
@param [in] context 本例拥有的字符串
@param [in] phone 测试规范号码
@param [in] code 服务生成的验证码
@param [in] expires 有效秒数
@return 测试适配是否接纳
*/
static int32_t CaptureAccountTestSms(void* context, const char* phone, const char* code, uint32_t expires)
{
    if (!context || !phone || !code || expires != 300) return ACCOUNT_INVALID;
    *static_cast<std::string*>(context) = code;
    return ACCOUNT_OK;
}

void AccountDatabaseTestCases::providers(const std::string& path)
{
    AccountDatabase database(path, true);
    const NetInterfaceOrigin mini = origin(3, 0x44);
    const NetInterfaceOrigin app = origin(2, 0x33);
    AccountProviderIdentity verified = {};
    std::memcpy(verified.issuer, "wechat-mini:fixture", 19);
    std::memcpy(verified.subject, "mini-subject", 13);
    std::memcpy(verified.unionIssuer, "wechat-union:fixture", 20);
    std::memcpy(verified.unionSubject, "verified-union-subject", 23);
    const AccountIdentity initial = VerifiedAccount(database.loginExternal(verified, mini, 200, 1000));
    CheckAccount(initial.m_login.size() == 17 && initial.m_phone.empty() && initial.m_passwordChangeRequired, "external automatic account");
    std::memset(verified.issuer, 0, sizeof(verified.issuer));
    std::memset(verified.subject, 0, sizeof(verified.subject));
    std::memcpy(verified.issuer, "wechat-app:fixture", 18);
    std::memcpy(verified.subject, "app-subject", 12);
    const AccountIdentity shared = VerifiedAccount(database.loginExternal(verified, app, 201, 1001));
    CheckAccount(shared.m_userId == initial.m_userId && shared.m_previousGeneration.empty() &&
        VerifiedAccount(database.state(initial.m_token, mini, 200, 1001)).m_userId == shared.m_userId,
        "verified union lost shared UID or evicted another product mobile slot");
    std::string captured;
    AccountProviderOptions provider = {};
    provider.structSize = sizeof(provider);
    provider.version = 1;
    provider.context = &captured;
    provider.sendSms = &CaptureAccountTestSms;
    std::atomic<bool> providerActive(false);
    std::string challenge;
    {
        AccountProviderPermit first(providerActive);
        CheckAccount(first.acquired(), "first provider permit");
        challenge = database.sendSms("+8613800000001", 2, shared.m_token, app, 201, 1002, provider, &first);
        AccountProviderPermit second(providerActive);
        CheckAccount(!first.acquired() && second.acquired(), "SMS callback did not return its permit");
        first.release();
        AccountProviderPermit concurrent(providerActive);
        CheckAccount(!concurrent.acquired(), "returned permit released another provider call");
    }
    CheckAccount(database.status() == ACCOUNT_OK && challenge.size() == 32 && captured.size() == 6, "phone challenge dispatch");
    const AccountIdentity bound = VerifiedAccount(database.verifySms(challenge, captured, shared.m_token, true, app, 201, 1003));
    CheckAccount(bound.m_userId == shared.m_userId && bound.m_phone == "+8613800000001" && bound.m_token.empty(), "phone bind ownership");
    const std::string login = database.sendSms("+8613800000001", 1, "", app, 201, 1063, provider);
    CheckAccount(database.status() == ACCOUNT_OK && login.size() == 32, "phone login challenge");
    const AccountIdentity byPhone = VerifiedAccount(database.verifySms(login, captured, "", false, app, 201, 1064));
    CheckAccount(byPhone.m_userId == bound.m_userId && byPhone.m_token.size() == 64, "phone login lost shared external account");
    const std::string fresh = database.sendSms("+8613800000002", 1, "", app, 201, 1065, provider);
    CheckAccount(database.status() == ACCOUNT_OK && fresh.size() == 32, "phone registration challenge");
    const AccountIdentity automatic = VerifiedAccount(database.verifySms(fresh, captured, "", false, app, 201, 1066));
    CheckAccount(automatic.m_login.size() == 17 && automatic.m_userId != bound.m_userId && automatic.m_passwordChangeRequired, "phone automatic registration");
}

void AccountDatabaseTestCases::answerBudget(const std::string& path)
{
    AccountDatabase database(path, true);
    const NetInterfaceOrigin desktop = origin(1, 0x71);
    const AccountIdentity user = VerifiedAccount(database.registerPassword("answer_budget", "test-password-123", desktop, 101, 1000));
    const AccountMathOrder pending = VerifiedAccount(database.createMathOrder(user.m_token, desktop, 101, AccountCrypto::randomHex(16), 1000));
    for (int32_t attempt = 1; attempt <= 5; ++attempt)
    {
        const int32_t expected = attempt < 5 ? ACCOUNT_WRONG_ANSWER : ACCOUNT_ATTEMPTS_EXHAUSTED;
        CheckAccount(database.answerQuestion(user.m_token, desktop, 101, pending.m_orderId,
            pending.m_questionId, 10000, 1000).m_result == expected, "wrong answer result did not follow five-attempt budget");
        const AccountMathOrder current = VerifiedAccount(database.queryOrder(user.m_token, desktop, 101, pending.m_orderId, 1000));
        CheckAccount(current.m_attemptsLeft == 5 - attempt &&
            current.m_state == (attempt < 5 ? ACCOUNT_ORDER_PENDING : ACCOUNT_ORDER_EXHAUSTED),
            "order exhausted before the fifth wrong answer");
    }
    CheckAccount(database.answerQuestion(user.m_token, desktop, 101, pending.m_orderId,
        pending.m_questionId, solve(pending.m_question), 1000).m_result == ACCOUNT_ATTEMPTS_EXHAUSTED,
        "exhausted order still fulfilled");
    CheckAccount(VerifiedAccount(database.state(user.m_token, desktop, 101, 1000)).m_vipUntil == 0,
        "wrong answers granted VIP");
}

/** 打开独立观察连接，配置只来源于当前随机库
@param [in] path 本例配置
@param [in,out] inspect 本例独占连接
@return 实际测试数据库名
*/
static std::string OpenAccountInspector(const std::string& path, MysqlCpp& inspect)
{
    std::vector<uint8_t> bytes;
    CheckAccount(CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(path), 16384, bytes), "read isolated inspector config");
    Cini config("", true);
    CheckAccount(config.loadData(std::string(bytes.begin(), bytes.end())), "load isolated inspector config");
    MysqlCppConfig options;
    options.m_ip = config.readIni("Host", "MySQL");
    options.m_port = std::stoi(config.readIni("Port", "MySQL"));
    options.m_account = config.readIni("User", "MySQL");
    options.m_password = config.readIni("Password", "MySQL");
    options.m_dbName = config.readIni("Database", "MySQL");
    options.m_autoCommit = true;
    CheckAccount(options.m_dbName.find("account_test_") == 0 && inspect.connect(options), "open random database inspector");
    return options.m_dbName;
}

/** 观察隔离MySQL的真实语句计数，不使用产品内部统计值
@param [in,out] inspect 独立观察连接
@param [in] name 固定服务器计数器名称
@return 服务器累计值
*/
static int64_t AccountSqlCounter(MysqlCpp& inspect, const char* name)
{
    CheckAccount(std::strcmp(name, "Com_stmt_prepare") == 0, "unknown SQL counter");
    const auto statement = inspect.prepare("SHOW GLOBAL STATUS LIKE 'Com_stmt_prepare'");
    CheckAccount(statement && statement->isValid(), "prepare server SQL counter");
    const auto rows = inspect.query(statement, false);
    CheckAccount(rows && rows->isValid() && rows->next(), "read server SQL counter");
    return rows->getInt64(1);
}

void AccountDatabaseTestCases::sqlCost(const std::string& path)
{
    AccountDatabase database(path, true);
    const NetInterfaceOrigin first = origin(1, 0x72);
    const NetInterfaceOrigin second = origin(1, 0x73);
    const AccountIdentity a = VerifiedAccount(database.registerPassword("cost_first", "test-password-123", first, 101, 1000));
    const AccountIdentity b = VerifiedAccount(database.registerPassword("cost_second", "test-password-456", second, 103, 1000));
    MysqlCpp inspect;
    OpenAccountInspector(path, inspect);
    VerifiedAccount(database.state(a.m_token, first, 101, 1000));
    std::ostringstream report;
    report << "phase,count,elapsed_us,server_prepares\n";
    const int64_t before = AccountSqlCounter(inspect, "Com_stmt_prepare");
    auto began = std::chrono::steady_clock::now();
    for (uint32_t iteration = 0; iteration < 20; ++iteration)
    {
        const bool even = iteration % 2 == 0;
        const AccountIdentity state = VerifiedAccount(database.state(even ? a.m_token : b.m_token,
            even ? first : second, even ? 101 : 103, 1000));
        CheckAccount(state.m_userId == (even ? a.m_userId : b.m_userId) && state.m_product == (even ? 101u : 103u),
            "SQL reuse leaked another account binding");
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - began).count();
    const int64_t prepares = AccountSqlCounter(inspect, "Com_stmt_prepare") - before;
    report << "state,20," << elapsed << ',' << prepares << '\n';
    const int64_t loginBefore = AccountSqlCounter(inspect, "Com_stmt_prepare");
    began = std::chrono::steady_clock::now();
    const AccountIdentity logged = VerifiedAccount(database.loginPassword("cost_first", "test-password-123", first, 101, 1000));
    report << "password_login,1," << std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - began).count() << ',' <<
        AccountSqlCounter(inspect, "Com_stmt_prepare") - loginBefore << '\n';
    const int64_t refreshBefore = AccountSqlCounter(inspect, "Com_stmt_prepare");
    began = std::chrono::steady_clock::now();
    const AccountIdentity rotated = VerifiedAccount(database.refresh(logged.m_token, first, 101, 1000));
    report << "refresh,1," << std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - began).count() << ',' <<
        AccountSqlCounter(inspect, "Com_stmt_prepare") - refreshBefore << '\n';
    CheckAccount(rotated.m_userId == a.m_userId && rotated.m_generation == logged.m_generation && rotated.m_token != logged.m_token,
        "optimized refresh changed identity/generation or retained token");
    CheckAccount(AccountNetworkFixture::write(path + ".sql-cost.csv", report.str()), "write SQL cost report");
    CheckAccount(prepares <= 40, "repeated state queries recompiled avoidable parameterless statements");
}

void AccountDatabaseTestCases::committedState(const std::string& path)
{
    AccountDatabase database(path, true);
    const NetInterfaceOrigin desktop = origin(1, 0x75);
    const AccountIdentity user = VerifiedAccount(database.registerPassword("snapshot_user", "test-password-123", desktop, 101, 1000));
    MysqlCpp writer;
    OpenAccountInspector(path, writer);
    bool snapshotIsolation = false;
    {
        const auto isolation = writer.query(writer.prepare("SELECT @@session.transaction_isolation"), false);
        CheckAccount(isolation && isolation->isValid() && isolation->next(), "inspect isolation mode");
        const std::string mode = isolation->getString(0);
        snapshotIsolation = mode == "REPEATABLE-READ" || mode == "READ-COMMITTED";
    }
    const auto clock = writer.prepare("UPDATE account_meta SET value=1001 WHERE `key`='last_utc'");
    const auto revoke = writer.prepare("UPDATE account_users SET enabled=0 WHERE login='snapshot_user'");
    CheckAccount(clock && revoke && clock->isValid() && revoke->isValid(), "prepare independent writer");
    for (int pass = 0; pass < 2; ++pass)
    {
        CheckAccount(writer.beginTransaction() && writer.executeUpdate(clock, false).m_affectedRows == 1 &&
            writer.executeUpdate(revoke, false).m_affectedRows == 1, "stage uncommitted clock and revocation");
        if (snapshotIsolation)
        {
            CheckAccount(VerifiedAccount(database.state(user.m_token, desktop, 101, 1000)).m_userId == user.m_userId &&
                database.state(user.m_token, desktop, 101, 1000, true).m_result == ACCOUNT_VIP_REQUIRED,
                "reader waited for writer or observed uncommitted data");
        }
        else
        {
            CheckAccount(database.state(user.m_token, desktop, 101, 1000).m_result == ACCOUNT_BUSY,
                "reader skipped the required clock lock in this isolation mode");
        }
        if (pass == 0)
        {
            CheckAccount(writer.rollback() &&
                VerifiedAccount(database.state(user.m_token, desktop, 101, 1000)).m_userId == user.m_userId,
                "rolled back revocation leaked");
        }
        else
        {
            CheckAccount(writer.commit(), "commit clock and revocation");
        }
    }
    CheckAccount(database.state(user.m_token, desktop, 101, 1000).m_result == ACCOUNT_CLOCK_ERROR &&
        database.state(user.m_token, desktop, 101, 1001).m_result == ACCOUNT_UNAUTHORIZED,
        "committed clock or revocation missed");
}

void AccountDatabaseTestCases::refreshFailure(const std::string& path)
{
    AccountDatabase database(path, true);
    const NetInterfaceOrigin desktop = origin(1, 0x74);
    const AccountIdentity user = VerifiedAccount(database.registerPassword("refresh_fault", "test-password-123", desktop, 101, 1000));
    MysqlCpp inspect;
    const std::string name = OpenAccountInspector(path, inspect);
    CheckAccount(inspect.executeUpdate(inspect.prepare("CREATE TABLE account_test_refresh_guard "
        "(token_hash VARBINARY(64) PRIMARY KEY) ENGINE=InnoDB"), false).m_success,
        "create isolated refresh guard");
    const auto guard = inspect.prepare("INSERT INTO account_test_refresh_guard(token_hash) VALUES(?)");
    guard->setString(0, AccountCrypto::digest(user.m_token));
    CheckAccount(inspect.executeUpdate(guard, false).m_success &&
        inspect.executeUpdate(inspect.prepare("ALTER TABLE account_session_tokens ADD CONSTRAINT account_test_refresh_guard_fk "
        "FOREIGN KEY(token_hash) REFERENCES account_test_refresh_guard(token_hash)"), false).m_success,
        "install isolated refresh faults");
    CheckAccount(database.refresh(user.m_token, desktop, 101, 1001).m_result == ACCOUNT_CONFLICT,
        "refresh constraint fault reported success");
    CheckAccount(VerifiedAccount(database.state(user.m_token, desktop, 101, 1000)).m_userId == user.m_userId,
        "failed refresh changed old token or committed clock");
    CheckAccount(inspect.executeUpdate(inspect.prepare("ALTER TABLE account_session_tokens DROP FOREIGN KEY account_test_refresh_guard_fk"), false).m_success &&
        inspect.executeUpdate(inspect.prepare("DROP TABLE account_test_refresh_guard"), false).m_success,
        "remove owned refresh faults");
    const AccountIdentity rotated = VerifiedAccount(database.refresh(user.m_token, desktop, 101, 1001));
    CheckAccount(database.state(user.m_token, desktop, 101, 1001).m_result == ACCOUNT_UNAUTHORIZED,
        "old token survived committed refresh");
    CheckAccount(database.state(rotated.m_token, desktop, 101, 1000).m_result == ACCOUNT_CLOCK_ERROR,
        "committed clock rolled backward");
    VerifiedAccount(database.state(rotated.m_token, desktop, 101, 1001));
    uint64_t connection = 0;
    {
        const auto query = inspect.prepare("SELECT ID FROM information_schema.PROCESSLIST WHERE DB=? AND ID<>CONNECTION_ID()");
        query->setString(0, name);
        const auto rows = inspect.query(query, false);
        CheckAccount(rows && rows->isValid() && rows->next(), "find owned warmed connection");
        connection = rows->getUInt64(0);
        CheckAccount(connection != 0 && !rows->next(), "connection fault target was not unique to random database");
    }
    CheckAccount(inspect.executeUpdate(inspect.prepare("KILL CONNECTION " + std::to_string(connection)), false).m_success,
        "disconnect only owned warmed connection");
    const AccountIdentity recovered = VerifiedAccount(database.state(rotated.m_token, desktop, 101, 1001));
    CheckAccount(recovered.m_userId == user.m_userId && recovered.m_generation == rotated.m_generation,
        "recreated statement connection lost authoritative identity");
}

NetInterfaceOrigin AccountDatabaseTestCases::origin(uint32_t platform, uint8_t device)
{
    NetInterfaceOrigin result = {};
    result.m_endpoint = UINT64_C(0x100000007);
    result.m_platform = platform;
    std::memset(result.m_device, device, sizeof(result.m_device));
    return result;
}

int32_t AccountDatabaseTestCases::solve(const std::string& text)
{
    std::istringstream input(text);
    int32_t left = 0;
    int32_t right = 0;
    char operation = 0;
    std::string equal;
    std::string mark;
    input >> left >> operation >> right >> equal >> mark;
    CheckAccount(!input.fail() && left >= 1 && left <= 20 && right >= 1 && right <= 20 && equal == "=" && mark == "?",
        "server question cannot be independently parsed");
    if (operation == '+') return left + right;
    if (operation == '-') return left - right;
    if (operation == '*') return left * right;
    throw std::runtime_error("unexpected math operation");
}

void AccountDatabaseTestCases::cryptoAndSchema(const std::string& path)
{
    // 独立参考：操作系统实现和可移植实现必须消费完整字节，包括内嵌零。
    {
        const std::string password("binary\0password", 15);
        const std::string salt("01234567\089abcdef", 16);
        uint8_t expected[32] = {};
        CheckAccount(NetInterface::pbkdf2Sha256(reinterpret_cast<const uint8_t*>(password.data()),
            static_cast<uint32_t>(password.size()), reinterpret_cast<const uint8_t*>(salt.data()),
            static_cast<uint32_t>(salt.size()), 100000, expected, sizeof(expected)) == NI_OK, "reference password derivation");
        const char digits[] = "0123456789abcdef";
        std::string hex;
        for (uint8_t byte : expected) { hex += digits[byte >> 4]; hex += digits[byte & 15]; }
        CheckAccount(AccountCrypto::password(password, salt) == hex, "platform PBKDF2 changed stored password format");
        NetInterface::wipe(expected, sizeof(expected));
    }

    CheckAccount(AccountCrypto::digest("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA256 independent vector");
    // 预期由Python/OpenSSL hashlib独立生成，不能来自被测Mbed TLS输出。
    CheckAccount(AccountCrypto::password("password-123", "0123456789abcdef0123456789abcdef") ==
        "51989a98bc0c06a7010e0389c8070ca63e3d55ccedbc0857562e77c4a15da182", "fixed PBKDF2 SHA256 100000 independent vector");
    const std::string a = AccountCrypto::randomHex(32);
    const std::string b = AccountCrypto::randomHex(32);
    CheckAccount(a != b && AccountCrypto::isHex(a, 64) && !AccountCrypto::equal(a, b) && AccountCrypto::equal(a, a),
        "session random/constant content comparison");
    AccountDatabase database(path, true);
    CheckAccount(database.status() == ACCOUNT_OK, "open isolated MySQL account schema");
    std::vector<uint8_t> bytes;
    CheckAccount(CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(path), 16384, bytes), "read isolated MySQL configuration");
    Cini config("", true);
    CheckAccount(config.loadData(std::string(bytes.begin(), bytes.end())), "load isolated MySQL configuration");
    MysqlCppConfig options;
    options.m_ip = config.readIni("Host", "MySQL");
    options.m_port = std::stoi(config.readIni("Port", "MySQL"));
    options.m_account = config.readIni("User", "MySQL");
    options.m_password = config.readIni("Password", "MySQL");
    options.m_dbName = config.readIni("Database", "MySQL");
    options.m_autoCommit = true;
    AccountSqlContext inspect;
    inspect.m_connected = inspect.m_handle.connect(options);
    CheckAccount(inspect.good(), "inspect MySQL account schema");
    AccountSql schema(inspect, "SELECT value FROM account_meta WHERE `key`='schema_version'");
    CheckAccount(schema.step() && schema.integer(0) == 6, "account MySQL schema version");
    AccountSql marker(inspect, "SELECT value FROM account_meta WHERE `key`='application_id'");
    CheckAccount(marker.step() && marker.integer(0) == 0x41434332, "account database marker");
    AccountSql durable(inspect, "SELECT @@global.innodb_flush_log_at_trx_commit");
    CheckAccount(durable.step() && durable.integer(0) == 1, "durable MySQL commit required");
    AccountSql engines(inspect, "SELECT count(*) FROM information_schema.tables WHERE table_schema=DATABASE() AND engine<>'InnoDB'");
    CheckAccount(engines.step() && engines.integer(0) == 0, "nontransactional account table rejected");
    AccountError(ACCOUNT_INVALID, []() { AccountDatabase relative("account.sqlite", true); return relative.status(); });
}

void AccountDatabaseTestCases::registration(const std::string& path)
{
    const NetInterfaceOrigin desktop = origin(1, 0x11);
    AccountIdentity first;
    {
        AccountDatabase database(path, true);
        first = VerifiedAccount(database.registerPassword("Test_Account", "test-password-123", desktop, PROJECT_LUMA_PLAYER, 1000));
        CheckAccount(first.m_login == "test_account" && first.m_userId.size() == 34 && first.m_token.size() == 64 &&
            first.m_vipUntil == 0 && first.m_slot == 1 && first.m_phone.empty(), "registered account values");
        AccountError(ACCOUNT_UNAUTHORIZED, [&]() { return database.loginPassword("test_account", "wrong-password", desktop, PROJECT_LUMA_PLAYER, 1001).m_result; });
        AccountError(ACCOUNT_CONFLICT, [&]() { return database.registerPassword("TEST_ACCOUNT", "another-password", desktop, PROJECT_LUMA_PLAYER, 1001).m_result; });
        AccountError(ACCOUNT_VIP_REQUIRED, [&]() { return database.state(first.m_token, desktop, PROJECT_LUMA_PLAYER, 1001, true).m_result; });
    }
    AccountDatabase reopened(path, true);
    const AccountIdentity restored = VerifiedAccount(reopened.state(first.m_token, desktop, PROJECT_LUMA_PLAYER, 1002));
    CheckAccount(restored.m_userId == first.m_userId && restored.m_login == first.m_login && restored.m_token.empty() &&
        restored.m_vipUntil == 0, "account restart or product sharing failed");
    AccountError(ACCOUNT_UNAUTHORIZED, [&]() { return reopened.state(first.m_token, desktop, PROJECT_PDF_READER, 1002).m_result; });
    CheckAccount(VerifiedAccount(reopened.loginPassword("test_account", "test-password-123", desktop, PROJECT_PDF_READER, 1002)).m_userId == first.m_userId,
        "independent product login did not preserve UID");
    const AccountIdentity automatic = VerifiedAccount(reopened.registerPassword("", "auto-password-123", desktop, PROJECT_COOK, 1002));
    CheckAccount(automatic.m_login.size() == 17 && automatic.m_userId != first.m_userId, "automatic account missing");
    AccountError(ACCOUNT_CLOCK_ERROR, [&]() { return reopened.state(first.m_token, desktop, PROJECT_LUMA_PLAYER, 999).m_result; });
}

void AccountDatabaseTestCases::productSchemaUpgrade(const std::string& path)
{
    const NetInterfaceOrigin pc = origin(1, 0x11);
    AccountIdentity a;
    AccountIdentity b;
    AccountMathOrder order;
    {
        AccountDatabase initial(path, true);
        a = VerifiedAccount(initial.registerPassword("schema5_user", "preserved-password", pc, 101, 1000));
        b = VerifiedAccount(initial.loginPassword("schema5_user", "preserved-password", pc, 103, 1000));
        const AccountMathOrder pending = VerifiedAccount(initial.createMathOrder(a.m_token, pc, 101, AccountCrypto::randomHex(16), 1000));
        order = VerifiedAccount(initial.answerQuestion(a.m_token, pc, 101, pending.m_orderId, pending.m_questionId,
            solve(pending.m_question), 1000));
    }
    std::vector<uint8_t> bytes;
    CheckAccount(CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(path), 16384, bytes), "schema5 fixture configuration read");
    Cini config("", true);
    CheckAccount(config.loadData(std::string(bytes.begin(), bytes.end())), "schema5 fixture configuration parse");
    MysqlCppConfig options;
    options.m_ip = config.readIni("Host", "MySQL");
    options.m_port = std::stoi(config.readIni("Port", "MySQL"));
    options.m_account = config.readIni("User", "MySQL");
    options.m_password = config.readIni("Password", "MySQL");
    options.m_dbName = config.readIni("Database", "MySQL");
    options.m_autoCommit = true;
    options.m_autoReconnect = false;
    AccountSqlContext inspect;
    inspect.m_connected = inspect.m_handle.connect(options);
    CheckAccount(inspect.m_connected && inspect.good(), "schema5 fixture MySQL connection");
    const std::string generation(32, 'e');
    const std::string device(32, '1');
    const std::string tokenA = AccountCrypto::digest(a.m_token);
    const std::string tokenB = AccountCrypto::digest(b.m_token);
    {
        AccountSql vip(inspect, "INSERT INTO account_vip(user_id,product,until_utc,level) VALUES(?,103,9000,4)");
        vip.text(1, a.m_userId);
        vip.execute();
    }
    for (int32_t checkpoint = 0; checkpoint < 5; ++checkpoint)
    {
        // 独立声明旧schema5，不调用产品升级代码生成旧库，也不删除任何用户/VIP/订单。
        AccountSql::run(inspect,
            "DROP TABLE account_session_tokens;DROP TABLE account_sessions;"
            "CREATE TABLE account_sessions(user_id VARBINARY(34) NOT NULL,slot INT NOT NULL,device VARBINARY(32) NOT NULL,"
            "token_hash VARBINARY(64) NOT NULL UNIQUE,generation VARBINARY(32) NOT NULL,expires_utc BIGINT NOT NULL,"
            "updated_utc BIGINT NOT NULL,PRIMARY KEY(user_id,slot),FOREIGN KEY(user_id) REFERENCES account_users(user_id)) ENGINE=InnoDB;"
            "CREATE TABLE account_session_tokens(token_hash VARBINARY(64) PRIMARY KEY,user_id VARBINARY(34) NOT NULL,"
            "slot INT NOT NULL,product INT NOT NULL,generation VARBINARY(32) NOT NULL,expires_utc BIGINT NOT NULL,"
            "UNIQUE(user_id,slot,product),FOREIGN KEY(user_id,slot) REFERENCES account_sessions(user_id,slot) ON DELETE CASCADE) ENGINE=InnoDB;"
            "UPDATE account_meta SET value=5 WHERE `key`='schema_version'");
        {
            AccountSql parent(inspect, "INSERT INTO account_sessions VALUES(?,1,?,?,?,?,1000)");
            parent.text(1, a.m_userId);
            parent.text(2, device);
            parent.text(3, tokenA);
            parent.text(4, generation);
            parent.integer(5, a.m_sessionExpires);
            parent.execute();
            AccountSql tokens(inspect, "INSERT INTO account_session_tokens VALUES(?,?,1,101,?,?),(?,?,1,103,?,?)");
            tokens.text(1, tokenA);
            tokens.text(2, a.m_userId);
            tokens.text(3, generation);
            tokens.integer(4, a.m_sessionExpires);
            tokens.text(5, tokenB);
            tokens.text(6, b.m_userId);
            tokens.text(7, generation);
            tokens.integer(8, b.m_sessionExpires);
            tokens.execute();
        }
        if (checkpoint >= 1)
        {
            AccountSql::run(inspect, "ALTER TABLE account_sessions ADD product INT NOT NULL DEFAULT 0");
        }
        if (checkpoint == 1)
        {
            AccountSql::run(inspect, "ALTER TABLE account_session_tokens DROP FOREIGN KEY account_session_tokens_ibfk_1,"
                "ADD CONSTRAINT unexpected_legacy_parent FOREIGN KEY(user_id,slot) REFERENCES account_sessions(user_id,slot) ON DELETE CASCADE");
            CheckAccount(inspect.good(), "unknown foreign key fixture");
            {
                AccountDatabase refused(path, true);
                CheckAccount(refused.status() == ACCOUNT_STORAGE_FAILED, "unknown legacy FK must fail before destructive parent deletion");
            }
            AccountSql tokens(inspect, "SELECT count(*) FROM account_session_tokens");
            AccountSql parents(inspect, "SELECT count(*) FROM account_sessions");
            AccountSql version(inspect, "SELECT value FROM account_meta WHERE `key`='schema_version'");
            CheckAccount(tokens.step() && tokens.integer(0) == 2 && parents.step() && parents.integer(0) == 1 &&
                version.step() && version.integer(0) == 5, "unsupported FK upgrade lost tokens/parents or finalized schema");
            AccountSql::run(inspect, "ALTER TABLE account_session_tokens DROP FOREIGN KEY unexpected_legacy_parent,"
                "ADD CONSTRAINT account_session_tokens_ibfk_1 FOREIGN KEY(user_id,slot) REFERENCES account_sessions(user_id,slot) ON DELETE CASCADE");
        }
        if (checkpoint >= 2)
        {
            AccountSql::run(inspect, "ALTER TABLE account_session_tokens DROP FOREIGN KEY account_session_tokens_ibfk_1;"
                "ALTER TABLE account_sessions DROP PRIMARY KEY,ADD PRIMARY KEY(user_id,slot,product);"
                "ALTER TABLE account_sessions DROP INDEX token_hash");
        }
        if (checkpoint >= 3)
        {
            // 中断在两个新父槽已写入但旧共享槽未移除的布局。
            AccountSql copies(inspect, "INSERT INTO account_sessions(user_id,slot,device,token_hash,generation,expires_utc,updated_utc,product) "
                                       "VALUES(?,1,?,?,?,?,1000,101),(?,1,?,?,?,?,1000,103)");
            copies.text(1, a.m_userId);
            copies.text(2, device);
            copies.text(3, tokenA);
            copies.text(4, generation);
            copies.integer(5, a.m_sessionExpires);
            copies.text(6, b.m_userId);
            copies.text(7, device);
            copies.text(8, tokenB);
            copies.text(9, generation);
            copies.integer(10, b.m_sessionExpires);
            copies.execute();
        }
        if (checkpoint >= 4)
        {
            AccountSql::run(inspect, "DELETE FROM account_sessions WHERE product=0;"
                "ALTER TABLE account_sessions ADD UNIQUE KEY token_hash(token_hash)");
        }
        CheckAccount(inspect.good(), "independent schema5/interrupted-DDL fixture creation");
        const int64_t utc = 1010 + checkpoint * 10;
        {
            AccountDatabase upgraded(path, true);
            CheckAccount(upgraded.status() == ACCOUNT_OK, "schema5 product upgrade/resume failed");
            const AccountIdentity keptA = VerifiedAccount(upgraded.state(a.m_token, pc, 101, utc));
            const AccountIdentity keptB = VerifiedAccount(upgraded.state(b.m_token, pc, 103, utc));
            CheckAccount(keptA.m_userId == a.m_userId && keptB.m_userId == a.m_userId &&
                keptA.m_generation == generation && keptB.m_generation == generation &&
                keptA.m_sessionExpires == a.m_sessionExpires && keptB.m_sessionExpires == b.m_sessionExpires,
                "upgrade changed token ownership, generation, device or expiry");
            CheckAccount(keptA.m_vipUntil == order.m_fulfilledUntil && keptA.m_vipLevel == 1 &&
                keptB.m_vipUntil == 9000 && keptB.m_vipLevel == 4,
                "upgrade changed independent VIP records");
            CheckAccount(VerifiedAccount(upgraded.queryOrder(a.m_token, pc, 101, order.m_orderId, utc)).m_fulfilledUntil == order.m_fulfilledUntil,
                "upgrade lost fulfilled order");
            AccountError(ACCOUNT_UNAUTHORIZED, [&]() { return upgraded.state(a.m_token, pc, 103, utc).m_result; });
            CheckAccount(VerifiedAccount(upgraded.loginPassword("schema5_user", "preserved-password", pc, 101, utc + 1)).m_userId == a.m_userId,
                "upgrade changed account password or UID");
        }
        AccountDatabase reopened(path, true);
        CheckAccount(reopened.status() == ACCOUNT_OK &&
            VerifiedAccount(reopened.state(b.m_token, pc, 103, utc + 2)).m_userId == a.m_userId,
            "reopening upgraded schema revoked another product");
        {
            AccountSql version(inspect, "SELECT value FROM account_meta WHERE `key`='schema_version'");
            CheckAccount(version.step() && version.integer(0) == 6, "product schema version not finalized");
            AccountSql parents(inspect, "SELECT count(*) FROM account_sessions WHERE product IN (101,103)");
            CheckAccount(parents.step() && parents.integer(0) == 2, "upgrade duplicated or lost product parent slots");
            AccountSql engines(inspect, "SELECT count(*) FROM information_schema.tables WHERE table_schema=DATABASE() AND table_name LIKE 'account\\_%' AND engine='InnoDB'");
            CheckAccount(engines.step() && engines.integer(0) == 11, "upgrade left temporary account tables or non-InnoDB data");
        }
    }
}

void AccountDatabaseTestCases::productSessions(const std::string& path)
{
    AccountDatabase database(path, true);
    const NetInterfaceOrigin pcA = origin(1, 0x11);
    const NetInterfaceOrigin pcB = origin(1, 0x22);
    const NetInterfaceOrigin phoneA = origin(2, 0x33);
    const NetInterfaceOrigin phoneB = origin(3, 0x44);
    const AccountIdentity a = VerifiedAccount(database.registerPassword("product_user", "test-password-123", pcA, 101, 1000));
    const AccountIdentity b = VerifiedAccount(database.loginPassword("product_user", "test-password-123", pcB, 103, 1001));
    CheckAccount(VerifiedAccount(database.state(a.m_token, pcA, 101, 1002)).m_userId == b.m_userId,
        "another product with an independent device revoked the existing desktop session");
    CheckAccount(VerifiedAccount(database.state(b.m_token, pcB, 103, 1002)).m_userId == a.m_userId,
        "products do not share the account UID");
    AccountError(ACCOUNT_UNAUTHORIZED, [&]() { return database.state(a.m_token, pcA, 103, 1002).m_result; });
    AccountError(ACCOUNT_UNAUTHORIZED, [&]() { return database.state(b.m_token, pcB, 101, 1002).m_result; });
    const AccountIdentity appA = VerifiedAccount(database.loginPassword("product_user", "test-password-123", phoneA, 101, 1003));
    const AccountIdentity appB = VerifiedAccount(database.loginPassword("product_user", "test-password-123", phoneB, 103, 1004));
    CheckAccount(VerifiedAccount(database.state(appA.m_token, phoneA, 101, 1005)).m_slot == 2 &&
        VerifiedAccount(database.state(appB.m_token, phoneB, 103, 1005)).m_slot == 2,
        "independent mobile installations evicted another product");
    const NetInterfaceOrigin cookDevice = origin(3, 0x55);
    const NetInterfaceOrigin splitDevice = origin(1, 0x66);
    const AccountIdentity cook = VerifiedAccount(database.loginPassword("product_user", "test-password-123", cookDevice, 100, 1005));
    const AccountIdentity split = VerifiedAccount(database.loginPassword("product_user", "test-password-123", splitDevice, 102, 1005));
    CheckAccount(cook.m_userId == a.m_userId && split.m_userId == a.m_userId &&
        VerifiedAccount(database.state(appA.m_token, phoneA, 101, 1005)).m_userId == a.m_userId &&
        VerifiedAccount(database.state(appB.m_token, phoneB, 103, 1005)).m_userId == a.m_userId,
        "four products with independent device identifiers did not coexist");
    const AccountIdentity replaced = VerifiedAccount(database.loginPassword("product_user", "test-password-123", pcB, 101, 1006));
    AccountError(ACCOUNT_UNAUTHORIZED, [&]() { return database.state(a.m_token, pcA, 101, 1007).m_result; });
    CheckAccount(VerifiedAccount(database.state(b.m_token, pcB, 103, 1007)).m_userId == a.m_userId &&
        VerifiedAccount(database.state(appA.m_token, phoneA, 101, 1007)).m_slot == 2,
        "same-product desktop replacement revoked another product or mobile slot");
    const AccountIdentity rotated = VerifiedAccount(database.refresh(replaced.m_token, pcB, 101, 1008));
    AccountError(ACCOUNT_UNAUTHORIZED, [&]() { return database.state(replaced.m_token, pcB, 101, 1009).m_result; });
    CheckAccount(VerifiedAccount(database.state(b.m_token, pcB, 103, 1009)).m_userId == a.m_userId,
        "refresh revoked another product");
    CheckAccount(VerifiedAccount(database.state(cook.m_token, cookDevice, 100, 1009)).m_userId == a.m_userId &&
        VerifiedAccount(database.state(split.m_token, splitDevice, 102, 1009)).m_userId == a.m_userId,
        "replacement/refresh leaked into Cook or SplitViewer");
    const NetInterfaceOrigin newEndpoint = origin(1, 0x22);
    NetInterfaceOrigin recovered = newEndpoint;
    recovered.m_endpoint += 10000;
    AccountDatabase otherInstance(path, true);
    CheckAccount(VerifiedAccount(otherInstance.state(rotated.m_token, recovered, 101, 1010)).m_userId == a.m_userId,
        "a new legal business endpoint or account instance lost the durable identity");
}

void AccountDatabaseTestCases::sessions(const std::string& path)
{
    AccountDatabase database(path, true);
    const NetInterfaceOrigin firstPc = origin(1, 0x11);
    const NetInterfaceOrigin secondPc = origin(1, 0x22);
    const NetInterfaceOrigin phone = origin(2, 0x33);
    const NetInterfaceOrigin wx = origin(3, 0x44);
    const AccountIdentity pc = VerifiedAccount(database.registerPassword("slot_user", "test-password-123", firstPc, PROJECT_LUMA_PLAYER, 1000));
    const AccountIdentity app = VerifiedAccount(database.loginPassword("slot_user", "test-password-123", phone, PROJECT_COOK, 1001));
    const AccountIdentity otherProduct = VerifiedAccount(database.loginPassword("slot_user", "test-password-123", firstPc, PROJECT_PDF_READER, 1001));
    CheckAccount(VerifiedAccount(database.state(pc.m_token, firstPc, PROJECT_LUMA_PLAYER, 1001)).m_userId == otherProduct.m_userId,
        "desktop product login revoked another product");
    CheckAccount(VerifiedAccount(database.state(otherProduct.m_token, firstPc, PROJECT_PDF_READER, 1001)).m_userId == app.m_userId,
        "phone evicted desktop");
    const AccountIdentity mini = VerifiedAccount(database.loginPassword("slot_user", "test-password-123", wx, PROJECT_COOK, 1002));
    AccountError(ACCOUNT_UNAUTHORIZED, [&]() { return database.state(app.m_token, phone, PROJECT_COOK, 1002).m_result; });
    AccountError(ACCOUNT_UNAUTHORIZED, [&]() { return database.state(mini.m_token, phone, PROJECT_COOK, 1002).m_result; });
    const AccountIdentity replacement = VerifiedAccount(database.loginPassword("slot_user", "test-password-123", secondPc, PROJECT_LUMA_PLAYER, 1003));
    AccountError(ACCOUNT_UNAUTHORIZED, [&]() { return database.state(pc.m_token, firstPc, PROJECT_LUMA_PLAYER, 1003).m_result; });
    CheckAccount(VerifiedAccount(database.state(otherProduct.m_token, firstPc, PROJECT_PDF_READER, 1003)).m_userId == pc.m_userId,
        "desktop replacement revoked another product");
    CheckAccount(VerifiedAccount(database.state(mini.m_token, wx, PROJECT_COOK, 1003)).m_slot == 2,
        "desktop evicted shared mobile slot");
    const AccountIdentity refreshed = VerifiedAccount(database.refresh(replacement.m_token, secondPc, PROJECT_LUMA_PLAYER, 1004));
    AccountError(ACCOUNT_UNAUTHORIZED, [&]() { return database.state(replacement.m_token, secondPc, PROJECT_LUMA_PLAYER, 1004).m_result; });
    database.logout(replacement.m_token, secondPc, PROJECT_LUMA_PLAYER, 1004);
    CheckAccount(database.status() == ACCOUNT_OK, "old logout operation failed");
    CheckAccount(VerifiedAccount(database.state(refreshed.m_token, secondPc, PROJECT_LUMA_PLAYER, 1004)).m_userId == pc.m_userId,
        "old logout revoked new token");
    database.logout(refreshed.m_token, secondPc, PROJECT_PDF_READER, 1004);
    CheckAccount(database.status() == ACCOUNT_UNAUTHORIZED, "wrong product logout accepted a live token");
    database.logout(refreshed.m_token, secondPc, PROJECT_LUMA_PLAYER, 1004);
    CheckAccount(database.status() == ACCOUNT_OK, "logout operation failed");
    AccountError(ACCOUNT_UNAUTHORIZED, [&]() { return database.state(refreshed.m_token, secondPc, PROJECT_LUMA_PLAYER, 1004).m_result; });
    CheckAccount(VerifiedAccount(database.state(otherProduct.m_token, firstPc, PROJECT_PDF_READER, 1004)).m_userId == pc.m_userId,
        "normal logout revoked another product");
}

void AccountDatabaseTestCases::orders(const std::string& path)
{
    AccountDatabase database(path, true);
    const NetInterfaceOrigin desktop = origin(1, 0x11);
    const AccountIdentity user = VerifiedAccount(database.registerPassword("math_user", "test-password-123", desktop, PROJECT_LUMA_PLAYER, 1000));
    const std::string key = AccountCrypto::randomHex(16);
    AccountMathOrder first = VerifiedAccount(database.createMathOrder(user.m_token, desktop, PROJECT_LUMA_PLAYER, key, 1000));
    CheckAccount(first.m_duration == 180 && first.m_attemptsLeft == 5 && first.m_expires == 1300 &&
        VerifiedAccount(database.createMathOrder(user.m_token, desktop, PROJECT_LUMA_PLAYER, key, 1000)).m_orderId == first.m_orderId, "order snapshot/idempotency");
    const AccountIdentity otherProduct = VerifiedAccount(database.loginPassword("math_user", "test-password-123", desktop, PROJECT_PDF_READER, 1000));
    AccountError(ACCOUNT_NOT_FOUND, [&]() { return database.queryOrder(otherProduct.m_token, desktop, PROJECT_PDF_READER, first.m_orderId, 1000).m_result; });
    AccountError(ACCOUNT_WRONG_ANSWER, [&]() { return database.answerQuestion(user.m_token, desktop, PROJECT_LUMA_PLAYER,
        first.m_orderId, first.m_questionId, 10000, 1000).m_result; });
    CheckAccount(VerifiedAccount(database.queryOrder(user.m_token, desktop, PROJECT_LUMA_PLAYER, first.m_orderId, 1000)).m_attemptsLeft == 4,
        "wrong answer budget was rolled back");
    const AccountMathOrder changed = VerifiedAccount(database.refreshQuestion(user.m_token, desktop, PROJECT_LUMA_PLAYER, first.m_orderId, 1000));
    AccountError(ACCOUNT_INVALID, [&]() { return database.answerQuestion(user.m_token, desktop, PROJECT_LUMA_PLAYER,
        first.m_orderId, first.m_questionId, solve(first.m_question), 1000).m_result; });
    first = VerifiedAccount(database.answerQuestion(user.m_token, desktop, PROJECT_LUMA_PLAYER, changed.m_orderId, changed.m_questionId, solve(changed.m_question), 1001));
    CheckAccount(first.m_state == ACCOUNT_ORDER_FULFILLED && first.m_fulfilledUntil == 1181, "first answer did not grant exactly 180 seconds");
    for (int32_t index = 0; index < 5; ++index)
    {
        CheckAccount(VerifiedAccount(database.answerQuestion(user.m_token, desktop, PROJECT_LUMA_PLAYER, first.m_orderId,
            first.m_questionId, solve(first.m_question), 1001)).m_fulfilledUntil == 1181, "same order granted twice");
    }
    const AccountMathOrder second = VerifiedAccount(database.createMathOrder(user.m_token, desktop, PROJECT_LUMA_PLAYER, AccountCrypto::randomHex(16), 1002));
    CheckAccount(VerifiedAccount(database.answerQuestion(user.m_token, desktop, PROJECT_LUMA_PLAYER, second.m_orderId, second.m_questionId,
        solve(second.m_question), 1002)).m_fulfilledUntil == 1361, "renewal did not extend existing expiry");
    CheckAccount(VerifiedAccount(database.state(otherProduct.m_token, desktop, PROJECT_PDF_READER, 1002)).m_vipUntil == 0, "VIP leaked into other product");
    CheckAccount(VerifiedAccount(database.state(user.m_token, desktop, PROJECT_LUMA_PLAYER, 1360, true)).m_vipUntil == 1361, "VIP lost early");
    AccountError(ACCOUNT_VIP_REQUIRED, [&]() { return database.state(user.m_token, desktop, PROJECT_LUMA_PLAYER, 1361, true).m_result; });
    AccountError(ACCOUNT_CLOCK_ERROR, [&]() { return database.state(user.m_token, desktop, PROJECT_LUMA_PLAYER, 1360, true).m_result; });
    const AccountMathOrder third = VerifiedAccount(database.createMathOrder(user.m_token, desktop, PROJECT_LUMA_PLAYER, AccountCrypto::randomHex(16), 1400));
    CheckAccount(VerifiedAccount(database.answerQuestion(user.m_token, desktop, PROJECT_LUMA_PLAYER, third.m_orderId, third.m_questionId,
        solve(third.m_question), 1400)).m_fulfilledUntil == 1580, "expired renewal did not start at server time");
    const AccountIdentity cook = VerifiedAccount(database.loginPassword("math_user", "test-password-123", desktop, PROJECT_COOK, 1400));
    const AccountMathOrder expired = VerifiedAccount(database.createMathOrder(cook.m_token, desktop, PROJECT_COOK, AccountCrypto::randomHex(16), 1400));
    AccountError(ACCOUNT_EXPIRED, [&]() { return database.answerQuestion(cook.m_token, desktop, PROJECT_COOK,
        expired.m_orderId, expired.m_questionId, solve(expired.m_question), 1700).m_result; });
}

void AccountDatabaseTestCases::transactionRollback(const std::string& path)
{
    AccountDatabase database(path, true);
    const NetInterfaceOrigin desktop = origin(1, 0x11);
    const AccountIdentity user = VerifiedAccount(database.registerPassword("rollback_user", "test-password-123", desktop, PROJECT_COOK, 1000));
    const AccountMathOrder pending = VerifiedAccount(database.createMathOrder(user.m_token, desktop, PROJECT_COOK, AccountCrypto::randomHex(16), 1000));
    std::vector<uint8_t> bytes;
    CheckAccount(CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(path), 16384, bytes), "read isolated MySQL configuration");
    Cini config("", true);
    CheckAccount(config.loadData(std::string(bytes.begin(), bytes.end())), "load isolated MySQL configuration");
    MysqlCppConfig options;
    options.m_ip = config.readIni("Host", "MySQL");
    options.m_port = std::stoi(config.readIni("Port", "MySQL"));
    options.m_account = config.readIni("User", "MySQL");
    options.m_password = config.readIni("Password", "MySQL");
    options.m_dbName = config.readIni("Database", "MySQL");
    options.m_autoCommit = true;
    AccountSqlContext fault;
    fault.m_connected = fault.m_handle.connect(options);
    CheckAccount(fault.good(), "MySQL fault injection connection");
    try
    {
        database.setCancellation([](void*) -> int32_t { return 1; }, nullptr);
        AccountError(ACCOUNT_CANCELLED, [&]() { return database.answerQuestion(user.m_token, desktop, PROJECT_COOK,
            pending.m_orderId, pending.m_questionId, solve(pending.m_question), 1000).m_result; });
        database.setCancellation(nullptr, nullptr);
        CheckAccount(VerifiedAccount(database.state(user.m_token, desktop, PROJECT_COOK, 1000)).m_vipUntil == 0 &&
            VerifiedAccount(database.queryOrder(user.m_token, desktop, PROJECT_COOK, pending.m_orderId, 1000)).m_state == ACCOUNT_ORDER_PENDING,
            "failed order retained partially granted VIP");
        {
            AccountSql query(fault, "SELECT count(*) FROM account_confirmations");
            CheckAccount(query.step() && query.integer(0) == 0, "failed fulfillment retained confirmation");
        }
        CheckAccount(fault.good(), "rollback inspection connection remains valid");
        CheckAccount(VerifiedAccount(database.answerQuestion(user.m_token, desktop, PROJECT_COOK, pending.m_orderId, pending.m_questionId,
            solve(pending.m_question), 1000)).m_fulfilledUntil == 1180, "rollback prevented valid retry");
    }
    catch (...)
    {
        fault.discard();
        throw;
    }
    fault.discard();
    AccountDatabase reopened(path, false);
    CheckAccount(VerifiedAccount(reopened.answerQuestion(user.m_token, desktop, PROJECT_COOK, pending.m_orderId, pending.m_questionId,
        solve(pending.m_question), 1001)).m_fulfilledUntil == 1180, "restart/disabled-channel retry duplicated or lost fulfillment");
}

void AccountDatabaseTestCases::concurrentFulfillment(const std::string& path)
{
    AccountDatabase database(path, true);
    const NetInterfaceOrigin desktop = origin(1, 0x11);
    const AccountIdentity user = VerifiedAccount(database.registerPassword("race_user", "test-password-123", desktop, PROJECT_COOK, 1000));
    const AccountMathOrder pending = VerifiedAccount(database.createMathOrder(user.m_token, desktop, PROJECT_COOK, AccountCrypto::randomHex(16), 1000));
    Semaphore gate;
    std::shared_ptr<AccountRaceTask> first(new AccountRaceTask(path, user.m_token, pending, gate));
    std::shared_ptr<AccountRaceTask> second(new AccountRaceTask(path, user.m_token, pending, gate));
    uint32_t firstThread = 0;
    uint32_t secondThread = 0;
    try
    {
        firstThread = CTaskThreadManager::instance().init();
        secondThread = CTaskThreadManager::instance().init();
        const std::shared_ptr<CTaskThread> firstExecutor = CTaskThreadManager::instance().getThreadInterface(firstThread);
        const std::shared_ptr<CTaskThread> secondExecutor = CTaskThreadManager::instance().getThreadInterface(secondThread);
        CheckAccount(firstExecutor && secondExecutor, "create account race executors");
        firstExecutor->tryPostTaskResult(first);
        secondExecutor->tryPostTaskResult(second);
        gate.signal();
        gate.signal();
        while (!first->m_done.load() || !second->m_done.load())
        {
            accountTestCheckpoint();
            CSystem::Sleep(1);
        }
        CheckAccount(first->m_result.load() == ACCOUNT_OK && second->m_result.load() == ACCOUNT_OK &&
            first->m_until.load() == 1180 && second->m_until.load() == 1180, "concurrent order was not once-only");
    }
    catch (...)
    {
        first->stopTask();
        second->stopTask();
        if (firstThread != 0) CTaskThreadManager::instance().uninit(firstThread);
        if (secondThread != 0) CTaskThreadManager::instance().uninit(secondThread);
        throw;
    }
    CTaskThreadManager::instance().uninit(firstThread);
    CTaskThreadManager::instance().uninit(secondThread);
    CheckAccount(VerifiedAccount(database.state(user.m_token, desktop, PROJECT_COOK, 1000, true)).m_vipUntil == 1180,
        "concurrent commits added twice");
}

void AccountDatabaseTestCases::realExpiry(const std::string& path)
{
    AccountDatabase database(path, true);
    const NetInterfaceOrigin desktop = origin(1, 0x11);
    int64_t utc = static_cast<int64_t>(std::time(nullptr));
    const AccountIdentity user = VerifiedAccount(database.registerPassword("expiry_user", "test-password-123", desktop, PROJECT_COOK, utc));
    utc = static_cast<int64_t>(std::time(nullptr));
    const AccountMathOrder pending = VerifiedAccount(database.createMathOrder(user.m_token, desktop, PROJECT_COOK, AccountCrypto::randomHex(16), utc));
    const AccountMathOrder paid = VerifiedAccount(database.answerQuestion(user.m_token, desktop, PROJECT_COOK,
        pending.m_orderId, pending.m_questionId, solve(pending.m_question), utc));
    CheckAccount(paid.m_fulfilledUntil == utc + 180 && VerifiedAccount(database.state(user.m_token, desktop, PROJECT_COOK, utc, true)).m_vipUntil == utc + 180,
        "real expiry grant start");
    const auto began = std::chrono::steady_clock::now();
    int64_t nextReport = 30000;
    while (true)
    {
        accountTestCheckpoint();
        const int64_t elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count();
        if (elapsed >= 180000) break;
        if (elapsed >= nextReport)
        {
            utc = static_cast<int64_t>(std::time(nullptr));
            const AccountIdentity current = VerifiedAccount(database.state(user.m_token, desktop, PROJECT_COOK, utc));
            CheckAccount(current.m_vipUntil == paid.m_fulfilledUntil, "real expiry changed stored entitlement");
            std::cout << "REAL_EXPIRY_WAIT elapsed_ms=" << elapsed << std::endl;
            nextReport += 30000;
        }
        CSystem::Sleep(250);
    }
    utc = static_cast<int64_t>(std::time(nullptr));
    CheckAccount(utc >= paid.m_fulfilledUntil, "wall clock changed during real expiry test");
    AccountError(ACCOUNT_VIP_REQUIRED, [&]() { return database.state(user.m_token, desktop, PROJECT_COOK, utc, true).m_result; });
    const AccountMathOrder renewed = VerifiedAccount(database.createMathOrder(user.m_token, desktop, PROJECT_COOK, AccountCrypto::randomHex(16), utc));
    CheckAccount(VerifiedAccount(database.answerQuestion(user.m_token, desktop, PROJECT_COOK, renewed.m_orderId, renewed.m_questionId,
        solve(renewed.m_question), utc)).m_fulfilledUntil == utc + 180 &&
        VerifiedAccount(database.state(user.m_token, desktop, PROJECT_COOK, utc, true)).m_vipUntil == utc + 180,
        "real expiry renewal failed");
}

void AccountDatabaseTestCases::passwordPolicy(const std::string& path)
{
    AccountDatabase database(path, false);
    CheckAccount(database.status() == ACCOUNT_OK, "initialize password policy fixture");
    std::vector<uint8_t> bytes;
    CheckAccount(CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(path), 16384, bytes), "read password policy config");
    Cini config("", true);
    CheckAccount(config.loadData(std::string(bytes.begin(), bytes.end())), "parse password policy config");
    MysqlCppConfig options;
    options.m_ip = config.readIni("Host", "MySQL");
    options.m_port = std::stoi(config.readIni("Port", "MySQL"));
    options.m_account = config.readIni("User", "MySQL");
    options.m_password = config.readIni("Password", "MySQL");
    options.m_dbName = config.readIni("Database", "MySQL");
    options.m_autoCommit = true;
    AccountSqlContext fixture;
    fixture.m_connected = fixture.m_handle.connect(options);
    CheckAccount(fixture.good(), "password policy SQL connection");
    const NetInterfaceOrigin desktop = origin(1, 0x41);
    const NetInterfaceOrigin mini = origin(3, 0x42);
    const std::string password = "policy-password-123";
    const AccountIdentity first = VerifiedAccount(database.registerPassword("policy_first", password, desktop, 101, 1000));
    const AccountIdentity second = VerifiedAccount(database.registerPassword("policy_second", password, desktop, 101, 1001));
    AccountError(ACCOUNT_UNAUTHORIZED, [&]() { return database.loginPassword("policy_first", "wrong-password", desktop, 101, 1002).m_result; });
    CheckAccount(VerifiedAccount(database.loginPassword("policy_first", password, desktop, 101, 1003)).m_userId == first.m_userId,
        "fixed-round password login changed identity");

    AccountProviderIdentity external = {};
    std::memcpy(external.issuer, "wechat-mini:policy", 19);
    std::memcpy(external.subject, "policy-subject", 15);
    const AccountIdentity providerUser = VerifiedAccount(database.loginExternal(external, mini, 101, 1004));
    std::string captured;
    AccountProviderOptions provider = {};
    provider.structSize = sizeof(provider);
    provider.version = 1;
    provider.context = &captured;
    provider.sendSms = &CaptureAccountTestSms;
    const std::string sms = database.sendSms("+8613800000097", 1, "", mini, 101, 1005, provider);
    CheckAccount(database.status() == ACCOUNT_OK, "policy phone signup code");
    const AccountIdentity phoneUser = VerifiedAccount(database.verifySms(sms, captured, "", false, mini, 101, 1006));

    std::string firstSalt;
    std::string firstHash;
    for (const std::string& user : std::vector<std::string>{first.m_userId, second.m_userId, providerUser.m_userId, phoneUser.m_userId})
    {
        AccountSql query(fixture, "SELECT iterations,password_salt,password_hash FROM account_users WHERE user_id=?");
        query.text(1, user);
        CheckAccount(query.step() && query.integer(0) == 100000 && query.text(1).size() == 32 && query.text(2).size() == 64,
            "registration/provider/phone password policy differs from 100000 rounds");
        if (user == first.m_userId)
        {
            firstSalt = query.text(1);
            firstHash = query.text(2);
        }
        if (user == second.m_userId)
        {
            CheckAccount(query.text(1) != firstSalt && query.text(2) != firstHash, "same passwords must retain independent salts");
        }
    }

    // 改密需要先绑定手机，再走真实的独立短信验证；不绕过服务端凭据校验。
    const AccountIdentity current = VerifiedAccount(database.loginPassword("policy_first", password, desktop, 101, 1007));
    const std::string bind = database.sendSms("+8613800000098", 2, current.m_token, desktop, 101, 1008, provider);
    CheckAccount(database.status() == ACCOUNT_OK, "policy phone binding code");
    VerifiedAccount(database.verifySms(bind, captured, current.m_token, true, desktop, 101, 1009));
    const std::string reset = database.sendSms("+8613800000098", 3, "", desktop, 101, 1070, provider);
    CheckAccount(database.status() == ACCOUNT_OK, "policy reset code");
    const std::string proof = database.verifyPasswordSms(reset, captured, desktop, 101, 1071);
    CheckAccount(database.status() == ACCOUNT_OK && proof.size() == 64, "policy reset proof");
    database.resetPassword(proof, "replacement-password-456", desktop, 101, 1072);
    CheckAccount(database.status() == ACCOUNT_OK, "policy reset commit");
    AccountSql changed(fixture, "SELECT iterations,password_salt,password_hash FROM account_users WHERE user_id=?");
    changed.text(1, first.m_userId);
    CheckAccount(changed.step() && changed.integer(0) == 100000 && changed.text(1) != firstSalt && changed.text(2) != firstHash,
        "password reset must use 100000 rounds with a new salt and verifier");
    AccountError(ACCOUNT_UNAUTHORIZED, [&]() { return database.loginPassword("policy_first", password, desktop, 101, 1073).m_result; });
    CheckAccount(VerifiedAccount(database.loginPassword("policy_first", "replacement-password-456", desktop, 101, 1074)).m_userId == first.m_userId,
        "fixed-round reset password cannot log in");
}

void AccountDatabaseTestCases::passwordRecovery(const std::string& path)
{
    AccountDatabase database(path, true);
    const NetInterfaceOrigin pc = origin(1, 0x11);
    const NetInterfaceOrigin phone = origin(2, 0x22);
    AccountIdentity user = VerifiedAccount(database.registerPassword("reset_user", "old-password-123", pc, 101, 1000));
    CheckAccount(!user.m_passwordChangeRequired && user.m_phone.empty(), "explicit registration flags");
    std::string captured;
    AccountProviderOptions provider = {};
    provider.sendSms = &CaptureAccountTestSms;
    provider.context = &captured;
    CheckAccount(database.sendSms("+8613800000012", 3, "", pc, 101, 1001, provider).empty() &&
        database.status() == ACCOUNT_UNAUTHORIZED, "unknown phone created an account during password recovery");
    const std::string bind = database.sendSms("+8613800000012", 2, user.m_token, pc, 101, 1001, provider);
    CheckAccount(database.status() == ACCOUNT_OK, "reset fixture phone send");
    const std::string bindCode = captured;
    CheckAccount(database.verifyPasswordSms(bind, bindCode, pc, 101, 1002).empty() && database.status() == ACCOUNT_UNAUTHORIZED,
        "binding code authorized password change");
    VerifiedAccount(database.verifySms(bind, bindCode, user.m_token, true, pc, 101, 1002));
    const AccountIdentity mobile = VerifiedAccount(database.loginPassword("reset_user", "old-password-123", phone, 102, 1003));
    const AccountIdentity otherProduct = VerifiedAccount(database.loginPassword("reset_user", "old-password-123", pc, 103, 1003));
    const std::string challenge = database.sendSms("+8613800000012", 3, user.m_token, pc, 101, 1062, provider);
    CheckAccount(database.status() == ACCOUNT_OK && challenge.size() == 32, "reset SMS dispatch");
    const std::string code = captured;
    CheckAccount(database.verifySms(challenge, code, "", false, pc, 101, 1063).m_result == ACCOUNT_UNAUTHORIZED,
        "reset code usable as login");
    CheckAccount(database.verifyPasswordSms(challenge, code, phone, 101, 1063).empty(), "wrong reset device accepted");
    const std::string wrong = code == "123456" ? "654321" : "123456";
    for (int index = 0; index < 5; ++index)
        CheckAccount(database.verifyPasswordSms(challenge, wrong, pc, 101, 1063).empty(), "wrong reset code accepted");
    CheckAccount(database.verifyPasswordSms(challenge, code, pc, 101, 1064).empty(), "reset attempt limit bypassed");
    const std::string next = database.sendSms("+8613800000012", 3, "", pc, 101, 1122, provider);
    CheckAccount(database.status() == ACCOUNT_OK, "forgot password without old password or token");
    const std::string nextCode = captured;
    const std::string proof = database.verifyPasswordSms(next, nextCode, pc, 101, 1123);
    CheckAccount(database.status() == ACCOUNT_OK && proof.size() == 64, "independent reset verification");
    CheckAccount(database.verifyPasswordSms(next, nextCode, pc, 101, 1123).empty(), "reset code reused");
    VerifiedAccount(database.state(user.m_token, pc, 101, 1123));
    database.resetPassword(std::string(64, 'a'), "new-password-456", pc, 101, 1123);
    CheckAccount(database.status() == ACCOUNT_UNAUTHORIZED, "fabricated proof accepted");
    database.resetPassword(proof, "new-password-456", pc, 102, 1123);
    CheckAccount(database.status() == ACCOUNT_UNAUTHORIZED, "cross product proof accepted");
    database.resetPassword(proof, "new-password-456", phone, 101, 1123);
    CheckAccount(database.status() == ACCOUNT_UNAUTHORIZED, "cross device proof accepted");
    database.resetPassword(proof, "short", pc, 101, 1123);
    CheckAccount(database.status() == ACCOUNT_INVALID, "short new password accepted");
    database.setCancellation([](void*) -> int32_t { return 1; }, nullptr);
    database.resetPassword(proof, "new-password-456", pc, 101, 1123);
    CheckAccount(database.status() == ACCOUNT_CANCELLED, "reset ignored cancellation");
    database.setCancellation(nullptr, nullptr);
    VerifiedAccount(database.state(user.m_token, pc, 101, 1123));
    database.resetPassword(proof, "new-password-456", pc, 101, 1124);
    CheckAccount(database.status() == ACCOUNT_OK, "verified reset commit");
    database.resetPassword(proof, "replacement-789", pc, 101, 1124);
    CheckAccount(database.status() == ACCOUNT_UNAUTHORIZED, "reset proof reused");
    CheckAccount(database.state(user.m_token, pc, 101, 1124).m_result == ACCOUNT_UNAUTHORIZED &&
        database.state(mobile.m_token, phone, 102, 1124).m_result == ACCOUNT_UNAUTHORIZED &&
        database.state(otherProduct.m_token, pc, 103, 1124).m_result == ACCOUNT_UNAUTHORIZED, "reset did not revoke all slots/products");
    CheckAccount(database.loginPassword("reset_user", "old-password-123", pc, 101, 1124).m_result == ACCOUNT_UNAUTHORIZED,
        "old password survived reset");
    user = VerifiedAccount(database.loginPassword("reset_user", "new-password-456", pc, 101, 1125));
    CheckAccount(!user.m_passwordChangeRequired && user.m_phone == "+8613800000012", "reset lost phone or prompt status");
    const std::string expiredCode = database.sendSms("+8613800000012", 3, "", pc, 101, 1182, provider);
    CheckAccount(database.status() == ACCOUNT_OK, "expiry fixture send");
    CheckAccount(database.verifyPasswordSms(expiredCode, captured, pc, 101, 1482).empty(), "expired code accepted");
    const std::string expiryChallenge = database.sendSms("+8613800000012", 3, "", pc, 101, 1483, provider);
    CheckAccount(database.status() == ACCOUNT_OK, "proof expiry fixture send");
    const std::string expiredProof = database.verifyPasswordSms(expiryChallenge, captured, pc, 101, 1484);
    CheckAccount(database.status() == ACCOUNT_OK, "proof expiry fixture verify");
    database.resetPassword(expiredProof, "expired-password", pc, 101, 1784);
    CheckAccount(database.status() == ACCOUNT_UNAUTHORIZED, "expired proof accepted");
}

void AccountDatabaseTestCases::schemaUpgrade(const std::string& path)
{
    AccountIdentity before;
    const NetInterfaceOrigin pc = origin(1, 0x11);
    {
        AccountDatabase database(path, true);
        before = VerifiedAccount(database.registerPassword("upgrade_user", "upgrade-password", pc, 101, 1000));
    }
    std::vector<uint8_t> bytes;
    CheckAccount(CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(path), 16384, bytes), "upgrade config read");
    Cini config("", true);
    CheckAccount(config.loadData(std::string(bytes.begin(), bytes.end())), "upgrade config parse");
    MysqlCppConfig options;
    options.m_ip = config.readIni("Host", "MySQL");
    options.m_port = std::stoi(config.readIni("Port", "MySQL"));
    options.m_account = config.readIni("User", "MySQL");
    options.m_password = config.readIni("Password", "MySQL");
    options.m_dbName = config.readIni("Database", "MySQL");
    options.m_autoCommit = true;
    AccountSqlContext inspect;
    inspect.m_connected = inspect.m_handle.connect(options);
    CheckAccount(inspect.good(), "upgrade fixture connection");
    // 独立还原真实schema4差异；仅本例随机新库，没有删除用户行。
    AccountSql::run(inspect, "DROP TABLE account_password_verifications;ALTER TABLE account_users DROP password_change_required;"
                            "UPDATE account_meta SET value=4 WHERE `key`='schema_version'");
    CheckAccount(inspect.good(), "schema4 fixture creation");
    {
        AccountDatabase upgraded(path, true);
        CheckAccount(upgraded.status() == ACCOUNT_OK, "schema4 automatic upgrade");
        const AccountIdentity kept = VerifiedAccount(upgraded.state(before.m_token, pc, 101, 1001));
        CheckAccount(kept.m_userId == before.m_userId && !kept.m_passwordChangeRequired, "upgrade changed existing account");
    }
    AccountSql::run(inspect, "DROP TABLE account_password_verifications;UPDATE account_meta SET value=4 WHERE `key`='schema_version'");
    CheckAccount(inspect.good(), "interrupted migration fixture");
    {
        AccountDatabase resumed(path, true);
        CheckAccount(resumed.status() == ACCOUNT_OK, "resume migration after column DDL");
        CheckAccount(VerifiedAccount(resumed.loginPassword("upgrade_user", "upgrade-password", pc, 101, 1002)).m_userId == before.m_userId,
            "upgrade changed existing password");
    }
    AccountDatabase reopened(path, true);
    CheckAccount(reopened.status() == ACCOUNT_OK, "schema5 repeated startup");
}