#pragma once
#include "AccountDatabaseTypes.h"
#include "AccountSqlContext.h"

// 服务端内部RAII语句，动态字段全部绑定，不拼接用户输入到SQL。
class AccountSql
{
  public:
    /** 编译固定SQL
    @param [in] database 当前工作线程独占连接
    @param [in] sql 静态SQL文字
    @param [in] phase 可空的固定阶段名，事务控制必须明确标注
    */
    AccountSql(AccountSqlContext& database, const char* sql, const char* phase = nullptr);

    /** finalize，无异常
    */
    ~AccountSql();

    /** 绑定文本且复制字节
    @param [in] index 1开始
    @param [in] value 不超过1MiB
    */
    void text(int32_t index, const std::string& value);

    /** 绑定完整64位整数
    @param [in] index 位置
    @param [in] value 数值
    */
    void integer(int32_t index, int64_t value);

    /** 下一行或完成，数据库错误记录到首个结果；不泄漏原SQL/绑定值
    @return 有行true，完成false
    */
    bool step();

    /** 要求无返回行的写操作完成
    */
    void execute();

    /** 拷贝当前行文本，NULL映射为空
    @param [in] column 0开始
    @return 字节串
    */
    std::string text(int32_t column) const;

    /** 完整64位列
    @param [in] column 0开始
    @return 数值
    */
    int64_t integer(int32_t column) const;

    /** 不含动态参数的固定SQL批次
    @param [in] database 连接
    @param [in] sql 固定SQL
    */
    static void run(AccountSqlContext& database, const char* sql);

    /** 转换MySQL错误，不输出SQL、密码或数据库内文本
    @param [in,out] database 当前操作的首个错误
    @param [in] result 底层操作是否成功
    @param [in] phase 固定阶段名称
    */
    static void check(AccountSqlContext& database, bool result, const char* phase = "sql");

  private:
    /** 禁止复制语句
    @param [in] other 独占对象
    */
    AccountSql(const AccountSql& other);

    /** 禁止赋值
    @param [in] other 独占对象
    @return 不可调用
    */
    AccountSql& operator=(const AccountSql& other);

  private:
    AccountSqlContext& m_database;
    std::shared_ptr<MysqlCppPrepareStatement> m_statement;
    std::shared_ptr<MysqlCppResultSet> m_rows;
    bool m_executed;
    bool m_query;
    const char* m_phase;
};

class AccountTransaction
{
  public:
    /** InnoDB事务锁定账号元数据行，跨服务进程串行提交；锁超时明确BUSY
    @param [in] database 连接
    */
    explicit AccountTransaction(AccountSqlContext& database);

    /** 未commit自动ROLLBACK，包括异常与提前返回
    */
    ~AccountTransaction();

    /** 成功持久化后才解除回滚责任
    */
    void commit();

  private:
    /** 禁止复制事务
    @param [in] other 独占对象
    */
    AccountTransaction(const AccountTransaction& other);

    /** 禁止赋值
    @param [in] other 独占对象
    @return 不可调用
    */
    AccountTransaction& operator=(const AccountTransaction& other);

  private:
    AccountSqlContext& m_database;
    bool m_started;
    bool m_committed;
};