#pragma once
#include "HiRedisConfig.h"
#include "HiRedisMacro.h"
#include <atomic>
#include <memory>
#include <stdint.h>
#include <string>

class HiRedis;
class HiRedisPoolGeneration;

/** 多线程共享的连接池。每份借用独占一个会话；init、close、uninit 由管理方串行调用
*/
class HiRedisAPI HiRedisConnectionPool
{
public:
    /** 构造未初始化的池
    */
    HiRedisConnectionPool();

    /** 关闭池。须先结束调用池方法的线程，已有借用可在池析构后释放
    */
    ~HiRedisConnectionPool();

    /** 使用配置的预建数及总上限初始化；已打开时成功返回并沿用原配置
    @param [in] config 创建或恢复会话时使用的配置，本次初始化按值保存
    @return 是否成功，池已打开时也返回 true
    */
    bool init(const HiRedisConfig& config = HiRedisConfig());

    /** 同 init(config)，用 error 输出本次失败原因，成功时清空
    @param [in] config 创建或恢复会话时使用的配置，本次初始化按值保存
    @param [out] error 本次调用的错误文本，成功时清空；并发调用使用各自的字符串
    @return 是否成功，池已打开时也返回 true
    */
    bool init(const HiRedisConfig& config, std::string& error);

    /** 用正数 connectionCount 同时指定预建数和总上限
    @param [in] config 创建或恢复会话时使用的配置，本次初始化按值保存
    @param [in] connectionCount 固定池的正连接数
    @return 是否成功，池已打开时也返回 true
    */
    bool init(const HiRedisConfig& config, size_t connectionCount);

    /** 初始化固定池，用 error 输出本次失败原因，成功时清空
    @param [in] config 创建或恢复会话时使用的配置，本次初始化按值保存
    @param [in] connectionCount 固定池的正连接数
    @param [out] error 本次调用的错误文本，成功时清空；并发调用使用各自的字符串
    @return 是否成功，池已打开时也返回 true
    */
    bool init(const HiRedisConfig& config, size_t connectionCount, std::string& error);

    /** 关闭空闲会话并唤醒等待者，已借出的会话在最后一份借用释放时关闭
    */
    void uninit();

    /** 关闭当前一代连接池，等同于 uninit
    */
    void close();

    /** 在配置的等待期限内独占借用连接，失败返回空
    @return 独占使用的会话，失败返回空
    */
    std::shared_ptr<HiRedis> acquire();

    /** 按配置的等待期限借用，用 error 输出本次失败原因，成功时清空
    @param [out] error 本次调用的错误文本，成功时清空；并发调用使用各自的字符串
    @return 独占使用的会话，失败返回空
    */
    std::shared_ptr<HiRedis> acquire(std::string& error);

    /** timeoutMs 仅限定等待名额的毫秒数；零立即尝试，负数无限等待
    @param [in] timeoutMs 等待名额的毫秒数，零立即尝试，负数无限等待
    @return 独占使用的会话，失败返回空
    */
    std::shared_ptr<HiRedis> acquire(int32_t timeoutMs);

    /** 在指定期限内借用，用 error 输出本次失败原因，成功时清空
    @param [out] error 本次调用的错误文本，成功时清空；并发调用使用各自的字符串
    @param [in] timeoutMs 等待名额的毫秒数，零立即尝试，负数无限等待
    @return 独占使用的会话，失败返回空
    */
    std::shared_ptr<HiRedis> acquire(int32_t timeoutMs, std::string& error);

    /** 扫描空闲槽位并返回观测数量；并发期间仅供监控
    @return 观测到的空闲会话数
    */
    size_t availableCount();

    /** 返回已建会话数，含外借及空闲会话，未完成的建连不计入
    @return 已建会话数，包括本代外借会话
    */
    size_t totalCount();

private:
    /** 验证容量并一次性发布完整的一代连接
    @param [in] config 创建或恢复会话时使用的配置，本次初始化按值保存
    @param [in] minimum 预建数和空闲保留数，可为零
    @param [in] maximum 总连接上限，-1 表示按需增长
    @param [out] error 本次调用的错误文本，成功时清空；并发调用使用各自的字符串
    @return 是否成功发布池或已有打开的池
    */
    bool initRange(const HiRedisConfig& config, size_t minimum, int64_t maximum, std::string& error);

    /** 绑定本次池代次，按默认或显式期限执行借用
    @param [out] error 本次调用的错误文本，成功时清空；并发调用使用各自的字符串
    @param [in] timeoutMs 等待名额的毫秒数，零立即尝试，负数无限等待
    @param [in] useDefault 为 true 时采用配置的借用等待期限
    @return 独占使用的会话，失败返回空
    */
    std::shared_ptr<HiRedis> acquireImpl(bool useDefault, int32_t timeoutMs, std::string& error);

    /** 固定当前槽位并取得独立的代次引用
    @return 本次操作持有的池代次，尚未发布时为空
    */
    std::shared_ptr<HiRedisPoolGeneration> snapshot();

    /** 连接池独占其发布状态，禁止复制
    @param [in] other 禁止复制的源池
    */
    HiRedisConnectionPool(const HiRedisConnectionPool& other) = delete;

    /** 连接池独占其发布状态，禁止赋值
    @param [in] other 禁止复制的源池
    @return 禁用的操作，不会执行
    */
    HiRedisConnectionPool& operator=(const HiRedisConnectionPool& other) = delete;

private:
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable:4251)
#endif
    // 当前向借用方发布的槽号。
    std::atomic<uint32_t> m_current;
    // 正在复制对应槽位引用的读者数量。
    std::atomic<uint32_t> m_readers[2];
    // 管理方仅改写未发布且无读者的槽位，借用独立持有所属代次。
    std::shared_ptr<HiRedisPoolGeneration> m_generations[2];
#ifdef _MSC_VER
#pragma warning(pop)
#endif
};