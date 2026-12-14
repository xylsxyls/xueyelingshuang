#ifndef LOCK_FREE_MAP_CLOCK_INL
#define LOCK_FREE_MAP_CLOCK_INL

#include <thread>

inline bool LockFreeMapClock::waitCapacity(uint32_t& retries, uint32_t fastRetries, int32_t sleepMilliseconds)
{
    if (retries < fastRetries)
    {
        ++retries;
        return true;
    }
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    (void)sleepMilliseconds;
    return false;
#else
    try
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(sleepMilliseconds));
        return true;
    }
    catch (...)
    {
        return false;
    }
#endif
}

inline uint64_t LockFreeMapClock::milliseconds()
{
#ifdef _WIN32
    const uint64_t kUnits = 1000;
    LARGE_INTEGER frequency, counter;
    if (!QueryPerformanceFrequency(&frequency) || !QueryPerformanceCounter(&counter) ||
        frequency.QuadPart <= 0 || counter.QuadPart < 0)
    {
        return 0;
    }
    const uint64_t divisor = static_cast<uint64_t>(frequency.QuadPart);
    const uint64_t ticks = static_cast<uint64_t>(counter.QuadPart);
    const uint64_t limit = (std::numeric_limits<uint64_t>::max)();
    if (divisor > limit / kUnits || ticks / divisor >= limit / kUnits)
    {
        return 0;
    }
    return (ticks / divisor) * kUnits + (ticks % divisor) * kUnits / divisor + 1;
#else
    const int64_t ticks = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    return ticks < 0 ? 0 : static_cast<uint64_t>(ticks) / 1000000 + 1;
#endif
}

inline bool LockFreeMapClock::idleElapsed(uint64_t start, uint64_t current, uint64_t minimum)
{
    // 两次向下取整后，差值恰好等于阈值并不能证明已经过完整的指定毫秒数。
    return minimum != 0 && start != 0 && current > start && current - start > minimum;
}

#endif