#pragma once
#include <stdint.h>
#include <chrono>
#include <limits>
#ifdef _WIN32
// 保留调用方已有的宏设置，避免本头首次引入 Windows SDK 时定义 min 和 max
#pragma push_macro("NOMINMAX")
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#pragma pop_macro("NOMINMAX")
#endif

/** 单调计时适配；Windows 避开 VS2013 steady_clock 的墙上时钟实现
*/
class LockFreeMapClock
{
public:
    /** 读取单调毫秒时间，保留零表示不可用
    @return 单调毫秒加一，系统失败或换算溢出时返回零
    */
    static uint64_t milliseconds();

    /** 判断两个向下取整的毫秒读数之间是否已经过完整空闲期
    @param [in] start 开始空闲时的单调读数
    @param [in] current 策略执行前的单调读数
    @param [in] minimum 要求的连续空闲毫秒数，零表示禁止缩容
    @return 读数有效且最短间隔已满足时为真
    */
    static bool idleElapsed(uint64_t start, uint64_t current, uint64_t minimum);

    /** 达到快速重试阈值后，按实例配置等待容量
    @param [in,out] retries 本次操作已使用的快速重试次数，达到阈值后保持不变
    @param [in] fastRetries 首次休眠前可快速重试的次数
    @param [in] sleepMilliseconds 休眠时长，配置入口保证为正毫秒数
    @return true允许重试；阻塞不可用或系统异常时false
    */
    static bool waitCapacity(uint32_t& retries, uint32_t fastRetries = 4096, int32_t sleepMilliseconds = 1);
};

#include "LockFreeMapClock.inl"