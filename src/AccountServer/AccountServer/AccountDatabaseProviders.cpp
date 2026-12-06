#include "AccountDatabase.h"
#include "AccountCrypto.h"
#include <cstring>
#include <sstream>
#include <iomanip>
#include <algorithm>

/** 只接收国际规范号码，由展示端负责输入格式化
@param [in] phone 号码
@return 是否E164
*/
static bool IsAccountPhone(const std::string& phone)
{
    return phone.size() >= 9 && phone.size() <= 16 && phone[0] == '+' && phone[1] >= '1' && phone[1] <= '9' &&
           phone.find_first_not_of("0123456789", 1) == std::string::npos;
}

/** 有界可信提供商字段，验证终止零及拒绝控制字符
@param [in] value 固定129字节
@param [in] optional 是否可空
@return 是否合法
*/
static bool IsAccountProviderField(const char* value, bool optional = false)
{
    const char* end = static_cast<const char*>(std::memchr(value, 0, 129));
    if (!end || (!optional && end == value))
    {
        return false;
    }
    for (const char* cursor = value; cursor != end; ++cursor)
    {
        if (static_cast<uint8_t>(*cursor) < 32 || static_cast<uint8_t>(*cursor) == 127)
        {
            return false;
        }
    }
    return true;
}

void AccountDatabase::checkCancellation()
{
    if (m_database.m_cancellation && m_database.m_cancellation(m_database.m_cancellationContext) != 0)
    {
        m_database.fail(ACCOUNT_CANCELLED);
    }
}

AccountAutomaticUser AccountDatabase::prepareAutomaticUser()
{
    AccountAutomaticUser candidate;
    checkCancellation();
    if (!m_database.good())
    {
        return candidate;
    }
    candidate.m_userId = "u_" + AccountCrypto::randomHex(16);
    candidate.m_login = "a" + AccountCrypto::randomHex(8);
    candidate.m_salt = AccountCrypto::randomHex(16);
    // 随机初始密码从不返回客户端，摘要计算期间不持有数据库事务锁。
    std::string password = AccountCrypto::randomHex(32);
    if (password.size() == 64 && candidate.m_salt.size() == 32)
    {
        candidate.m_hash = AccountCrypto::password(password, candidate.m_salt);
    }
    NetInterface::wipe(password.empty() ? nullptr : reinterpret_cast<uint8_t*>(&password[0]), static_cast<uint32_t>(password.size()));
    checkCancellation();
    if (candidate.m_userId.size() != 34 || candidate.m_login.size() != 17 || candidate.m_salt.size() != 32 || candidate.m_hash.size() != 64)
    {
        m_database.fail(ACCOUNT_UNAVAILABLE);
    }
    return candidate;
}

std::string AccountDatabase::createAutomaticUser(const AccountAutomaticUser& candidate, const std::string& phone, int64_t utc)
{
    // 预读后身份被并发删除的极少数情况要求重试，不在持锁时临时计算摘要。
    if (candidate.m_hash.empty())
    {
        m_database.fail(ACCOUNT_BUSY);
        return std::string();
    }
    AccountSql insert(m_database, "INSERT INTO account_users(user_id,login,phone,password_salt,password_hash,iterations,created_utc,password_change_required) "
                                  "VALUES(?,?,NULLIF(?,''),?,?,100000,?,1)");
    insert.text(1, candidate.m_userId);
    insert.text(2, candidate.m_login);
    insert.text(3, phone);
    insert.text(4, candidate.m_salt);
    insert.text(5, candidate.m_hash);
    insert.integer(6, utc);
    insert.execute();
    return m_database.good() ? candidate.m_userId : std::string();
}

std::string AccountDatabase::sendSms(const std::string& phone, uint32_t purpose, const std::string& token, const NetInterfaceOrigin& origin,
                                     uint32_t product, int64_t utc, const AccountProviderOptions& provider, AccountProviderPermit* permit)
{
    beginOperation();
    if (!m_database.good())
    {
        return std::string();
    }
    checkProduct(product);
    const int32_t deviceSlot = slot(origin);
    if (!IsAccountPhone(phone) || (purpose != ACCOUNT_SMS_LOGIN && purpose != ACCOUNT_SMS_BIND_PHONE && purpose != ACCOUNT_SMS_RESET_PASSWORD))
    {
        m_database.fail(ACCOUNT_INVALID);
        return std::string();
    }
    if (!provider.sendSms)
    {
        m_database.fail(ACCOUNT_CHANNEL_DISABLED);
        return std::string();
    }
    const std::string challenge = AccountCrypto::randomHex(16);
    uint64_t number = UINT64_MAX;
    for (uint32_t attempt = 0; attempt < 8 && number >= UINT64_MAX - UINT64_MAX % 1000000; ++attempt)
    {
        const std::string random = AccountCrypto::randomHex(8);
        if (!AccountCrypto::isHex(random, 16))
        {
            m_database.fail(ACCOUNT_UNAVAILABLE);
            return std::string();
        }
        number = 0;
        for (char value : random)
        {
            number = (number << 4) | (value <= '9' ? value - '0' : value - 'a' + 10);
        }
    }
    if (challenge.size() != 32 || number >= UINT64_MAX - UINT64_MAX % 1000000)
    {
        m_database.fail(ACCOUNT_UNAVAILABLE);
        return std::string();
    }
    std::ostringstream value;
    value << std::setw(6) << std::setfill('0') << number % 1000000;
    std::string code = value.str();
    const std::string digest = AccountCrypto::digest(challenge + code);
    if (digest.size() != 64)
    {
        m_database.fail(ACCOUNT_UNAVAILABLE);
    }
    checkCancellation();
    {
        AccountTransaction transaction(m_database);
        checkClock(utc);
        AccountIdentity current;
        if (purpose == 2)
        {
            current = identity(token, origin, product, utc);
        }
        if (purpose == ACCOUNT_SMS_RESET_PASSWORD)
        {
            if (!token.empty())
            {
                current = identity(token, origin, product, utc);
                if (current.m_phone != phone)
                {
                    m_database.fail(ACCOUNT_UNAUTHORIZED);
                }
            }
            else
            {
                AccountSql owner(m_database, "SELECT user_id FROM account_users WHERE phone=? AND enabled=1");
                owner.text(1, phone);
                if (owner.step())
                {
                    current.m_userId = owner.text(0);
                }
                else m_database.fail(ACCOUNT_UNAUTHORIZED);
            }
        }
        AccountSql purge(m_database, "DELETE FROM account_sms WHERE created_utc<?");
        purge.integer(1, utc - 3600);
        purge.execute();
        AccountSql rate(m_database, "SELECT count(*),coalesce(max(created_utc),0) FROM account_sms WHERE phone=?");
        rate.text(1, phone);
        if (rate.step() && (rate.integer(0) >= 5 || (rate.integer(0) != 0 && utc - rate.integer(1) < 60)))
        {
            m_database.fail(ACCOUNT_BUSY);
            NetInterface::wipe(reinterpret_cast<uint8_t*>(&code[0]), static_cast<uint32_t>(code.size()));
            return std::string();
        }
        AccountSql global(m_database, "SELECT count(*) FROM account_sms");
        if (global.step() && global.integer(0) >= 1000)
        {
            m_database.fail(ACCOUNT_BUSY);
            NetInterface::wipe(reinterpret_cast<uint8_t*>(&code[0]), static_cast<uint32_t>(code.size()));
            return std::string();
        }
        if (!m_database.good())
        {
            NetInterface::wipe(reinterpret_cast<uint8_t*>(&code[0]), static_cast<uint32_t>(code.size()));
            return std::string();
        }
        AccountSql insert(m_database,
                          "INSERT INTO account_sms(challenge,phone,purpose,user_id,generation,device,slot,code_hash,created_utc,expires_utc,used) "
                          "VALUES(?,?,?,?,?,?,?,?,?,?,2)");
        insert.text(1, challenge);
        insert.text(2, phone);
        insert.integer(3, purpose);
        insert.text(4, current.m_userId);
        insert.text(5, current.m_generation);
        insert.text(6, device(origin));
        insert.integer(7, deviceSlot);
        insert.text(8, digest);
        insert.integer(9, utc);
        insert.integer(10, utc + 300);
        insert.execute();
        transaction.commit();
    }
    // used=2为不可验证的发送预留。失败/取消/进程退出保留计数，不能回滚已经或可能发出的短信。
    checkCancellation();
    const int32_t sent = m_database.good() ? provider.sendSms(provider.context, phone.c_str(), code.c_str(), 300) : m_database.m_result;
    if (permit != nullptr) permit->release();
    NetInterface::wipe(reinterpret_cast<uint8_t*>(&code[0]), static_cast<uint32_t>(code.size()));
    checkCancellation();
    if (sent != ACCOUNT_OK || !m_database.good())
    {
        m_database.fail(sent >= ACCOUNT_INVALID && sent <= ACCOUNT_CANCELLED ? sent : ACCOUNT_UNAVAILABLE);
        return std::string();
    }
    {
        AccountTransaction transaction(m_database);
        checkClock(utc);
        AccountSql pending(m_database, "SELECT user_id,generation FROM account_sms WHERE challenge=? AND used=2 AND expires_utc>?");
        pending.text(1, challenge);
        pending.integer(2, utc);
        if (!pending.step())
        {
            m_database.fail(ACCOUNT_UNAUTHORIZED);
        }
        const std::string user = pending.text(0);
        const std::string generation = pending.text(1);
        if (purpose == ACCOUNT_SMS_BIND_PHONE || (purpose == ACCOUNT_SMS_RESET_PASSWORD && !token.empty()))
        {
            const AccountIdentity current = identity(token, origin, product, utc);
            if (current.m_userId != user || current.m_generation != generation ||
                (purpose == ACCOUNT_SMS_RESET_PASSWORD && current.m_phone != phone)) m_database.fail(ACCOUNT_UNAUTHORIZED);
        }
        if (purpose == ACCOUNT_SMS_RESET_PASSWORD && token.empty())
        {
            AccountSql owner(m_database, "SELECT user_id FROM account_users WHERE user_id=? AND phone=? AND enabled=1");
            owner.text(1, user);
            owner.text(2, phone);
            if (!owner.step())
            {
                m_database.fail(ACCOUNT_UNAUTHORIZED);
            }
        }
        AccountSql activate(m_database, "UPDATE account_sms SET used=0 WHERE challenge=? AND used=2 AND expires_utc>?");
        activate.text(1, challenge);
        activate.integer(2, utc);
        activate.execute();
        if (m_database.good() && m_database.m_changes != 1)
        {
            m_database.fail(ACCOUNT_UNAUTHORIZED);
        }
        transaction.commit();
    }
    return m_database.good() ? challenge : std::string();
}

AccountIdentity AccountDatabase::verifySms(const std::string& challenge, const std::string& code, const std::string& token, bool bind,
                                           const NetInterfaceOrigin& origin, uint32_t product, int64_t utc)
{
    beginOperation();
    if (!m_database.good())
    {
        return finishIdentity(AccountIdentity());
    }
    checkProduct(product);
    const int32_t deviceSlot = slot(origin);
    if (!AccountCrypto::isHex(challenge, 32) || code.size() != 6 || code.find_first_not_of("0123456789") != std::string::npos)
    {
        m_database.fail(ACCOUNT_INVALID);
        return finishIdentity(AccountIdentity());
    }
    AccountAutomaticUser candidate;
    if (!bind)
    {
        AccountSql prepare(m_database, "SELECT s.phone FROM account_sms s LEFT JOIN account_users u ON u.phone=s.phone "
                                       "WHERE s.challenge=? AND s.purpose=1 AND s.device=? AND s.slot=? AND s.expires_utc>? "
                                       "AND s.attempts<5 AND s.used=0 AND s.code_hash=? AND u.user_id IS NULL");
        prepare.text(1, challenge);
        prepare.text(2, device(origin));
        prepare.integer(3, deviceSlot);
        prepare.integer(4, utc);
        prepare.text(5, AccountCrypto::digest(challenge + code));
        if (prepare.step())
        {
            candidate = prepareAutomaticUser();
        }
    }
    AccountTransaction transaction(m_database);
    checkClock(utc);
    std::string phone;
    std::string user;
    std::string generation;
    std::string stored;
    {
        AccountSql query(m_database, "SELECT phone,user_id,generation,code_hash,purpose,device,slot,expires_utc,attempts,used "
                                     "FROM account_sms WHERE challenge=?");
        query.text(1, challenge);
        if (!query.step() || query.integer(4) != (bind ? 2 : 1) || query.text(5) != device(origin) || query.integer(6) != deviceSlot ||
            query.integer(7) <= utc || query.integer(8) >= 5 || query.integer(9) != 0)
        {
            m_database.fail(ACCOUNT_UNAUTHORIZED);
            return finishIdentity(AccountIdentity());
        }
        phone = query.text(0);
        user = query.text(1);
        generation = query.text(2);
        stored = query.text(3);
    }
    if (!AccountCrypto::equal(stored, AccountCrypto::digest(challenge + code)))
    {
        AccountSql attempt(m_database, "UPDATE account_sms SET attempts=attempts+1 WHERE challenge=?");
        attempt.text(1, challenge);
        attempt.execute();
        transaction.commit();
        m_database.fail(ACCOUNT_UNAUTHORIZED);
        return finishIdentity(AccountIdentity());
    }
    AccountIdentity current;
    if (bind)
    {
        current = identity(token, origin, product, utc);
        if (current.m_userId != user || current.m_generation != generation)
        {
            m_database.fail(ACCOUNT_UNAUTHORIZED);
        }
        AccountSql update(m_database, "UPDATE account_users SET phone=? WHERE user_id=? AND (phone IS NULL OR phone=?)");
        update.text(1, phone);
        update.text(2, user);
        update.text(3, phone);
        update.execute();
        if (m_database.good() && m_database.m_changes != 1)
        {
            m_database.fail(ACCOUNT_CONFLICT);
        }
    }
    else
    {
        AccountSql existing(m_database, "SELECT user_id,enabled FROM account_users WHERE phone=?");
        existing.text(1, phone);
        if (existing.step())
        {
            user = existing.text(0);
            if (existing.integer(1) != 1)
            {
                m_database.fail(ACCOUNT_UNAUTHORIZED);
            }
        }
        if (user.empty() && m_database.good())
        {
            user = createAutomaticUser(candidate, phone, utc);
        }
    }
    AccountSql consumed(m_database, "UPDATE account_sms SET used=1 WHERE challenge=? AND used=0");
    consumed.text(1, challenge);
    consumed.execute();
    AccountIdentity result = bind ? identity(token, origin, product, utc) : issueSession(user, origin, product, utc);
    transaction.commit();
    return finishIdentity(result);
}

AccountIdentity AccountDatabase::loginExternal(const AccountProviderIdentity& external, const NetInterfaceOrigin& origin, uint32_t product,
                                               int64_t utc)
{
    beginOperation();
    if (!m_database.good())
    {
        return finishIdentity(AccountIdentity());
    }
    checkProduct(product);
    slot(origin);
    if (!IsAccountProviderField(external.issuer) || !IsAccountProviderField(external.subject) ||
        !IsAccountProviderField(external.unionIssuer, true) || !IsAccountProviderField(external.unionSubject, true) ||
        ((*external.unionIssuer == 0) != (*external.unionSubject == 0)))
    {
        m_database.fail(ACCOUNT_INVALID);
        return finishIdentity(AccountIdentity());
    }
    bool known = false;
    for (uint32_t index = 0; index < 2; ++index)
    {
        const char* issuer = index == 0 ? external.issuer : external.unionIssuer;
        const char* subject = index == 0 ? external.subject : external.unionSubject;
        if (!*issuer)
        {
            continue;
        }
        AccountSql existing(m_database, "SELECT user_id FROM account_external_identities WHERE provider=? AND subject=?");
        existing.text(1, issuer);
        existing.text(2, subject);
        if (existing.step())
        {
            known = true;
        }
    }
    AccountAutomaticUser candidate;
    if (!known)
    {
        candidate = prepareAutomaticUser();
    }
    // 预读只决定是否准备候选；身份合并、禁用和冲突仍在下面短事务内完整重查。
    AccountTransaction transaction(m_database);
    checkClock(utc);
    std::string user;
    for (uint32_t index = 0; index < 2; ++index)
    {
        const char* issuer = index == 0 ? external.issuer : external.unionIssuer;
        const char* subject = index == 0 ? external.subject : external.unionSubject;
        if (!*issuer)
        {
            continue;
        }
        AccountSql query(m_database, "SELECT e.user_id,u.enabled FROM account_external_identities e "
                                     "JOIN account_users u ON u.user_id=e.user_id WHERE e.provider=? AND e.subject=?");
        query.text(1, issuer);
        query.text(2, subject);
        if (query.step())
        {
            if (query.integer(1) != 1)
            {
                m_database.fail(ACCOUNT_UNAUTHORIZED);
            }
            else if (!user.empty() && user != query.text(0))
            {
                m_database.fail(ACCOUNT_CONFLICT);
            }
            else
            {
                user = query.text(0);
            }
        }
    }
    if (user.empty() && m_database.good())
    {
        user = createAutomaticUser(candidate, "", utc);
    }
    for (uint32_t index = 0; index < 2; ++index)
    {
        const char* issuer = index == 0 ? external.issuer : external.unionIssuer;
        const char* subject = index == 0 ? external.subject : external.unionSubject;
        if (!*issuer)
        {
            continue;
        }
        AccountSql insert(m_database, "INSERT INTO account_external_identities(provider,subject,user_id) VALUES(?,?,?) ON DUPLICATE KEY UPDATE user_id=user_id");
        insert.text(1, issuer);
        insert.text(2, subject);
        insert.text(3, user);
        insert.execute();
    }
    AccountIdentity result = issueSession(user, origin, product, utc);
    transaction.commit();
    return finishIdentity(result);
}

std::string AccountDatabase::verifyPasswordSms(const std::string& challenge, const std::string& code,
                                               const NetInterfaceOrigin& origin, uint32_t product, int64_t utc)
{
    beginOperation();
    if (!m_database.good()) return std::string();
    checkProduct(product);
    const int32_t deviceSlot = slot(origin);
    if (!AccountCrypto::isHex(challenge, 32) || code.size() != 6 || code.find_first_not_of("0123456789") != std::string::npos)
    {
        m_database.fail(ACCOUNT_INVALID);
        return std::string();
    }
    AccountTransaction transaction(m_database);
    checkClock(utc);
    std::string user;
    std::string phone;
    std::string stored;
    {
        AccountSql query(m_database, "SELECT s.user_id,s.phone,s.code_hash FROM account_sms s JOIN account_users u "
                                     "ON u.user_id=s.user_id AND u.phone=s.phone WHERE s.challenge=? AND s.purpose=3 "
                                     "AND s.device=? AND s.slot=? AND s.expires_utc>? AND s.attempts<5 AND s.used=0 AND u.enabled=1");
        query.text(1, challenge);
        query.text(2, device(origin));
        query.integer(3, deviceSlot);
        query.integer(4, utc);
        if (!query.step())
        {
            m_database.fail(ACCOUNT_UNAUTHORIZED);
            return std::string();
        }
        user = query.text(0);
        phone = query.text(1);
        stored = query.text(2);
    }
    if (!AccountCrypto::equal(stored, AccountCrypto::digest(challenge + code)))
    {
        AccountSql attempt(m_database, "UPDATE account_sms SET attempts=attempts+1 WHERE challenge=?");
        attempt.text(1, challenge);
        attempt.execute();
        transaction.commit();
        m_database.fail(ACCOUNT_UNAUTHORIZED);
        return std::string();
    }
    const std::string proof = AccountCrypto::randomHex(32);
    const std::string hash = AccountCrypto::digest(proof);
    if (proof.size() != 64 || hash.size() != 64)
    {
        m_database.fail(ACCOUNT_UNAVAILABLE);
        return std::string();
    }
    AccountSql purge(m_database, "DELETE FROM account_password_verifications WHERE expires_utc<=?");
    purge.integer(1, utc);
    purge.execute();
    AccountSql consume(m_database, "UPDATE account_sms SET used=1 WHERE challenge=?");
    consume.text(1, challenge);
    consume.execute();
    AccountSql insert(m_database, "INSERT INTO account_password_verifications(proof_hash,user_id,phone,product,device,slot,expires_utc) "
                                  "VALUES(?,?,?,?,?,?,?)");
    insert.text(1, hash);
    insert.text(2, user);
    insert.text(3, phone);
    insert.integer(4, product);
    insert.text(5, device(origin));
    insert.integer(6, deviceSlot);
    insert.integer(7, utc + 300);
    insert.execute();
    transaction.commit();
    return m_database.good() ? proof : std::string();
}

std::string AccountDatabase::resetPassword(const std::string& proof, const std::string& password, const NetInterfaceOrigin& origin,
                                    uint32_t product, int64_t utc)
{
    beginOperation();
    if (!m_database.good()) return std::string();
    checkProduct(product);
    const int32_t deviceSlot = slot(origin);
    if (!AccountCrypto::isHex(proof, 64) || password.size() < 8 || password.size() > 128 ||
        std::find_if(password.begin(), password.end(), [](char c) { return static_cast<uint8_t>(c) < 32 || c == 127; }) != password.end())
    {
        m_database.fail(ACCOUNT_INVALID);
        return std::string();
    }
    std::string user;
    {
        AccountSql query(m_database, "SELECT p.user_id FROM account_password_verifications p JOIN account_users u "
                                     "ON u.user_id=p.user_id AND u.phone=p.phone WHERE p.proof_hash=? AND p.product=? "
                                     "AND p.device=? AND p.slot=? AND p.expires_utc>? AND u.enabled=1");
        query.text(1, AccountCrypto::digest(proof));
        query.integer(2, product);
        query.text(3, device(origin));
        query.integer(4, deviceSlot);
        query.integer(5, utc);
        if (!query.step())
        {
            m_database.fail(ACCOUNT_UNAUTHORIZED);
            return std::string();
        }
        user = query.text(0);
    }
    checkCancellation();
    if (!m_database.good())
    {
        return std::string();
    }
    const std::string salt = AccountCrypto::randomHex(16);
    const std::string hash = salt.size() == 32 ? AccountCrypto::password(password, salt) : std::string();
    if (hash.size() != 64)
    {
        m_database.fail(ACCOUNT_UNAVAILABLE);
        return std::string();
    }
    checkCancellation();
    if (!m_database.good())
    {
        return std::string();
    }
    AccountTransaction transaction(m_database);
    checkClock(utc);
    {
        AccountSql query(m_database, "SELECT p.user_id FROM account_password_verifications p JOIN account_users u "
                                     "ON u.user_id=p.user_id AND u.phone=p.phone WHERE p.proof_hash=? AND p.product=? "
                                     "AND p.device=? AND p.slot=? AND p.expires_utc>? AND u.enabled=1");
        query.text(1, AccountCrypto::digest(proof));
        query.integer(2, product);
        query.text(3, device(origin));
        query.integer(4, deviceSlot);
        query.integer(5, utc);
        if (!query.step())
        {
            m_database.fail(ACCOUNT_UNAUTHORIZED);
            return std::string();
        }
        if (query.text(0) != user)
        {
            m_database.fail(ACCOUNT_UNAUTHORIZED);
        }
    }
    AccountSql update(m_database, "UPDATE account_users SET password_salt=?,password_hash=?,iterations=100000,"
                                  "password_change_required=0 WHERE user_id=?");
    update.text(1, salt);
    update.text(2, hash);
    update.text(3, user);
    update.execute();
    // 同一事务使全部产品、电脑和手机名额的旧token及所有未完成改密材料失效。
    AccountSql revoke(m_database, "DELETE FROM account_sessions WHERE user_id=?");
    revoke.text(1, user);
    revoke.execute();
    AccountSql proofs(m_database, "DELETE FROM account_password_verifications WHERE user_id=?");
    proofs.text(1, user);
    proofs.execute();
    AccountSql codes(m_database, "UPDATE account_sms SET used=1 WHERE user_id=? AND purpose=3");
    codes.text(1, user);
    codes.execute();
    transaction.commit();
    return m_database.good() ? user : std::string();
}