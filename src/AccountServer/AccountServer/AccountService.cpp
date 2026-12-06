#include "AccountService.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <chrono>
#include <ctime>
#include <cstring>
#include <stdexcept>

/** 读取动态消息中的字符串，保持原字段类型、长度和NUL约束
@param [in] message 已解析消息
@param [in] field 协议字段号
@param [out] value 字符串，失败清空
@param [in] limit 最大字节数
@param [in] optional 是否允许缺失
@return 是否符合协议
*/
static bool ReadAccountString(const ProtoMessage& message, int32_t field, std::string& value, uint32_t limit, bool optional = false)
{
    value.clear();
    Variant item;
    if (!message.getKeyValue(field, item))
    {
        return optional;
    }
    if (item.type() != Variant::STRING)
    {
        return false;
    }
    item.toString(value);
    if (value.size() > limit || value.find('\0') != std::string::npos)
    {
        value.clear();
        return false;
    }
    return true;
}

/** 严格读取INT32，禁止把字符串或UINT64隐式转成业务值
@param [in] message 已解析消息
@param [in] field 协议字段号
@param [out] value 成功时写入
@return 字段是否存在且类型正确
*/
static bool ReadAccountInt(const ProtoMessage& message, int32_t field, int32_t& value)
{
    Variant item;
    if (!message.getKeyValue(field, item) || item.type() != Variant::INT32)
    {
        return false;
    }
    value = static_cast<int32_t>(item);
    return true;
}

/** 只输出成功提交的身份，普通查询不携带令牌
@param [in,out] output 共享消息
@param [in] value 数据库结果
@return 原业务结果
*/
static int32_t WriteAccountIdentity(ProtoMessage& output, const AccountIdentity& value)
{
    if (value.m_result == ACCOUNT_OK)
    {
        output.setKeyValue(ACCOUNT_FIELD_USER_ID, Variant(value.m_userId, Variant::STRING, true));
        output.setKeyValue(ACCOUNT_FIELD_LOGIN, Variant(value.m_login, Variant::STRING, true));
        output.setKeyValue(ACCOUNT_FIELD_PHONE, Variant(value.m_phone, Variant::STRING, true));
        output.setKeyValue(ACCOUNT_FIELD_PASSWORD_CHANGE_REQUIRED, Variant(static_cast<int32_t>(value.m_passwordChangeRequired ? 1 : 0)));
        output.setKeyValue(ACCOUNT_FIELD_PHONE_BOUND, Variant(static_cast<int32_t>(value.m_phone.empty() ? 0 : 1)));
        output.setKeyValue(ACCOUNT_FIELD_GENERATION, Variant(value.m_generation, Variant::STRING, true));
        output.setKeyValue(ACCOUNT_FIELD_SERVER_UTC, Variant(static_cast<uint64_t>(value.m_serverUtc)));
        output.setKeyValue(ACCOUNT_FIELD_SESSION_EXPIRES, Variant(static_cast<uint64_t>(value.m_sessionExpires)));
        output.setKeyValue(ACCOUNT_FIELD_VIP_UNTIL, Variant(static_cast<uint64_t>(value.m_vipUntil)));
        output.setKeyValue(ACCOUNT_FIELD_VIP_LEVEL, Variant(static_cast<int32_t>(value.m_vipLevel)));
        if (!value.m_token.empty())
        {
            output.setKeyValue(ACCOUNT_FIELD_TOKEN, Variant(value.m_token, Variant::STRING, true));
        }
    }
    return value.m_result;
}

/** 订单显示字段不包含答案或渠道确认凭据
@param [in,out] output 消息
@param [in] value 存储结果
@return 原业务结果
*/
static int32_t WriteAccountOrder(ProtoMessage& output, const AccountMathOrder& value)
{
    if (value.m_result == ACCOUNT_OK)
    {
        output.setKeyValue(ACCOUNT_FIELD_ORDER_ID, Variant(value.m_orderId, Variant::STRING, true));
        output.setKeyValue(ACCOUNT_FIELD_QUESTION_ID, Variant(value.m_questionId, Variant::STRING, true));
        output.setKeyValue(ACCOUNT_FIELD_QUESTION, Variant(value.m_question, Variant::STRING, true));
        output.setKeyValue(ACCOUNT_FIELD_QUESTION_EXPIRES, Variant(static_cast<uint64_t>(value.m_expires)));
        output.setKeyValue(ACCOUNT_FIELD_FULFILLED_UNTIL, Variant(static_cast<uint64_t>(value.m_fulfilledUntil)));
        output.setKeyValue(ACCOUNT_FIELD_ORDER_STATE, Variant(static_cast<int32_t>(value.m_state)));
        output.setKeyValue(ACCOUNT_FIELD_ATTEMPTS_LEFT, Variant(static_cast<int32_t>(value.m_attemptsLeft)));
        output.setKeyValue(ACCOUNT_FIELD_DURATION_SECONDS, Variant(static_cast<int32_t>(value.m_duration)));
    }
    return value.m_result;
}

AccountService::AccountService(const std::string& path, bool mathEnabled,
    const std::shared_ptr<AccountAuthenticationBudget>& authentication) :
m_path(path),
m_database(path, mathEnabled),
m_mathEnabled(mathEnabled),
m_authentication(authentication ? authentication : std::shared_ptr<AccountAuthenticationBudget>(new AccountAuthenticationBudget))
{
    m_database.setRealtimeClock(true);
    std::memset(&m_effect, 0, sizeof(m_effect));
    std::memset(&m_providers, 0, sizeof(m_providers));
}

AccountService::~AccountService()
{
    NetInterface::wipe(m_response.empty() ? nullptr : m_response.data(), static_cast<uint32_t>(m_response.size()));
}

int32_t AccountService::status() const
{
    return m_database.status();
}

const std::vector<uint8_t>& AccountService::response() const
{
    return m_response;
}

void AccountService::resetResponse()
{
    discardResponse();
    std::memset(&m_effect, 0, sizeof(m_effect));
}

void AccountService::discardResponse()
{
    NetInterface::wipe(m_response.empty() ? nullptr : m_response.data(), static_cast<uint32_t>(m_response.size()));
    m_response.clear();
    m_database.setCancellation(nullptr, nullptr);
}

int32_t AccountService::copyEffect(AccountServiceEffect& effect) const
{
    effect = m_effect;
    return effect.user[0] != '\0' && (effect.slot != 0 || effect.revokeOnly != 0) ? ACCOUNT_OK : ACCOUNT_NOT_FOUND;
}

int32_t AccountService::identityEffect(const AccountIdentity& identity)
{
    if (identity.m_result == ACCOUNT_OK && !identity.m_userId.empty() && identity.m_userId.size() <= 34 && identity.m_generation.size() == 32)
    {
        m_effect.slot = identity.m_slot;
        m_effect.product = identity.m_product;
        std::memcpy(m_effect.user, identity.m_userId.data(), identity.m_userId.size());
        std::memcpy(m_effect.generation, identity.m_generation.data(), 32);
        if (identity.m_previousGeneration.size() == 32)
        {
            std::memcpy(m_effect.previousGeneration, identity.m_previousGeneration.data(), 32);
        }
    }
    return identity.m_result;
}

void AccountService::setProviders(const AccountProviderOptions* options)
{
    std::memset(&m_providers, 0, sizeof(m_providers));
    if (options)
    {
        m_providers = *options;
    }
}

AccountService* AccountService::createWorker() const
{
    std::unique_ptr<AccountService> worker(new AccountService(m_path, m_mathEnabled, m_authentication));
    worker->m_providers = m_providers;
    for (const auto& policy : m_mathProducts)
    {
        worker->setMathEnabled(policy.first, policy.second);
    }
    return worker.release();
}

int32_t AccountService::setMathEnabled(uint32_t product, bool enabled)
{
    const int32_t result = m_database.setMathEnabled(product, enabled);
    if (result == ACCOUNT_OK)
    {
        m_mathProducts[product] = enabled;
    }
    return result;
}

bool AccountService::acceptAuthentication(uint64_t endpoint)
{
    return m_authentication->accept(endpoint);
}

/** 配置单键认证窗口，预留候选和退役余量，不为小表建立整数查找缓存
@return 有限池配置
*/
static LockFreeHashMapPoolConfig AccountBudgetPool()
{
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 64;
    config.maximumCapacity = 256;
    config.directoryCapacity = 4;
    config.protectionRecordCount = 32;
    config.lookupCacheCapacity = 0;
    return config;
}

AccountAuthenticationWindow::AccountAuthenticationWindow() :
m_count(0)
{
    std::memset(m_endpoints, 0, sizeof(m_endpoints));
    std::memset(m_times, 0, sizeof(m_times));
}

AccountAuthenticationBudget::AccountAuthenticationBudget() :
m_windows(1, AccountBudgetPool()), m_providerActive(false)
{
    if (m_windows.status() != LockFreeHashMapOk ||
        !m_windows.trySet(0, AccountAuthenticationWindow()).m_committed)
    {
        throw std::runtime_error("cannot initialize account authentication budget");
    }
}

AccountProviderPermit::AccountProviderPermit(std::atomic<bool>& active) :
m_active(nullptr)
{
    bool expected = false;
    if (active.compare_exchange_strong(expected, true, std::memory_order_acquire))
    {
        m_active = &active;
    }
}

AccountProviderPermit::~AccountProviderPermit()
{
    if (m_active != nullptr)
    {
        m_active->store(false, std::memory_order_release);
    }
}

bool AccountProviderPermit::acquired() const
{
    return m_active != nullptr;
}

bool AccountAuthenticationBudget::accept(uint64_t endpoint)
{
    if (endpoint == 0)
    {
        return false;
    }
    for (uint32_t attempt = 0; attempt < 16; ++attempt)
    {
        LockFreeHashMap<uint32_t, AccountAuthenticationWindow>::Snapshot observed;
        if (m_windows.find(0, observed).m_status != LockFreeHashMapOk || !observed.m_value)
        {
            return false;
        }
        const uint64_t now = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
        const AccountAuthenticationWindow& previous = *observed.m_value;
        AccountAuthenticationWindow next;
        uint32_t sourceCount = 0;
        for (uint32_t index = 0; index < previous.m_count; ++index)
        {
            // 时间异常保留额度，不用无符号下溢误删未到期记录。
            if (now >= previous.m_times[index] && now - previous.m_times[index] >= 60000)
            {
                continue;
            }
            next.m_endpoints[next.m_count] = previous.m_endpoints[index];
            next.m_times[next.m_count++] = previous.m_times[index];
            sourceCount += previous.m_endpoints[index] == endpoint ? 1 : 0;
        }
        if (next.m_count >= 60 || sourceCount >= 5)
        {
            return false;
        }
        next.m_endpoints[next.m_count] = endpoint;
        next.m_times[next.m_count++] = now;
        const LockFreeHashMapResult result = m_windows.tryCompareExchange(0, observed.m_version, next, nullptr, false, false);
        if (result.m_committed)
        {
            return true;
        }
        if (result.m_status != LockFreeHashMapVersionMismatch && result.m_status != LockFreeHashMapReservationBusy)
        {
            return false;
        }
    }
    return false;
}

int32_t AccountService::execute(uint32_t operation, const AccountOrigin& source, const uint8_t* data, uint32_t size,
                                AccountCancellation cancellation, void* context)
{
    resetResponse();
    m_database.setCancellation(cancellation, context);
    m_database.setOperation(operation);
    ProtoMessage request;
    ProtoMessage output;
    NetInterfaceOrigin origin = {};
    origin.m_platform = source.platform;
    origin.m_endpoint = source.endpoint;
    uint8_t combined = 0;
    for (uint32_t index = 0; index < 16; ++index)
    {
        origin.m_device[index] = source.device[index];
        combined |= source.device[index];
    }
    const int64_t utc = static_cast<int64_t>(std::time(nullptr));
    int32_t result = ACCOUNT_INVALID;
    if (origin.m_endpoint == 0 || origin.m_platform < 1 || origin.m_platform > 3 || combined == 0)
    {
        result = ACCOUNT_UNAUTHORIZED;
    }
    else if (cancellation != nullptr && cancellation(context) != 0)
    {
        result = ACCOUNT_CANCELLED;
    }
    else if (request.from(size ? std::string(reinterpret_cast<const char*>(data), size) : std::string()))
    {
        result = dispatch(operation, origin, request, output, utc);
    }
    m_database.setCancellation(nullptr, nullptr);
    output.setKeyValue(ACCOUNT_FIELD_RESULT, Variant(result));
    output.setCode(result, result == ACCOUNT_OK ? "" : accountProtocolResultText(result));
    const int64_t serverUtc = static_cast<int64_t>(std::time(nullptr));
    if (serverUtc < 0)
    {
        return ACCOUNT_UNAVAILABLE;
    }
    output.setKeyValue(ACCOUNT_FIELD_SERVER_UTC, Variant(static_cast<uint64_t>(serverUtc)));
    std::string encoded;
    if (!output.toString(encoded) || encoded.size() > 8192)
    {
        return ACCOUNT_UNAVAILABLE;
    }
    m_response.assign(encoded.begin(), encoded.end());
    NetInterface::wipe(encoded.empty() ? nullptr : reinterpret_cast<uint8_t*>(&encoded[0]), static_cast<uint32_t>(encoded.size()));
    return result;
}

int32_t AccountService::dispatch(uint32_t operation, const NetInterfaceOrigin& origin, ProtoMessage& request, ProtoMessage& output,
                                 int64_t utc)
{
    int32_t product = 0;
    if (!ReadAccountInt(request, ACCOUNT_FIELD_PRODUCT, product) || product <= 0)
    {
        return ACCOUNT_INVALID;
    }
    output.setKeyValue(ACCOUNT_FIELD_PRODUCT, Variant(static_cast<int32_t>(product)));
    if (operation == ACCOUNT_VERIFY_PASSWORD_SMS || operation == ACCOUNT_RESET_PASSWORD)
    {
        if (!acceptAuthentication(origin.m_endpoint)) return ACCOUNT_BUSY;
        if (operation == ACCOUNT_VERIFY_PASSWORD_SMS)
        {
            std::string challenge;
            std::string code;
            if (!ReadAccountString(request, ACCOUNT_FIELD_CHALLENGE, challenge, 32) || !ReadAccountString(request, ACCOUNT_FIELD_CODE, code, 6))
                return ACCOUNT_INVALID;
            std::string proof = m_database.verifyPasswordSms(challenge, code, origin, product, utc);
            NetInterface::wipe(code.empty() ? nullptr : reinterpret_cast<uint8_t*>(&code[0]), static_cast<uint32_t>(code.size()));
            if (m_database.status() == ACCOUNT_OK)
            {
                output.setKeyValue(ACCOUNT_FIELD_VERIFICATION, Variant(proof, Variant::STRING, true));
                output.setKeyValue(ACCOUNT_FIELD_VERIFICATION_EXPIRES, Variant(static_cast<uint64_t>(utc + 300)));
            }
            NetInterface::wipe(proof.empty() ? nullptr : reinterpret_cast<uint8_t*>(&proof[0]), static_cast<uint32_t>(proof.size()));
        }
        else
        {
            std::string proof;
            std::string password;
            if (!ReadAccountString(request, ACCOUNT_FIELD_VERIFICATION, proof, 64) ||
                !ReadAccountString(request, ACCOUNT_FIELD_NEW_PASSWORD, password, 128)) return ACCOUNT_INVALID;
            const std::string user = m_database.resetPassword(proof, password, origin, product, utc);
            if (m_database.status() == ACCOUNT_OK && !user.empty() && user.size() <= 34)
            {
                m_effect.revokeOnly = 1;
                std::memcpy(m_effect.user, user.data(), user.size());
            }
            NetInterface::wipe(password.empty() ? nullptr : reinterpret_cast<uint8_t*>(&password[0]), static_cast<uint32_t>(password.size()));
            NetInterface::wipe(proof.empty() ? nullptr : reinterpret_cast<uint8_t*>(&proof[0]), static_cast<uint32_t>(proof.size()));
        }
        return m_database.status();
    }
    if (operation == ACCOUNT_QUERY_CHANNELS)
    {
        output.setKeyValue(ACCOUNT_FIELD_SMS_ENABLED, Variant(static_cast<int32_t>(m_providers.sendSms ? 1 : 0)));
        output.setKeyValue(ACCOUNT_FIELD_WECHAT_ENABLED, Variant(static_cast<int32_t>(m_providers.verifyExternal && m_providers.wechatEnabled ? 1 : 0)));
        output.setKeyValue(ACCOUNT_FIELD_QQ_ENABLED, Variant(static_cast<int32_t>(m_providers.verifyExternal && m_providers.qqEnabled ? 1 : 0)));
        output.setKeyValue(ACCOUNT_FIELD_MATH_ENABLED, Variant(static_cast<int32_t>(m_database.mathEnabled(static_cast<uint32_t>(product)) ? 1 : 0)));
        return ACCOUNT_OK;
    }
    if (operation >= ACCOUNT_SEND_SMS && operation <= ACCOUNT_LOGIN_QQ)
    {
        const bool external = operation == ACCOUNT_LOGIN_WECHAT || operation == ACCOUNT_LOGIN_QQ;
        if ((external &&
             (!m_providers.verifyExternal || (operation == ACCOUNT_LOGIN_WECHAT ? !m_providers.wechatEnabled : !m_providers.qqEnabled))) ||
            (!external && !m_providers.sendSms))
        {
            return ACCOUNT_CHANNEL_DISABLED;
        }
        if (!acceptAuthentication(origin.m_endpoint))
        {
            return ACCOUNT_BUSY;
        }
        AccountIdentity value;
        if (external)
        {
            std::string authorization;
            if (!ReadAccountString(request, ACCOUNT_FIELD_AUTHORIZATION, authorization, 2048) || authorization.empty())
            {
                return ACCOUNT_INVALID;
            }
            AccountProviderIdentity verified = {};
            int32_t result = ACCOUNT_UNAVAILABLE;
            {
                AccountProviderPermit permit(m_authentication->m_providerActive);
                if (!permit.acquired())
                {
                    NetInterface::wipe(reinterpret_cast<uint8_t*>(&authorization[0]), static_cast<uint32_t>(authorization.size()));
                    return ACCOUNT_BUSY;
                }
                result = m_providers.verifyExternal(m_providers.context, operation == ACCOUNT_LOGIN_WECHAT ? 1 : 2,
                    origin.m_platform, authorization.c_str(), &verified);
            }
            NetInterface::wipe(reinterpret_cast<uint8_t*>(&authorization[0]), static_cast<uint32_t>(authorization.size()));
            if (result != ACCOUNT_OK)
            {
                return result >= ACCOUNT_INVALID && result <= ACCOUNT_CANCELLED ? result : ACCOUNT_UNAVAILABLE;
            }
            value = m_database.loginExternal(verified, origin, product, utc);
        }
        else
        {
            std::string token;
            ReadAccountString(request, ACCOUNT_FIELD_TOKEN, token, 64, true);
            if (operation == ACCOUNT_SEND_SMS)
            {
                std::string phone;
                int32_t purpose = 0;
                if (!ReadAccountString(request, ACCOUNT_FIELD_PHONE, phone, 16) || !ReadAccountInt(request, ACCOUNT_FIELD_PURPOSE, purpose))
                {
                    return ACCOUNT_INVALID;
                }
                AccountProviderPermit permit(m_authentication->m_providerActive);
                if (!permit.acquired())
                {
                    NetInterface::wipe(token.empty() ? nullptr : reinterpret_cast<uint8_t*>(&token[0]), static_cast<uint32_t>(token.size()));
                    return ACCOUNT_BUSY;
                }
                const std::string challenge = m_database.sendSms(phone, purpose, token, origin, product, utc, m_providers);
                if (!challenge.empty())
                {
                    output.setKeyValue(ACCOUNT_FIELD_CHALLENGE, Variant(challenge, Variant::STRING, true));
                    output.setKeyValue(ACCOUNT_FIELD_QUESTION_EXPIRES, Variant(static_cast<uint64_t>(utc + 300)));
                }
                return m_database.status();
            }
            std::string challenge;
            std::string code;
            if (!ReadAccountString(request, ACCOUNT_FIELD_CHALLENGE, challenge, 32) || !ReadAccountString(request, ACCOUNT_FIELD_CODE, code, 6))
            {
                return ACCOUNT_INVALID;
            }
            value = m_database.verifySms(challenge, code, token, operation == ACCOUNT_BIND_PHONE, origin, product, utc);
            NetInterface::wipe(code.empty() ? nullptr : reinterpret_cast<uint8_t*>(&code[0]), static_cast<uint32_t>(code.size()));
        }
        identityEffect(value);
        return WriteAccountIdentity(output, value);
    }
    if (operation == ACCOUNT_REGISTER_PASSWORD || operation == ACCOUNT_LOGIN_PASSWORD)
    {
        std::string login;
        std::string password;
        if (!ReadAccountString(request, ACCOUNT_FIELD_LOGIN, login, 64, operation == ACCOUNT_REGISTER_PASSWORD) ||
            !ReadAccountString(request, ACCOUNT_FIELD_PASSWORD, password, 1024))
        {
            return ACCOUNT_INVALID;
        }
        if (!acceptAuthentication(origin.m_endpoint))
        {
            return ACCOUNT_BUSY;
        }
        const AccountIdentity value = operation == ACCOUNT_REGISTER_PASSWORD
                                          ? m_database.registerPassword(login, password, origin, product, utc)
                                          : m_database.loginPassword(login, password, origin, product, utc);
        NetInterface::wipe(password.empty() ? nullptr : reinterpret_cast<uint8_t*>(&password[0]), static_cast<uint32_t>(password.size()));
        identityEffect(value);
        return WriteAccountIdentity(output, value);
    }
    std::string token;
    if (!ReadAccountString(request, ACCOUNT_FIELD_TOKEN, token, 64) || token.size() != 64)
    {
        return ACCOUNT_UNAUTHORIZED;
    }
    if (operation == ACCOUNT_QUERY_STATE || operation == ACCOUNT_REQUIRE_VIP)
    {
        const AccountIdentity value = m_database.state(token, origin, product, utc, operation == ACCOUNT_REQUIRE_VIP);
        identityEffect(value);
        return WriteAccountIdentity(output, value);
    }
    if (operation == ACCOUNT_REFRESH_SESSION)
    {
        const AccountIdentity value = m_database.refresh(token, origin, product, utc);
        identityEffect(value);
        return WriteAccountIdentity(output, value);
    }
    if (operation == ACCOUNT_LOGOUT)
    {
        const AccountIdentity revoked = m_database.logout(token, origin, product, utc);
        identityEffect(revoked);
        m_effect.revokeOnly = 1;
        return m_database.status();
    }
    if (operation == ACCOUNT_CREATE_MATH_ORDER)
    {
        std::string key;
        if (!ReadAccountString(request, ACCOUNT_FIELD_IDEMPOTENCY_KEY, key, 32))
        {
            return ACCOUNT_INVALID;
        }
        return WriteAccountOrder(output, m_database.createMathOrder(token, origin, product, key, utc));
    }
    std::string order;
    if (!ReadAccountString(request, ACCOUNT_FIELD_ORDER_ID, order, 32))
    {
        return ACCOUNT_INVALID;
    }
    if (operation == ACCOUNT_QUERY_ORDER)
    {
        return WriteAccountOrder(output, m_database.queryOrder(token, origin, product, order, utc));
    }
    if (operation == ACCOUNT_REFRESH_QUESTION)
    {
        return WriteAccountOrder(output, m_database.refreshQuestion(token, origin, product, order, utc));
    }
    if (operation == ACCOUNT_CANCEL_ORDER)
    {
        return WriteAccountOrder(output, m_database.cancelOrder(token, origin, product, order, utc));
    }
    if (operation == ACCOUNT_ANSWER_QUESTION)
    {
        std::string question;
        int32_t answer = 0;
        if (!ReadAccountString(request, ACCOUNT_FIELD_QUESTION_ID, question, 32) || !ReadAccountInt(request, ACCOUNT_FIELD_ANSWER, answer))
        {
            return ACCOUNT_INVALID;
        }
        return WriteAccountOrder(output, m_database.answerQuestion(token, origin, product, order, question, answer, utc));
    }
    return ACCOUNT_INVALID;
}