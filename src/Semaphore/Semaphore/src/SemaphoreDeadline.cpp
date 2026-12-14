#include "SemaphoreDeadline.h"
#include <algorithm>
#ifdef _WIN32
#include <Windows.h>
#include <atomic>

// 计数器频率在系统运行期间固定，首次并发读取可以分别查询并写入相同结果。
static std::atomic<uint64_t> s_ticksPerSecond(0);
#else
#include <chrono>
#endif

SemaphoreDeadline::SemaphoreDeadline(bool infinite, uint32_t milliseconds) :
m_infinite(infinite),
m_started(infinite || milliseconds == 0 ? 0 : nanoseconds()),
m_milliseconds(milliseconds)
{

}

uint32_t SemaphoreDeadline::remaining(uint32_t maximum) const
{
    if (m_infinite)
    {
        return maximum;
    }
    if (m_milliseconds == 0 || maximum == 0)
    {
        return 0;
    }
    return remainingAt(nanoseconds(), maximum);
}

uint32_t SemaphoreDeadline::competitiveSlice(
    const SemaphoreDeadline& promotion, uint32_t maximum, bool& priority) const
{
    const uint64_t timestamp = nanoseconds();
    const uint32_t allowance = promotion.remainingAt(timestamp, maximum);
    priority = allowance == 0;
    return m_infinite ? allowance : remainingAt(timestamp, allowance);
}

uint32_t SemaphoreDeadline::remainingAt(uint64_t timestamp, uint32_t maximum) const
{
    const uint64_t elapsed = elapsedMilliseconds(m_started, timestamp);
    return elapsed >= m_milliseconds ? 0 : (std::min)(maximum, m_milliseconds - static_cast<uint32_t>(elapsed));
}

uint64_t SemaphoreDeadline::elapsedMilliseconds(uint64_t started, uint64_t timestamp)
{
    return timestamp >= started ? (timestamp - started) / 1000000 : 0;
}

uint64_t SemaphoreDeadline::nanoseconds()
{
#ifdef _WIN32
    uint64_t frequency = s_ticksPerSecond.load(std::memory_order_relaxed);
    if (frequency == 0)
    {
        LARGE_INTEGER value;
        if (!::QueryPerformanceFrequency(&value) || value.QuadPart <= 0)
        {
            return ::GetTickCount64() * 1000000;
        }
        frequency = static_cast<uint64_t>(value.QuadPart);
        s_ticksPerSecond.store(frequency, std::memory_order_relaxed);
    }
    LARGE_INTEGER ticks;
    if (!::QueryPerformanceCounter(&ticks))
    {
        return ::GetTickCount64() * 1000000;
    }
    const uint64_t value = static_cast<uint64_t>(ticks.QuadPart);
    // 拆开整秒和余数，避免先把开机以来的全部计数乘以十亿。
    return value / frequency * 1000000000 +
        static_cast<uint64_t>(static_cast<double>(value % frequency) * 1000000000.0 / frequency);
#else
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
#endif
}