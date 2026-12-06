#pragma once
#include "MysqlCppConfig.h"
#include "MysqlCppMacro.h"
#include "MysqlCppExecuteResult.h"
#include "MysqlCppResultSet.h"
#include "MysqlCppPrepareStatement.h"
#include <memory>
#include <stdint.h>
#include <string>

/** MySQL连接封装，隐藏mysql-connector-cpp底层类型，提供连接、查询、更新和事务操作
*/
class MysqlCppAPI MysqlCpp
{
public:
    /** 构造函数，只做成员变量默认值初始化，不获取驱动也不连接服务器
    */
    MysqlCpp();

    /** 析构函数，兜底关闭当前MySQL连接，重复uninit安全
    */
    ~MysqlCpp();

public:
    /** 在初始化前复制连接配置，uninit 后可以重新配置
    @param [in] config 主机、认证、选库、自动提交、重连及超时参数
    @return 保存成功返回 true，已初始化或连接参数非法返回 false 并保留已有配置
    */
    bool configure(const MysqlCppConfig& config);

    /** 使用保存的配置建连，尚未配置时使用默认参数，必要时自动初始化驱动
    @return 成功返回 true，失败原因见 lastError
    */
    bool connect();

    /** 在启动工作线程前取得并发布本模块的驱动，可重复调用
    @return 驱动可用返回 true；其他线程正在首次初始化或驱动失败返回 false，可重试
    */
    static bool initializeDriver();

    /** 初始化MySQL驱动入口，可在connect前显式调用，也会在首次connect时自动触发
    @return 返回true表示底层驱动入口获取成功
    */
    bool init();

    /** 反初始化MySQL连接对象，关闭当前连接并清空驱动状态
    */
    void uninit();

    /** 判断当前对象是否已经完成初始化
    @return 返回true表示已经成功调用init
    */
    bool isInit() const;

    /** 使用指定地址、端口、账号和密码，不自动选择数据库
    @param [in] ip MySQL服务器IP或域名
    @param [in] port MySQL端口
    @param [in] account 登录账号
    @param [in] password 登录密码
    @return 返回是否连接成功
    */
    bool connect(const std::string& ip,
                 int32_t port,
                 const std::string& account,
                 const std::string& password);

    /** 按完整配置建立连接，连接成功后会按配置选择数据库和设置自动提交
    @param [in] config 连接配置
    @return 返回是否连接成功
    */
    bool connect(const MysqlCppConfig& config);

    /** 关闭当前连接，重复调用安全
    */
    void close();

    /** 关闭原会话，以保存的配置建立新会话；原会话未提交的事务随断开而回滚
    @return 返回是否重连成功
    */
    bool reconnect();

    /** 检测当前连接是否仍可用，失败时不会抛异常
    @return 返回连接是否可访问MySQL服务器
    */
    bool ping() const;

    /** 检测本对象是否持有可用连接对象
    @return 返回当前连接对象是否存在且底层认为有效
    */
    bool isConnected() const;

    /** 获取最近一次失败原因
    @return 返回错误文本，成功后通常为空字符串
    */
    std::string lastError() const;

    /** 先切换数据库，再设置自动提交策略。第二步失败时，已切换的库仍是当前库，重连也使用该库。
    @param [in] dbName 原始数据库名，不含 NUL；名称中的反引号由本库编码
    @param [in] autoCommit 是否自动提交事务
    @return 返回是否选择成功
    */
    bool selectDb(const std::string& dbName, bool autoCommit = false);

    /** 创建预处理语句，等同于 prepare
    @param [in] sqlString 带占位符的SQL语句
    @return 返回预处理语句对象，准备失败时用 isValid 和 lastError 检查原因
    */
    std::shared_ptr<MysqlCppPrepareStatement> preparedStatementCreator(const std::string& sqlString);

    /** 创建预处理语句
    @param [in] sqlString 带占位符的SQL语句
    @return 返回预处理语句对象，准备失败时用 isValid 和 lastError 检查原因
    */
    std::shared_ptr<MysqlCppPrepareStatement> prepare(const std::string& sqlString);

    /** 执行一次 SQL，根据服务端返回的列信息决定是否交付结果集
    @param [in] statement 已绑定参数的预处理语句
    @param [in] isCommit 执行后是否提交事务
    @return 查询SQL返回结果集，非查询SQL返回空结果集
    */
    std::shared_ptr<MysqlCppResultSet> execute(const std::shared_ptr<MysqlCppPrepareStatement>& statement, bool isCommit = true);

    /** 执行查询SQL并返回结果集
    @param [in] statement 已绑定参数的预处理语句
    @param [in] isCommit 执行后是否提交事务
    @return 返回结果集，执行失败时返回无效结果集
    */
    std::shared_ptr<MysqlCppResultSet> query(const std::shared_ptr<MysqlCppPrepareStatement>& statement, bool isCommit = true);

    /** 执行 INSERT/UPDATE/DELETE 等非查询 SQL，已知返回列的语句会在发送前被拒绝
    @param [in] statement 已绑定参数的预处理语句
    @param [in] isCommit 执行后是否提交事务
    @return 返回行数、会话自增 ID 及错误信息。执行或请求的提交失败时，行数和 ID 均为 0
    */
    MysqlCppExecuteResult executeUpdate(const std::shared_ptr<MysqlCppPrepareStatement>& statement, bool isCommit = true);

    /** 为库内作用域事务开启事务并记录其所属会话
    @param [out] execution 仅填写弱会话标识，失败时该标识为空
    @return 已切换到手动提交时返回 true
    */
    bool beginScopedTransaction(MysqlCppExecution& execution);

    /** 开启事务，会把当前连接切到非自动提交
    @return 返回是否开启成功
    */
    bool beginTransaction();

    /** 提交当前事务
    @return 返回是否提交成功
    */
    bool commit();

    /** 回滚当前事务
    @return 返回是否回滚成功
    */
    bool rollback();

    /** 执行mysql命令行导入SQL文件
    @param [in] sqlPath SQL文件路径
    @param [in] host 非空 MySQL 主机，遵循 setEndpoint 的地址规则，IPv6 可带方括号
    @param [in] user 登录账号
    @param [in] password 登录密码
    @param [in] database 目标数据库名
    */
    void importSql(const std::string& sqlPath,
                   const std::string& host,
                   const std::string& user,
                   const std::string& password,
                   const std::string& database);

    /** 用 mysqldump 导出一个数据库，端口取当前连接配置
    @param [in] sqlPath 导出文件保存路径
    @param [in] host 非空 MySQL 主机，遵循 setEndpoint 的地址规则，IPv6 可带方括号
    @param [in] user 登录账号
    @param [in] password 登录密码
    @param [in] exportData 数据库名，按一个独立参数传递
    */
    void exportSql(const std::string& sqlPath,
                   const std::string& host,
                   const std::string& user,
                   const std::string& password,
                   const std::string& exportData);

    /** 导出指定数据库中的一张表，结果通过 lastError 查询
    @param [in] sqlPath SQL 输出路径，已存在的文件会被覆盖
    @param [in] host 非空服务器主机，格式同 setEndpoint。端口取保存的配置，默认 3306
    @param [in] user 登录账号
    @param [in] password 登录密码
    @param [in] database 数据库名
    @param [in] table 表名，空串表示整个数据库
    */
    void exportSql(const std::string& sqlPath, const std::string& host, const std::string& user,
        const std::string& password, const std::string& database, const std::string& table);

    /** 设置自动提交状态
    @param [in] autoCommit true表示每条SQL自动提交，false表示由调用方显式提交或回滚
    */
    void setAutoCommit(bool autoCommit);

protected:
    /** 内部连接有效性检查
    @return 返回当前连接是否可继续执行SQL
    */
    bool check() const;

    /** 检查连接与预处理语句的归属并记录错误。
    @param [in] statement 本次准备执行的语句
    @return 当前连接拥有该有效语句时返回 true
    */
    bool checkStatement(const std::shared_ptr<MysqlCppPrepareStatement>& statement);

    /** 保存最近一次错误文本
    @param [in] error 错误文本，传空字符串表示清空错误
    */
    void setLastError(const std::string& error);

    /** 查询当前连接最后一次INSERT产生的自增ID
    @return 返回自增ID，没有或查询失败时返回0
    */
    uint64_t queryLastInsertId() const;

private:
    /** 检查连接与预处理语句的归属并记录错误。
    @param [in] statement 本次准备执行的语句
    @param [in,out] execution 当前调用的上下文，成功时填入借用语句
    @return 当前连接拥有该有效语句时返回 true
    */
    bool selectStatement(const std::shared_ptr<MysqlCppPrepareStatement>& statement, MysqlCppExecution& execution);

    /** 执行事务控制命令并记录驱动错误
    @param [in] command 库内固定的 SQL 命令
    @param [in] failure 捕获非 SQL 异常时记录的诊断
    @return 服务端接受命令时返回 true
    */
    bool executeControl(const char* command, const char* failure);

    /** 获取内部同步调用所用的会话快照，供语句、结果与作用域事务校验归属
    @return 仅在库实现中定义的借用上下文，关闭或重连使原会话标识失效
    */
    MysqlCppExecution currentExecution() const;

    /** 禁止拷贝构造，避免多个对象同时释放同一底层连接
    @param [in] other 另一个MySQL连接对象
    */
    MysqlCpp(const MysqlCpp& other);

    /** 禁止赋值，避免多个对象同时释放同一底层连接
    @param [in] other 另一个MySQL连接对象
    @return 不会被调用
    */
    MysqlCpp& operator=(const MysqlCpp& other);

private:
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable:4251)
#endif
    // 仅当前连接持有的会话标识；关闭和重连使已借出的语句、结果和事务同时失效。
    std::shared_ptr<unsigned char> m_session;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 本类拥有的连接句柄，由 close 释放
    void* m_con;
    // 当前对象是否已经完成init
    bool m_isInit;
    // 最近一次成功或尝试连接使用的配置，用于重连和恢复数据库设置
    MysqlCppConfig m_config;
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable:4251)
#endif
    // 最近一次操作失败时的错误信息
    std::string m_lastError;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
};