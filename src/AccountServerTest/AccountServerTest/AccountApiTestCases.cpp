#include "AccountApiTestCases.h"
#include "Account/AccountNetSender.h"
#include "AccountDatabaseTestCases.h"
#include "AccountCProbe.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <cstring>
#include <vector>
#include <ctime>
#include "Account/AccountWire.h"
#include "ProtoMessageManager/ProtoMessageManagerAPI.h"

/** 明确断言，失败交给既有测试runner报告
@param [in] value 断言条件
@param [in] reason 诊断
*/
static void CheckAccountApi(bool value, const char* reason)
{
    accountTestCheckpoint();
    if (!value)
    {
        throw std::runtime_error(reason);
    }
}

/** 独立构造参数，只用公开protobuf ABI
@param [in] values 字符串参数字段
@param [in] answer 是否写整数答案
@param [in] number 整数答案
@return 完整protobuf
*/
static std::vector<uint8_t> AccountParameters(const std::vector<std::pair<int32_t, std::string>>& values,
    bool answer = false, int32_t number = 0)
{
    NetInterfaceMessageHandle message = nullptr;
    CheckAccountApi(NetInterface::messageCreate(&message) == NI_OK, "parameter create");
    try
    {
        for (const auto& value : values)
        {
            CheckAccountApi(NetInterface::messageSetValue(message, 0, value.first, 4,
                reinterpret_cast<const uint8_t*>(value.second.data()), static_cast<uint32_t>(value.second.size())) == NI_OK, "parameter string");
        }
        if (answer)
        {
            uint8_t bytes[4];
            for (uint32_t index = 0; index < 4; ++index)
            {
                bytes[index] = static_cast<uint8_t>(static_cast<uint32_t>(number) >> (index * 8));
            }
            CheckAccountApi(NetInterface::messageSetValue(message, 0, ACCOUNT_FIELD_ANSWER, 1, bytes, sizeof(bytes)) == NI_OK, "parameter answer");
        }
        uint32_t size = 0;
        const int32_t probe = NetInterface::messageEncode(message, nullptr, 0, &size);
        CheckAccountApi(probe == NI_BUFFER_TOO_SMALL || probe == NI_OK, "parameter encode size");
        std::vector<uint8_t> result(size);
        CheckAccountApi(NetInterface::messageEncode(message, size ? result.data() : nullptr, size, &size) == NI_OK, "parameter encode");
        NetInterface::messageDestroy(message);
        return result;
    }
    catch (...)
    {
        NetInterface::messageDestroy(message);
        throw;
    }
}

/** 使用公开字段ABI读取字符串
@param [in] data 完整protobuf
@param [in] field 字段
@return 字符串
*/
static std::string AccountResponseString(const std::vector<uint8_t>& data, int32_t field)
{
    NetInterfaceMessageHandle message = nullptr;
    CheckAccountApi(NetInterface::messageCreate(&message) == NI_OK, "response create");
    int32_t type = 0;
    uint32_t size = 0;
    const bool parsed = NetInterface::messageParse(message, data.data(), static_cast<uint32_t>(data.size())) == NI_OK;
    const int32_t status = NetInterface::messageGetValue(message, 0, field, &type, nullptr, 0, &size);
    std::vector<uint8_t> bytes(size);
    const int32_t copied = NetInterface::messageGetValue(message, 0, field, &type, size ? bytes.data() : nullptr, size, &size);
    NetInterface::messageDestroy(message);
    CheckAccountApi(parsed && (status == NI_OK || status == NI_BUFFER_TOO_SMALL) && type == 4 && copied == NI_OK, "response string field");
    return size ? std::string(reinterpret_cast<const char*>(bytes.data()), size) : std::string();
}

/** 有效请求只执行一次，探测输出容量不能重做服务操作
@param [in,out] client 账号客户端
@param [in] operation 命令
@param [in] id 请求号
@param [in] parameters 参数
@return 接纳的请求体
*/
static std::vector<uint8_t> BuildAccountRequest(Account& client, uint32_t operation, uint64_t id,
    const std::vector<uint8_t>& parameters)
{
    uint32_t size = 0;
    const uint8_t* input = parameters.empty() ? nullptr : parameters.data();
    CheckAccountApi(client.buildRequest(operation, id, input, static_cast<uint32_t>(parameters.size()), nullptr, 0, &size) == NI_BUFFER_TOO_SMALL,
        "SDK capacity probe unexpectedly registered request");
    std::vector<uint8_t> output(size);
    CheckAccountApi(client.buildRequest(operation, id, input, static_cast<uint32_t>(parameters.size()), output.data(), size, &size) == NI_OK,
        "SDK request build");
    return output;
}

/** 服务公开C入口的完整执行及响应拷贝
@param [in] service 服务核心
@param [in] operation 命令
@param [in] request 请求体
@param [in] expected 预期业务码
@return 服务器响应
*/
static std::vector<uint8_t> ExecuteAccountRequest(AccountServiceHandle service, uint32_t operation,
    const std::vector<uint8_t>& request, int32_t expected)
{
    AccountOrigin origin = {};
    origin.platform = 1;
    origin.endpoint = UINT64_C(0x100000007);
    std::memset(origin.device, 0x11, sizeof(origin.device));
    CheckAccountApi(accountServiceExecute(service, operation, &origin, request.data(), static_cast<uint32_t>(request.size())) == expected,
        "service returned wrong business code");
    uint32_t size = 0;
    CheckAccountApi(accountServiceCopyResponse(service, nullptr, 0, &size) == NI_BUFFER_TOO_SMALL && size <= 8192, "service response probe");
    std::vector<uint8_t> output(size);
    CheckAccountApi(accountServiceCopyResponse(service, output.data(), size, &size) == NI_OK, "service response copy");
    return output;
}

AccountApiTestResources::AccountApiTestResources() :
m_service(nullptr)
{
}

AccountApiTestResources::~AccountApiTestResources()
{
    accountServiceClose(m_service);
}

void AccountApiTestCases::eventProduct(const std::string& path)
{
    AccountApiTestResources resources;
    Account& client = resources.m_client;
    CheckAccountApi(accountServiceOpen(reinterpret_cast<const uint8_t*>(path.data()), static_cast<uint32_t>(path.size()), 1,
        &resources.m_service) == ACCOUNT_OK && client.init(101) == ACCOUNT_OK && client.setConnection(1) == ACCOUNT_OK,
        "event product fixture open");
    const auto parameters = AccountParameters({{ACCOUNT_FIELD_LOGIN, "event_product_account"}, {ACCOUNT_FIELD_PASSWORD, "fixture-password-2026"}});
    const auto registration = ExecuteAccountRequest(resources.m_service, ACCOUNT_REGISTER_PASSWORD,
        BuildAccountRequest(client, ACCOUNT_REGISTER_PASSWORD, 1, parameters), ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 1, ACCOUNT_REGISTER_PASSWORD, true, registration.data(),
        static_cast<uint32_t>(registration.size())) == ACCOUNT_OK, "event product initial identity");
    const auto query = ExecuteAccountRequest(resources.m_service, ACCOUNT_QUERY_STATE,
        BuildAccountRequest(client, ACCOUNT_QUERY_STATE, 2, {}), ACCOUNT_OK);
    AccountWire event;
    event.writeResult(ACCOUNT_UNAUTHORIZED);
    event.writeInt(ACCOUNT_FIELD_PRODUCT, 103);
    event.writeString(ACCOUNT_FIELD_USER_ID, AccountResponseString(registration, ACCOUNT_FIELD_USER_ID));
    event.writeString(ACCOUNT_FIELD_GENERATION, AccountResponseString(registration, ACCOUNT_FIELD_GENERATION));
    std::vector<uint8_t> bytes;
    CheckAccountApi(event.encode(bytes), "event product encode");
    const int32_t other = client.applyEvent(1, bytes.data(), static_cast<uint32_t>(bytes.size()));
    CheckAccountApi(other == ACCOUNT_INVALID || other == ACCOUNT_NOT_FOUND, "foreign product event revoked local account");
    AccountWire malformed;
    malformed.writeResult(ACCOUNT_UNAUTHORIZED);
    malformed.writeString(ACCOUNT_FIELD_USER_ID, AccountResponseString(registration, ACCOUNT_FIELD_USER_ID));
    malformed.writeString(ACCOUNT_FIELD_GENERATION, AccountResponseString(registration, ACCOUNT_FIELD_GENERATION));
    CheckAccountApi(malformed.encode(bytes) && client.applyEvent(1, bytes.data(), static_cast<uint32_t>(bytes.size())) == ACCOUNT_INVALID,
        "missing product event revoked local account");
    malformed.writeString(ACCOUNT_FIELD_PRODUCT, "101");
    CheckAccountApi(malformed.encode(bytes) && client.applyEvent(1, bytes.data(), static_cast<uint32_t>(bytes.size())) == ACCOUNT_INVALID,
        "wrong product type event revoked local account");
    CheckAccountApi(client.applyResponse(1, 2, ACCOUNT_QUERY_STATE, true, query.data(),
        static_cast<uint32_t>(query.size())) == ACCOUNT_OK, "foreign product event swallowed pending local query");
    event.writeInt(ACCOUNT_FIELD_PRODUCT, 101);
    CheckAccountApi(event.encode(bytes) && client.applyEvent(1, bytes.data(), static_cast<uint32_t>(bytes.size())) == ACCOUNT_OK,
        "matching product revocation not applied");
    uint8_t authorization[8192];
    uint32_t size = 0;
    CheckAccountApi(client.buildAuthorization(nullptr, 0, authorization, sizeof(authorization), &size) == NI_INVALID_STATE,
        "matching event retained local authorization");
}

void AccountApiTestCases::responseProduct(const std::string& path)
{
    AccountApiTestResources resources;
    Account& client = resources.m_client;
    CheckAccountApi(accountServiceOpen(reinterpret_cast<const uint8_t*>(path.data()), static_cast<uint32_t>(path.size()), 1,
        &resources.m_service) == ACCOUNT_OK && client.init(101) == ACCOUNT_OK && client.setConnection(1) == ACCOUNT_OK,
        "response product fixture open");
    const auto parameters = AccountParameters({{ACCOUNT_FIELD_LOGIN, "reply_product_account"}, {ACCOUNT_FIELD_PASSWORD, "fixture-password-2026"}});
    const auto registration = ExecuteAccountRequest(resources.m_service, ACCOUNT_REGISTER_PASSWORD,
        BuildAccountRequest(client, ACCOUNT_REGISTER_PASSWORD, 1, parameters), ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 1, ACCOUNT_REGISTER_PASSWORD, true, registration.data(),
        static_cast<uint32_t>(registration.size())) == ACCOUNT_OK, "response product initial identity");
    BuildAccountRequest(client, ACCOUNT_QUERY_STATE, 2, {});
    AccountWire response;
    response.writeResult(ACCOUNT_UNAUTHORIZED);
    response.writeInt(ACCOUNT_FIELD_PRODUCT, 103);
    std::vector<uint8_t> bytes;
    CheckAccountApi(response.encode(bytes), "response product encode");
    CheckAccountApi(client.applyResponse(1, 2, ACCOUNT_QUERY_STATE, true, bytes.data(),
        static_cast<uint32_t>(bytes.size())) == ACCOUNT_INVALID, "foreign product error accepted as local authorization result");
    uint8_t authorization[8192];
    uint32_t size = 0;
    CheckAccountApi(client.buildAuthorization(nullptr, 0, authorization, sizeof(authorization), &size) == NI_OK,
        "foreign product error erased local credential");
    AccountWire malformed;
    malformed.writeResult(ACCOUNT_UNAUTHORIZED);
    for (uint64_t id = 3; id <= 4; ++id)
    {
        BuildAccountRequest(client, ACCOUNT_QUERY_STATE, id, {});
        if (id == 4) malformed.writeString(ACCOUNT_FIELD_PRODUCT, "101");
        CheckAccountApi(malformed.encode(bytes) && client.applyResponse(1, id, ACCOUNT_QUERY_STATE, true, bytes.data(),
            static_cast<uint32_t>(bytes.size())) == ACCOUNT_INVALID, "malformed product denial accepted");
        CheckAccountApi(client.buildAuthorization(nullptr, 0, authorization, sizeof(authorization), &size) == NI_OK,
            "malformed product denial erased local credential");
    }
    BuildAccountRequest(client, ACCOUNT_QUERY_STATE, 5, {});
    response.writeInt(ACCOUNT_FIELD_PRODUCT, 101);
    CheckAccountApi(response.encode(bytes) && client.applyResponse(1, 5, ACCOUNT_QUERY_STATE, true, bytes.data(),
        static_cast<uint32_t>(bytes.size())) == ACCOUNT_UNAUTHORIZED, "matching product denial not applied");
    CheckAccountApi(client.buildAuthorization(nullptr, 0, authorization, sizeof(authorization), &size) == NI_INVALID_STATE,
        "matching product denial left authorization usable");
}

void AccountApiTestCases::lateLoginEvent(const std::string& path)
{
    AccountApiTestResources resources;
    Account& client = resources.m_client;
    CheckAccountApi(accountServiceOpen(reinterpret_cast<const uint8_t*>(path.data()), static_cast<uint32_t>(path.size()), 1,
        &resources.m_service) == ACCOUNT_OK && client.init(101) == ACCOUNT_OK && client.setConnection(1) == ACCOUNT_OK,
        "late event fixture open");
    const auto parameters = AccountParameters({{ACCOUNT_FIELD_LOGIN, "late_event_account"}, {ACCOUNT_FIELD_PASSWORD, "fixture-password-2026"}});
    const auto registration = ExecuteAccountRequest(resources.m_service, ACCOUNT_REGISTER_PASSWORD,
        BuildAccountRequest(client, ACCOUNT_REGISTER_PASSWORD, 1, parameters), ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 1, ACCOUNT_REGISTER_PASSWORD, true, registration.data(),
        static_cast<uint32_t>(registration.size())) == ACCOUNT_OK, "late event initial identity");
    const std::string uid = AccountResponseString(registration, ACCOUNT_FIELD_USER_ID);
    const std::string previous = AccountResponseString(registration, ACCOUNT_FIELD_GENERATION);
    const auto oldState = ExecuteAccountRequest(resources.m_service, ACCOUNT_QUERY_STATE,
        BuildAccountRequest(client, ACCOUNT_QUERY_STATE, 2, {}), ACCOUNT_OK);
    const auto newLogin = BuildAccountRequest(client, ACCOUNT_LOGIN_PASSWORD, 3, parameters);
    AccountWire logout;
    logout.writeInt(ACCOUNT_FIELD_PRODUCT, 101);
    logout.writeString(ACCOUNT_FIELD_TOKEN, AccountResponseString(registration, ACCOUNT_FIELD_TOKEN));
    std::vector<uint8_t> logoutBytes;
    CheckAccountApi(logout.encode(logoutBytes), "late event logout encode");
    ExecuteAccountRequest(resources.m_service, ACCOUNT_LOGOUT, logoutBytes, ACCOUNT_OK);
    const auto response = ExecuteAccountRequest(resources.m_service, ACCOUNT_LOGIN_PASSWORD, newLogin, ACCOUNT_OK);
    CheckAccountApi(AccountResponseString(response, ACCOUNT_FIELD_GENERATION) != previous, "late event has a genuine new session");
    AccountWire event;
    event.writeResult(ACCOUNT_UNAUTHORIZED);
    event.writeInt(ACCOUNT_FIELD_PRODUCT, 101);
    event.writeString(ACCOUNT_FIELD_USER_ID, uid);
    event.writeString(ACCOUNT_FIELD_GENERATION, previous);
    std::vector<uint8_t> bytes;
    CheckAccountApi(event.encode(bytes) && client.applyEvent(1, bytes.data(), static_cast<uint32_t>(bytes.size())) == ACCOUNT_OK,
        "old session revocation event applied");
    CheckAccountApi(client.applyResponse(1, 3, ACCOUNT_LOGIN_PASSWORD, true, response.data(),
        static_cast<uint32_t>(response.size())) == ACCOUNT_OK, "old session event swallowed the already submitted new login");
    const int32_t late = client.applyResponse(1, 2, ACCOUNT_QUERY_STATE, true, oldState.data(), static_cast<uint32_t>(oldState.size()));
    CheckAccountApi(late == ACCOUNT_CANCELLED || late == ACCOUNT_INVALID, "late old query restored previous identity");
    CheckAccountApi(client.applyEvent(1, bytes.data(), static_cast<uint32_t>(bytes.size())) == ACCOUNT_NOT_FOUND,
        "old event revoked the new generation");
    const auto query = BuildAccountRequest(client, ACCOUNT_QUERY_STATE, 4, {});
    CheckAccountApi(AccountResponseString(query, ACCOUNT_FIELD_TOKEN) == AccountResponseString(response, ACCOUNT_FIELD_TOKEN),
        "new login credential not retained after old event/response");
    const auto current = ExecuteAccountRequest(resources.m_service, ACCOUNT_QUERY_STATE, query, ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 4, ACCOUNT_QUERY_STATE, true, current.data(), static_cast<uint32_t>(current.size())) == ACCOUNT_OK,
        "new login did not remain usable");

    // 同一撤权也可能先以旧查询的UNAUTHORIZED响应到达，不能取消已提交的新认证。
    const auto rejectedQuery = BuildAccountRequest(client, ACCOUNT_QUERY_STATE, 5, {});
    const auto nextLogin = BuildAccountRequest(client, ACCOUNT_LOGIN_PASSWORD, 6, parameters);
    logout.writeString(ACCOUNT_FIELD_TOKEN, AccountResponseString(response, ACCOUNT_FIELD_TOKEN));
    CheckAccountApi(logout.encode(logoutBytes), "late unauthorized logout encode");
    ExecuteAccountRequest(resources.m_service, ACCOUNT_LOGOUT, logoutBytes, ACCOUNT_OK);
    const auto rejection = ExecuteAccountRequest(resources.m_service, ACCOUNT_QUERY_STATE, rejectedQuery, ACCOUNT_UNAUTHORIZED);
    CheckAccountApi(client.applyResponse(1, 5, ACCOUNT_QUERY_STATE, true, rejection.data(),
        static_cast<uint32_t>(rejection.size())) == ACCOUNT_UNAUTHORIZED, "old unauthorized response was not applied");
    const auto next = ExecuteAccountRequest(resources.m_service, ACCOUNT_LOGIN_PASSWORD, nextLogin, ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 6, ACCOUNT_LOGIN_PASSWORD, true, next.data(),
        static_cast<uint32_t>(next.size())) == ACCOUNT_OK, "old unauthorized response cancelled the already submitted new login");
    const auto nextQuery = BuildAccountRequest(client, ACCOUNT_QUERY_STATE, 7, {});
    CheckAccountApi(AccountResponseString(nextQuery, ACCOUNT_FIELD_TOKEN) == AccountResponseString(next, ACCOUNT_FIELD_TOKEN),
        "new credential lost after old unauthorized response");
    const auto nextState = ExecuteAccountRequest(resources.m_service, ACCOUNT_QUERY_STATE, nextQuery, ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 7, ACCOUNT_QUERY_STATE, true, nextState.data(),
        static_cast<uint32_t>(nextState.size())) == ACCOUNT_OK, "new session unusable after old unauthorized response");
}

void AccountApiTestCases::dynamicMessage(const std::string& path)
{
    AccountApiTestResources resources;
    CheckAccountApi(accountServiceOpen(reinterpret_cast<const uint8_t*>(path.data()), static_cast<uint32_t>(path.size()), 1,
        &resources.m_service) == ACCOUNT_OK, "dynamic message service open");
    ProtoMessage request;
    request.setKeyValue(ACCOUNT_FIELD_PRODUCT, Variant(static_cast<int32_t>(101)));
    request.setKeyValue(ACCOUNT_FIELD_LOGIN, Variant("dynamic_account"));
    request.setKeyValue(ACCOUNT_FIELD_PASSWORD, Variant("dynamic-password-123"));
    request.setKeyValue(59999, Variant("future optional field"));
    std::string encoded;
    CheckAccountApi(request.toString(encoded), "dynamic registration encode");
    const std::vector<uint8_t> input(encoded.begin(), encoded.end());
    const std::vector<uint8_t> response = ExecuteAccountRequest(resources.m_service, ACCOUNT_REGISTER_PASSWORD, input, ACCOUNT_OK);
    ProtoMessage result;
    CheckAccountApi(result.from(std::string(response.begin(), response.end())) && result.getCode() == ACCOUNT_OK,
        "dynamic response parse");
    Variant value;
    CheckAccountApi(result.getKeyValue(ACCOUNT_FIELD_USER_ID, value) && value.type() == Variant::STRING && !value.toString().empty(),
        "dynamic response identity");
    CheckAccountApi(result.getKeyValue(ACCOUNT_FIELD_SERVER_UTC, value) && value.type() == Variant::UINT64,
        "dynamic response timestamp type");
    CheckAccountApi(!AccountResponseString(response, ACCOUNT_FIELD_TOKEN).empty(), "dynamic response client ABI");
    request.setKeyValue(ACCOUNT_FIELD_PRODUCT, Variant(static_cast<uint64_t>(101)));
    CheckAccountApi(request.toString(encoded), "wrong product type encode");
    ExecuteAccountRequest(resources.m_service, ACCOUNT_QUERY_CHANNELS,
        std::vector<uint8_t>(encoded.begin(), encoded.end()), ACCOUNT_INVALID);
    request.setKeyValue(ACCOUNT_FIELD_PRODUCT, Variant(static_cast<int32_t>(101)));
    request.setKeyValue(ACCOUNT_FIELD_LOGIN, Variant(std::string("dynamic\0account", 15), Variant::STRING, true));
    CheckAccountApi(request.toString(encoded), "embedded NUL encode");
    ExecuteAccountRequest(resources.m_service, ACCOUNT_LOGIN_PASSWORD,
        std::vector<uint8_t>(encoded.begin(), encoded.end()), ACCOUNT_INVALID);
    request.setKeyValue(ACCOUNT_FIELD_LOGIN, Variant("dynamic_account"));
    request.setKeyValue(ACCOUNT_FIELD_PASSWORD, Variant(std::string("dynamic-password-123"), Variant::BLOB, true));
    CheckAccountApi(request.toString(encoded), "wrong password type encode");
    ExecuteAccountRequest(resources.m_service, ACCOUNT_LOGIN_PASSWORD,
        std::vector<uint8_t>(encoded.begin(), encoded.end()), ACCOUNT_INVALID);
    ExecuteAccountRequest(resources.m_service, ACCOUNT_QUERY_CHANNELS, std::vector<uint8_t>(1, 0xff), ACCOUNT_INVALID);
}

AccountSenderProbe::AccountSenderProbe(Account& account) :
m_account(&account), m_next(UINT64_C(0xfedcba9876543210)), m_prepared(0), m_posts(0), m_cancels(0),
m_beginResult(NI_OK), m_postResult(NI_OK), m_preparedResult(NI_OK), m_operation(ACCOUNT_QUERY_CHANNELS),
m_postThrows(false), m_early(false), m_switchConnection(false)
{
}

int32_t AccountSenderProbe::beginRequest(AccountSenderProbe* client, uint32_t product, uint32_t operation, uint32_t timeout, uint64_t& id)
{
    CheckAccountApi(product == 102 && operation == m_operation && timeout == 1234, "sender arguments");
    CheckAccountApi(client == this, "wrong sender client");
    uint64_t nested = 1;
    CheckAccountApi(m_account->request(operation, nullptr, 0, timeout, &nested) == NI_INVALID_STATE && nested == 0 &&
        m_account->bindSender(nullptr) == NI_INVALID_STATE, "submission reentry or rebind accepted");
    id = m_beginResult == NI_OK ? m_next++ : 0;
    return m_beginResult;
}

int32_t AccountSenderProbe::postRequest(AccountSenderProbe* client, uint64_t id, const uint8_t* bytes, uint32_t size)
{
    CheckAccountApi(client == this, "wrong sender client");
    ++m_posts;
    AccountWire body;
    int32_t product = 0;
    CheckAccountApi(id == m_prepared && body.parse(bytes, size) && body.readInt(ACCOUNT_FIELD_PRODUCT, product) && product == 102,
        "post preceded context or lost account product");
    if (m_early)
    {
        AccountWire reply;
        reply.writeResult(ACCOUNT_NOT_FOUND);
        reply.writeInt(ACCOUNT_FIELD_PRODUCT, product);
        std::vector<uint8_t> encoded;
        CheckAccountApi(reply.encode(encoded) && m_account->applyResponse(1, id, m_operation, true,
            encoded.data(), static_cast<uint32_t>(encoded.size())) == ACCOUNT_NOT_FOUND, "early response lost");
    }
    if (m_postThrows)
    {
        throw std::runtime_error("injected unknown post outcome");
    }
    return m_postResult;
}

int32_t AccountSenderProbe::cancelRequest(AccountSenderProbe* client, uint64_t id)
{
    CheckAccountApi(id == m_prepared, "cancel changed original id");
    CheckAccountApi(client == this, "wrong sender client");
    ++m_cancels;
    return NI_OK;
}

int32_t AccountSenderProbe::prepared(void* context, uint64_t id, uint32_t operation)
{
    AccountSenderProbe* probe = static_cast<AccountSenderProbe*>(context);
    CheckAccountApi(operation == probe->m_operation, "prepared operation changed");
    probe->m_prepared = id;
    if (probe->m_switchConnection)
    {
        CheckAccountApi(probe->m_account->setConnection(2) == ACCOUNT_OK, "prepared generation switch failed");
    }
    return probe->m_preparedResult;
}

/** 借用发送器的负向、完整编号、唯一提交和早到响应契约 */
static void CheckAccountSenderContract()
{
    Account client;
    CheckAccountApi(client.init(102) == ACCOUNT_OK, "sender probe init");
    AccountSenderProbe sender(client);
    AccountNetSenderAdapter<AccountSenderProbe, AccountSenderProbe> binding(sender, &sender);
    AccountSenderCallbacks invalid = {};
    invalid.structSize = sizeof(invalid);
    invalid.version = 2;
    CheckAccountApi(client.bindSender(&invalid) == NI_INVALID_ARGUMENT && client.bindSender(nullptr) == NI_OK, "bad sender table accepted");
    uint64_t id = 1;
    CheckAccountApi(client.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) == NI_INVALID_STATE && id == 0, "disconnected request accepted");
    CheckAccountApi(client.setConnection(1) == ACCOUNT_OK &&
        client.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) == NI_INVALID_STATE, "unbound request accepted");
    CheckAccountApi(binding.bind(client, AccountSenderProbe::prepared, &sender) == NI_OK &&
        client.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) == NI_OK && id == UINT64_C(0xfedcba9876543210) &&
        sender.m_posts == 1 && client.bindSender(nullptr) == NI_INVALID_STATE && client.cancel(id) == ACCOUNT_OK, "full-width submission failed");
    sender.m_postResult = NI_LIMIT_EXCEEDED;
    CheckAccountApi(client.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) == NI_LIMIT_EXCEEDED &&
        sender.m_posts == 2 && sender.m_cancels == 1, "refused post replayed or leaked");
    const uint8_t malformed = 0xff;
    CheckAccountApi(client.request(ACCOUNT_QUERY_CHANNELS, &malformed, 1, 1234, &id) == NI_PROTOCOL_ERROR &&
        sender.m_posts == 2 && sender.m_cancels == 2, "malformed body posted or leaked");
    sender.m_preparedResult = NI_INVALID_STATE;
    CheckAccountApi(client.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) == NI_INVALID_STATE &&
        sender.m_posts == 2 && sender.m_cancels == 3, "prepared rejection posted or leaked");
    sender.m_beginResult = NI_LIMIT_EXCEEDED;
    CheckAccountApi(client.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) == NI_LIMIT_EXCEEDED && id == 0 &&
        sender.m_posts == 2 && sender.m_cancels == 3, "failed reservation submitted");
    sender.m_beginResult = sender.m_postResult = sender.m_preparedResult = NI_OK;
    sender.m_early = true;
    CheckAccountApi(client.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) == NI_OK && sender.m_posts == 3 &&
        client.bindSender(nullptr) == NI_OK, "early terminal retained pending state");
    sender.m_early = false;
    sender.m_switchConnection = true;
    CheckAccountApi(binding.bind(client, AccountSenderProbe::prepared, &sender) == NI_OK &&
        client.request(ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1234, &id) == NI_INVALID_STATE &&
        sender.m_posts == 3 && sender.m_cancels == 3 && client.bindSender(nullptr) == NI_OK,
        "prepared generation change posted old request or cancelled new client");
    AccountWire identity;
    identity.writeResult(ACCOUNT_OK);
    identity.writeInt(ACCOUNT_FIELD_PRODUCT, 102);
    identity.writeString(ACCOUNT_FIELD_USER_ID, "u_" + std::string(32, '1'));
    identity.writeString(ACCOUNT_FIELD_LOGIN, "submission_fixture");
    identity.writeString(ACCOUNT_FIELD_PHONE, "");
    identity.writeString(ACCOUNT_FIELD_TOKEN, std::string(64, 'a'));
    identity.writeString(ACCOUNT_FIELD_GENERATION, std::string(32, 'b'));
    identity.writeTime(ACCOUNT_FIELD_SERVER_UTC, 1000);
    identity.writeTime(ACCOUNT_FIELD_SESSION_EXPIRES, 2000);
    identity.writeTime(ACCOUNT_FIELD_VIP_UNTIL, 0);
    identity.writeInt(ACCOUNT_FIELD_VIP_LEVEL, 0);
    std::vector<uint8_t> identityBytes;
    BuildAccountRequest(client, ACCOUNT_LOGIN_PASSWORD, 1, {});
    CheckAccountApi(identity.encode(identityBytes) && client.applyResponse(2, 1, ACCOUNT_LOGIN_PASSWORD, true,
        identityBytes.data(), static_cast<uint32_t>(identityBytes.size())) == ACCOUNT_OK, "submission identity fixture");
    sender.m_switchConnection = false;
    sender.m_operation = ACCOUNT_REFRESH_SESSION;
    sender.m_postResult = NI_LIMIT_EXCEEDED;
    CheckAccountApi(binding.bind(client, AccountSenderProbe::prepared, &sender) == NI_OK &&
        client.request(ACCOUNT_REFRESH_SESSION, nullptr, 0, 1234, &id) == NI_LIMIT_EXCEEDED,
        "refresh post rejection not reported");
    uint8_t bytes[8192] = {};
    uint32_t size = 0;
    int32_t authenticated = 0;
    AccountWire state;
    CheckAccountApi(client.copyState(bytes, sizeof(bytes), &size) == NI_OK && state.parse(bytes, size) &&
        state.readInt(ACCOUNT_FIELD_AUTHENTICATED, authenticated) && authenticated == 1,
        "unaccepted refresh post revoked existing login");
    sender.m_postThrows = true;
    CheckAccountApi(client.request(ACCOUNT_REFRESH_SESSION, nullptr, 0, 1234, &id) == NI_NO_MEMORY &&
        client.copyState(bytes, sizeof(bytes), &size) == NI_OK && state.parse(bytes, size) &&
        state.readInt(ACCOUNT_FIELD_AUTHENTICATED, authenticated) && authenticated == 0 &&
        client.bindSender(nullptr) == NI_OK, "unknown post outcome retained online proof or pending request");
}

void AccountApiTestCases::publicApi(const std::string& path)
{
    CheckAccountSenderContract();
    AccountApiTestResources resources;
    CheckAccountApi(accountServiceOpen(reinterpret_cast<const uint8_t*>(path.data()), static_cast<uint32_t>(path.size()), 1, &resources.m_service) == ACCOUNT_OK,
        "public account service open");
    Account& client = resources.m_client;
    CheckAccountApi(client.init(PROJECT_LUMA_PLAYER) == ACCOUNT_OK && client.setConnection(1) == ACCOUNT_OK, "public client init");
    const auto login = AccountParameters({std::make_pair(ACCOUNT_FIELD_LOGIN, "sdk_user"), std::make_pair(ACCOUNT_FIELD_PASSWORD, "sdk-password-123")});
    auto request = BuildAccountRequest(client, ACCOUNT_REGISTER_PASSWORD, 1, login);
    auto response = ExecuteAccountRequest(resources.m_service, ACCOUNT_REGISTER_PASSWORD, request, ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 1, ACCOUNT_REGISTER_PASSWORD, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_OK,
        "SDK register response");
    const std::string user = AccountResponseString(response, ACCOUNT_FIELD_USER_ID);
    request = BuildAccountRequest(client, ACCOUNT_REQUIRE_VIP, 2, {});
    response = ExecuteAccountRequest(resources.m_service, ACCOUNT_REQUIRE_VIP, request, ACCOUNT_VIP_REQUIRED);
    CheckAccountApi(client.applyResponse(1, 2, ACCOUNT_REQUIRE_VIP, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_VIP_REQUIRED,
        "non-VIP SDK authorized VIP");
    uint8_t stateBytes[8192] = {};
    uint32_t stateSize = 0;
    AccountWire state;
    int32_t authenticated = 0;
    CheckAccountApi(client.copyState(stateBytes, sizeof(stateBytes), &stateSize) == NI_OK &&
        state.parse(stateBytes, stateSize) && state.readInt(ACCOUNT_FIELD_AUTHENTICATED, authenticated) && authenticated == 1,
        "VIP denial incorrectly logged out valid identity");
    request = BuildAccountRequest(client, ACCOUNT_CREATE_MATH_ORDER, 3,
        AccountParameters({std::make_pair(ACCOUNT_FIELD_IDEMPOTENCY_KEY, "0123456789abcdef0123456789abcdef")}));
    response = ExecuteAccountRequest(resources.m_service, ACCOUNT_CREATE_MATH_ORDER, request, ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 3, ACCOUNT_CREATE_MATH_ORDER, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_OK, "SDK order");
    const std::string order = AccountResponseString(response, ACCOUNT_FIELD_ORDER_ID);
    const std::string question = AccountResponseString(response, ACCOUNT_FIELD_QUESTION_ID);
    const int32_t answer = AccountDatabaseTestCases::solve(AccountResponseString(response, ACCOUNT_FIELD_QUESTION));
    request = BuildAccountRequest(client, ACCOUNT_ANSWER_QUESTION, 4,
        AccountParameters({std::make_pair(ACCOUNT_FIELD_ORDER_ID, order), std::make_pair(ACCOUNT_FIELD_QUESTION_ID, question)}, true, answer));
    response = ExecuteAccountRequest(resources.m_service, ACCOUNT_ANSWER_QUESTION, request, ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 4, ACCOUNT_ANSWER_QUESTION, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_OK, "SDK answer basic path");
    request = BuildAccountRequest(client, ACCOUNT_REQUIRE_VIP, 5, {});
    response = ExecuteAccountRequest(resources.m_service, ACCOUNT_REQUIRE_VIP, request, ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 5, ACCOUNT_REQUIRE_VIP, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_OK, "SDK online VIP");
    request = BuildAccountRequest(client, ACCOUNT_QUERY_STATE, 6, {});
    const auto stale = ExecuteAccountRequest(resources.m_service, ACCOUNT_QUERY_STATE, request, ACCOUNT_OK);
    request = BuildAccountRequest(client, ACCOUNT_REFRESH_SESSION, 7, {});
    response = ExecuteAccountRequest(resources.m_service, ACCOUNT_REFRESH_SESSION, request, ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 7, ACCOUNT_REFRESH_SESSION, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_OK &&
        client.applyResponse(1, 6, ACCOUNT_QUERY_STATE, true, stale.data(), static_cast<uint32_t>(stale.size())) == ACCOUNT_CANCELLED, "old query overwrote rotated session");
    CheckAccountApi(client.setConnection(0) == ACCOUNT_OK && client.setConnection(2) == ACCOUNT_OK, "SDK reconnect");
    request = BuildAccountRequest(client, ACCOUNT_QUERY_STATE, 1, {});
    CheckAccountApi(client.applyResponse(1, 1, ACCOUNT_QUERY_STATE, true, stale.data(), static_cast<uint32_t>(stale.size())) == ACCOUNT_INVALID,
        "old connection response matched new request");
    response = ExecuteAccountRequest(resources.m_service, ACCOUNT_QUERY_STATE, request, ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(2, 1, ACCOUNT_QUERY_STATE, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_OK &&
        AccountResponseString(response, ACCOUNT_FIELD_USER_ID) == user, "reconnect lost account session");
    BuildAccountRequest(client, ACCOUNT_QUERY_STATE, 2, {});
    CheckAccountApi(client.applyResponse(2, 2, ACCOUNT_QUERY_STATE, false, nullptr, 0) == ACCOUNT_UNAVAILABLE &&
        client.copyState(stateBytes, sizeof(stateBytes), &stateSize) == NI_OK && state.parse(stateBytes, stateSize) &&
        state.readInt(ACCOUNT_FIELD_AUTHENTICATED, authenticated) && authenticated == 1,
        "single query transport failure revoked valid login");
    BuildAccountRequest(client, ACCOUNT_QUERY_STATE, 3, {});
    AccountWire denied;
    denied.writeResult(ACCOUNT_INVALID);
    denied.writeInt(ACCOUNT_FIELD_PRODUCT, PROJECT_LUMA_PLAYER);
    std::vector<uint8_t> deniedBytes;
    CheckAccountApi(denied.encode(deniedBytes) && client.applyResponse(2, 3, ACCOUNT_QUERY_STATE, true,
        deniedBytes.data(), static_cast<uint32_t>(deniedBytes.size())) == ACCOUNT_INVALID &&
        client.copyState(stateBytes, sizeof(stateBytes), &stateSize) == NI_OK && state.parse(stateBytes, stateSize) &&
        state.readInt(ACCOUNT_FIELD_AUTHENTICATED, authenticated) && authenticated == 1,
        "business parameter rejection revoked valid login");
    // 在真实服务返回的当前身份基础上模拟结果不明，旧查询不能恢复在线证明。
    uint64_t nextId = 4;
    for (uint32_t scenario = 0; scenario < 5; ++scenario)
    {
        const uint64_t queryId = nextId++;
        request = BuildAccountRequest(client, ACCOUNT_QUERY_STATE, queryId, {});
        const auto delayed = ExecuteAccountRequest(resources.m_service, ACCOUNT_QUERY_STATE, request, ACCOUNT_OK);
        const uint64_t refreshId = nextId++;
        BuildAccountRequest(client, ACCOUNT_REFRESH_SESSION, refreshId, {});
        if (scenario == 0)
        {
            CheckAccountApi(client.applyResponse(2, refreshId, ACCOUNT_REFRESH_SESSION, false, nullptr, 0) == ACCOUNT_UNAVAILABLE,
                "uncertain refresh transport result");
        }
        else if (scenario == 1)
        {
            CheckAccountApi(client.cancel(refreshId) == ACCOUNT_OK, "uncertain refresh cancellation");
        }
        else
        {
            AccountWire failed;
            failed.writeResult(scenario == 2 ? ACCOUNT_STORAGE_FAILED : ACCOUNT_OK);
            failed.writeInt(ACCOUNT_FIELD_PRODUCT, scenario == 4 ? PROJECT_LUMA_PLAYER + 1 : PROJECT_LUMA_PLAYER);
            if (scenario == 3)
            {
                failed.writeInt(ACCOUNT_FIELD_RESULT, ACCOUNT_INVALID);
            }
            std::vector<uint8_t> failedBytes;
            CheckAccountApi(failed.encode(failedBytes) &&
                client.applyResponse(2, refreshId, ACCOUNT_REFRESH_SESSION, true, failedBytes.data(),
                    static_cast<uint32_t>(failedBytes.size())) == (scenario == 2 ? ACCOUNT_STORAGE_FAILED : ACCOUNT_INVALID),
                "uncertain or malformed refresh response");
        }
        CheckAccountApi(client.applyResponse(2, queryId, ACCOUNT_QUERY_STATE, true, delayed.data(),
            static_cast<uint32_t>(delayed.size())) == ACCOUNT_CANCELLED &&
            client.copyState(stateBytes, sizeof(stateBytes), &stateSize) == NI_OK && state.parse(stateBytes, stateSize) &&
            state.readInt(ACCOUNT_FIELD_AUTHENTICATED, authenticated) && authenticated == 0,
            "late query restored identity after uncertain session mutation");
        const uint64_t recoverId = nextId++;
        request = BuildAccountRequest(client, ACCOUNT_QUERY_STATE, recoverId, {});
        response = ExecuteAccountRequest(resources.m_service, ACCOUNT_QUERY_STATE, request, ACCOUNT_OK);
        CheckAccountApi(client.applyResponse(2, recoverId, ACCOUNT_QUERY_STATE, true, response.data(),
            static_cast<uint32_t>(response.size())) == ACCOUNT_OK &&
            client.copyState(stateBytes, sizeof(stateBytes), &stateSize) == NI_OK && state.parse(stateBytes, stateSize) &&
            state.readInt(ACCOUNT_FIELD_AUTHENTICATED, authenticated) && authenticated == 1,
            "fresh online query did not recover retained valid credentials");
    }
    uint32_t required = 9;
    CheckAccountApi(accountServiceExecute(resources.m_service, ACCOUNT_QUERY_STATE, nullptr, nullptr, 0) == ACCOUNT_INVALID &&
        accountServiceCopyResponse(resources.m_service, nullptr, 0, &required) == NI_NOT_FOUND && required == 0, "invalid API reused old response");
    CheckAccountApi(client.setConnection(0) == ACCOUNT_OK, "SDK disconnect");
    CheckAccountApi(client.buildRequest(ACCOUNT_QUERY_STATE, 2, nullptr, 0, nullptr, 0, &required) == NI_INVALID_STATE, "SDK offline request accepted");
}

/** 首次入口不取消，第二次提交检查取消；用于验证真实事务回滚
@param [in] context 当前调用的检查次数
@return 是否达到提交检查
*/
static int32_t CancelAccountCommit(void* context)
{
    int32_t* checks = static_cast<int32_t*>(context);
    ++*checks;
    return *checks >= 2 ? 1 : 0;
}

void AccountApiTestCases::cancellation(const std::string& path)
{
    AccountApiTestResources resources;
    CheckAccountApi(accountServiceOpen(reinterpret_cast<const uint8_t*>(path.data()), static_cast<uint32_t>(path.size()), 1, &resources.m_service) == ACCOUNT_OK,
        "cancel test service open");
    Account& client = resources.m_client;
    CheckAccountApi(client.init(PROJECT_LUMA_PLAYER) == ACCOUNT_OK && client.setConnection(1) == ACCOUNT_OK, "cancel test client");
    const auto parameters = AccountParameters({std::make_pair(ACCOUNT_FIELD_LOGIN, "cancel_user"), std::make_pair(ACCOUNT_FIELD_PASSWORD, "cancel-password-123")});
    auto request = BuildAccountRequest(client, ACCOUNT_REGISTER_PASSWORD, 1, parameters);
    AccountOrigin origin = {};
    origin.platform = 1;
    origin.endpoint = UINT64_C(0x100000007);
    std::memset(origin.device, 0x11, sizeof(origin.device));
    int32_t checks = 0;
    CheckAccountApi(accountServiceExecuteCancellable(resources.m_service, ACCOUNT_REGISTER_PASSWORD, &origin,
        request.data(), static_cast<uint32_t>(request.size()), &CancelAccountCommit, &checks) == ACCOUNT_CANCELLED && checks >= 2,
        "cancelled registration committed");
    CheckAccountApi(client.cancel(1) == ACCOUNT_OK, "cancel test settle old request");
    request = BuildAccountRequest(client, ACCOUNT_LOGIN_PASSWORD, 2, parameters);
    const auto missing = ExecuteAccountRequest(resources.m_service, ACCOUNT_LOGIN_PASSWORD, request, ACCOUNT_UNAUTHORIZED);
    CheckAccountApi(client.applyResponse(1, 2, ACCOUNT_LOGIN_PASSWORD, true, missing.data(), static_cast<uint32_t>(missing.size())) == ACCOUNT_UNAUTHORIZED,
        "cancelled user persisted");
    request = BuildAccountRequest(client, ACCOUNT_REGISTER_PASSWORD, 3, parameters);
    const auto created = ExecuteAccountRequest(resources.m_service, ACCOUNT_REGISTER_PASSWORD, request, ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 3, ACCOUNT_REGISTER_PASSWORD, true, created.data(), static_cast<uint32_t>(created.size())) == ACCOUNT_OK,
        "cancellation leaked into next request");
}

void AccountApiTestCases::pureC(const std::string& path)
{
    (void)path;
    CheckAccountApi(accountPureCProbe() == 0, "pure C public API probe failed");
}

/** 仅测试夹具捕获随机验证码，不对外发送、不写入日志
@param [in] context 测试拥有的字符串
@param [in] phone 规范手机号
@param [in] code 服务端生成的六位验证码
@param [in] expires 有效秒数
@return 提供商状态
*/
static int32_t CaptureApiSms(void* context, const char* phone, const char* code, uint32_t expires)
{
    if (!context || !phone || !code || expires != 300) return ACCOUNT_INVALID;
    *static_cast<std::string*>(context) = code;
    return ACCOUNT_OK;
}

/** 确定的提供商验证夹具，故意只接受一个测试授权码
@param [in] context 未使用
@param [in] provider 1微信、2QQ
@param [in] platform 网关可信来源
@param [in] authorization 测试授权码
@param [out] identity 已验证的测试命名空间和身份
@return 验证结果
*/
static int32_t VerifyApiProvider(void* context, uint32_t provider, uint32_t platform, const char* authorization, AccountProviderIdentity* identity)
{
    (void)context;
    if (platform != 1 || std::strcmp(authorization, "fixture-authorization") != 0 || (provider != 1 && provider != 2)) return ACCOUNT_UNAUTHORIZED;
    std::memset(identity, 0, sizeof(*identity));
    std::strcpy(identity->issuer, provider == 1 ? "wechat-test:app" : "qq-test:app");
    std::strcpy(identity->subject, "verified-fixture-subject");
    return ACCOUNT_OK;
}

/** 验证SDK成功登录后的统一显示状态，不读取内部状态成员
@param [in] client SDK
@param [in] bound 手机绑定预期
@param [in] change 修改初始密码提示预期
*/
static void CheckApiHints(Account& client, bool bound, bool change)
{
    uint8_t bytes[8192];
    uint32_t size = 0;
    CheckAccountApi(client.copyState(bytes, sizeof(bytes), &size) == NI_OK, "SDK hints snapshot");
    AccountWire state;
    CheckAccountApi(state.parse(bytes, size), "SDK hints parse");
    int32_t value = 0;
    CheckAccountApi(state.readInt(ACCOUNT_FIELD_AUTHENTICATED, value) && value == 1, "SDK authenticated flag");
    CheckAccountApi(state.readInt(ACCOUNT_FIELD_PHONE_BOUND, value) && value == (bound ? 1 : 0), "SDK phone bound flag");
    CheckAccountApi(state.readInt(ACCOUNT_FIELD_BIND_PHONE_REQUIRED, value) && value == (bound ? 0 : 1), "SDK phone reminder");
    CheckAccountApi(state.readInt(ACCOUNT_FIELD_PASSWORD_CHANGE_REQUIRED, value) && value == (change ? 1 : 0), "SDK password reminder");
    std::string display;
    CheckAccountApi(state.readString(ACCOUNT_FIELD_PHONE_DISPLAY, display, 32) && (bound ? !display.empty() && display[0] == '+' : display == "\xe6\x9c\xaa\xe7\xbb\x91\xe5\xae\x9a"),
        "SDK phone display");
}

void AccountApiTestCases::passwordRecovery(const std::string& path)
{
    std::string code;
    AccountProviderOptions provider = {};
    provider.structSize = sizeof(provider);
    provider.version = 1;
    provider.context = &code;
    provider.sendSms = &CaptureApiSms;
    std::string userName;
    {
        AccountDatabase database(path, true);
        const NetInterfaceOrigin origin = AccountDatabaseTestCases::origin(1, 0x11);
        const int64_t utc = static_cast<int64_t>(std::time(nullptr)) - 120;
        const std::string challenge = database.sendSms("+8613800000014", 1, "", origin, PROJECT_LUMA_PLAYER, utc, provider);
        const AccountIdentity automatic = database.verifySms(challenge, code, "", false, origin, PROJECT_LUMA_PLAYER, utc + 1);
        CheckAccountApi(automatic.m_result == ACCOUNT_OK && automatic.m_passwordChangeRequired, "automatic reset fixture");
        userName = automatic.m_login;
    }
    AccountApiTestResources resources;
    CheckAccountApi(accountServiceOpen(reinterpret_cast<const uint8_t*>(path.data()), static_cast<uint32_t>(path.size()), 1, &resources.m_service) == ACCOUNT_OK,
        "reset service open");
    CheckAccountApi(accountServiceSetProviders(resources.m_service, &provider) == ACCOUNT_OK, "reset SMS adapter injection");
    Account& client = resources.m_client;
    CheckAccountApi(client.init(PROJECT_LUMA_PLAYER) == ACCOUNT_OK && client.setConnection(1) == ACCOUNT_OK, "reset SDK create");
    AccountWire send;
    send.writeString(ACCOUNT_FIELD_PHONE, "+8613800000014");
    send.writeInt(ACCOUNT_FIELD_PURPOSE, ACCOUNT_SMS_RESET_PASSWORD);
    std::vector<uint8_t> parameters;
    CheckAccountApi(send.encode(parameters), "reset send parameters");
    auto request = BuildAccountRequest(client, ACCOUNT_SEND_SMS, 1, parameters);
    auto response = ExecuteAccountRequest(resources.m_service, ACCOUNT_SEND_SMS, request, ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 1, ACCOUNT_SEND_SMS, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_OK, "reset SMS SDK response");
    const std::string challenge = AccountResponseString(response, ACCOUNT_FIELD_CHALLENGE);
    request = BuildAccountRequest(client, ACCOUNT_VERIFY_PASSWORD_SMS, 2,
        AccountParameters({std::make_pair(ACCOUNT_FIELD_CHALLENGE, challenge), std::make_pair(ACCOUNT_FIELD_CODE, code)}));
    response = ExecuteAccountRequest(resources.m_service, ACCOUNT_VERIFY_PASSWORD_SMS, request, ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 2, ACCOUNT_VERIFY_PASSWORD_SMS, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_OK,
        "independent verify SDK response");
    uint8_t safe[8192];
    uint32_t length = 0;
    CheckAccountApi(client.copyResponse(safe, sizeof(safe), &length) == NI_OK, "sanitized verification response");
    CheckAccountApi(AccountResponseString(std::vector<uint8_t>(safe, safe + length), ACCOUNT_FIELD_VERIFICATION).empty(), "SDK exposed reset proof");
    request = BuildAccountRequest(client, ACCOUNT_RESET_PASSWORD, 3, AccountParameters({std::make_pair(ACCOUNT_FIELD_NEW_PASSWORD, "user-chosen-password")}));
    response = ExecuteAccountRequest(resources.m_service, ACCOUNT_RESET_PASSWORD, request, ACCOUNT_OK);
    AccountServiceEffect effect = {};
    CheckAccountApi(accountServiceCopyEffect(resources.m_service, &effect) == ACCOUNT_OK &&
        effect.user[0] != 0 && effect.product == 0 && effect.slot == 0 && effect.revokeOnly == 1 && effect.generation[0] == 0,
        "committed reset did not report account-wide revocation");
    CheckAccountApi(client.applyResponse(1, 3, ACCOUNT_RESET_PASSWORD, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_OK,
        "new password SDK response");
    CheckAccountApi(client.buildAuthorization(nullptr, 0, safe, sizeof(safe), &length) == NI_INVALID_STATE, "reset retained authorization");
    request = BuildAccountRequest(client, ACCOUNT_LOGIN_PASSWORD, 4,
        AccountParameters({std::make_pair(ACCOUNT_FIELD_LOGIN, userName), std::make_pair(ACCOUNT_FIELD_PASSWORD, "user-chosen-password")}));
    response = ExecuteAccountRequest(resources.m_service, ACCOUNT_LOGIN_PASSWORD, request, ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 4, ACCOUNT_LOGIN_PASSWORD, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_OK, "new password login");
    CheckApiHints(client, true, false);
}

void AccountApiTestCases::loginChannels(const std::string& path)
{
    AccountApiTestResources resources;
    CheckAccountApi(accountServiceOpen(reinterpret_cast<const uint8_t*>(path.data()), static_cast<uint32_t>(path.size()), 1, &resources.m_service) == ACCOUNT_OK,
        "channels service open");
    Account& client = resources.m_client;
    CheckAccountApi(client.init(PROJECT_LUMA_PLAYER) == ACCOUNT_OK && client.setConnection(1) == ACCOUNT_OK, "channels SDK create");
    auto request = BuildAccountRequest(client, ACCOUNT_LOGIN_WECHAT, 1,
        AccountParameters({std::make_pair(ACCOUNT_FIELD_AUTHORIZATION, "fixture-authorization")}));
    auto response = ExecuteAccountRequest(resources.m_service, ACCOUNT_LOGIN_WECHAT, request, ACCOUNT_CHANNEL_DISABLED);
    CheckAccountApi(client.applyResponse(1, 1, ACCOUNT_LOGIN_WECHAT, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_CHANNEL_DISABLED,
        "unconfigured channel must stay disabled");
    std::string code;
    AccountProviderOptions provider = {};
    provider.structSize = sizeof(provider);
    provider.version = 1;
    provider.context = &code;
    provider.sendSms = &CaptureApiSms;
    provider.verifyExternal = &VerifyApiProvider;
    provider.wechatEnabled = provider.qqEnabled = 1;
    CheckAccountApi(accountServiceSetProviders(resources.m_service, &provider) == ACCOUNT_OK, "test providers injection");
    std::string wechatUser;
    for (uint64_t id = 2; id <= 3; ++id)
    {
        const uint32_t operation = id == 2 ? ACCOUNT_LOGIN_WECHAT : ACCOUNT_LOGIN_QQ;
        request = BuildAccountRequest(client, operation, id, AccountParameters({std::make_pair(ACCOUNT_FIELD_AUTHORIZATION, "fixture-authorization")}));
        response = ExecuteAccountRequest(resources.m_service, operation, request, ACCOUNT_OK);
        CheckAccountApi(client.applyResponse(1, id, operation, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_OK, "external login response");
        CheckApiHints(client, false, true);
        const std::string user = AccountResponseString(response, ACCOUNT_FIELD_USER_ID);
        if (id == 2) wechatUser = user;
        else CheckAccountApi(user != wechatUser, "unrelated QQ and WeChat identities merged");
    }
    AccountWire send;
    send.writeString(ACCOUNT_FIELD_PHONE, "+8613800000015");
    send.writeInt(ACCOUNT_FIELD_PURPOSE, ACCOUNT_SMS_LOGIN);
    std::vector<uint8_t> parameters;
    CheckAccountApi(send.encode(parameters), "SMS login parameters");
    request = BuildAccountRequest(client, ACCOUNT_SEND_SMS, 4, parameters);
    response = ExecuteAccountRequest(resources.m_service, ACCOUNT_SEND_SMS, request, ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 4, ACCOUNT_SEND_SMS, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_OK, "SMS send response");
    request = BuildAccountRequest(client, ACCOUNT_LOGIN_SMS, 5,
        AccountParameters({std::make_pair(ACCOUNT_FIELD_CHALLENGE, AccountResponseString(response, ACCOUNT_FIELD_CHALLENGE)), std::make_pair(ACCOUNT_FIELD_CODE, code)}));
    response = ExecuteAccountRequest(resources.m_service, ACCOUNT_LOGIN_SMS, request, ACCOUNT_OK);
    CheckAccountApi(client.applyResponse(1, 5, ACCOUNT_LOGIN_SMS, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_OK, "SMS login response");
    CheckApiHints(client, true, true);
    request = BuildAccountRequest(client, ACCOUNT_LOGIN_WECHAT, 6, AccountParameters({std::make_pair(ACCOUNT_FIELD_AUTHORIZATION, "invalid-authorization")}));
    response = ExecuteAccountRequest(resources.m_service, ACCOUNT_LOGIN_WECHAT, request, ACCOUNT_UNAUTHORIZED);
    CheckAccountApi(client.applyResponse(1, 6, ACCOUNT_LOGIN_WECHAT, true, response.data(), static_cast<uint32_t>(response.size())) == ACCOUNT_UNAUTHORIZED,
        "invalid external identity accepted");
}