#pragma once
#include <stdint.h>
#include <chrono>
#include <limits>
#ifdef _WIN32
#include <Windows.h>
#elif !defined(__EMSCRIPTEN__)
#include <time.h>
#endif

/** 基准与进展诊断共用计时，区分墙钟耗时和工作线程的 CPU 时间
*/
class LockFreeMapBenchmarkClock
{
public:
    /** 读取单调纳秒样本，避免计时函数调用改变短负载口径
    @return 纳秒加一，系统失败或换算溢出时返回零
    */
    static uint64_t nanoseconds();

    /** 查询当前线程累计 CPU 时间，仅提供诊断，不参与公平性通过条件
    @return 纳秒数；平台不支持或查询失败时为 UINT64_MAX
    */
    static uint64_t cpuNanoseconds();
    /** 换算从给定起点到本次观测的线程 CPU 时间增量
    @param [in] start 当前线程先前的累计 CPU 纳秒数
    @return 经过的 CPU 纳秒数，缺样或回退时为 UINT64_MAX
    */
    static uint64_t cpuElapsed(uint64_t start);
};

#include "LockFreeMapBenchmarkClock.inl"