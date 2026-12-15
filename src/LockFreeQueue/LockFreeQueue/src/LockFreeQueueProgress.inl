#ifndef LOCK_FREE_QUEUE_PROGRESS_INL
#define LOCK_FREE_QUEUE_PROGRESS_INL

#if defined(_MSC_VER) && _MSC_VER < 1900
inline uint64_t LockFreeQueueProgress::performanceMilliseconds()
{
    LARGE_INTEGER counter, frequency;
    if (!QueryPerformanceCounter(&counter) || !QueryPerformanceFrequency(&frequency) || counter.QuadPart < 0 ||
        frequency.QuadPart <= 0)
    {
        return 0;
    }
    const uint64_t seconds = static_cast<uint64_t>(counter.QuadPart / frequency.QuadPart);
    if (seconds > (UINT64_MAX - 999) / 1000)
    {
        return 0;
    }
    const uint64_t fraction = static_cast<uint64_t>(counter.QuadPart % frequency.QuadPart);
    const uint64_t milliseconds = static_cast<uint64_t>(static_cast<double>(fraction) * 1000.0 / frequency.QuadPart);
    return seconds * 1000 + (milliseconds < 1000 ? milliseconds : 999);
}
#endif

inline LockFreeQueueProgress::LockFreeQueueProgress() :
m_remaining(4096), m_interval(4096), m_state(kWaiting)
{

}

inline void LockFreeQueueProgress::configureInterval(uint16_t operations)
{
    m_remaining = operations;
    m_interval = operations;
}

inline void LockFreeQueueProgress::begin(bool wait)
{
    m_state = wait ? kWaiting : 0;
}

inline bool LockFreeQueueProgress::retry(uint8_t attemptBudget, bool publisherPause)
{
    uint16_t failures = m_state & kFailureMask;
    if ((m_state & kWaiting) == 0 && failures >= attemptBudget)
    {
        m_state |= kInterrupted;
        return false;
    }
    failures = (failures + 1) & kFailureMask;
    m_state = static_cast<uint16_t>((m_state & ~kFailureMask) | failures);
    // 发布路径和计数回绕可能同时要求退避。每次失败至多休眠或让步一次。
    if (publisherPause || failures == 0)
    {
        pausePublisher();
    }
    else if ((failures & 15) == 0)
    {
        std::this_thread::yield();
    }
    return true;
}

inline bool LockFreeQueueProgress::waitCapacity(uint32_t& retries, uint32_t retriesBeforeSleep, uint32_t sleepMilliseconds,
    bool* yielded)
{
    if (yielded != nullptr)
    {
        *yielded = true;
    }
    if (retries < retriesBeforeSleep)
    {
        ++retries;
        // 容量只能由消费或回收释放；密集重试也要给这些线程运行机会。
        if ((retries & 15) == 0)
        {
            std::this_thread::yield();
        }
        else if (yielded != nullptr)
        {
            *yielded = false;
        }
        return true;
    }
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    (void)sleepMilliseconds;
    return false;
#else
    try
    {
        // 旧版 Windows 运行库把毫秒数转为 long，UINT32_MAX 也会被系统视为无限等待。
        // 分段保持总请求时长，任何一段失败都按本次等待失败处理。
        while (sleepMilliseconds != 0)
        {
            const uint32_t slice = sleepMilliseconds > uint32_t(INT32_MAX) ? uint32_t(INT32_MAX) : sleepMilliseconds;
            std::this_thread::sleep_for(std::chrono::milliseconds(slice));
            sleepMilliseconds -= slice;
        }
        return true;
    }
    catch (...)
    {
        return false;
    }
#endif
}

#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline void LockFreeQueueProgress::pausePublisher()
{
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    try
    {
        const std::chrono::microseconds quantum(1);
        std::this_thread::sleep_for(quantum);
    }
    catch (...)
    {
        std::this_thread::yield();
    }
#else
    std::this_thread::yield();
#endif
}

inline void LockFreeQueueProgress::noteCapacityPressure()
{
    // 在恢复连续提交后尽早让其他生产者参与。再次遇满不能推迟原有让步点。
    const uint16_t kPressureBudget = 16;
    if (m_remaining > kPressureBudget)
    {
        m_remaining = kPressureBudget;
    }
}

inline void LockFreeQueueProgress::interrupt()
{
    m_state |= kInterrupted;
}

inline bool LockFreeQueueProgress::interrupted() const
{
    return (m_state & kInterrupted) != 0;
}

inline void LockFreeQueueProgress::resume()
{
    m_state &= static_cast<uint16_t>(~kInterrupted);
}

inline bool LockFreeQueueProgress::waiting() const
{
    return (m_state & kWaiting) != 0;
}

inline void LockFreeQueueProgress::advance(size_t count, bool alreadyYielded)
{
    if (count == 1)
    {
        if (--m_remaining != 0)
        {
            return;
        }
    }
    else if (count < m_remaining)
    {
        m_remaining -= static_cast<uint16_t>(count);
        return;
    }
    // 容量退避已让出执行机会，仍然结算登记的操作预算，避免同轮连续让步。
    if (alreadyYielded)
    {
        m_remaining = m_interval;
        return;
    }
    yieldOperations();
}

#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline void LockFreeQueueProgress::yieldOperations()
{
    m_remaining = m_interval;
    std::this_thread::yield();
}

#endif