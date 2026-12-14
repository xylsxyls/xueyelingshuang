#pragma once

#include <chrono>
#include <cstdint>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

#ifdef _WIN32
/** 在创建工作线程前取得本次进程共用的高精度计数频率
@return 每秒计数，查询失败时为零并使用 steady_clock
*/
static inline uint64_t LockFreeQueueCounterFrequency()
{
    LARGE_INTEGER frequency;
    return QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0 ? static_cast<uint64_t>(frequency.QuadPart) : 0;
}

static const uint64_t g_lockFreeQueueFrequency = LockFreeQueueCounterFrequency();
#endif

/** 读取原始单调计数，延迟测量在结束后再换算
@return Windows 高精度计数器值，不可用时和其他平台均为纳秒
*/
static inline uint64_t LockFreeQueueRawTicks()
{
#ifdef _WIN32
    if (g_lockFreeQueueFrequency)
    {
        LARGE_INTEGER value = {};
        QueryPerformanceCounter(&value);
        return static_cast<uint64_t>(value.QuadPart);
    }
#endif
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

/** 将原始时间戳或时间差转换成纳秒
@param [in] value 与本进程时基匹配的计数
@return 换算后向下取整的纳秒数
*/
static inline uint64_t LockFreeQueueNanoseconds(uint64_t value)
{
#ifdef _WIN32
    if (g_lockFreeQueueFrequency)
    {
        return (value / g_lockFreeQueueFrequency) * 1000000000ULL +
            (value % g_lockFreeQueueFrequency) * 1000000000ULL / g_lockFreeQueueFrequency;
    }
#endif
    return value;
}

/** 对单次操作的原始计数差作一次换算，避免把起点换算耗时计入接口延迟
@param [in] start 同一高精度计数器的起点
@return 纳秒差值
*/
static inline uint64_t LockFreeQueueElapsed(uint64_t start)
{
    return LockFreeQueueNanoseconds(LockFreeQueueRawTicks() - start);
}