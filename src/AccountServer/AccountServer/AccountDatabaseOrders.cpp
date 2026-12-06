#include "AccountDatabase.h"
#include "AccountCrypto.h"
#include <algorithm>
#include <sstream>

void AccountDatabase::question(std::string& text, int32_t& answer)
{
    const std::string random = AccountCrypto::randomHex(3);
    if (random.size() != 6)
    {
        m_database.fail(ACCOUNT_UNAVAILABLE);
        return;
    }
    uint32_t value = 0;
    for (char c : random)
    {
        value = value * 16 + static_cast<uint32_t>(c <= '9' ? c - '0' : c - 'a' + 10);
    }
    const int32_t left = static_cast<int32_t>((value & 255) % 20 + 1);
    const int32_t right = static_cast<int32_t>(((value >> 8) & 255) % 20 + 1);
    const uint32_t operation = (value >> 16) % 3;
    answer = operation == 0 ? left + right : operation == 1 ? left - right : left * right;
    std::ostringstream display;
    display << left << (operation == 0 ? " + " : operation == 1 ? " - " : " * ") << right << " = ?";
    text = display.str();
}

AccountMathOrder AccountDatabase::order(const std::string& user, uint32_t product, const std::string& orderId, int64_t utc)
{
    if (!AccountCrypto::isHex(orderId, 32))
    {
        m_database.fail(ACCOUNT_NOT_FOUND);
        return finishOrder(AccountMathOrder());
    }
    AccountSql query(m_database,
                     "SELECT order_id,user_id,product,state,question_id,question_text,attempts,expires_utc,duration,fulfilled_until "
                     "FROM account_orders WHERE order_id=? AND user_id=? AND product=?");
    query.text(1, orderId);
    query.text(2, user);
    query.integer(3, product);
    if (!query.step())
    {
        m_database.fail(ACCOUNT_NOT_FOUND);
        return finishOrder(AccountMathOrder());
    }
    AccountMathOrder result = {};
    result.m_orderId = query.text(0);
    result.m_userId = query.text(1);
    result.m_product = static_cast<uint32_t>(query.integer(2));
    result.m_state = static_cast<int32_t>(query.integer(3));
    result.m_questionId = query.text(4);
    result.m_question = query.text(5);
    result.m_attemptsLeft = (std::max)(0, 5 - static_cast<int32_t>(query.integer(6)));
    result.m_expires = query.integer(7);
    result.m_duration = static_cast<int32_t>(query.integer(8));
    result.m_fulfilledUntil = query.integer(9);
    if (result.m_state == ACCOUNT_ORDER_PENDING && result.m_expires <= utc)
    {
        AccountSql expire(m_database, "UPDATE account_orders SET state=3 WHERE order_id=? AND state=0");
        expire.text(1, orderId);
        expire.execute();
        result.m_state = ACCOUNT_ORDER_EXPIRED;
    }
    return finishOrder(result);
}

AccountMathOrder AccountDatabase::createMathOrder(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product,
                                                  const std::string& key, int64_t utc)
{
    beginOperation();
    if (!m_database.good())
    {
        return finishOrder(AccountMathOrder());
    }

    if (!mathEnabled(product))
    {
        m_database.fail(ACCOUNT_CHANNEL_DISABLED);
        return finishOrder(AccountMathOrder());
    }
    if (!AccountCrypto::isHex(key, 32))
    {
        m_database.fail(ACCOUNT_INVALID);
        return finishOrder(AccountMathOrder());
    }
    AccountTransaction transaction(m_database);
    checkClock(utc);
    const AccountIdentity current = identity(token, origin, product, utc);
    std::string existing;
    {
        AccountSql query(m_database, "SELECT order_id FROM account_orders WHERE user_id=? AND product=? AND client_key=?");
        query.text(1, current.m_userId);
        query.integer(2, product);
        query.text(3, key);
        if (query.step())
        {
            existing = query.text(0);
        }
    }
    if (!existing.empty())
    {
        AccountMathOrder result = order(current.m_userId, product, existing, utc);
        transaction.commit();
        return finishOrder(result);
    }
    {
        AccountSql expire(m_database, "UPDATE account_orders SET state=3 WHERE user_id=? AND product=? AND state=0 AND expires_utc<=?");
        expire.text(1, current.m_userId);
        expire.integer(2, product);
        expire.integer(3, utc);
        expire.execute();
        AccountSql count(m_database, "SELECT count(*) FROM account_orders WHERE user_id=? AND product=? AND state=0");
        count.text(1, current.m_userId);
        count.integer(2, product);
        if (!count.step() || count.integer(0) >= 5)
        {
            m_database.fail(ACCOUNT_BUSY);
            return finishOrder(AccountMathOrder());
        }
    }
    const std::string id = AccountCrypto::randomHex(16);
    const std::string questionId = AccountCrypto::randomHex(16);
    std::string display;
    int32_t answer = 0;
    question(display, answer);
    if (id.size() != 32 || questionId.size() != 32 || display.empty())
    {
        m_database.fail(ACCOUNT_UNAVAILABLE);
        return finishOrder(AccountMathOrder());
    }
    AccountSql insert(
        m_database,
        "INSERT INTO "
        "account_orders(order_id,user_id,product,client_key,channel,duration,question_id,question_text,answer,created_utc,expires_utc) "
        "VALUES(?,?,?,?,'math',180,?,?,?,?,?)");
    insert.text(1, id);
    insert.text(2, current.m_userId);
    insert.integer(3, product);
    insert.text(4, key);
    insert.text(5, questionId);
    insert.text(6, display);
    insert.integer(7, answer);
    insert.integer(8, utc);
    insert.integer(9, utc + 300);
    insert.execute();
    AccountMathOrder result = order(current.m_userId, product, id, utc);
    transaction.commit();
    return finishOrder(result);
}

AccountMathOrder AccountDatabase::queryOrder(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product,
                                             const std::string& orderId, int64_t utc)
{
    beginOperation();
    if (!m_database.good())
    {
        return finishOrder(AccountMathOrder());
    }

    AccountTransaction transaction(m_database);
    checkClock(utc);
    const AccountIdentity current = identity(token, origin, product, utc);
    AccountMathOrder result = order(current.m_userId, product, orderId, utc);
    transaction.commit();
    return finishOrder(result);
}

AccountMathOrder AccountDatabase::refreshQuestion(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product,
                                                  const std::string& orderId, int64_t utc)
{
    beginOperation();
    if (!m_database.good())
    {
        return finishOrder(AccountMathOrder());
    }

    if (!mathEnabled(product))
    {
        m_database.fail(ACCOUNT_CHANNEL_DISABLED);
        return finishOrder(AccountMathOrder());
    }
    AccountTransaction transaction(m_database);
    checkClock(utc);
    const AccountIdentity current = identity(token, origin, product, utc);
    const AccountMathOrder previous = order(current.m_userId, product, orderId, utc);
    if (previous.m_state != ACCOUNT_ORDER_PENDING)
    {
        transaction.commit();
        m_database.fail(previous.m_state == ACCOUNT_ORDER_EXPIRED ? ACCOUNT_EXPIRED : ACCOUNT_INVALID);
        return finishOrder(AccountMathOrder());
    }
    std::string display;
    int32_t answer = 0;
    question(display, answer);
    AccountSql write(m_database, "UPDATE account_orders SET question_id=?,question_text=?,answer=?,attempts=0,refreshes=refreshes+1 "
                                 "WHERE order_id=? AND refreshes<5 AND state=0");
    const std::string questionId = AccountCrypto::randomHex(16);
    if (questionId.size() != 32 || display.empty())
    {
        m_database.fail(ACCOUNT_UNAVAILABLE);
        return finishOrder(AccountMathOrder());
    }
    write.text(1, questionId);
    write.text(2, display);
    write.integer(3, answer);
    write.text(4, orderId);
    write.execute();
    if (m_database.m_changes != 1)
    {
        m_database.fail(ACCOUNT_ATTEMPTS_EXHAUSTED);
        return finishOrder(AccountMathOrder());
    }
    AccountMathOrder result = order(current.m_userId, product, orderId, utc);
    transaction.commit();
    return finishOrder(result);
}

void AccountDatabase::fulfill(const AccountMathOrder& current, const AccountVerifiedConfirmation& confirmation, int64_t utc)
{
    // 调用者持有InnoDB元数据行锁，并已经验证账号、题目或真实支付渠道证明。
    AccountSql snapshot(m_database, "SELECT channel,amount_minor,currency,duration,state FROM account_orders WHERE order_id=?");
    snapshot.text(1, current.m_orderId);
    if (!snapshot.step() || snapshot.text(0) != confirmation.m_channel || snapshot.integer(1) != confirmation.m_amountMinor ||
        snapshot.text(2) != confirmation.m_currency || snapshot.integer(3) != ACCOUNT_MATH_VIP_SECONDS ||
        snapshot.integer(4) != ACCOUNT_ORDER_PENDING || confirmation.m_confirmationId.empty() || confirmation.m_confirmationId.size() > 128)
    {
        m_database.fail(ACCOUNT_INVALID);
        return;
    }
    int64_t previousUntil = 0;
    int32_t previousLevel = 0;
    {
        AccountSql vip(m_database, "SELECT until_utc,level FROM account_vip WHERE user_id=? AND product=?");
        vip.text(1, current.m_userId);
        vip.integer(2, current.m_product);
        if (vip.step())
        {
            previousUntil = vip.integer(0);
            previousLevel = static_cast<int32_t>(vip.integer(1));
        }
    }
    if (previousUntil > INT64_C(253402000000))
    {
        m_database.fail(ACCOUNT_STORAGE_FAILED);
        return;
    }
    const int64_t until = (std::max)(utc, previousUntil) + ACCOUNT_MATH_VIP_SECONDS;
    // 有效高等级只续时；已经到期的历史等级不由演示订单重新激活
    const int32_t level = previousUntil > utc ? (std::max)(1, previousLevel) : 1;
    AccountSql receipt(
        m_database,
        "INSERT INTO account_confirmations(channel,confirmation_id,order_id,amount_minor,currency,confirmed_utc) VALUES(?,?,?,?,?,?)");
    receipt.text(1, confirmation.m_channel);
    receipt.text(2, confirmation.m_confirmationId);
    receipt.text(3, current.m_orderId);
    receipt.integer(4, confirmation.m_amountMinor);
    receipt.text(5, confirmation.m_currency);
    receipt.integer(6, utc);
    receipt.execute();
    AccountSql vip(m_database, "INSERT INTO account_vip(user_id,product,until_utc,level) VALUES(?,?,?,?) "
                               "ON DUPLICATE KEY UPDATE until_utc=VALUES(until_utc),level=VALUES(level)");
    vip.text(1, current.m_userId);
    vip.integer(2, current.m_product);
    vip.integer(3, until);
    vip.integer(4, level);
    vip.execute();
    AccountSql done(m_database, "UPDATE account_orders SET state=1,confirmed_utc=?,fulfilled_until=? WHERE order_id=? AND state=0");
    done.integer(1, utc);
    done.integer(2, until);
    done.text(3, current.m_orderId);
    done.execute();
    if (m_database.m_changes != 1)
    {
        m_database.fail(ACCOUNT_STORAGE_FAILED);
        return;
    }
}

AccountMathOrder AccountDatabase::answerQuestion(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product,
                                                 const std::string& orderId, const std::string& questionId, int32_t answer, int64_t utc)
{
    beginOperation();
    if (!m_database.good())
    {
        return finishOrder(AccountMathOrder());
    }

    AccountTransaction transaction(m_database);
    checkClock(utc);
    const AccountIdentity current = identity(token, origin, product, utc);
    AccountMathOrder result = order(current.m_userId, product, orderId, utc);
    if (result.m_questionId != questionId)
    {
        m_database.fail(ACCOUNT_INVALID);
        return finishOrder(AccountMathOrder());
    }
    if (result.m_state == ACCOUNT_ORDER_FULFILLED)
    {
        transaction.commit();
        return finishOrder(result);
    }
    if (!mathEnabled(product))
    {
        m_database.fail(ACCOUNT_CHANNEL_DISABLED);
        return finishOrder(AccountMathOrder());
    }
    if (result.m_state != ACCOUNT_ORDER_PENDING)
    {
        transaction.commit();
        m_database.fail(result.m_state == ACCOUNT_ORDER_EXPIRED     ? ACCOUNT_EXPIRED
                        : result.m_state == ACCOUNT_ORDER_EXHAUSTED ? ACCOUNT_ATTEMPTS_EXHAUSTED
                                                                    : ACCOUNT_CANCELLED);
        return finishOrder(AccountMathOrder());
    }
    int32_t expected = 0;
    {
        AccountSql query(m_database, "SELECT answer FROM account_orders WHERE order_id=?");
        query.text(1, orderId);
        if (!query.step())
        {
            m_database.fail(ACCOUNT_NOT_FOUND);
            return finishOrder(AccountMathOrder());
        }
        expected = static_cast<int32_t>(query.integer(0));
    }
    if (answer != expected)
    {
        AccountSql tried(m_database,
                         "UPDATE account_orders SET state=CASE WHEN attempts+1>=5 THEN 4 ELSE 0 END,attempts=attempts+1 WHERE order_id=?");
        tried.text(1, orderId);
        tried.execute();
        transaction.commit();
        m_database.fail(result.m_attemptsLeft <= 1 ? ACCOUNT_ATTEMPTS_EXHAUSTED : ACCOUNT_WRONG_ANSWER);
        return finishOrder(AccountMathOrder());
    }
    AccountVerifiedConfirmation verified = {};
    verified.m_channel = "math";
    verified.m_confirmationId = orderId + ":" + questionId;
    verified.m_amountMinor = 0;
    fulfill(result, verified, utc);
    result = order(current.m_userId, product, orderId, utc);
    transaction.commit();
    return finishOrder(result);
}

AccountMathOrder AccountDatabase::cancelOrder(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product,
                                              const std::string& orderId, int64_t utc)
{
    beginOperation();
    if (!m_database.good())
    {
        return finishOrder(AccountMathOrder());
    }

    AccountTransaction transaction(m_database);
    checkClock(utc);
    const AccountIdentity current = identity(token, origin, product, utc);
    AccountMathOrder result = order(current.m_userId, product, orderId, utc);
    if (result.m_state == ACCOUNT_ORDER_PENDING || result.m_state == ACCOUNT_ORDER_EXHAUSTED)
    {
        AccountSql cancel(m_database, "UPDATE account_orders SET state=2 WHERE order_id=? AND state IN(0,4)");
        cancel.text(1, orderId);
        cancel.execute();
        result.m_state = ACCOUNT_ORDER_CANCELLED;
    }
    transaction.commit();
    return finishOrder(result);
}