#include "AccountClientState.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <cstring>

/** 校验摘要/随机身份的精确文本
@param [in] text 小写十六进制
@param [in] size 长度
@return 是否有效
*/
static bool IsAccountHex(const std::string& text, uint32_t size)
{
    return text.size() == size && text.find_first_not_of("0123456789abcdef") == std::string::npos;
}

/** 是否使用独立认证材料建立会话，不依赖当前旧会话令牌
@param [in] operation 账号命令
@return 新登录或注册
*/
static bool StartsAccountSession(uint32_t operation)
{
    return operation == ACCOUNT_REGISTER_PASSWORD || operation == ACCOUNT_LOGIN_PASSWORD || operation == ACCOUNT_LOGIN_SMS ||
           operation == ACCOUNT_LOGIN_WECHAT || operation == ACCOUNT_LOGIN_QQ;
}

/** 会话改变命令不能并行提交，避免晚响应覆盖新登录
@param [in] operation 命令
@return 是否改变会话
*/
static bool ChangesAccountSession(uint32_t operation)
{
    return StartsAccountSession(operation) || operation == ACCOUNT_REFRESH_SESSION ||
           operation == ACCOUNT_LOGOUT || operation == ACCOUNT_VERIFY_PASSWORD_SMS || operation == ACCOUNT_RESET_PASSWORD;
}

/** 旧会话失效后只保留使用独立认证材料的新登录，旧会话请求不能恢复身份
@param [in,out] pending 等待中的请求
@param [in] revision 清除旧身份后的状态版本
*/
static void PreserveNewAccountLogins(std::map<uint64_t, AccountClientPending>& pending, uint64_t revision)
{
    for (auto request = pending.begin(); request != pending.end();)
    {
        if (StartsAccountSession(request->second.m_operation))
        {
            request->second.m_revision = revision;
            ++request;
        }
        else
        {
            request = pending.erase(request);
        }
    }
}

AccountClientPending::AccountClientPending(uint32_t operation, uint64_t revision) :
m_operation(operation),
m_revision(revision)
{
}

AccountClientState::AccountClientState(uint32_t product) :
m_sender(),
m_submitting(false),
m_product(product),
m_generation(0),
m_highestGeneration(0),
m_lastId(0),
m_revision(0),
m_identityValid(false),
m_passwordChangeRequired(false),
m_verificationExpires(0),
m_serverUtc(0),
m_sessionExpires(0),
m_vipUntil(0),
m_vipLevel(0)
{
}

AccountClientState::~AccountClientState()
{
    invalidate(true);
}

int32_t AccountClientState::bindSender(const AccountSenderCallbacks* callbacks)
{
    if (m_submitting || !m_pending.empty()) { return NI_INVALID_STATE; }
    if (callbacks != nullptr && (callbacks->structSize != sizeof(AccountSenderCallbacks) || callbacks->version != 1 ||
        callbacks->begin == nullptr || callbacks->post == nullptr || callbacks->cancel == nullptr))
    { return NI_INVALID_ARGUMENT; }
    m_sender = callbacks == nullptr ? AccountSenderCallbacks() : *callbacks;
    return NI_OK;
}

int32_t AccountClientState::request(uint32_t operation, const uint8_t* parameters, uint32_t size,
    uint32_t timeoutMs, uint64_t* requestId)
{
    if (m_generation == 0 || m_submitting || m_sender.begin == nullptr)
    {
        return NI_INVALID_STATE;
    }
    const AccountSenderCallbacks sender = m_sender;
    const uint64_t generation = m_generation;
    const uint64_t revision = m_revision;
    uint8_t body[8192] = {};
    uint64_t id = 0;
    int32_t status = NI_INVALID_STATE;
    bool posting = false;
    bool uncertain = false;
    m_submitting = true;
    try
    {
        status = sender.begin(sender.context, m_product, operation, timeoutMs, &id);
        if (status == NI_OK && id != 0)
        {
            *requestId = id;
        }
        if (status == NI_OK && (generation != m_generation || revision != m_revision))
        {
            status = NI_INVALID_STATE;
        }
        if (status == NI_OK && id == 0)
        {
            status = NI_PROTOCOL_ERROR;
        }
        if (status == NI_OK)
        {
            if (sender.prepared != nullptr)
            {
                status = sender.prepared(sender.preparedContext, id, operation);
            }
            uint32_t encoded = 0;
            if (status == NI_OK && (generation != m_generation || revision != m_revision))
            {
                status = NI_INVALID_STATE;
            }
            if (status == NI_OK)
            {
                status = build(operation, id, parameters, size, body, sizeof(body), &encoded);
            }
            if (status == NI_OK)
            {
                posting = true;
                status = sender.post(sender.context, id, body, encoded);
            }
        }
    }
    catch (...)
    {
        // 正常非OK表示post未接纳；回调抛出则无法证明提交前后的位置。
        uncertain = posting;
        status = NI_NO_MEMORY;
    }
    if (status != NI_OK && id != 0 && generation == m_generation)
    {
        // 仅清理这次预留，不自动重放写入；不影响该NetSender的其他业务请求。
        if (uncertain)
        {
            cancel(id);
        }
        else
        {
            // 本地失败或post明确未接纳，不能因此撤回既有登录。
            m_pending.erase(id);
        }
        try
        {
            sender.cancel(sender.context, id);
        }
        catch (...)
        {
            /* C回调不得抛出；仍以本次提交失败回报。 */
        }
    }
    NetInterface::wipe(body, sizeof(body));
    m_submitting = false;
    return status;
}

void AccountClientState::clearVerification()
{
    NetInterface::wipe(m_passwordVerification.empty() ? nullptr : reinterpret_cast<uint8_t*>(&m_passwordVerification[0]),
                     static_cast<uint32_t>(m_passwordVerification.size()));
    m_passwordVerification.clear();
    m_verificationExpires = 0;
}

void AccountClientState::invalidate(bool clearToken)
{
    clearVerification();
    m_identityValid = false;
    m_vipUntil = 0;
    m_vipLevel = 0;
    if (clearToken)
    {
        m_response.clear();
        NetInterface::wipe(m_token.empty() ? nullptr : reinterpret_cast<uint8_t*>(&m_token[0]), static_cast<uint32_t>(m_token.size()));
        m_token.clear();
        m_user.clear();
        m_login.clear();
        m_phone.clear();
        m_passwordChangeRequired = false;
        m_sessionGeneration.clear();
        m_sessionExpires = 0;
    }
}

void AccountClientState::invalidateProof()
{
    invalidate(false);
    ++m_revision;
    // 独立材料建立的新登录不依赖旧令牌；其他在途结果仍须结算但不能恢复旧证明。
    for (auto& request : m_pending)
    {
        if (StartsAccountSession(request.second.m_operation))
        {
            request.second.m_revision = m_revision;
        }
    }
}

int32_t AccountClientState::setConnection(uint64_t generation)
{
    if (generation == m_generation)
    {
        return ACCOUNT_OK;
    }
    if (generation != 0 && generation <= m_highestGeneration)
    {
        return ACCOUNT_INVALID;
    }
    m_generation = generation;
    if (generation != 0)
    {
        m_highestGeneration = generation;
    }
    m_pending.clear();
    m_response.clear();
    m_lastId = 0;
    ++m_revision;
    invalidate(false);
    return ACCOUNT_OK;
}

int32_t AccountClientState::build(uint32_t operation, uint64_t requestId, const uint8_t* parameters, uint32_t size, uint8_t* output,
                                  uint32_t capacity, uint32_t* required)
{
    *required = 0;
    if (m_generation == 0)
    {
        return NI_INVALID_STATE;
    }
    if (operation < ACCOUNT_REGISTER_PASSWORD || (operation > ACCOUNT_RESET_PASSWORD || operation == ACCOUNT_EVENT_SESSION_REPLACED) || requestId == 0 || requestId <= m_lastId)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (m_pending.size() >= 16)
    {
        return NI_LIMIT_EXCEEDED;
    }
    if (ChangesAccountSession(operation))
    {
        for (const auto& pending : m_pending)
        {
            if (ChangesAccountSession(pending.second.m_operation))
            {
                return NI_LIMIT_EXCEEDED;
            }
        }
    }
    AccountWire message;
    if (!message.parse(parameters, size))
    {
        return NI_PROTOCOL_ERROR;
    }
    if (operation == ACCOUNT_RESET_PASSWORD && m_passwordVerification.empty()) return NI_INVALID_STATE;
    message.writeString(ACCOUNT_FIELD_VERIFICATION, operation == ACCOUNT_RESET_PASSWORD ? m_passwordVerification : "");
    message.writeInt(ACCOUNT_FIELD_PRODUCT, static_cast<int32_t>(m_product));
    message.writeString(ACCOUNT_FIELD_TOKEN, m_token);
    std::vector<uint8_t> bytes;
    if (!message.encode(bytes))
    {
        return NI_PROTOCOL_ERROR;
    }
    *required = static_cast<uint32_t>(bytes.size());
    if (capacity < bytes.size())
    {
        NetInterface::wipe(bytes.empty() ? nullptr : bytes.data(), static_cast<uint32_t>(bytes.size()));
        return NI_BUFFER_TOO_SMALL;
    }
    if (operation == ACCOUNT_VERIFY_PASSWORD_SMS) clearVerification();
    try
    {
        m_pending.emplace(requestId, AccountClientPending(operation, m_revision));
    }
    catch (...)
    {
        NetInterface::wipe(bytes.empty() ? nullptr : bytes.data(), static_cast<uint32_t>(bytes.size()));
        throw;
    }
    m_lastId = requestId;
    if (!bytes.empty())
    {
        std::memcpy(output, bytes.data(), bytes.size());
    }
    NetInterface::wipe(bytes.empty() ? nullptr : bytes.data(), static_cast<uint32_t>(bytes.size()));
    return NI_OK;
}

bool AccountClientState::updateIdentity(AccountWire& message, bool newToken)
{
    std::string token;
    std::string user;
    std::string login;
    std::string phone;
    std::string generation;
    int64_t utc = 0;
    int64_t expires = 0;
    int64_t vip = 0;
    int32_t level = 0;
    int32_t changeRequired = 0;
    // 旧服务端没有提示字段，兼容读取；权限始终由服务端判定。
    message.readInt(ACCOUNT_FIELD_PASSWORD_CHANGE_REQUIRED, changeRequired);
    if (changeRequired != 0 && changeRequired != 1) return false;
    if (!message.readString(ACCOUNT_FIELD_USER_ID, user, 128) || user.empty() || !message.readString(ACCOUNT_FIELD_LOGIN, login, 64) ||
        login.empty() || !message.readString(ACCOUNT_FIELD_PHONE, phone, 32) ||
        !message.readString(ACCOUNT_FIELD_GENERATION, generation, 32) || !IsAccountHex(generation, 32) ||
        !message.readTime(ACCOUNT_FIELD_SERVER_UTC, utc) || utc <= 0 || !message.readTime(ACCOUNT_FIELD_SESSION_EXPIRES, expires) ||
        expires <= utc || !message.readTime(ACCOUNT_FIELD_VIP_UNTIL, vip) || !message.readInt(ACCOUNT_FIELD_VIP_LEVEL, level) ||
        level < 0 || level > 100 || (newToken && (!message.readString(ACCOUNT_FIELD_TOKEN, token, 64) || !IsAccountHex(token, 64))))
    {
        return false;
    }
    if (!newToken && (m_token.empty() || (!m_user.empty() && m_user != user) ||
        (!m_sessionGeneration.empty() && m_sessionGeneration != generation)))
    {
        return false;
    }
    if (newToken)
    {
        NetInterface::wipe(m_token.empty() ? nullptr : reinterpret_cast<uint8_t*>(&m_token[0]), static_cast<uint32_t>(m_token.size()));
        m_token.swap(token);
        NetInterface::wipe(token.empty() ? nullptr : reinterpret_cast<uint8_t*>(&token[0]), static_cast<uint32_t>(token.size()));
    }
    m_user.swap(user);
    m_login.swap(login);
    m_phone.swap(phone);
    m_sessionGeneration.swap(generation);
    m_serverUtc = utc;
    m_sessionExpires = expires;
    m_vipUntil = vip;
    m_vipLevel = level;
    m_identityValid = true;
    m_passwordChangeRequired = changeRequired != 0;
    return true;
}

int32_t AccountClientState::apply(uint64_t generation, uint64_t requestId, uint32_t operation, bool transportOk, const uint8_t* data,
                                  uint32_t size)
{
    const auto pending = m_pending.find(requestId);
    if (generation == 0 || generation != m_generation || pending == m_pending.end() || pending->second.m_operation != operation)
    {
        return ACCOUNT_INVALID;
    }
    const uint64_t revision = pending->second.m_revision;
    m_pending.erase(pending);
    if (revision != m_revision)
    {
        return ACCOUNT_CANCELLED;
    }
    m_response.clear();
    if (!transportOk)
    {
        // 单次传输失败不是身份撤销；会话变更结果不明时必须重新核验。
        if (ChangesAccountSession(operation))
        {
            invalidateProof();
        }
        return ACCOUNT_UNAVAILABLE;
    }
    AccountWire message;
    if (!message.parse(data, size))
    {
        invalidateProof();
        return ACCOUNT_INVALID;
    }
    int32_t product = 0;
    if (!message.readInt(ACCOUNT_FIELD_PRODUCT, product) || static_cast<uint32_t>(product) != m_product)
    {
        if (ChangesAccountSession(operation))
        {
            invalidateProof();
        }
        return ACCOUNT_INVALID;
    }
    int32_t result = ACCOUNT_INVALID;
    if (!message.readResult(result))
    {
        invalidateProof();
        return ACCOUNT_INVALID;
    }
    AccountWire safeResponse;
    if (!safeResponse.parse(data, size))
    {
        // 二次解析也可能因资源不足失败，不能保留结果不明的会话证明。
        invalidateProof();
        return ACCOUNT_INVALID;
    }
    safeResponse.writeString(ACCOUNT_FIELD_TOKEN, "");
    safeResponse.writeString(ACCOUNT_FIELD_VERIFICATION, "");
    safeResponse.writeString(ACCOUNT_FIELD_PASSWORD, "");
    safeResponse.writeString(ACCOUNT_FIELD_NEW_PASSWORD, "");
    safeResponse.writeString(ACCOUNT_FIELD_CODE, "");
    if (!safeResponse.encode(m_response))
    {
        m_response.clear();
        invalidateProof();
        return ACCOUNT_INVALID;
    }
    if (result != ACCOUNT_OK)
    {
        if (operation == ACCOUNT_VERIFY_PASSWORD_SMS || operation == ACCOUNT_RESET_PASSWORD) clearVerification();
        if (result == ACCOUNT_UNAUTHORIZED &&
            (!ChangesAccountSession(operation) || operation == ACCOUNT_REFRESH_SESSION || operation == ACCOUNT_LOGOUT))
        {
            invalidate(true);
            ++m_revision;
            PreserveNewAccountLogins(m_pending, m_revision);
        }
        if (result == ACCOUNT_VIP_REQUIRED)
        {
            // 权益拒绝只清显示权益，不把仍有效的登录误判为断线。
            m_vipUntil = 0;
            m_vipLevel = 0;
        }
        if (result == ACCOUNT_CLOCK_ERROR || (ChangesAccountSession(operation) &&
            (result == ACCOUNT_STORAGE_FAILED || result == ACCOUNT_UNAVAILABLE)))
        {
            invalidateProof();
        }
        return result;
    }
    if (operation == ACCOUNT_VERIFY_PASSWORD_SMS)
    {
        std::string proof;
        int64_t expires = 0;
        int64_t utc = 0;
        if (!message.readString(ACCOUNT_FIELD_VERIFICATION, proof, 64) || !IsAccountHex(proof, 64) ||
            !message.readTime(ACCOUNT_FIELD_VERIFICATION_EXPIRES, expires) || !message.readTime(ACCOUNT_FIELD_SERVER_UTC, utc) ||
            utc <= 0 || expires <= utc || expires - utc > 300)
        {
            NetInterface::wipe(proof.empty() ? nullptr : reinterpret_cast<uint8_t*>(&proof[0]), static_cast<uint32_t>(proof.size()));
            m_response.clear();
            clearVerification();
            return ACCOUNT_INVALID;
        }
        clearVerification();
        m_passwordVerification.swap(proof);
        m_verificationExpires = expires;
        ++m_revision;
    }
    else if (operation == ACCOUNT_LOGOUT || operation == ACCOUNT_RESET_PASSWORD)
    {
        invalidate(true);
        ++m_revision;
    }
    else if (ChangesAccountSession(operation) || operation == ACCOUNT_QUERY_STATE || operation == ACCOUNT_REQUIRE_VIP ||
             operation == ACCOUNT_BIND_PHONE)
    {
        if (!updateIdentity(message, ChangesAccountSession(operation)))
        {
            m_response.clear();
            invalidateProof();
            return ACCOUNT_INVALID;
        }
        if (ChangesAccountSession(operation) || operation == ACCOUNT_BIND_PHONE)
        {
            clearVerification();
            ++m_revision;
        }
    }
    return ACCOUNT_OK;
}

int32_t AccountClientState::cancel(uint64_t requestId)
{
    const auto pending = m_pending.find(requestId);
    if (pending == m_pending.end())
    {
        return ACCOUNT_NOT_FOUND;
    }
    const uint32_t operation = pending->second.m_operation;
    const bool current = pending->second.m_revision == m_revision;
    m_pending.erase(pending);
    if (current && operation == ACCOUNT_VERIFY_PASSWORD_SMS)
    {
        clearVerification();
    }
    else if (current && ChangesAccountSession(operation))
    {
        // 取消本地等待不能证明服务端未提交刷新/退出/改密。
        invalidateProof();
    }
    return ACCOUNT_OK;
}

int32_t AccountClientState::copyState(uint8_t* output, uint32_t capacity, uint32_t* required)
{
    AccountWire message;
    message.writeResult(ACCOUNT_OK);
    message.writeInt(ACCOUNT_FIELD_PRODUCT, static_cast<int32_t>(m_product));
    message.writeInt(ACCOUNT_FIELD_CONNECTED, m_generation != 0 ? 1 : 0);
    message.writeString(ACCOUNT_FIELD_USER_ID, m_user);
    message.writeString(ACCOUNT_FIELD_LOGIN, m_login);
    message.writeString(ACCOUNT_FIELD_PHONE, m_phone);
    message.writeInt(ACCOUNT_FIELD_AUTHENTICATED, m_identityValid ? 1 : 0);
    message.writeInt(ACCOUNT_FIELD_PHONE_BOUND, m_phone.empty() ? 0 : 1);
    message.writeString(ACCOUNT_FIELD_PHONE_DISPLAY, m_phone.empty() ? "\xe6\x9c\xaa\xe7\xbb\x91\xe5\xae\x9a" : m_phone);
    message.writeInt(ACCOUNT_FIELD_BIND_PHONE_REQUIRED, m_identityValid && m_phone.empty() ? 1 : 0);
    message.writeInt(ACCOUNT_FIELD_PASSWORD_CHANGE_REQUIRED, m_identityValid && m_passwordChangeRequired ? 1 : 0);
    message.writeInt(ACCOUNT_FIELD_PASSWORD_VERIFIED, m_passwordVerification.empty() ? 0 : 1);
    message.writeTime(ACCOUNT_FIELD_VERIFICATION_EXPIRES, m_verificationExpires);
    message.writeTime(ACCOUNT_FIELD_SERVER_UTC, m_serverUtc);
    message.writeTime(ACCOUNT_FIELD_SESSION_EXPIRES, m_sessionExpires);
    message.writeTime(ACCOUNT_FIELD_VIP_UNTIL, m_identityValid ? m_vipUntil : 0);
    message.writeInt(ACCOUNT_FIELD_VIP_LEVEL, m_identityValid ? m_vipLevel : 0);
    std::vector<uint8_t> bytes;
    if (!message.encode(bytes))
    {
        return NI_PROTOCOL_ERROR;
    }
    *required = static_cast<uint32_t>(bytes.size());
    if (capacity < bytes.size())
    {
        return NI_BUFFER_TOO_SMALL;
    }
    if (!bytes.empty())
    {
        std::memcpy(output, bytes.data(), bytes.size());
    }
    return NI_OK;
}

int32_t AccountClientState::authorization(const uint8_t* parameters, uint32_t size, uint8_t* output, uint32_t capacity, uint32_t* required)
{
    *required = 0;
    if (m_generation == 0 || !m_identityValid || m_token.empty())
    {
        return NI_INVALID_STATE;
    }
    AccountWire message;
    if (!message.parse(parameters, size))
    {
        return NI_PROTOCOL_ERROR;
    }
    message.writeString(ACCOUNT_FIELD_TOKEN, m_token);
    message.writeInt(ACCOUNT_FIELD_PRODUCT, static_cast<int32_t>(m_product));
    message.writeString(ACCOUNT_FIELD_GENERATION, m_sessionGeneration);
    std::vector<uint8_t> bytes;
    if (!message.encode(bytes))
    {
        return NI_PROTOCOL_ERROR;
    }
    *required = static_cast<uint32_t>(bytes.size());
    const int32_t result = capacity < bytes.size() ? NI_BUFFER_TOO_SMALL : NI_OK;
    if (result == NI_OK && !bytes.empty())
    {
        std::memcpy(output, bytes.data(), bytes.size());
    }
    NetInterface::wipe(bytes.empty() ? nullptr : bytes.data(), static_cast<uint32_t>(bytes.size()));
    return result;
}

int32_t AccountClientState::copyResponse(uint8_t* output, uint32_t capacity, uint32_t* required) const
{
    *required = static_cast<uint32_t>(m_response.size());
    if (m_response.empty())
    {
        return NI_NOT_FOUND;
    }
    if (capacity < m_response.size())
    {
        return NI_BUFFER_TOO_SMALL;
    }
    std::memcpy(output, m_response.data(), m_response.size());
    return NI_OK;
}

int32_t AccountClientState::event(uint64_t generation, const uint8_t* bytes, uint32_t size)
{
    if (generation == 0 || generation != m_generation)
    {
        return ACCOUNT_INVALID;
    }
    AccountWire message;
    int32_t product = 0;
    std::string user;
    std::string previous;
    if (!message.parse(bytes, size) || !message.readInt(ACCOUNT_FIELD_PRODUCT, product) || static_cast<uint32_t>(product) != m_product ||
        message.result() != ACCOUNT_UNAUTHORIZED || !message.readString(ACCOUNT_FIELD_USER_ID, user, 128) ||
        !message.readString(ACCOUNT_FIELD_GENERATION, previous, 32) || !IsAccountHex(previous, 32))
    {
        return ACCOUNT_INVALID;
    }
    if (m_user != user || m_sessionGeneration != previous)
    {
        return ACCOUNT_NOT_FOUND;
    }
    invalidate(true);
    ++m_revision;
    PreserveNewAccountLogins(m_pending, m_revision);
    return ACCOUNT_OK;
}