#include "AccountRequestTestCases.h"
#include "AccountDatabaseTestCases.h"
#include "../../AccountServer/AccountServer/AccountFrameTask.h"
#include "Account/AccountWire.h"
#include "Cini/CiniAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <chrono>
#include <cstring>
#include <ctime>
#include <cstdio>

/** 独立断言，由正式runner生成结果
@param [in] value 判定
@param [in] reason 失败说明
*/
static void CheckRequest(bool value, const char* reason)
{
    accountTestCheckpoint();
    if (!value)
    {
        throw std::runtime_error(reason);
    }
}

/** 只连接本例runner生成的随机新库，准备独立权益预期
@param [in] path 隔离配置
@param [out] inspect 独立检查连接
*/
static void OpenRequestInspector(const std::string& path, AccountSqlContext& inspect)
{
    std::vector<uint8_t> bytes;
    CheckRequest(CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(path), 16384, bytes), "read isolated inspector config");
    Cini ini("", true);
    CheckRequest(ini.loadData(std::string(bytes.begin(), bytes.end())), "inspector INI");
    MysqlCppConfig options;
    options.m_ip = ini.readIni("Host", "MySQL");
    options.m_port = std::stoi(ini.readIni("Port", "MySQL"));
    options.m_account = ini.readIni("User", "MySQL");
    options.m_password = ini.readIni("Password", "MySQL");
    options.m_dbName = ini.readIni("Database", "MySQL");
    options.m_autoCommit = true;
    inspect.m_connected = inspect.m_handle.connect(options);
    CheckRequest(inspect.good(), "connect isolated inspector");
}

void AccountRequestTestCases::vipLevels(const std::string& path)
{
    AccountDatabase database(path, true);
    const NetInterfaceOrigin origin = AccountDatabaseTestCases::origin(1, 0x11);
    const AccountIdentity user = database.registerPassword("level_user", "test-password-123", origin, 103, 1000);
    CheckRequest(user.m_result == ACCOUNT_OK, "VIP fixture registration");
    AccountSqlContext inspect;
    OpenRequestInspector(path, inspect);
    AccountSql seed(inspect, "INSERT INTO account_vip(user_id,product,until_utc,level) VALUES(?,103,2000,3),(?,101,3000,4)");
    seed.text(1, user.m_userId);
    seed.text(2, user.m_userId);
    seed.execute();
    CheckRequest(inspect.good(), "seed independent high VIP");
    const AccountMathOrder pending = database.createMathOrder(user.m_token, origin, 103, std::string(32, 'a'), 1000);
    CheckRequest(pending.m_result == ACCOUNT_OK, "high VIP order");
    const int32_t answer = AccountDatabaseTestCases::solve(pending.m_question);
    const AccountMathOrder paid = database.answerQuestion(user.m_token, origin, 103, pending.m_orderId, pending.m_questionId, answer, 1001);
    const AccountIdentity vip = database.state(user.m_token, origin, 103, 1001, true);
    CheckRequest(paid.m_result == ACCOUNT_OK && paid.m_fulfilledUntil == 2180 && vip.m_result == ACCOUNT_OK &&
        vip.m_vipLevel == 3 && vip.m_vipUntil == 2180, "active high VIP downgraded or lost duration");
    CheckRequest(database.answerQuestion(user.m_token, origin, 103, pending.m_orderId, pending.m_questionId, answer, 1002).m_fulfilledUntil == 2180,
        "high VIP idempotency");
    const AccountIdentity otherLogin = database.loginPassword("level_user", "test-password-123", origin, 101, 1002);
    CheckRequest(otherLogin.m_result == ACCOUNT_OK && otherLogin.m_userId == user.m_userId, "other product login");
    const AccountIdentity other = database.state(otherLogin.m_token, origin, 101, 1002, true);
    CheckRequest(other.m_result == ACCOUNT_OK && other.m_vipLevel == 4 && other.m_vipUntil == 3000, "cross-product VIP changed");
    const AccountMathOrder expired = database.createMathOrder(user.m_token, origin, 103, std::string(32, 'b'), 2181);
    CheckRequest(expired.m_result == ACCOUNT_OK, "expired history order");
    CheckRequest(database.answerQuestion(user.m_token, origin, 103, expired.m_orderId, expired.m_questionId,
        AccountDatabaseTestCases::solve(expired.m_question), 2181).m_result == ACCOUNT_OK, "expired history fulfillment");
    const AccountIdentity renewed = database.state(user.m_token, origin, 103, 2181, true);
    CheckRequest(renewed.m_result == ACCOUNT_OK && renewed.m_vipLevel == 1 && renewed.m_vipUntil == 2361,
        "expired high tier was resurrected by demo");
    for (int32_t level = 0; level >= -1; --level)
    {
        AccountSql change(inspect, "UPDATE account_vip SET level=? WHERE user_id=? AND product=103");
        change.integer(1, level);
        change.text(2, user.m_userId);
        change.execute();
        CheckRequest(inspect.good() && database.state(user.m_token, origin, 103, 2182, true).m_result == ACCOUNT_VIP_REQUIRED,
            "non-positive VIP level with future expiry was authorized");
        CheckRequest(database.state(std::string(64, '0'), origin, 103, 2182, true).m_result == ACCOUNT_UNAUTHORIZED,
            "VIP error masked invalid identity");
    }
    AccountSql restore(inspect, "UPDATE account_vip SET level=1 WHERE user_id=? AND product=103");
    restore.text(1, user.m_userId);
    restore.execute();
    CheckRequest(inspect.good() && database.state(user.m_token, origin, 103, 2182, true).m_result == ACCOUNT_OK &&
        database.state(user.m_token, origin, 103, 2361, true).m_result == ACCOUNT_VIP_REQUIRED,
        "positive VIP or exact expiry boundary changed");
}

void AccountRequestTestCases::productChannels(const std::string& path)
{
    AccountDatabase database(path, true);
    const NetInterfaceOrigin origin = AccountDatabaseTestCases::origin(1, 0x11);
    const AccountIdentity user = database.registerPassword("channel_user", "test-password-123", origin, 103, 1000);
    CheckRequest(user.m_result == ACCOUNT_OK, "policy fixture registration");
    const AccountMathOrder pending = database.createMathOrder(user.m_token, origin, 103, std::string(32, 'a'), 1000);
    CheckRequest(pending.m_result == ACCOUNT_OK && database.setMathEnabled(103, false) == ACCOUNT_OK, "disable product");
    CheckRequest(database.createMathOrder(user.m_token, origin, 103, std::string(32, 'b'), 1000).m_result == ACCOUNT_CHANNEL_DISABLED &&
        database.refreshQuestion(user.m_token, origin, 103, pending.m_orderId, 1000).m_result == ACCOUNT_CHANNEL_DISABLED &&
        database.answerQuestion(user.m_token, origin, 103, pending.m_orderId, pending.m_questionId,
            AccountDatabaseTestCases::solve(pending.m_question), 1000).m_result == ACCOUNT_CHANNEL_DISABLED, "disabled product still grants");
    const AccountIdentity otherLogin = database.loginPassword("channel_user", "test-password-123", origin, 101, 1000);
    CheckRequest(otherLogin.m_result == ACCOUNT_OK && otherLogin.m_userId == user.m_userId, "other policy product login");
    const AccountMathOrder allowed = database.createMathOrder(otherLogin.m_token, origin, 101, std::string(32, 'c'), 1000);
    CheckRequest(allowed.m_result == ACCOUNT_OK && database.answerQuestion(otherLogin.m_token, origin, 101, allowed.m_orderId,
        allowed.m_questionId, AccountDatabaseTestCases::solve(allowed.m_question), 1000).m_result == ACCOUNT_OK, "other product disabled");
    CheckRequest(database.setMathEnabled(101, false) == ACCOUNT_OK && database.queryOrder(otherLogin.m_token, origin, 101, allowed.m_orderId, 1001).m_state == ACCOUNT_ORDER_FULFILLED &&
        database.state(otherLogin.m_token, origin, 101, 1001, true).m_vipUntil == 1180, "disable removed fulfilled entitlement");
    AccountDatabase globallyOff(path, false);
    CheckRequest(globallyOff.setMathEnabled(103, true) == ACCOUNT_OK && !globallyOff.mathEnabled(103), "product bypassed global disable");
    AccountServiceHandle owner = nullptr;
    AccountServiceHandle worker = nullptr;
    try
    {
        CheckRequest(accountServiceOpen(reinterpret_cast<const uint8_t*>(path.data()), static_cast<uint32_t>(path.size()), 1, &owner) == ACCOUNT_OK,
            "policy service open");
        CheckRequest(accountServiceSetMathProduct(owner, 103, 0) == ACCOUNT_OK && accountServiceSetMathProduct(owner, 0, 0) == ACCOUNT_INVALID &&
            accountServiceSetMathProduct(owner, 104, 2) == ACCOUNT_INVALID, "public policy validation");
        CheckRequest(accountServiceCreateWorker(owner, &worker) == ACCOUNT_OK, "policy worker creation");
        const AccountOrigin source = {1, 55, {1}};
        for (uint32_t product : std::vector<uint32_t>{103, 101})
        {
            AccountWire message;
            message.writeInt(ACCOUNT_FIELD_PRODUCT, product);
            std::vector<uint8_t> bytes;
            CheckRequest(message.encode(bytes), "policy message");
            CheckRequest(accountServiceExecute(worker, ACCOUNT_QUERY_CHANNELS, &source, bytes.data(), static_cast<uint32_t>(bytes.size())) == ACCOUNT_OK,
                "query copied product policy");
            uint8_t response[8192];
            uint32_t size = 0;
            CheckRequest(accountServiceCopyResponse(worker, response, sizeof(response), &size) == NI_OK, "policy response");
            AccountWire output;
            int32_t enabled = -1;
            CheckRequest(output.parse(response, size) && output.readInt(ACCOUNT_FIELD_MATH_ENABLED, enabled) && enabled == (product == 103 ? 0 : 1),
                "worker reports wrong product policy");
        }
    }
    catch (...)
    {
        accountServiceClose(worker);
        accountServiceClose(owner);
        throw;
    }
    accountServiceClose(worker);
    accountServiceClose(owner);
}

void AccountRequestTestCases::sharedBudget(const std::string& path)
{
    for (uint32_t mode = 0; mode < 2; ++mode)
    {
        AccountServiceHandle owner = nullptr;
        AccountServiceHandle worker = nullptr;
        try
        {
            CheckRequest(accountServiceOpen(reinterpret_cast<const uint8_t*>(path.data()), static_cast<uint32_t>(path.size()), 1, &owner) == ACCOUNT_OK &&
                accountServiceCreateWorker(owner, &worker) == ACCOUNT_OK, "shared budget handles");
            AccountWire request;
            request.writeInt(ACCOUNT_FIELD_PRODUCT, 101);
            std::vector<uint8_t> bytes;
            CheckRequest(request.encode(bytes), "budget body");
            const uint32_t limit = mode == 0 ? 5 : 60;
            for (uint32_t index = 0; index <= limit; ++index)
            {
                AccountOrigin origin = {1, mode == 0 ? 55 : index + 1, {1}};
                const int32_t result = accountServiceExecute(index % 2 == 0 ? owner : worker, ACCOUNT_VERIFY_PASSWORD_SMS,
                    &origin, bytes.data(), static_cast<uint32_t>(bytes.size()));
                CheckRequest(result == (index < limit ? ACCOUNT_INVALID : ACCOUNT_BUSY), "worker multiplied authentication budget");
            }
            if (mode == 0)
            {
                // 单来源第6次被拒绝，不能误占其他来源的全局额度。
                for (uint32_t index = 0; index <= 55; ++index)
                {
                    AccountOrigin other = {1, 1000 + index, {1}};
                    const int32_t result = accountServiceExecute(worker, ACCOUNT_VERIFY_PASSWORD_SMS, &other,
                        bytes.data(), static_cast<uint32_t>(bytes.size()));
                    CheckRequest(result == (index < 55 ? ACCOUNT_INVALID : ACCOUNT_BUSY),
                        "rejected source consumed global budget or global cap was bypassed");
                }
            }
            // 关闭owner后worker仍拥有独立连接和共享预算对象
            accountServiceClose(owner);
            owner = nullptr;
            AccountOrigin origin = {1, 999, {1}};
            CheckRequest(accountServiceExecute(worker, ACCOUNT_QUERY_CHANNELS, &origin, bytes.data(), static_cast<uint32_t>(bytes.size())) == ACCOUNT_OK,
                "worker depended on owner lifetime");
        }
        catch (...)
        {
            accountServiceClose(worker);
            accountServiceClose(owner);
            throw;
        }
        accountServiceClose(worker);
        accountServiceClose(owner);
    }
}

AccountPoolTestResources::AccountPoolTestResources(const std::string& path) :
m_timedOut(false), m_smsResult(ACCOUNT_OK), m_smsCalls(0)
{
    m_configuration.m_databasePath = path;
    m_configuration.m_workers = 2;
    CheckRequest(m_state.initialize(2), "initialize worker mailboxes");
    m_configuration.m_providers.context = this;
    m_configuration.m_providers.verifyExternal = &AccountPoolTestResources::verifyProvider;
    m_configuration.m_providers.wechatEnabled = 1;
}

AccountPoolTestResources::~AccountPoolTestResources()
{
    m_state.stop();
    m_release.signal();
    for (uint32_t id : m_threads)
    {
        while (true)
        {
            const CTaskThreadResult closed = CTaskThreadManager::instance().uninit(id);
            if (closed.m_status == CTaskThreadOk || closed.m_status == CTaskThreadNotFound)
            {
                break;
            }
            CSystem::sleepPrecise(10);
        }
    }
}

void AccountPoolTestResources::start()
{
    m_threads.reserve(2);
    for (uint32_t index = 0; index < 2; ++index)
    {
        const uint32_t id = CTaskThreadManager::instance().init();
        m_threads.push_back(id);
        auto thread = CTaskThreadManager::instance().getThreadInterface(id);
        CheckRequest(thread != nullptr, "create actual database worker");
        const std::shared_ptr<CTask> task(new AccountDatabaseTask(m_configuration, m_state, index));
        CheckRequest(thread->tryPostTaskResult(task).m_committed, "database/frame task not accepted");
    }
    while (!m_state.m_databaseReady.load() && !m_state.m_stop.load())
    {
        accountTestCheckpoint();
        CSystem::Sleep(1);
    }
    CheckRequest(m_state.m_databaseReady.load(), "actual database pool initialization failed");
}

int32_t AccountPoolTestResources::verifyProvider(void* context, uint32_t provider, uint32_t platform,
    const char* authorization, AccountProviderIdentity* identity)
{
    (void)provider;
    (void)platform;
    (void)authorization;
    (void)identity;
    AccountPoolTestResources* resources = static_cast<AccountPoolTestResources*>(context);
    resources->m_entered.signal();
    if (!resources->m_release.wait(10000))
    {
        resources->m_timedOut.store(true);
        return ACCOUNT_UNAVAILABLE;
    }
    return ACCOUNT_UNAUTHORIZED;
}

std::shared_ptr<AccountServerRequest> AccountPoolTestResources::submit(uint32_t operation, uint64_t id,
    uint64_t endpoint, const std::vector<uint8_t>& body, bool cancelled, uint32_t product)
{
    std::shared_ptr<AccountServerRequest> request(new AccountServerRequest);
    request->m_origin.platform = 1;
    request->m_origin.endpoint = endpoint;
    std::memset(request->m_origin.device, 0x11, 16);
    request->m_frame.m_kind = NI_REQUEST;
    request->m_frame.m_productId = product;
    request->m_frame.m_messageType = operation;
    request->m_frame.m_requestId = id;
    request->m_deadline = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count()) + 15000;
    request->m_stop = &m_state.m_stop;
    request->m_input = body;
    request->m_cancelled.store(cancelled);
    CheckRequest(m_state.pendingCount() < 64, "pool capacity exceeded");
    m_state.m_requests.push_back(request);
    m_state.dispatch();
    return request;
}

std::vector<std::shared_ptr<AccountServerRequest>> AccountPoolTestResources::take(uint32_t count)
{
    std::vector<std::shared_ptr<AccountServerRequest>> result;
    while (result.size() < count)
    {
        accountTestCheckpoint();
        m_state.dispatch();
        CheckRequest(!m_state.m_stop.load(), "database pool stopped unexpectedly");
        while (!m_state.m_completed.empty() && result.size() < count)
        {
            result.push_back(m_state.m_completed.front());
            m_state.m_completed.pop_front();
        }
        if (result.size() < count)
        {
            CSystem::sleepPrecise(1);
        }
    }
    return result;
}

void AccountRequestTestCases::workerIsolation(const std::string& path)
{
    AccountIdentity user;
    {
        AccountDatabase seed(path, true);
        user = seed.registerPassword("independent_user", "test-password-123",
            AccountDatabaseTestCases::origin(1, 0x11), 101, static_cast<int64_t>(std::time(nullptr)));
        CheckRequest(user.m_result == ACCOUNT_OK, "independent query fixture");
    }
    AccountPoolTestResources resources(path);
    resources.start();
    AccountWire external;
    external.writeInt(ACCOUNT_FIELD_PRODUCT, 103);
    external.writeString(ACCOUNT_FIELD_AUTHORIZATION, "controlled-test-only");
    std::vector<uint8_t> bytes;
    CheckRequest(external.encode(bytes), "slow request body");
    resources.submit(ACCOUNT_LOGIN_WECHAT, 1, 11, bytes);
    CheckRequest(resources.m_entered.wait(5000), "slow operation was never reached");
    AccountWire state;
    state.writeInt(ACCOUNT_FIELD_PRODUCT, 103);
    state.writeString(ACCOUNT_FIELD_TOKEN, user.m_token);
    CheckRequest(state.encode(bytes), "query body");
    resources.submit(ACCOUNT_QUERY_CHANNELS, 2, 11, bytes);
    resources.submit(ACCOUNT_QUERY_STATE, 3, 22, bytes);
    const auto independent = resources.take(1);
    CheckRequest(independent[0]->m_frame.m_requestId == 3, "slow root blocked independent query or same-root request overtook");
    NetInterfaceFrame response = independent[0]->m_frame;
    response.m_kind = NI_RESPONSE;
    response.m_payload = independent[0]->m_response.data();
    response.m_payloadSize = static_cast<uint32_t>(independent[0]->m_response.size());
    NetInterfaceRpcView rpc = {};
    CheckRequest(NetInterfaceRpc::parse(response, rpc) == NI_OK, "real worker response RPC");
    AccountWire output;
    int32_t product = 0;
    CheckRequest(output.parse(rpc.m_data, rpc.m_size) && output.result() == ACCOUNT_OK && output.readInt(ACCOUNT_FIELD_PRODUCT, product) && product == 101,
        "query did not validate real account or trusted product");
    resources.m_release.signal();
    const auto rest = resources.take(2);
    CheckRequest(rest[0]->m_frame.m_requestId == 1 && rest[1]->m_frame.m_requestId == 2 && !resources.m_timedOut.load(),
        "same-root FIFO or controlled gate failed");
    AccountWire registration;
    registration.writeString(ACCOUNT_FIELD_LOGIN, "cancelled_pool_user");
    registration.writeString(ACCOUNT_FIELD_PASSWORD, "test-password-123");
    CheckRequest(registration.encode(bytes), "cancel body");
    const auto cancelled = resources.submit(ACCOUNT_REGISTER_PASSWORD, 4, 33, bytes, true);
    const auto ended = resources.take(1);
    CheckRequest(ended[0] == cancelled && ended[0]->m_cancelled.load(), "cancelled queued request was not settled");
    AccountSqlContext inspect;
    OpenRequestInspector(path, inspect);
    AccountSql absent(inspect, "SELECT count(*) FROM account_users WHERE login='cancelled_pool_user'");
    CheckRequest(absent.step() && absent.integer(0) == 0, "cancelled registration committed a user");
}

void AccountRequestTestCases::frameTasks(const std::string& path)
{
    (void)path;
    AccountServerState state;
    CheckRequest(state.initialize(1), "initialize frame mailbox");
    const uint32_t id = CTaskThreadManager::instance().init();
    try
    {
        auto thread = CTaskThreadManager::instance().getThreadInterface(id);
        CheckRequest(thread != nullptr, "frame executor");
        for (uint32_t index = 0; index < 3; ++index)
        {
            std::shared_ptr<AccountServerRequest> request(new AccountServerRequest);
            request->m_frame.m_kind = index == 2 ? NI_CANCEL : NI_REQUEST;
            request->m_frame.m_productId = 101;
            request->m_frame.m_messageType = index == 1 ? ACCOUNT_EVENT_SESSION_REPLACED : ACCOUNT_QUERY_CHANNELS;
            request->m_frame.m_requestId = index + 1;
            request->m_serviceEpoch = 7;
            request->m_deadline = 1000;
            if (index != 2)
            {
                request->m_input.resize(16);
                uint32_t size = 0;
                CheckRequest(NetInterfaceRpc::encode(NI_REQUEST, 100, 55, nullptr, 0,
                    request->m_input.data(), 16, size) == NI_OK, "frame RPC encoding");
            }
            const std::shared_ptr<CTask> task(new AccountFrameTask(request, state));
            CheckRequest(thread->tryPostTaskResult(task).m_committed, "database/frame task not accepted");
        }
        thread.reset();
        CheckRequest(CTaskThreadManager::instance().waitForEnd(id).m_status == CTaskThreadOk, "frame worker join failed");
    }
    catch (...)
    {
        while (true)
        {
            const CTaskThreadResult closed = CTaskThreadManager::instance().uninit(id);
            if (closed.m_status == CTaskThreadOk || closed.m_status == CTaskThreadNotFound)
            {
                break;
            }
            CSystem::sleepPrecise(10);
        }
        throw;
    }
    std::shared_ptr<AccountServerRequest> frames[3];
    for (uint32_t index = 0; index < 3; ++index)
    {
        CheckRequest(state.m_frames.pop(&frames[index]), "frame completion mailbox");
    }
    std::shared_ptr<AccountServerRequest> unexpected;
    CheckRequest(!state.m_frames.pop(&unexpected), "duplicate frame completion");
    CheckRequest(frames[0]->m_validation == NI_OK && frames[0]->m_deadline == 1100 &&
        frames[0]->m_serviceEpoch == 7 && frames[0]->m_input.empty(), "frame deadline extended or source epoch lost");
    CheckRequest(frames[1]->m_validation != NI_OK && frames[2]->m_validation == NI_OK,
        "event accepted as request or cancel control rejected");
}

/** 解码实际worker产生的RPC响应
@param [in] request 完成请求
@param [out] level 可空，非空读取等级
@return 账号业务结果
*/
static int32_t DecodePoolResponse(const std::shared_ptr<AccountServerRequest>& request, int32_t* level = nullptr)
{
    NetInterfaceFrame frame = request->m_frame;
    frame.m_kind = NI_RESPONSE;
    frame.m_payload = request->m_response.data();
    frame.m_payloadSize = static_cast<uint32_t>(request->m_response.size());
    NetInterfaceRpcView rpc = {};
    CheckRequest(NetInterfaceRpc::parse(frame, rpc) == NI_OK, "decode worker RPC");
    AccountWire output;
    CheckRequest(output.parse(rpc.m_data, rpc.m_size), "decode worker account response");
    if (level)
    {
        CheckRequest(output.readInt(ACCOUNT_FIELD_VIP_LEVEL, *level), "missing VIP level");
    }
    return output.result();
}

void AccountRequestTestCases::queuedRootFifo(const std::string& path)
{
    const NetInterfaceOrigin origin = AccountDatabaseTestCases::origin(1, 0x11);
    const int64_t utc = static_cast<int64_t>(std::time(nullptr));
    AccountDatabase seed(path, true);
    const AccountIdentity user = seed.registerPassword("queued_root_user", "test-password-123", origin, 101, utc);
    const AccountMathOrder pending = seed.createMathOrder(user.m_token, origin, 101, std::string(32, 'a'), utc);
    CheckRequest(user.m_result == ACCOUNT_OK && pending.m_result == ACCOUNT_OK, "queued root fixture");
    AccountPoolTestResources resources(path);
    resources.start();
    AccountWire message;
    std::vector<uint8_t> body;
    message.writeString(ACCOUNT_FIELD_AUTHORIZATION, "controlled-test-only");
    CheckRequest(message.encode(body), "encode blocked provider");
    resources.submit(ACCOUNT_LOGIN_WECHAT, 1, 11, body);
    CheckRequest(resources.m_entered.wait(5000), "provider A did not block");

    message.writeString(ACCOUNT_FIELD_TOKEN, user.m_token);
    message.writeString(ACCOUNT_FIELD_ORDER_ID, pending.m_orderId);
    message.writeString(ACCOUNT_FIELD_QUESTION_ID, pending.m_questionId);
    message.writeInt(ACCOUNT_FIELD_ANSWER, AccountDatabaseTestCases::solve(pending.m_question));
    CheckRequest(message.encode(body), "encode root B mutation");
    resources.submit(ACCOUNT_ANSWER_QUESTION, 2, 22, body);
    resources.submit(ACCOUNT_QUERY_STATE, 3, 22, body);
    resources.submit(ACCOUNT_QUERY_STATE, 4, 33, body);
    const auto independent = resources.take(1);
    CheckRequest(independent[0]->m_frame.m_requestId == 4 && DecodePoolResponse(independent[0]) == ACCOUNT_OK,
        "reserved worker bypassed earlier queued same-root mutation or blocked independent query");
    resources.m_release.signal();
    const auto rest = resources.take(3);
    CheckRequest(rest[0]->m_frame.m_requestId == 1 && rest[1]->m_frame.m_requestId == 2 && rest[2]->m_frame.m_requestId == 3,
        "queued root completion order violated");
    int32_t level = 0;
    CheckRequest(DecodePoolResponse(rest[1]) == ACCOUNT_OK && DecodePoolResponse(rest[2], &level) == ACCOUNT_OK && level == 1,
        "same-root query did not observe preceding fulfillment");
    CheckRequest(!resources.m_timedOut.load(), "FIFO gate timed out");
}

int32_t AccountPoolTestResources::sendSms(void* context, const char* phone, const char* code, uint32_t lifetime)
{
    (void)phone;
    (void)lifetime;
    AccountPoolTestResources* resources = static_cast<AccountPoolTestResources*>(context);
    resources->m_smsCode = code;
    ++resources->m_smsCalls;
    resources->m_entered.signal();
    if (!resources->m_release.wait(10000))
    {
        resources->m_timedOut.store(true);
        return ACCOUNT_UNAVAILABLE;
    }
    return resources->m_smsResult.load();
}

void AccountRequestTestCases::smsIsolation(const std::string& path)
{
    AccountDatabase seed(path, true);
    const NetInterfaceOrigin origin = AccountDatabaseTestCases::origin(1, 0x11);
    const AccountIdentity user = seed.registerPassword("sms_query_user", "test-password-123", origin, 103,
        static_cast<int64_t>(std::time(nullptr)));
    CheckRequest(user.m_result == ACCOUNT_OK, "SMS isolation fixture");
    AccountPoolTestResources resources(path);
    resources.m_configuration.m_providers.sendSms = &AccountPoolTestResources::sendSms;
    resources.start();
    AccountWire message;
    std::vector<uint8_t> body;
    message.writeString(ACCOUNT_FIELD_PHONE, "+8613800000022");
    message.writeInt(ACCOUNT_FIELD_PURPOSE, ACCOUNT_SMS_LOGIN);
    CheckRequest(message.encode(body), "encode controlled SMS");
    resources.submit(ACCOUNT_SEND_SMS, 1, 11, body);
    CheckRequest(resources.m_entered.wait(5000), "actual sendSms callback did not block");

    message.writeString(ACCOUNT_FIELD_TOKEN, user.m_token);
    CheckRequest(message.encode(body), "encode product103 query");
    resources.submit(ACCOUNT_QUERY_STATE, 2, 33, body, false, 103);
    const auto independent = resources.take(1);
    CheckRequest(independent[0]->m_frame.m_requestId == 2 && DecodePoolResponse(independent[0]) == ACCOUNT_OK,
        "blocked sendSms held global transaction lock and failed unrelated product103 query");
    resources.m_release.signal();
    const auto sent = resources.take(1);
    CheckRequest(sent[0]->m_frame.m_requestId == 1 && DecodePoolResponse(sent[0]) == ACCOUNT_OK && !resources.m_timedOut.load(),
        "controlled SMS failed after release");
}

/** 限流拒绝应在进入该回调前返回
@param [in] context 调用次数
@param [in] phone 测试号码
@param [in] code 不记录验证码
@param [in] lifetime 有效期秒
@return 模拟发送失败
*/
static int32_t RejectLifecycleSms(void* context, const char* phone, const char* code, uint32_t lifetime)
{
    (void)phone;
    (void)code;
    (void)lifetime;
    ++*static_cast<int32_t*>(context);
    return ACCOUNT_UNAVAILABLE;
}

void AccountRequestTestCases::smsLifecycle(const std::string& path)
{
    const NetInterfaceOrigin origin = AccountDatabaseTestCases::origin(1, 0x11);
    for (uint32_t mode = 0; mode < 5; ++mode)
    {
        const std::string phone = "+861380000003" + std::to_string(mode);
        std::string challenge;
        std::string code;
        {
            AccountPoolTestResources resources(path);
            resources.m_configuration.m_providers.sendSms = &AccountPoolTestResources::sendSms;
            if (mode == 3)
            {
                resources.m_smsResult.store(ACCOUNT_UNAVAILABLE);
            }
            resources.start();
            AccountWire message;
            message.writeString(ACCOUNT_FIELD_PHONE, phone);
            message.writeInt(ACCOUNT_FIELD_PURPOSE, ACCOUNT_SMS_LOGIN);
            std::vector<uint8_t> body;
            CheckRequest(message.encode(body), "SMS lifecycle body");
            const auto request = resources.submit(ACCOUNT_SEND_SMS, 1, 11, body);
            CheckRequest(resources.m_entered.wait(5000), "SMS lifecycle callback not entered");
            CheckRequest(resources.m_smsCalls.load() == 1, "unexpected provider side effects");
            code = resources.m_smsCode;
            AccountSqlContext inspect;
            OpenRequestInspector(path, inspect);
            AccountSql pending(inspect, "SELECT challenge,used FROM account_sms WHERE phone=?");
            pending.text(1, phone);
            CheckRequest(pending.step() && pending.integer(1) == 2, "pending SMS not committed as unusable reservation");
            challenge = pending.text(0);
            AccountDatabase database(path, true);
            const int64_t utc = static_cast<int64_t>(std::time(nullptr));
            CheckRequest(database.verifySms(challenge, code, "", false, origin, 101, utc).m_result == ACCOUNT_UNAUTHORIZED,
                "in-flight SMS challenge was already usable");
            if (mode == 0)
            {
                request->m_cancelled.store(true);
            }
            // 此测试没有网络宿主；worker在回调返回后才再次读deadline，release提供同步边界。
            if (mode == 1)
            {
                request->m_deadline = 0;
            }
            if (mode == 2)
            {
                resources.m_state.stop();
            }
            resources.m_release.signal();
            if (mode != 2)
            {
                const auto completed = resources.take(1);
                if (mode < 2)
                {
                    CheckRequest(completed[0]->m_cancelled.load(), "SMS ignored cancellation or deadline");
                }
                if (mode == 3)
                {
                    CheckRequest(DecodePoolResponse(completed[0]) == ACCOUNT_UNAVAILABLE, "provider failure became success");
                }
                if (mode == 4)
                {
                    CheckRequest(DecodePoolResponse(completed[0]) == ACCOUNT_OK, "successful SMS not activated");
                }
            }
            CheckRequest(!resources.m_timedOut.load(), "SMS lifecycle gate timed out");
            // 析构设置停止并join所属真实数据库Task；停止场景也在此等待回调和线程退出。
        }
        AccountDatabase database(path, true);
        const int64_t utc = static_cast<int64_t>(std::time(nullptr));
        const AccountIdentity login = database.verifySms(challenge, code, "", false, origin, 101, utc);
        CheckRequest(login.m_result == (mode == 4 ? ACCOUNT_OK : ACCOUNT_UNAUTHORIZED), "cancelled/failed/stopped SMS remained usable");
        AccountSqlContext inspect;
        OpenRequestInspector(path, inspect);
        AccountSql row(inspect, "SELECT used FROM account_sms WHERE challenge=?");
        row.text(1, challenge);
        CheckRequest(row.step() && row.integer(0) == (mode == 4 ? 1 : 2), "SMS reservation disappeared or was activated after failure");
        int32_t retries = 0;
        AccountProviderOptions provider = {};
        provider.context = &retries;
        provider.sendSms = &RejectLifecycleSms;
        CheckRequest(database.sendSms(phone, ACCOUNT_SMS_LOGIN, "", origin, 101, utc, provider).empty() &&
            database.status() == ACCOUNT_BUSY && retries == 0, "uncertain sent SMS did not retain rate budget");
        if (mode != 4)
        {
            AccountSql absent(inspect, "SELECT count(*) FROM account_users WHERE phone=?");
            absent.text(1, phone);
            CheckRequest(absent.step() && absent.integer(0) == 0, "cancelled/failed SMS created account");
        }
    }
}

AccountRecoveryTestResources::AccountRecoveryTestResources(const std::string& path) :
m_originalTimeout(0)
{
    OpenRequestInspector(path, m_inspect);
    AccountSql query(m_inspect, "SELECT @@global.wait_timeout");
    CheckRequest(query.step(), "read owned MySQL wait_timeout");
    m_originalTimeout = query.integer(0);
}

AccountRecoveryTestResources::~AccountRecoveryTestResources()
{
    if (m_originalTimeout > 0)
    {
        m_inspect.m_result = ACCOUNT_OK;
        const std::string sql = "SET GLOBAL wait_timeout=" + std::to_string(m_originalTimeout);
        AccountSql::run(m_inspect, sql.c_str());
    }
    for (AccountServiceHandle handle : m_handles)
    {
        accountServiceClose(handle);
    }
}

void AccountRecoveryTestResources::timeout(int64_t value)
{
    const std::string sql = "SET GLOBAL wait_timeout=" + std::to_string(value);
    AccountSql::run(m_inspect, sql.c_str());
    CheckRequest(m_inspect.good(), "set owned MySQL wait_timeout");
}

void AccountRequestTestCases::idleRecovery(const std::string& path)
{
    const NetInterfaceOrigin origin = AccountDatabaseTestCases::origin(1, 0x11);
    AccountDatabase seed(path, true);
    const int64_t utc = static_cast<int64_t>(std::time(nullptr));
    const AccountIdentity user = seed.registerPassword("recovery_user", "test-password-123", origin, 100, utc);
    const AccountMathOrder order = seed.createMathOrder(user.m_token, origin, 100, std::string(32, 'a'), utc);
    const AccountMathOrder granted = seed.answerQuestion(user.m_token, origin, 100, order.m_orderId, order.m_questionId,
        AccountDatabaseTestCases::solve(order.m_question), utc);
    CheckRequest(user.m_result == ACCOUNT_OK && granted.m_result == ACCOUNT_OK, "recovery persisted fixture");
    AccountRecoveryTestResources resources(path);
    resources.timeout(1);
    resources.m_handles.resize(4, nullptr);
    CheckRequest(accountServiceOpen(reinterpret_cast<const uint8_t*>(path.data()), static_cast<uint32_t>(path.size()), 1,
        &resources.m_handles[0]) == ACCOUNT_OK, "open recovery owner");
    for (uint32_t index = 1; index < 4; ++index)
    {
        CheckRequest(accountServiceCreateWorker(resources.m_handles[0], &resources.m_handles[index]) == ACCOUNT_OK, "open recovery worker");
    }
    resources.timeout(resources.m_originalTimeout);
    // 有意超过真实服务端1秒wait_timeout；不是用随机延时安排并发顺序。
    CSystem::Sleep(2200);
    AccountWire login;
    login.writeInt(ACCOUNT_FIELD_PRODUCT, 100);
    login.writeString(ACCOUNT_FIELD_LOGIN, "recovery_user");
    login.writeString(ACCOUNT_FIELD_PASSWORD, "test-password-123");
    std::vector<uint8_t> input;
    CheckRequest(login.encode(input), "encode recovery login");
    for (uint32_t index = 0; index < 4; ++index)
    {
        AccountOrigin source = {1, index + 11, {0}};
        std::memset(source.device, 0x11, 16);
        const AccountServiceHandle handle = resources.m_handles[index];
        CheckRequest(accountServiceExecute(handle, ACCOUNT_LOGIN_PASSWORD, &source, input.data(), static_cast<uint32_t>(input.size())) == ACCOUNT_OK,
            "expired worker connection did not recover on real login");
        uint8_t response[8192];
        uint32_t size = 0;
        CheckRequest(accountServiceCopyResponse(handle, response, sizeof(response), &size) == NI_OK, "copy recovered login");
        AccountWire output;
        std::string token;
        std::string uid;
        int64_t until = 0;
        CheckRequest(output.parse(response, size) && output.result() == ACCOUNT_OK && output.readString(ACCOUNT_FIELD_TOKEN, token, 64) &&
            output.readString(ACCOUNT_FIELD_USER_ID, uid, 34) && uid == user.m_userId && output.readTime(ACCOUNT_FIELD_VIP_UNTIL, until) &&
            until == granted.m_fulfilledUntil, "recovery lost user or entitlement");
        AccountWire state;
        state.writeInt(ACCOUNT_FIELD_PRODUCT, 100);
        state.writeString(ACCOUNT_FIELD_TOKEN, token);
        std::vector<uint8_t> query;
        CheckRequest(state.encode(query) && accountServiceExecute(handle, ACCOUNT_QUERY_STATE, &source, query.data(), static_cast<uint32_t>(query.size())) == ACCOUNT_OK,
            "recovered worker could not query actual account");
    }
    AccountSql count(resources.m_inspect, "SELECT count(*) FROM account_users");
    CheckRequest(count.step() && count.integer(0) == 1, "recovery recreated or duplicated users");
}

void AccountRequestTestCases::queryPressure(const std::string& path)
{
    AccountIdentity users[4];
    std::vector<uint8_t> bodies[4];
    const int64_t utc = static_cast<int64_t>(std::time(nullptr));
    {
        AccountDatabase seed(path, true);
        for (uint32_t index = 0; index < 4; ++index)
        {
            users[index] = seed.registerPassword("pressure_user_" + std::to_string(index), "test-password-123",
                AccountDatabaseTestCases::origin(1, 0x11), 100 + index, utc);
            CheckRequest(users[index].m_result == ACCOUNT_OK, "pressure fixture registration");
            AccountWire body;
            body.writeString(ACCOUNT_FIELD_TOKEN, users[index].m_token);
            body.writeInt(ACCOUNT_FIELD_PRODUCT, 999); // 不可信正文不能覆盖实际路由产品。
            CheckRequest(body.encode(bodies[index]), "pressure body");
        }
    }
    AccountPoolTestResources resources(path);
    resources.start();
    const auto started = std::chrono::steady_clock::now();
    uint32_t completed = 0;
    const uint32_t rounds = 125;
    for (uint32_t batch = 0; batch < rounds; ++batch)
    {
        for (uint32_t index = 0; index < 32; ++index)
        {
            const uint32_t product = index % 4;
            const uint64_t id = batch * 32 + index + 1;
            resources.submit(ACCOUNT_QUERY_STATE, id, product + 1, bodies[product], false, 100 + product);
        }
        uint64_t previous[4] = {};
        for (const auto& request : resources.take(32))
        {
            const uint32_t product = request->m_frame.m_productId - 100;
            CheckRequest(product < 4 && request->m_frame.m_requestId > previous[product], "pressure root FIFO or product");
            previous[product] = request->m_frame.m_requestId;
            NetInterfaceFrame frame = request->m_frame;
            frame.m_kind = NI_RESPONSE;
            frame.m_payload = request->m_response.data();
            frame.m_payloadSize = static_cast<uint32_t>(request->m_response.size());
            NetInterfaceRpcView rpc = {};
            AccountWire output;
            std::string user;
            int32_t actualProduct = 0;
            CheckRequest(NetInterfaceRpc::parse(frame, rpc) == NI_OK && rpc.m_value == NI_RPC_SUCCESS &&
                output.parse(rpc.m_data, rpc.m_size) && output.result() == ACCOUNT_OK &&
                output.readString(ACCOUNT_FIELD_USER_ID, user, 64) && user == users[product].m_userId &&
                output.readInt(ACCOUNT_FIELD_PRODUCT, actualProduct) && actualProduct == static_cast<int32_t>(100 + product),
                "pressure lost response or crossed account/product");
            ++completed;
        }
        CheckRequest(resources.m_state.pendingCount() == 0, "pressure request budget leaked");
    }
    // 撤压后同一工作池必须继续处理，不能留下不可见占位。
    resources.submit(ACCOUNT_QUERY_STATE, 5001, 1, bodies[0], true, 100);
    const auto cancelled = resources.take(1);
    CheckRequest(cancelled[0]->m_cancelled.load(), "pressure cancellation lost");
    resources.submit(ACCOUNT_REFRESH_SESSION, 5002, 1, bodies[0], false, 100);
    CheckRequest(DecodePoolResponse(resources.take(1)[0]) == ACCOUNT_OK, "pressure recovery refresh failed");
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    std::printf("ACCOUNT_POOL_PRESSURE completed=%u elapsed_ms=%lld workers=2 products=4\n", completed, static_cast<long long>(elapsed));
    CheckRequest(completed == rounds * 32 && elapsed < 60000, "pressure incomplete or exceeds finite budget");
}