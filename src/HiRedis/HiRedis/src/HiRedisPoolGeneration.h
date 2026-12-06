#pragma once
#include "HiRedis.h"
#include <atomic>
#include <memory>

class HiRedisPoolWake;

/** 一次成功初始化的会话与等待资源，最后一份操作或借用引用释放后销毁
*/
class HiRedisPoolGeneration : public std::enable_shared_from_this<HiRedisPoolGeneration>
{
public:
    /** 保存只读的配置和容量，分配空闲槽与系统等待资源
    @param [in] config 创建或恢复会话时使用的配置，本次初始化按值保存
    @param [in] minimum 预建数和空闲保留数，可为零
    @param [in] maximum 总连接上限，无限配置使用 size_t 最大值
    */
    HiRedisPoolGeneration(const HiRedisConfig& config, size_t minimum, size_t maximum);

    /** 回收初始化中途失败或仍未关闭的空闲会话
    */
    ~HiRedisPoolGeneration();

    /** 所有预建连接成功后返回 true，失败原因写入 error
    @param [out] error 本次调用的错误文本，成功时清空；并发调用使用各自的字符串
    @return 所有预建连接是否就绪
    */
    bool prepare(std::string& error);

    /** 封闭所有空闲槽并唤醒本代等待者
    */
    void close();

    /** 借用独占会话，等待期限仅用于竞争名额
    @param [out] error 本次调用的错误文本，成功时清空；并发调用使用各自的字符串
    @param [in] timeoutMs 等待名额的毫秒数，零立即尝试，负数无限等待
    @param [in] useDefault 为 true 时采用配置的借用等待期限
    @return 独占使用的会话，失败返回空
    */
    std::shared_ptr<HiRedis> acquire(bool useDefault, int32_t timeoutMs, std::string& error);

    /** 统计观测到的可借槽位
    @return 观测到的空闲会话数
    */
    size_t availableCount() const;

public:
    // 关闭标志，发布后本代不能再打开。
    std::atomic<bool> m_closed;
    // 已预占的物理会话数，含建连中、已借出及空闲会话。
    std::atomic<size_t> m_reserved;
    // 已经建立并由本代持有的会话数。
    std::atomic<size_t> m_live;

private:
    /** 尝试取出空闲会话或预占新连接名额，满池时返回空且 error 为空
    @param [out] error 本次调用的错误文本，成功时清空；并发调用使用各自的字符串
    @return 转交给借用者的会话指针，未取得名额或失败时为空
    */
    HiRedis* tryAcquire(std::string& error);

    /** 归还到首个空槽，无空槽或已经关闭时销毁连接
    @param [in] connection 本次转移所有权的会话指针
    */
    void release(HiRedis* connection);

    /** 销毁会话并归还物理名额
    @param [in] connection 本次转移所有权的会话指针
    */
    void discard(HiRedis* connection);

private:
    // 本代连接统一使用的初始配置。
    const HiRedisConfig m_config;
    // 初始化预建及归还保留的空闲槽数量。
    const size_t m_minimum;
    // 含正在建连的物理名额上限。
    const size_t m_maximum;
    // 此对象地址标记永久封闭的槽位，从不用于连接。
    HiRedis m_closedSlot;
    // 每个槽只处于空、独占一个会话、已封闭三种状态之一。
    std::unique_ptr<std::atomic<HiRedis*>[]> m_idle;
    // 本代等待者共享的系统唤醒资源。
    std::unique_ptr<HiRedisPoolWake> m_wake;
};