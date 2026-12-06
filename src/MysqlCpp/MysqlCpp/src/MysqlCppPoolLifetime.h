#pragma once
#include "MysqlCppConfig.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>
#include <chrono>
#include <memory>

class MysqlCpp;

/** 一代连接池的独立状态，由池和外借连接共同持有 */
struct MysqlCppPoolLifetime
{
    /** 分配固定数量的空闲槽；额外的活动连接只占名额
    @param [in] config 这一代连接使用的配置
    @param [in] minimum 可缓存的连接数
    @param [in] maximum 总名额，SIZE_MAX 对应不限制配置上限
    */
    MysqlCppPoolLifetime(const MysqlCppConfig& config, size_t minimum, size_t maximum);

    /** 释放初始化失败时已预建的连接，以及本代剩余的空闲连接 */
    ~MysqlCppPoolLifetime();

    /** 检查实际目标平台的原子能力和本地等待后端
    @return 全部可用时返回 true
    */
    bool supported() const;

    /** 观察当前空闲槽的数量；并发借还时是逐槽采样
    @return 本次观察到的空闲连接数
    */
    size_t availableCount() const;

    /** 争用一个空闲连接或建连名额
    @param [out] connection 成功取得的独占连接，否则为空
    @param [out] error 实际建连失败时记录原因
    @return 已取得连接或操作失败返回 true；池满返回 false
    */
    bool tryTake(MysqlCpp*& connection, std::string& error);

    /** 归还或关闭一条已计数的连接
    @param [in] connection 本次独占的非空连接
    @param [in] reusable 会话是否可继续借出
    */
    void release(MysqlCpp* connection, bool reusable);

    /** 删除一条连接，然后归还总数与建连名额
    @param [in] connection 从槽中取走或外借的非空连接
    */
    void discard(MysqlCpp* connection);

    /** 停止借用，释放空闲连接并通知全部等待者 */
    void close();

    /** 为已登记的等待者发布一次重新检查名额的通知
    @return 本次是否发布了新许可
    */
    bool notifyOne();

    /** 等待池状态变化；登记后重新检查以覆盖归还先于睡眠的情况
    @param [in] deadline 整次借用的单调时钟截止点，空指针持续等待
    @param [out] error 超时或等待系统错误
    @return 可重试借用返回 true
    */
    bool waitForChange(const std::chrono::steady_clock::time_point* deadline, std::string& error);

    // 只读连接参数；在最后一个借用释放前保持有效
    const MysqlCppConfig m_config;
    // 固定空闲槽数
    const size_t m_minimum;
    // 已建与正在建连共用的最大名额数
    const size_t m_maximum;
    // 槽中指针代表该槽独占连接；空值代表可接收归还
    std::unique_ptr<std::atomic<MysqlCpp*>[]> m_slots;
    // 外借、空闲及在途建连的名额合计
    std::atomic<size_t> m_reserved;
    // 已成功创建且尚未释放的连接数
    std::atomic<size_t> m_total;
    // 本代关闭后永不重新开放
    std::atomic<bool> m_closed;
    // 已登记等待数减去已承诺的通知数；负值是超时或复查成功后可供下次使用的许可。
    std::atomic<ptrdiff_t> m_demand;
    // 只用于等待状态变化，许可不代表连接所有权
    Semaphore m_wake;
};