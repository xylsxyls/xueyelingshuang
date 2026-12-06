#include "AccountDatabase.h"
#include "AccountCrypto.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <algorithm>
#include <ctime>
#include <chrono>
#include "Cini/CiniAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "CSystem/CSystemAPI.h"

AccountDatabase::AccountDatabase(const std::string& path, bool mathEnabled) :
m_initialResult(ACCOUNT_OK),
m_nextRecovery(0),
m_recoveryDelay(250),
m_mathEnabled(mathEnabled),
m_realtimeClock(false),
m_snapshotReads(false)
{
    const bool absolute = !path.empty() && (path[0] == '/' || (path.size() > 3 && path[1] == ':' && (path[2] == '/' || path[2] == '\\') &&
                                                               ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'))));
    if (!absolute || path.size() > 4096 || path.find('\0') != std::string::npos)
    {
        m_initialResult = ACCOUNT_INVALID;
        m_database.fail(m_initialResult);
        return;
    }
    std::vector<uint8_t> configuration;
    if (!CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(path), 16384, configuration))
    {
        m_initialResult = ACCOUNT_INVALID;
        m_database.fail(m_initialResult);
        return;
    }
    Cini ini("", true);
    if (!ini.loadData(std::string(configuration.begin(), configuration.end())))
    {
        m_initialResult = ACCOUNT_INVALID;
        m_database.fail(m_initialResult);
        return;
    }
    MysqlCppConfig options;
    options.m_ip = ini.readIni("Host", "MySQL");
    options.m_account = ini.readIni("User", "MySQL");
    options.m_password = ini.readIni("Password", "MySQL");
    const std::string name = ini.readIni("Database", "MySQL");
    const std::string port = ini.readIni("Port", "MySQL");
    if (options.m_ip.empty() || options.m_account.empty() || name.empty() || name.size() > 64 ||
        name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos ||
        port.empty() || port.size() > 5 || port.find_first_not_of("0123456789") != std::string::npos)
    {
        m_initialResult = ACCOUNT_INVALID;
        m_database.fail(m_initialResult);
        return;
    }
    options.m_port = std::stoi(port);
    options.m_autoCommit = true;
    options.m_autoReconnect = false;
    options.m_connectTimeoutSeconds = 2;
    // 预留服务端返回两秒行锁超时的时间，避免客户端先断开健康连接。
    options.m_readTimeoutSeconds = 4;
    options.m_writeTimeoutSeconds = 2;
    m_connectionOptions = options;
    m_connectionOptions.m_dbName = name;
    if (options.m_port < 1 || options.m_port > 65535 || !m_database.m_handle.connect(options))
    {
        m_initialResult = ACCOUNT_STORAGE_FAILED;
        m_database.fail(m_initialResult);
        return;
    }
    m_database.m_connected = true;
    configureConnection(true);
    const std::string create = "CREATE DATABASE IF NOT EXISTS `" + name + "` CHARACTER SET utf8mb4 COLLATE utf8mb4_bin";
    AccountSql::run(m_database, create.c_str());
    if (m_database.good()) AccountSql::check(m_database, m_database.m_handle.selectDb(name, true));
    if (m_database.good()) initialize();
    m_initialResult = m_database.m_result;
    if (m_initialResult != ACCOUNT_OK)
    {
        m_database.m_prepared.clear();
        m_database.m_handle.close();
        m_database.m_connected = false;
    }
}

AccountDatabase::~AccountDatabase()
{
    m_database.m_prepared.clear();
    m_database.m_handle.close();
}

int32_t AccountDatabase::status() const
{
    return m_database.m_result;
}

void AccountDatabase::setCancellation(AccountCancellation cancellation, void* context)
{
    m_database.m_cancellation = cancellation;
    m_database.m_cancellationContext = context;
}

void AccountDatabase::setOperation(uint32_t operation)
{
    m_database.m_operation = operation;
}

void AccountDatabase::configureConnection(bool startup)
{
    AccountSql::run(m_database, "SET NAMES utf8mb4;SET SESSION sql_mode='STRICT_ALL_TABLES,NO_ENGINE_SUBSTITUTION';SET SESSION innodb_lock_wait_timeout=2");
    {
        AccountSql durable(m_database, "SELECT @@global.innodb_flush_log_at_trx_commit,@@session.transaction_isolation");
        if (!durable.step())
        {
            m_database.fail(ACCOUNT_STORAGE_FAILED);
        }
        else
        {
            const std::string isolation = durable.text(1);
            m_snapshotReads = isolation == "REPEATABLE-READ" || isolation == "READ-COMMITTED";
        }
        if (m_database.good() && durable.integer(0) != 1)
        {
            if (!startup)
            {
                m_database.fail(ACCOUNT_STORAGE_FAILED);
                return;
            }
            // 只沿用首次初始化的安装修正，运行时恢复不修改全局配置。
            AccountSql::run(m_database, "SET GLOBAL innodb_flush_log_at_trx_commit=1");
            AccountSql verify(m_database, "SELECT @@global.innodb_flush_log_at_trx_commit");
            if (!verify.step() || verify.integer(0) != 1)
            {
                m_database.fail(ACCOUNT_STORAGE_FAILED);
            }
        }
    }
}

void AccountDatabase::recoverConnection()
{
    const uint64_t now = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    if (now < m_nextRecovery)
    {
        m_database.fail(ACCOUNT_STORAGE_FAILED);
        return;
    }
    m_database.m_result = ACCOUNT_OK;
    checkCancellation();
    if (m_database.m_result != ACCOUNT_OK)
    {
        return;
    }
    m_database.diagnose("reconnect", 0, "begin");
    m_database.m_prepared.clear();
    m_database.m_connected = m_database.m_handle.connect(m_connectionOptions);
    AccountSql::check(m_database, m_database.m_connected, "connect");
    checkCancellation();
    if (m_database.good())
    {
        configureConnection(false);
    }
    checkCancellation();
    if (m_database.good())
    {
        // 不执行initialize或CREATE，原账号库不存在/版本异常时明确失败。
        AccountSql marker(m_database, "SELECT value FROM account_meta WHERE `key`='application_id'");
        if (!marker.step() || marker.integer(0) != 0x41434332)
        {
            m_database.fail(ACCOUNT_STORAGE_FAILED);
        }
        AccountSql version(m_database, "SELECT value FROM account_meta WHERE `key`='schema_version'");
        if (!version.step() || version.integer(0) != 6)
        {
            m_database.fail(ACCOUNT_STORAGE_FAILED);
        }
        AccountSql engines(m_database, "SELECT count(*),sum(engine<>'InnoDB') FROM information_schema.tables "
                                      "WHERE table_schema=DATABASE() AND table_name LIKE 'account\\_%'");
        if (!engines.step() || engines.integer(0) != 11 || engines.integer(1) != 0)
        {
            m_database.fail(ACCOUNT_STORAGE_FAILED);
        }
        AccountSql session(m_database, "SELECT @@autocommit,@@character_set_connection,@@session.innodb_lock_wait_timeout,@@session.sql_mode");
        if (!session.step() || session.integer(0) != 1 || session.text(1) != "utf8mb4" || session.integer(2) != 2 ||
            session.text(3).find("STRICT_ALL_TABLES") == std::string::npos ||
            session.text(3).find("NO_ENGINE_SUBSTITUTION") == std::string::npos) m_database.fail(ACCOUNT_STORAGE_FAILED);
    }
    checkCancellation();
    if (m_database.good())
    {
        m_nextRecovery = 0;
        m_recoveryDelay = 250;
        m_database.diagnose("reconnect", 0, "ready");
    }
    else
    {
        m_database.discard();
        const uint64_t ended = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
        m_nextRecovery = ended + m_recoveryDelay;
        m_recoveryDelay = (std::min)(2000U, m_recoveryDelay * 2);
        m_database.diagnose("reconnect", 0, m_database.m_result == ACCOUNT_CANCELLED ? "cancelled" : "failed");
    }
}

void AccountDatabase::beginOperation()
{
    m_database.m_result = m_initialResult;
    checkCancellation();
    if (m_database.m_result != ACCOUNT_OK)
    {
        return;
    }
    if (m_database.m_transaction || m_database.m_statements != 0)
    {
        m_database.fail(ACCOUNT_STORAGE_FAILED);
        m_database.diagnose("boundary", 0, "borrowed-no-reconnect");
        return;
    }
    if (m_database.m_connected)
    {
        // 业务开始前探测；任何失败的业务本身都不在本请求中重试。
        AccountSql probe(m_database, "SELECT 1");
        if (!probe.step())
        {
            m_database.fail(ACCOUNT_STORAGE_FAILED);
        }
    }
    checkCancellation();
    if (!m_database.m_connected && m_database.m_result != ACCOUNT_CANCELLED)
    {
        recoverConnection();
    }
}

AccountIdentity AccountDatabase::finishIdentity(const AccountIdentity& value) const
{
    AccountIdentity result = m_database.good() ? value : AccountIdentity();
    result.m_result = m_database.m_result;
    return result;
}

AccountMathOrder AccountDatabase::finishOrder(const AccountMathOrder& value) const
{
    AccountMathOrder result = m_database.good() ? value : AccountMathOrder();
    result.m_result = m_database.m_result;
    return result;
}

void AccountDatabase::initialize()
{
    // DDL在MySQL会隐式提交；初始化持有命名锁并在最后写schema标记，可重复恢复。
    AccountSql schemaLock(m_database, "SELECT GET_LOCK(CONCAT(DATABASE(),':account-schema'),5)");
    if (!schemaLock.step() || schemaLock.integer(0) != 1)
    {
        m_database.fail(ACCOUNT_BUSY);
        return;
    }
    AccountSql exists(m_database, "SELECT count(*) FROM information_schema.tables WHERE table_schema=DATABASE() AND table_name='account_meta'");
    if (!exists.step()) return;
    bool initialized = false;
    if (exists.integer(0) != 0)
    {
        AccountSql marker(m_database, "SELECT value FROM account_meta WHERE `key`='application_id'");
        if (!marker.step() || marker.integer(0) != 0x41434332)
        {
            m_database.fail(ACCOUNT_STORAGE_FAILED);
            return;
        }
        AccountSql version(m_database, "SELECT value FROM account_meta WHERE `key`='schema_version'");
        initialized = version.step();
        if (initialized && version.integer(0) != 4 && version.integer(0) != 5 && version.integer(0) != 6)
        {
            m_database.fail(ACCOUNT_STORAGE_FAILED);
            return;
        }
    }
    else
    {
        AccountSql empty(m_database, "SELECT count(*) FROM information_schema.tables WHERE table_schema=DATABASE()");
        if (!empty.step() || empty.integer(0) != 0)
        {
            m_database.fail(ACCOUNT_STORAGE_FAILED);
            return;
        }
    }
    if (!initialized) AccountSql::run(m_database,
        "CREATE TABLE IF NOT EXISTS account_meta (`key` VARBINARY(64) PRIMARY KEY,value BIGINT NOT NULL) ENGINE=InnoDB;"
        "INSERT INTO account_meta (`key`,value) VALUES ('last_utc',0),('application_id',1094927154) ON DUPLICATE KEY UPDATE value=value;"
        "CREATE TABLE IF NOT EXISTS account_users(user_id VARBINARY(34) PRIMARY KEY,login VARBINARY(64) NOT NULL UNIQUE,phone VARBINARY(32) UNIQUE,password_salt VARBINARY(128) NOT NULL,password_hash VARBINARY(64) NOT NULL,iterations INT NOT NULL,enabled INT NOT NULL DEFAULT 1,created_utc BIGINT NOT NULL) ENGINE=InnoDB;"
        "CREATE TABLE IF NOT EXISTS account_sessions(user_id VARBINARY(34) NOT NULL,slot INT NOT NULL,device VARBINARY(32) NOT NULL,token_hash VARBINARY(64) NOT NULL UNIQUE,generation VARBINARY(32) NOT NULL,expires_utc BIGINT NOT NULL,updated_utc BIGINT NOT NULL,PRIMARY KEY(user_id,slot),FOREIGN KEY(user_id) REFERENCES account_users(user_id)) ENGINE=InnoDB;"
        "CREATE TABLE IF NOT EXISTS account_vip(user_id VARBINARY(34) NOT NULL,product INT NOT NULL,until_utc BIGINT NOT NULL,level INT NOT NULL DEFAULT 1,PRIMARY KEY(user_id,product),FOREIGN KEY(user_id) REFERENCES account_users(user_id)) ENGINE=InnoDB;"
        "CREATE TABLE IF NOT EXISTS account_orders(order_id VARBINARY(64) PRIMARY KEY,user_id VARBINARY(34) NOT NULL,product INT NOT NULL,client_key VARBINARY(64) NOT NULL,channel VARBINARY(64) NOT NULL,duration INT NOT NULL,amount_minor BIGINT NOT NULL DEFAULT 0,currency VARBINARY(16) NOT NULL DEFAULT '',state INT NOT NULL DEFAULT 0,question_id VARBINARY(64) NOT NULL,question_text VARBINARY(128) NOT NULL,answer INT NOT NULL,attempts INT NOT NULL DEFAULT 0,refreshes INT NOT NULL DEFAULT 0,created_utc BIGINT NOT NULL,expires_utc BIGINT NOT NULL,confirmed_utc BIGINT,fulfilled_until BIGINT NOT NULL DEFAULT 0,UNIQUE(user_id,product,client_key),INDEX account_orders_pending(user_id,product,state),FOREIGN KEY(user_id) REFERENCES account_users(user_id)) ENGINE=InnoDB;"
        "CREATE TABLE IF NOT EXISTS account_confirmations(channel VARBINARY(64) NOT NULL,confirmation_id VARBINARY(128) NOT NULL,order_id VARBINARY(64) NOT NULL UNIQUE,amount_minor BIGINT NOT NULL,currency VARBINARY(16) NOT NULL,confirmed_utc BIGINT NOT NULL,PRIMARY KEY(channel,confirmation_id),FOREIGN KEY(order_id) REFERENCES account_orders(order_id)) ENGINE=InnoDB;"
        "CREATE TABLE IF NOT EXISTS account_external_identities(provider VARBINARY(128) NOT NULL,subject VARBINARY(128) NOT NULL,user_id VARBINARY(34) NOT NULL,union_id VARBINARY(128),PRIMARY KEY(provider,subject),FOREIGN KEY(user_id) REFERENCES account_users(user_id)) ENGINE=InnoDB;"
        "CREATE TABLE IF NOT EXISTS account_migrations(source VARBINARY(128) NOT NULL,source_id VARBINARY(128) NOT NULL,user_id VARBINARY(34) NOT NULL,fingerprint VARBINARY(64) NOT NULL,completed_utc BIGINT NOT NULL,PRIMARY KEY(source,source_id)) ENGINE=InnoDB;"
        "CREATE TABLE IF NOT EXISTS account_session_tokens(token_hash VARBINARY(64) PRIMARY KEY,user_id VARBINARY(34) NOT NULL,slot INT NOT NULL,product INT NOT NULL,generation VARBINARY(32) NOT NULL,expires_utc BIGINT NOT NULL,UNIQUE(user_id,slot,product),FOREIGN KEY(user_id,slot) REFERENCES account_sessions(user_id,slot) ON DELETE CASCADE) ENGINE=InnoDB;"
        "CREATE TABLE IF NOT EXISTS account_sms(challenge VARBINARY(64) PRIMARY KEY,phone VARBINARY(32) NOT NULL,purpose INT NOT NULL,user_id VARBINARY(34) NOT NULL,generation VARBINARY(32) NOT NULL,device VARBINARY(32) NOT NULL,slot INT NOT NULL,code_hash VARBINARY(64) NOT NULL,created_utc BIGINT NOT NULL,expires_utc BIGINT NOT NULL,attempts INT NOT NULL DEFAULT 0,used INT NOT NULL DEFAULT 0,INDEX account_sms_rate(phone,created_utc)) ENGINE=InnoDB;"
        "INSERT INTO account_meta (`key`,value) VALUES ('schema_version',4),('application_id',1094927154) ON DUPLICATE KEY UPDATE value=VALUES(value);");
    AccountSql revision(m_database, "SELECT value FROM account_meta WHERE `key`='schema_version'");
    if (revision.step() && revision.integer(0) == 4)
    {
        // 支持中断后重启：MySQL DDL隐式提交，只有全部步骤成功才提升版本。
        AccountSql column(m_database, "SELECT count(*) FROM information_schema.columns WHERE table_schema=DATABASE() "
                                      "AND table_name='account_users' AND column_name='password_change_required'");
        if (column.step() && column.integer(0) == 0)
            AccountSql::run(m_database, "ALTER TABLE account_users ADD password_change_required INT NOT NULL DEFAULT 0");
        AccountSql::run(m_database,
            "CREATE TABLE IF NOT EXISTS account_password_verifications(proof_hash VARBINARY(64) PRIMARY KEY,"
            "user_id VARBINARY(34) NOT NULL,phone VARBINARY(32) NOT NULL,product INT NOT NULL,"
            "device VARBINARY(32) NOT NULL,slot INT NOT NULL,expires_utc BIGINT NOT NULL,"
            "INDEX account_password_expiry(expires_utc),FOREIGN KEY(user_id) REFERENCES account_users(user_id)) ENGINE=InnoDB;"
            "UPDATE account_meta SET value=5 WHERE `key`='schema_version'");
    }
    {
        AccountSql version(m_database, "SELECT value FROM account_meta WHERE `key`='schema_version'");
        if (version.step() && version.integer(0) == 5)
        {
            upgradeProductSessions();
        }
    }
    AccountSql release(m_database, "SELECT RELEASE_LOCK(CONCAT(DATABASE(),':account-schema'))");
    if (!release.step() || release.integer(0) != 1) m_database.fail(ACCOUNT_STORAGE_FAILED);
    AccountSql engines(m_database, "SELECT count(*),sum(engine<>'InnoDB') FROM information_schema.tables WHERE table_schema=DATABASE() AND table_name LIKE 'account\\_%'");
    if (!engines.step() || engines.integer(0) != 11 || engines.integer(1) != 0) m_database.fail(ACCOUNT_STORAGE_FAILED);
}

void AccountDatabase::upgradeProductSessions()
{
    // 版本6写入前不允许其他旧服务运行；每个DDL以实际元数据判断是否已完成。
    {
        AccountSql column(m_database, "SELECT count(*) FROM information_schema.columns WHERE table_schema=DATABASE() "
                                      "AND table_name='account_sessions' AND column_name='product'");
        if (column.step() && column.integer(0) == 0)
        {
            AccountSql::run(m_database, "ALTER TABLE account_sessions ADD product INT NOT NULL DEFAULT 0");
        }
    }
    {
        AccountSql foreignKey(m_database, "SELECT count(*) FROM information_schema.referential_constraints WHERE constraint_schema=DATABASE() "
                                          "AND table_name='account_session_tokens' AND constraint_name='account_session_tokens_ibfk_1'");
        if (foreignKey.step() && foreignKey.integer(0) != 0)
        {
            AccountSql::run(m_database, "ALTER TABLE account_session_tokens DROP FOREIGN KEY account_session_tokens_ibfk_1");
        }
    }
    {
        // An unknown old FK could cascade-delete every token when the product=0 parent is removed.
        AccountSql keys(m_database, "SELECT count(*),COALESCE(SUM(constraint_name<>'account_session_tokens_product_fk' "
            "OR column_name<>referenced_column_name OR column_name NOT IN ('user_id','slot','product')),0) "
            "FROM information_schema.key_column_usage WHERE table_schema=DATABASE() "
            "AND table_name='account_session_tokens' AND referenced_table_name='account_sessions'");
        if (!keys.step() || (keys.integer(0) != 0 && keys.integer(0) != 3) || keys.integer(1) != 0)
        {
            m_database.fail(ACCOUNT_STORAGE_FAILED);
            return;
        }
    }
    {
        AccountSql primary(m_database, "SELECT GROUP_CONCAT(column_name ORDER BY seq_in_index) FROM information_schema.statistics "
                                       "WHERE table_schema=DATABASE() AND table_name='account_sessions' AND index_name='PRIMARY'");
        if (!primary.step())
        {
            m_database.fail(ACCOUNT_STORAGE_FAILED);
        }
        else if (primary.text(0) == "user_id,slot")
        {
            AccountSql::run(m_database, "ALTER TABLE account_sessions DROP PRIMARY KEY,ADD PRIMARY KEY(user_id,slot,product)");
        }
        else if (primary.text(0) != "user_id,slot,product")
        {
            m_database.fail(ACCOUNT_STORAGE_FAILED);
        }
    }
    {
        AccountSql unique(m_database, "SELECT count(*) FROM information_schema.statistics WHERE table_schema=DATABASE() "
                                      "AND table_name='account_sessions' AND index_name='token_hash'");
        if (unique.step() && unique.integer(0) != 0)
        {
            AccountSql::run(m_database, "ALTER TABLE account_sessions DROP INDEX token_hash");
        }
    }
    {
        AccountSql invalid(m_database, "SELECT count(*) FROM account_session_tokens WHERE product<=0 OR slot NOT IN (1,2)");
        if (!invalid.step() || invalid.integer(0) != 0)
        {
            m_database.fail(ACCOUNT_STORAGE_FAILED);
        }
    }
    if (!m_database.good())
    {
        return;
    }
    AccountSql::run(m_database,
        "INSERT INTO account_sessions(user_id,slot,product,device,token_hash,generation,expires_utc,updated_utc) "
        "SELECT s.user_id,s.slot,t.product,s.device,t.token_hash,s.generation,LEAST(s.expires_utc,t.expires_utc),s.updated_utc "
        "FROM account_sessions s JOIN account_session_tokens t ON t.user_id=s.user_id AND t.slot=s.slot WHERE s.product=0 "
        "ON DUPLICATE KEY UPDATE product=VALUES(product)");
    {
        AccountSql missing(m_database, "SELECT count(*) FROM account_session_tokens t LEFT JOIN account_sessions s "
                                       "ON s.user_id=t.user_id AND s.slot=t.slot AND s.product=t.product WHERE s.user_id IS NULL");
        if (!missing.step() || missing.integer(0) != 0)
        {
            m_database.fail(ACCOUNT_STORAGE_FAILED);
        }
    }
    if (!m_database.good())
    {
        return;
    }
    // 原product=0只是没有产品归属的旧父槽；所有原token均已找到自身产品父行。
    AccountSql::run(m_database, "DELETE FROM account_sessions WHERE product=0");
    {
        AccountSql unique(m_database, "SELECT count(*) FROM information_schema.statistics WHERE table_schema=DATABASE() "
                                      "AND table_name='account_sessions' AND index_name='token_hash'");
        if (unique.step() && unique.integer(0) == 0)
        {
            AccountSql::run(m_database, "ALTER TABLE account_sessions ADD UNIQUE KEY token_hash(token_hash)");
        }
    }
    {
        AccountSql foreignKey(m_database, "SELECT count(*) FROM information_schema.referential_constraints WHERE constraint_schema=DATABASE() "
                                          "AND table_name='account_session_tokens' AND constraint_name='account_session_tokens_product_fk'");
        if (foreignKey.step() && foreignKey.integer(0) == 0)
        {
            AccountSql::run(m_database, "ALTER TABLE account_session_tokens ADD CONSTRAINT account_session_tokens_product_fk "
                                      "FOREIGN KEY(user_id,slot,product) REFERENCES account_sessions(user_id,slot,product) ON DELETE CASCADE");
        }
    }
    if (m_database.good())
    {
        AccountSql::run(m_database, "UPDATE account_meta SET value=6 WHERE `key`='schema_version'");
    }
}

int32_t AccountDatabase::setMathEnabled(uint32_t product, bool enabled)
{
    if (product == 0 || product > INT32_MAX || (m_mathProducts.count(product) == 0 && m_mathProducts.size() >= 64))
    {
        return ACCOUNT_INVALID;
    }
    m_mathProducts[product] = enabled;
    return ACCOUNT_OK;
}

bool AccountDatabase::mathEnabled(uint32_t product) const
{
    const auto found = m_mathProducts.find(product);
    return m_mathEnabled && (found == m_mathProducts.end() || found->second);
}

void AccountDatabase::setRealtimeClock(bool enabled)
{
    m_realtimeClock = enabled;
}

void AccountDatabase::checkClock(int64_t& utc)
{
    if (m_realtimeClock)
    {
        utc = static_cast<int64_t>(std::time(nullptr));
    }
    if (utc <= 0 || utc > INT64_C(253401696000))
    {
        m_database.fail(ACCOUNT_CLOCK_ERROR);
        return;
    }
    // AccountTransaction已锁定并读取此行；同一事务中不重复查询或写入相同秒。
    if (!m_database.m_transaction || m_database.m_lockedUtc < 0 || m_database.m_lockedUtc > utc)
    {
        m_database.fail(ACCOUNT_CLOCK_ERROR);
        return;
    }
    if (m_database.m_lockedUtc < utc)
    {
        AccountSql write(m_database, "UPDATE account_meta SET value=? WHERE `key`='last_utc' AND value<?");
        write.integer(1, utc);
        write.integer(2, utc);
        write.execute();
        if (m_database.good())
        {
            m_database.m_lockedUtc = utc;
        }
    }
}

void AccountDatabase::checkProduct(uint32_t product)
{
    if (product == 0 || product > INT32_MAX)
    {
        m_database.fail(ACCOUNT_INVALID);
        return;
    }
}

/** 将可信来源映射到设备槽
@param [in] origin 网关提供的来源
@return 电脑或移动设备槽，0表示无效
*/
static int32_t AccountDeviceSlot(const NetInterfaceOrigin& origin)
{
    uint8_t combined = 0;
    for (uint32_t index = 0; index < 16; ++index)
    {
        combined |= origin.m_device[index];
    }
    if (origin.m_endpoint == 0 || origin.m_platform < 1 || origin.m_platform > 3 || combined == 0)
    {
        return 0;
    }
    return origin.m_platform == 1 ? 1 : 2;
}

int32_t AccountDatabase::slot(const NetInterfaceOrigin& origin)
{
    const int32_t value = AccountDeviceSlot(origin);
    if (value == 0) m_database.fail(ACCOUNT_UNAUTHORIZED);
    return value;
}

std::string AccountDatabase::device(const NetInterfaceOrigin& origin)
{
    const char hex[] = "0123456789abcdef";
    std::string result(32, '0');
    for (uint32_t index = 0; index < 16; ++index)
    {
        result[index * 2] = hex[origin.m_device[index] >> 4];
        result[index * 2 + 1] = hex[origin.m_device[index] & 15];
    }
    return result;
}

std::string AccountDatabase::normalizeLogin(const std::string& login)
{
    const size_t begin = login.find_first_not_of(" \t\r\n");
    const size_t end = login.find_last_not_of(" \t\r\n");
    const std::string trimmed = begin == std::string::npos ? "" : login.substr(begin, end - begin + 1);
    if (trimmed.size() < 3 || trimmed.size() > 64)
    {
        m_database.fail(ACCOUNT_INVALID);
        return std::string();
    }
    std::string result = trimmed;
    // 兼容Cook原有64字节和中文登录名；ASCII大小写规则保留，拒绝控制字节和非法UTF8。
    for (size_t index = 0; index < result.size(); ++index)
    {
        const uint8_t first = static_cast<uint8_t>(result[index]);
        if (first < 0x80)
        {
            if (first < 0x20 || first == 0x7f)
            {
                m_database.fail(ACCOUNT_INVALID);
                return std::string();
            }
            continue;
        }
        const uint32_t count = first >= 0xc2 && first <= 0xdf ? 1 : first >= 0xe0 && first <= 0xef ? 2 :
            first >= 0xf0 && first <= 0xf4 ? 3 : 0;
        uint32_t code = count ? first & (0x7f >> (count + 1)) : 0;
        if (count == 0 || result.size() - index - 1 < count)
        {
            m_database.fail(ACCOUNT_INVALID);
            return std::string();
        }
        for (uint32_t next = 0; next < count; ++next)
        {
            const uint8_t byte = static_cast<uint8_t>(result[++index]);
            if ((byte & 0xc0) != 0x80)
            {
                m_database.fail(ACCOUNT_INVALID);
                return std::string();
            }
            code = (code << 6) | (byte & 0x3f);
        }
        if ((count == 1 && code < 0x80) || (count == 2 && code < 0x800) || (count == 3 && code < 0x10000) ||
            code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff))
        {
            m_database.fail(ACCOUNT_INVALID);
            return std::string();
        }
    }
    for (char& value : result)
    {
        if (value >= 'A' && value <= 'Z')
        {
            value = static_cast<char>(value + ('a' - 'A'));
        }
    }
    return result;
}

AccountIdentity AccountDatabase::identity(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product, int64_t utc)
{
    checkProduct(product);
    const int32_t deviceSlot = slot(origin);
    if (!AccountCrypto::isHex(token, 64))
    {
        m_database.fail(ACCOUNT_UNAUTHORIZED);
        return finishIdentity(AccountIdentity());
    }
    if (!m_database.good()) return finishIdentity(AccountIdentity());
    const AccountIdentity result = lookupIdentity(token, origin, product, utc, deviceSlot, false);
    if (result.m_userId.empty()) m_database.fail(ACCOUNT_UNAUTHORIZED);
    return finishIdentity(result);
}

static const char AccountIdentityQuery[] =
    "SELECT u.user_id,u.login,coalesce(u.phone,''),s.generation,t.expires_utc,coalesce(v.until_utc,0),coalesce(v.level,0),"
    "s.device,s.slot,u.password_change_required FROM account_session_tokens t JOIN account_sessions s ON s.user_id=t.user_id AND s.slot=t.slot AND s.product=t.product "
    "JOIN account_users u ON u.user_id=s.user_id LEFT JOIN account_vip v ON v.user_id=s.user_id AND v.product=? "
    "WHERE t.token_hash=? AND t.generation=s.generation AND s.expires_utc>? AND t.product=? AND u.enabled=1";
static const std::string AccountCurrentIdentityQuery = std::string(AccountIdentityQuery) +
    " AND (SELECT value FROM account_meta WHERE `key`='last_utc')=?";

AccountIdentity AccountDatabase::lookupIdentity(const std::string& token, const NetInterfaceOrigin& origin,
    uint32_t product, int64_t utc, int32_t deviceSlot, bool currentSecond)
{
    AccountSql query(m_database, currentSecond ? AccountCurrentIdentityQuery.c_str() : AccountIdentityQuery);
    query.integer(1, product);
    const std::string digest = AccountCrypto::digest(token);
    if (digest.size() != 64)
    {
        m_database.fail(ACCOUNT_UNAVAILABLE);
        return finishIdentity(AccountIdentity());
    }
    query.text(2, digest);
    query.integer(3, utc);
    query.integer(4, product);
    if (currentSecond) query.integer(5, utc);
    if (!query.step() || query.integer(4) <= utc || query.integer(8) != deviceSlot || query.text(7) != device(origin))
    {
        return AccountIdentity();
    }
    AccountIdentity result = {};
    result.m_userId = query.text(0);
    result.m_login = query.text(1);
    result.m_phone = query.text(2);
    result.m_generation = query.text(3);
    result.m_sessionExpires = query.integer(4);
    result.m_vipUntil = query.integer(5);
    result.m_vipLevel = static_cast<int32_t>(query.integer(6));
    result.m_serverUtc = utc;
    result.m_slot = deviceSlot;
    result.m_product = product;
    result.m_passwordChangeRequired = query.integer(9) != 0;
    return finishIdentity(result);
}

AccountIdentity AccountDatabase::issueSession(const std::string& user, const NetInterfaceOrigin& origin, uint32_t product, int64_t utc)
{
    const std::string token = AccountCrypto::randomHex(32);
    const int32_t deviceSlot = slot(origin);
    const std::string deviceValue = device(origin);
    std::string generation;
    std::string previous;
    {
        AccountSql current(m_database, "SELECT device,generation,expires_utc FROM account_sessions WHERE user_id=? AND slot=? AND product=?");
        current.text(1, user);
        current.integer(2, deviceSlot);
        current.integer(3, product);
        if (current.step())
        {
            previous = current.text(1);
            if (current.text(0) == deviceValue && current.integer(2) > utc)
            {
                generation = previous;
            }
        }
    }
    if (generation.empty())
    {
        generation = AccountCrypto::randomHex(16);
        AccountSql revoke(m_database, "DELETE FROM account_session_tokens WHERE user_id=? AND slot=? AND product=?");
        revoke.text(1, user);
        revoke.integer(2, deviceSlot);
        revoke.integer(3, product);
        revoke.execute();
    }
    const std::string digest = AccountCrypto::digest(token);
    if (token.size() != 64 || generation.size() != 32 || digest.size() != 64)
    {
        m_database.fail(ACCOUNT_UNAVAILABLE);
        return finishIdentity(AccountIdentity());
    }
    AccountSql write(
        m_database, "INSERT INTO account_sessions(user_id,slot,device,token_hash,generation,expires_utc,updated_utc,product) VALUES(?,?,?,?,?,?,?,?) "
                    "ON DUPLICATE KEY UPDATE device=VALUES(device),token_hash=VALUES(token_hash),"
                    "generation=VALUES(generation),expires_utc=VALUES(expires_utc),updated_utc=VALUES(updated_utc)");
    write.text(1, user);
    write.integer(2, deviceSlot);
    write.text(3, deviceValue);
    write.text(4, digest);
    write.text(5, generation);
    write.integer(6, utc + 604800);
    write.integer(7, utc);
    write.integer(8, product);
    write.execute();
    AccountSql grant(m_database,
                     "INSERT INTO account_session_tokens(token_hash,user_id,slot,product,generation,expires_utc) VALUES(?,?,?,?,?,?) "
                     "ON DUPLICATE KEY UPDATE "
                     "token_hash=VALUES(token_hash),generation=VALUES(generation),expires_utc=VALUES(expires_utc)");
    grant.text(1, digest);
    grant.text(2, user);
    grant.integer(3, deviceSlot);
    grant.integer(4, product);
    grant.text(5, generation);
    grant.integer(6, utc + 604800);
    grant.execute();
    AccountIdentity result = identity(token, origin, product, utc);
    result.m_token = token;
    if (!previous.empty() && previous != generation)
    {
        result.m_previousGeneration = previous;
    }
    return finishIdentity(result);
}

AccountIdentity AccountDatabase::registerPassword(const std::string& login, const std::string& password, const NetInterfaceOrigin& origin,
                                                  uint32_t product, int64_t utc)
{
    beginOperation();
    if (!m_database.good())
    {
        return finishIdentity(AccountIdentity());
    }

    checkProduct(product);
    slot(origin);
    if (password.size() < 8 || password.size() > 128 ||
        std::find_if(password.begin(), password.end(),
                     [](char c)
                     {
                         return static_cast<uint8_t>(c) < 32 || c == 127;
                     }) != password.end())
    {
        m_database.fail(ACCOUNT_INVALID);
        return finishIdentity(AccountIdentity());
    }
    const std::string id = "u_" + AccountCrypto::randomHex(16);
    const std::string name = login.empty() ? "a" + AccountCrypto::randomHex(8) : normalizeLogin(login);
    const std::string saltValue = AccountCrypto::randomHex(16);
    if (!m_database.good())
    {
        return finishIdentity(AccountIdentity());
    }
    const std::string hash = AccountCrypto::password(password, saltValue);
    if (id.size() != 34 || name.size() < 3 || saltValue.size() != 32 || hash.size() != 64)
    {
        m_database.fail(ACCOUNT_UNAVAILABLE);
        return finishIdentity(AccountIdentity());
    }
    AccountTransaction transaction(m_database);
    checkClock(utc);
    AccountSql insert(
        m_database, "INSERT INTO account_users(user_id,login,password_salt,password_hash,iterations,created_utc) VALUES(?,?,?,?,100000,?)");
    insert.text(1, id);
    insert.text(2, name);
    insert.text(3, saltValue);
    insert.text(4, hash);
    insert.integer(5, utc);
    insert.execute();
    AccountIdentity result = issueSession(id, origin, product, utc);
    transaction.commit();
    return finishIdentity(result);
}

AccountIdentity AccountDatabase::loginPassword(const std::string& login, const std::string& password, const NetInterfaceOrigin& origin,
                                               uint32_t product, int64_t utc)
{
    beginOperation();
    if (!m_database.good())
    {
        return finishIdentity(AccountIdentity());
    }

    checkProduct(product);
    slot(origin);
    const std::string name = normalizeLogin(login);
    std::string id;
    std::string saltValue = "account-missing-user-dummy-salt-v2";
    std::string stored;
    {
        AccountSql query(m_database,
                         "SELECT user_id,password_salt,password_hash FROM account_users WHERE login=? AND enabled=1 AND iterations=100000");
        query.text(1, name);
        if (query.step())
        {
            id = query.text(0);
            saltValue = query.text(1);
            stored = query.text(2);
        }
    }
    if (!m_database.good())
    {
        return finishIdentity(AccountIdentity());
    }
    if (password.empty() || password.size() > 1024)
    {
        m_database.fail(ACCOUNT_UNAUTHORIZED);
        return finishIdentity(AccountIdentity());
    }
    const std::string derived = AccountCrypto::password(password, saltValue);
    if (derived.size() != 64)
    {
        m_database.fail(ACCOUNT_UNAVAILABLE);
        return finishIdentity(AccountIdentity());
    }
    if (id.empty() || !AccountCrypto::equal(derived, stored))
    {
        m_database.fail(ACCOUNT_UNAUTHORIZED);
        return finishIdentity(AccountIdentity());
    }
    AccountTransaction transaction(m_database);
    checkClock(utc);
    AccountSql verified(m_database, "SELECT user_id FROM account_users WHERE user_id=? AND password_hash=? AND enabled=1 AND iterations=100000");
    verified.text(1, id);
    verified.text(2, stored);
    if (!verified.step())
    {
        m_database.fail(ACCOUNT_UNAUTHORIZED);
        return finishIdentity(AccountIdentity());
    }
    AccountIdentity result = issueSession(id, origin, product, utc);
    transaction.commit();
    return finishIdentity(result);
}

AccountIdentity AccountDatabase::state(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product, int64_t utc,
                                       bool requireVip)
{
    beginOperation();
    if (!m_database.good())
    {
        return finishIdentity(AccountIdentity());
    }

    // 单条自动提交查询从同一InnoDB快照核对已提交的秒、会话和本产品权益。
    const int64_t sample = m_realtimeClock ? static_cast<int64_t>(std::time(nullptr)) : utc;
    const int32_t deviceSlot = AccountDeviceSlot(origin);
    if (m_snapshotReads && sample > 0 && sample <= INT64_C(253401696000) && deviceSlot != 0 &&
        product > 0 && product <= INT32_MAX && AccountCrypto::isHex(token, 64))
    {
        const AccountIdentity current = lookupIdentity(token, origin, product, sample, deviceSlot, true);
        if (!m_database.good()) return finishIdentity(AccountIdentity());
        if (!current.m_userId.empty() && (!m_realtimeClock || static_cast<int64_t>(std::time(nullptr)) == sample))
        {
            checkCancellation();
            if (requireVip && (current.m_vipLevel <= 0 || current.m_vipUntil <= sample))
                m_database.fail(ACCOUNT_VIP_REQUIRED);
            return finishIdentity(current);
        }
    }
    // 时间推进、回拨或身份未命中时，在事务内重新取时并保留原有错误和回滚语义。
    AccountTransaction transaction(m_database);
    checkClock(utc);
    AccountIdentity result = identity(token, origin, product, utc);
    if (requireVip && m_database.good() && (result.m_vipLevel <= 0 || result.m_vipUntil <= utc))
    {
        // 到期拒绝也保存已观察到的时间，不能因随后时钟回拨重新放行。
        transaction.commit();
        m_database.fail(ACCOUNT_VIP_REQUIRED);
        return finishIdentity(AccountIdentity());
    }
    transaction.commit();
    return finishIdentity(result);
}

AccountIdentity AccountDatabase::refresh(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product, int64_t utc)
{
    beginOperation();
    if (!m_database.good())
    {
        return finishIdentity(AccountIdentity());
    }

    AccountTransaction transaction(m_database);
    checkClock(utc);
    AccountIdentity result = identity(token, origin, product, utc);
    if (!m_database.good())
    {
        return finishIdentity(result);
    }
    const std::string next = AccountCrypto::randomHex(32);
    const std::string digest = AccountCrypto::digest(next);
    if (next.size() != 64 || digest.size() != 64)
    {
        m_database.fail(ACCOUNT_UNAVAILABLE);
        return finishIdentity(result);
    }
    AccountSql parent(m_database, "UPDATE account_sessions SET token_hash=?,expires_utc=?,updated_utc=? "
        "WHERE user_id=? AND slot=? AND product=? AND generation=?");
    parent.text(1, digest);
    parent.integer(2, utc + 604800);
    parent.integer(3, utc);
    parent.text(4, result.m_userId);
    parent.integer(5, result.m_slot);
    parent.integer(6, product);
    parent.text(7, result.m_generation);
    parent.execute();
    if (m_database.good() && m_database.m_changes != 1)
    {
        m_database.fail(ACCOUNT_UNAUTHORIZED);
    }
    AccountSql grant(m_database, "UPDATE account_session_tokens SET token_hash=?,expires_utc=? "
        "WHERE token_hash=? AND user_id=? AND slot=? AND product=? AND generation=?");
    grant.text(1, digest);
    grant.integer(2, utc + 604800);
    grant.text(3, AccountCrypto::digest(token));
    grant.text(4, result.m_userId);
    grant.integer(5, result.m_slot);
    grant.integer(6, product);
    grant.text(7, result.m_generation);
    grant.execute();
    if (m_database.good() && m_database.m_changes != 1)
    {
        m_database.fail(ACCOUNT_UNAUTHORIZED);
    }
    result.m_token = next;
    result.m_sessionExpires = utc + 604800;
    transaction.commit();
    return finishIdentity(result);
}

AccountIdentity AccountDatabase::logout(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product, int64_t utc)
{
    beginOperation();
    AccountIdentity result;
    if (!m_database.good())
    {
        return finishIdentity(result);
    }
    checkProduct(product);
    const int32_t deviceSlot = slot(origin);
    if (!AccountCrypto::isHex(token, 64))
    {
        m_database.fail(ACCOUNT_UNAUTHORIZED);
        return finishIdentity(result);
    }
    AccountTransaction transaction(m_database);
    checkClock(utc);
    {
        AccountSql current(m_database, "SELECT t.user_id,t.generation,t.product,s.device,t.slot,s.generation "
                                       "FROM account_session_tokens t JOIN account_sessions s "
                                       "ON s.user_id=t.user_id AND s.slot=t.slot AND s.product=t.product WHERE t.token_hash=?");
        current.text(1, AccountCrypto::digest(token));
        if (!current.step())
        {
            // 重复退出的旧token不再关联任何有效槽，不能退出后来旋转出的会话。
            transaction.commit();
            return finishIdentity(result);
        }
        if (current.integer(2) != product || current.integer(4) != deviceSlot || current.text(3) != device(origin))
        {
            m_database.fail(ACCOUNT_UNAUTHORIZED);
            return finishIdentity(result);
        }
        if (current.text(1) != current.text(5))
        {
            transaction.commit();
            return finishIdentity(result);
        }
        result.m_userId = current.text(0);
        result.m_generation = current.text(1);
        result.m_previousGeneration = result.m_generation;
        result.m_slot = deviceSlot;
        result.m_product = product;
    }
    AccountSql remove(m_database, "DELETE FROM account_sessions WHERE user_id=? AND slot=? AND product=? AND generation=?");
    remove.text(1, result.m_userId);
    remove.integer(2, deviceSlot);
    remove.integer(3, product);
    remove.text(4, result.m_generation);
    remove.execute();
    transaction.commit();
    return finishIdentity(result);
}