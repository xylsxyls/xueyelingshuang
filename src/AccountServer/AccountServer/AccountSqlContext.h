#pragma once
#include "AccountServiceTypes.h"
#include "MysqlCpp/MysqlCppAPI.h"
#include <map>
#include <memory>
#include <string>

// 当前工作执行者独占的连接及首个错误；失败后全部SQL短路，commit拒绝。
struct AccountSqlContext
{
    MysqlCpp m_handle;
    bool m_connected;
    int32_t m_changes;
    int32_t m_result;
    // 存活的RAII语句数，归零后才允许关闭失效连接
    uint32_t m_statements;
    // 当前AccountTransaction尚未结束
    bool m_transaction;
    // 仅当前事务持锁时有效的权威时间，避免再次读取同一行
    int64_t m_lockedUtc;
    // 每连接最多32条无参数语句；不缓存用户绑定值或业务授权结果
    std::map<std::string, std::shared_ptr<MysqlCppPrepareStatement>> m_prepared;
    // 仅命令号，不保存请求参数
    uint32_t m_operation;
    // 所属执行线程编号，宿主另输出worker索引映射
    uint32_t m_executor;
    AccountCancellation m_cancellation;
    void* m_cancellationContext;

  public:
    /** 初始化为空连接和成功状态
    */
    AccountSqlContext();

    /** 保存本操作首个错误，后续错误不覆盖它
    @param [in] result AccountResult
    */
    void fail(int32_t result);

    /** 检查是否仍可执行数据库操作
    @return 是否没有错误且连接有效
    */
    bool good() const;

    /** 标记不可继续使用，最后一个语句释放后才关闭底层连接
    */
    void discard();

    /** 脱敏阶段诊断，不接收SQL或业务参数
    @param [in] phase 固定阶段文字
    @param [in] code 原始MySQL码，未知0
    @param [in] outcome 固定处理结果
    */
    void diagnose(const char* phase, int32_t code, const char* outcome) const;
};