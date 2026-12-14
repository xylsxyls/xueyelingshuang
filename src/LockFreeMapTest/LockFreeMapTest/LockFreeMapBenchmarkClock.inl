#ifndef LOCK_FREE_MAP_BENCHMARK_CLOCK_INL
#define LOCK_FREE_MAP_BENCHMARK_CLOCK_INL

inline uint64_t LockFreeMapBenchmarkClock::nanoseconds()
{
    const uint64_t units = 1000000000;
#ifdef _WIN32
    LARGE_INTEGER frequency, counter;
    if (!QueryPerformanceFrequency(&frequency) || !QueryPerformanceCounter(&counter) ||
        frequency.QuadPart <= 0 || counter.QuadPart < 0)
    {
        return 0;
    }
    const uint64_t divisor = static_cast<uint64_t>(frequency.QuadPart);
    const uint64_t ticks = static_cast<uint64_t>(counter.QuadPart);
    const uint64_t limit = (std::numeric_limits<uint64_t>::max)();
    if (divisor > limit / units || ticks / divisor >= limit / units)
    {
        return 0;
    }
    return (ticks / divisor) * units + (ticks % divisor) * units / divisor + 1;
#else
    const int64_t ticks = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    return ticks < 0 ? 0 : static_cast<uint64_t>(ticks) / (1000000000 / units) + 1;
#endif
}

inline uint64_t LockFreeMapBenchmarkClock::cpuNanoseconds()
{
#ifdef _WIN32
    FILETIME created, ended, kernel, user;
    if (GetThreadTimes(GetCurrentThread(), &created, &ended, &kernel, &user))
    {
        const uint64_t kernelTime = (static_cast<uint64_t>(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime;
        const uint64_t userTime = (static_cast<uint64_t>(user.dwHighDateTime) << 32) | user.dwLowDateTime;
        const uint64_t limit = (std::numeric_limits<uint64_t>::max)() / 100;
        if (kernelTime <= limit && userTime <= limit - kernelTime)
        {
            return (kernelTime + userTime) * 100;
        }
    }
#elif !defined(__EMSCRIPTEN__) && defined(CLOCK_THREAD_CPUTIME_ID) && \
    (!defined(__APPLE__) || __ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ >= 101200 || \
    __ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__ >= 100000)
    // 仅在部署目标支持线程 CPU 时钟时调用，其他目标保留缺样。
    struct timespec sample = {};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &sample) == 0 && sample.tv_sec >= 0 &&
        sample.tv_nsec >= 0 && sample.tv_nsec < 1000000000)
    {
        const uint64_t seconds = static_cast<uint64_t>(sample.tv_sec);
        const uint64_t nanos = static_cast<uint64_t>(sample.tv_nsec);
        if (seconds <= (UINT64_MAX - nanos) / 1000000000)
        {
            return seconds * 1000000000 + nanos;
        }
    }
#endif
    return (std::numeric_limits<uint64_t>::max)();
}

inline uint64_t LockFreeMapBenchmarkClock::cpuElapsed(uint64_t start)
{
    const uint64_t end = cpuNanoseconds();
    return end != UINT64_MAX && end >= start ? end - start : UINT64_MAX;
}

#endif