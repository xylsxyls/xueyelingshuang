#pragma once
#include "MysqlCppConfig.h"
#include "MysqlCppMacro.h"
#include <memory>
#include <stdint.h>
#include <string>

class MysqlCpp;
struct MysqlCppPoolLifetime;

/** MySQL连接池，init 与其他池成员调用错开；初始化后可多线程借还，关闭由生命周期管理线程发起。借用独占会话，最后一个 shared_ptr 释放时自动归还
*/
class MysqlCppAPI MysqlCppConnectionPool
{
public:
    /** 构造函数，只做成员变量默认值初始化，不创建连接
    */
    MysqlCppConnectionPool();

    /** 析构函数，会兜底关闭连接池，调用方仍应在退出前主动调用uninit
    */
    ~MysqlCppConnectionPool();

public:
    /** 按配置的空闲目标和总量上限初始化，默认预建一个、最多一个
    @param [in] config 包含连接参数及 m_poolMinConnections、m_poolMaxConnections
    @return 成功或已初始化时为 true，范围无效、仍有旧借用或资源不足时为 false
    */
    bool init(const MysqlCppConfig& config = MysqlCppConfig());

    /** 按配置初始化，并写入本次调用的诊断
    @param [in] config 初始化配置
    @param [out] error 失败原因，成功时清空
    @return 初始化是否成功
    */
    bool init(const MysqlCppConfig& config, std::string& error);

    /** 初始化连接池，已经初始化时直接返回true，不会重建已有连接
    @param [in] config 每个连接使用的MySQL配置
    @param [in] connectionCount 需要创建的连接数量
    @return 返回是否全部连接创建成功
    */
    bool init(const MysqlCppConfig& config, size_t connectionCount);

    /** 初始化固定容量的连接池，并取得本次诊断
    @param [in] config 连接配置
    @param [in] connectionCount 正的固定连接数
    @param [out] error 失败原因，成功时清空
    @return 初始化是否成功
    */
    bool init(const MysqlCppConfig& config, size_t connectionCount, std::string& error);

    /** 停止借用并唤醒等待者，关闭空闲连接，外借连接在最后一个引用释放时关闭，可重复调用
    */
    void uninit();

    /** 关闭连接池，立即释放空闲连接，外借连接仍可使用到归还
    */
    void close();

    /** 使用初始化配置中的等待期限获取连接
    @return 成功时持有独占使用的连接，否则为空
    */
    std::shared_ptr<MysqlCpp> acquire();

    /** 按配置的等待时间借用，并取得独立的错误文本
    @param [out] error 本次失败原因，成功时清空
    @return 独占使用的连接，失败返回空指针
    */
    std::shared_ptr<MysqlCpp> acquire(std::string& error);

    /** 获取一个可用连接
    @param [in] timeoutMs 本次等待名额的毫秒数，0 表示立即返回，负数持续等待
    @return 返回连接对象，超时或连接池未初始化时返回空shared_ptr
    */
    std::shared_ptr<MysqlCpp> acquire(int32_t timeoutMs);

    /** 指定本次等待期限并取得本次诊断
    @param [in] timeoutMs 等待名额的毫秒数，0 立即尝试，负数持续等待
    @param [out] error 失败原因，成功时清空
    @return 成功取得的连接，失败返回空指针
    */
    std::shared_ptr<MysqlCpp> acquire(int32_t timeoutMs, std::string& error);

    /** 获取当前空闲连接数量
    @return 返回逐槽观察到的空闲数，并发借还时可变化
    */
    size_t availableCount();

    /** 获取连接池总连接数量
    @return 返回空闲数与外借数之和，包含关闭后仍未归还的连接，不包含正在建连的预占名额
    */
    size_t totalCount();

private:
    /** 按统一的固定或弹性边界构造池
    @param [in] config 每个连接使用的参数
    @param [in] minimum 预建数量及空闲目标
    @param [out] error 本次调用诊断，成功时清空
    @param [in] maximum 已创建及建连中的总名额上限，SIZE_MAX 表示无配置上限
    @return 是否初始化成功
    */
    bool initRange(const MysqlCppConfig& config, size_t minimum, size_t maximum, std::string& error);

    /** 禁止拷贝构造，避免多个连接池同时管理同一批连接
    @param [in] other 另一个连接池对象
    */
    MysqlCppConnectionPool(const MysqlCppConnectionPool& other);

    /** 禁止赋值，避免多个连接池同时管理同一批连接
    @param [in] other 另一个连接池对象
    @return 不会被调用
    */
    MysqlCppConnectionPool& operator=(const MysqlCppConnectionPool& other);

private:
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable:4251)
#endif
    // 本代状态，借用独立延长其寿命；仅由独占的初始化操作更换。
    std::shared_ptr<MysqlCppPoolLifetime> m_lifetime;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
};