#include "AccountSql.h"

#include <cstdio>
#include <cstring>
#include "CSystem/CSystemAPI.h"

AccountSqlContext::AccountSqlContext() :
m_connected(false), m_changes(0), m_result(ACCOUNT_OK), m_statements(0), m_transaction(false), m_lockedUtc(-1),
m_operation(0), m_executor(CSystem::SystemThreadId()), m_cancellation(nullptr), m_cancellationContext(nullptr)
{
}

void AccountSqlContext::fail(int32_t result)
{
    if (m_result == ACCOUNT_OK) m_result = result;
}

bool AccountSqlContext::good() const
{
    return m_result == ACCOUNT_OK && m_connected;
}

void AccountSqlContext::discard()
{
    m_connected = false;
    m_prepared.clear();
    if (m_statements == 0)
    {
        m_handle.close();
    }
}

void AccountSqlContext::diagnose(const char* phase, int32_t code, const char* outcome) const
{
    std::fprintf(stderr, "ACCOUNT_DATABASE worker=%u operation=%u phase=%s code=%d outcome=%s\n",
        m_executor, m_operation, phase, code, outcome);
}

void AccountSql::check(AccountSqlContext& database, bool result, const char* phase)
{
    if (result)
    {
        return;
    }
    const std::string error = database.m_handle.lastError();
    const size_t position = error.rfind(" code=");
    const std::string code = position == std::string::npos ? "" : error.substr(position + 6);
    const int32_t number = !code.empty() && code.size() <= 6 && code.find_first_not_of("0123456789") == std::string::npos ? std::stoi(code) : 0;
    database.diagnose(phase, number, "failed");
    database.fail(number == 1205 || number == 1213 || number == 3572 ? ACCOUNT_BUSY :
        number == 1062 || number == 1451 || number == 1452 ? ACCOUNT_CONFLICT : ACCOUNT_STORAGE_FAILED);
    if (number == 2002 || number == 2003 || number == 2005 || number == 2006 || number == 2013 || number == 2014 || number == 2055)
    {
        database.discard();
    }
}

AccountSql::AccountSql(AccountSqlContext& database, const char* sql, const char* phase) :
m_database(database), m_executed(false), m_query(sql != nullptr && std::strncmp(sql, "SELECT", 6) == 0), m_phase(phase)
{
    ++m_database.m_statements;
    try
    {
        if (m_database.good())
        {
            // 无绑定参数才复用；在途结果仍借用同一语句时，另建临时语句。
            const bool cacheable = sql != nullptr && std::strchr(sql, '?') == nullptr &&
                m_query;
            const auto cached = cacheable ? m_database.m_prepared.find(sql) : m_database.m_prepared.end();
            if (cached != m_database.m_prepared.end() && cached->second.use_count() == 1)
            {
                m_statement = cached->second;
            }
            else
            {
                m_statement = m_database.m_handle.prepare(sql);
                if (cacheable && cached == m_database.m_prepared.end() && m_database.m_prepared.size() < 32 &&
                    m_statement && m_statement->isValid())
                {
                    m_database.m_prepared.emplace(sql, m_statement);
                }
            }
            check(m_database, m_statement && m_statement->isValid(), m_phase ? m_phase : "prepare");
        }
    }
    catch (...)
    {
        m_statement.reset();
        --m_database.m_statements;
        m_database.fail(ACCOUNT_STORAGE_FAILED);
        m_database.discard();
        throw;
    }
}

AccountSql::~AccountSql()
{
    m_rows.reset();
    m_statement.reset();
    --m_database.m_statements;
    if (!m_database.m_connected && m_database.m_statements == 0)
    {
        m_database.m_handle.close();
    }
}

void AccountSql::text(int32_t index, const std::string& value)
{
    if (index <= 0 || value.size() > 1048576) m_database.fail(ACCOUNT_INVALID);
    if (m_database.good()) m_statement->setString(index - 1, value);
}

void AccountSql::integer(int32_t index, int64_t value)
{
    if (index <= 0) m_database.fail(ACCOUNT_INVALID);
    if (m_database.good()) m_statement->setInt64(index - 1, value);
}

bool AccountSql::step()
{
    if (!m_database.good()) return false;
    if (!m_executed)
    {
        m_executed = true;
        if (m_query)
        {
            m_rows = m_database.m_handle.query(m_statement, false);
            check(m_database, m_rows && m_rows->isValid(), m_phase ? m_phase : "query");
        }
        else
        {
            const MysqlCppExecuteResult result = m_database.m_handle.executeUpdate(m_statement, false);
            check(m_database, result.m_success, m_phase ? m_phase : "execute");
            m_database.m_changes = result.m_success ? result.m_affectedRows : 0;
        }
    }
    return m_database.good() && m_rows && m_rows->next();
}

void AccountSql::execute()
{
    if (step()) m_database.fail(ACCOUNT_STORAGE_FAILED);
}

std::string AccountSql::text(int32_t column) const
{
    return m_database.good() && m_rows && column >= 0 ? m_rows->getString(column) : std::string();
}

int64_t AccountSql::integer(int32_t column) const
{
    return m_database.good() && m_rows && column >= 0 ? m_rows->getInt64(column) : 0;
}

void AccountSql::run(AccountSqlContext& database, const char* sql)
{
    // 只分割库内固定DDL/事务语句；动态值必须通过AccountSql绑定。
    const std::string batch(sql);
    size_t begin = 0;
    while (begin < batch.size() && database.good())
    {
        const size_t end = batch.find(';', begin);
        const std::string part = batch.substr(begin, end == std::string::npos ? end : end - begin);
        if (part.find_first_not_of(" \r\n\t") != std::string::npos)
        {
            AccountSql statement(database, part.c_str());
            statement.execute();
        }
        if (end == std::string::npos) break;
        begin = end + 1;
    }
}

AccountTransaction::AccountTransaction(AccountSqlContext& database) :
m_database(database), m_started(false), m_committed(false)
{
    try
    {
        if (m_database.m_transaction)
        {
            m_database.fail(ACCOUNT_STORAGE_FAILED);
            return;
        }
        if (m_database.good())
        {
            // 新版MysqlCpp以普通控制命令检查回执；MySQL 8不允许prepare START TRANSACTION。
            AccountSql::check(m_database, m_database.m_handle.beginTransaction(), "begin");
            if (!m_database.good()) { m_database.discard(); }
        }
        m_started = m_database.good();
        m_database.m_transaction = m_started;
        m_database.m_lockedUtc = -1;
        // 锁在事务结束时自动释放，覆盖跨AccountServer进程的同一账号库。
        AccountSql lock(m_database, "SELECT value FROM account_meta WHERE `key`='last_utc' FOR UPDATE");
        if (!lock.step())
        {
            m_database.fail(ACCOUNT_STORAGE_FAILED);
        }
        else
        {
            m_database.m_lockedUtc = lock.integer(0);
        }
    }
    catch (...)
    {
        m_database.fail(ACCOUNT_STORAGE_FAILED);
        m_database.discard();
        m_database.m_transaction = false;
        m_database.m_lockedUtc = -1;
        throw;
    }
}

AccountTransaction::~AccountTransaction()
{
    if (!m_started) { return; }
    // 恢复自动提交前必须确认事务已提交或已回滚，失败连接不复用。
    const int32_t original = m_database.m_result;
    m_database.m_result = ACCOUNT_OK;
    try
    {
        if (m_started && !m_committed && m_database.m_connected)
        {
            AccountSql::check(m_database, m_database.m_handle.rollback(), "rollback");
            if (!m_database.good())
            {
                m_database.discard();
            }
        }
        if (m_started && m_database.m_connected)
        {
            m_database.m_handle.setAutoCommit(true);
            AccountSql::check(m_database, m_database.m_handle.lastError().empty(), "restore-autocommit");
            if (!m_database.good()) { m_database.discard(); }
        }
    }
    catch (...)
    {
        // 析构不能抛出第二个异常，也不能复用仍可能持有事务的连接。
        m_database.fail(ACCOUNT_STORAGE_FAILED);
        m_database.discard();
    }
    if (original != ACCOUNT_OK)
    {
        m_database.m_result = original;
    }
    m_database.m_transaction = false;
    m_database.m_lockedUtc = -1;
}

void AccountTransaction::commit()
{
    if (m_database.m_cancellation != nullptr && m_database.m_cancellation(m_database.m_cancellationContext) != 0)
        m_database.fail(ACCOUNT_CANCELLED);
    if (m_started && m_database.good())
    {
        AccountSql::check(m_database, m_database.m_handle.commit(), "commit");
        m_committed = m_database.good();
        if (!m_committed)
        {
            // COMMIT可能已到服务端；本请求失败，丢弃连接，不在原请求中重连/重放。
            m_database.diagnose("commit", 0, "unknown-discarded");
            m_database.discard();
        }
    }
}