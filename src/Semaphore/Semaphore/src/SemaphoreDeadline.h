#pragma once
#include <stdint.h>

/** 一次调用的单调时间预算，不在重复唤醒或组合操作的第二阶段重新计时
*/
class SemaphoreDeadline
{
public:
    /** 从当前时刻开始计时，无限等待和零预算探测不读取时钟
    @param [in] infinite 是否无限等待
    @param [in] milliseconds 有限等待总毫秒数
    */
    SemaphoreDeadline(bool infinite, uint32_t milliseconds);

    /** 读取剩余片段，超时返回0
    @param [in] maximum 本次允许等待的最大毫秒数
    @return 不超过maximum的剩余毫秒数
    */
    uint32_t remaining(uint32_t maximum = UINT32_MAX) const;

    /** 竞争等待只采样一次时钟，分别约束升级期限与调用期限
    @param [in] promotion 本次竞争阶段的有限升级期限
    @param [in] maximum 配置的单次等待片段上限，须为正数
    @param [out] priority 升级期限是否已到
    @return 两个期限内允许的等待毫秒数
    */
    uint32_t competitiveSlice(const SemaphoreDeadline& promotion, uint32_t maximum, bool& priority) const;

    /** 读取单调时钟，供等待预算、记录空闲和增长间隔使用
    @return 单调纳秒时间，实际分辨率由平台决定
    */
    static uint64_t nanoseconds();

    /** 保留两个读数的精度，相减后再按整毫秒计算，避免跨整毫秒时提前缩容
    @param [in] started 区间起点，单调纳秒
    @param [in] timestamp 本次观测时刻，单调纳秒
    @return 已经过的完整毫秒，观测早于起点时返回0
    */
    static uint64_t elapsedMilliseconds(uint64_t started, uint64_t timestamp);

private:
    /** 按给定时刻计算有限期限的剩余片段
    @param [in] timestamp 单调时钟纳秒读数
    @param [in] maximum 本次等待上限，单位毫秒
    @return 剩余毫秒数，超时为0
    */
    uint32_t remainingAt(uint64_t timestamp, uint32_t maximum) const;

private:
    // 无限预算不建立截止时间
    bool m_infinite;
    // 调用开始的纳秒时间，使用时间差避免截止时间加法溢出
    uint64_t m_started;
    // 初始预算，单位毫秒
    uint32_t m_milliseconds;
};