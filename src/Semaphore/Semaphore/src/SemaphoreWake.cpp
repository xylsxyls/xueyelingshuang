#include "SemaphoreWake.h"
#ifdef _WIN32
#include "SemaphoreDeadline.h"
#include <Windows.h>
#elif defined(__EMSCRIPTEN__)
#include <emscripten/threading.h>
#include <cerrno>
#elif defined(__linux__) || defined(__ANDROID__)
#include <linux/futex.h>
#include <linux/types.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <time.h>
#include <cerrno>
#elif defined(__APPLE__)
#include <dispatch/dispatch.h>
#else
#error Semaphore needs a supported native waiting backend
#endif

std::atomic<uint32_t> SemaphoreWake::s_cleanupFailures(0);
#ifdef _WIN32
// 与等待字使用相同的无锁整数类型。只有主模块确定缺少导出时才缓存后备选择。
static std::atomic<uint32_t> s_addressUnavailable(0);
std::atomic<void*> SemaphoreWake::s_cachedWaitAddress(nullptr);
std::atomic<void*> SemaphoreWake::s_cachedWakeAddress(nullptr);
#endif

SemaphoreWake::SemaphoreWake() :
m_word(0),
m_sleepers(0),
#if defined(_WIN32) || defined(__APPLE__)
m_handle(nullptr),
#endif
#ifdef _WIN32
m_waitAddress(nullptr),
m_wakeAddress(nullptr),
#endif
#ifdef __APPLE__
m_hint(0),
#endif
m_initializationStatus(SEMAPHORE_OK),
m_initializationError(0)
{
    static_assert(sizeof(std::atomic<uint32_t>) == sizeof(uint32_t), "Native wait word must be 32 bits");
    if (!m_word.is_lock_free() || !m_sleepers.is_lock_free() || !s_cleanupFailures.is_lock_free()
#ifdef _WIN32
        || !s_cachedWaitAddress.is_lock_free()
#endif
        )
    {
        failInitialization(SEMAPHORE_UNSUPPORTED);
        return;
    }
#ifdef _WIN32
    // 已发布的函数对直接用于构造，模块查询辅助函数只走首次解析的慢路径。
    m_waitAddress = s_cachedWaitAddress.load(std::memory_order_acquire);
    if (m_waitAddress != nullptr)
    {
        m_wakeAddress = s_cachedWakeAddress.load(std::memory_order_relaxed);
    }
    else
    {
        loadAddressFunctions();
    }
    if (!canWaitAddress())
    {
        m_handle = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (m_handle == nullptr)
        {
            failInitialization(SEMAPHORE_SYSTEM_ERROR, static_cast<int32_t>(::GetLastError()));
        }
    }
#elif defined(__APPLE__)
    m_handle = dispatch_semaphore_create(0);
    if (m_handle == nullptr)
    {
        failInitialization(SEMAPHORE_NO_MEMORY);
    }
#endif
}

SemaphoreWake::~SemaphoreWake()
{
#ifdef _WIN32
    if (m_handle != nullptr && !::CloseHandle(m_handle))
    {
        recordCleanupFailure();
    }
#elif defined(__APPLE__)
    if (m_handle != nullptr)
    {
        dispatch_release(static_cast<dispatch_semaphore_t>(m_handle));
    }
#endif
}

void SemaphoreWake::failInitialization(SemaphoreStatus status, int32_t nativeError)
{
    m_initializationStatus = status;
    m_initializationError = nativeError;
}

uint32_t SemaphoreWake::snapshot() const
{
    return m_word.load();
}

SemaphoreResult SemaphoreWake::notify(std::atomic<uint32_t>* address)
{
    if (m_initializationStatus != SEMAPHORE_OK)
    {
        return initializationResult();
    }
    if (address != nullptr)
    {
        return notifyAddress(*address);
    }
    // 无等待者是通知热路径，直接返回，避免进入提示字更新函数。
    const uint32_t sleepers = m_sleepers.load();
    if (sleepers == 0)
    {
        return SemaphoreResult();
    }
    publishHint();
    if (canWaitAddress())
    {
        return notifyAddress(m_word);
    }
#ifdef _WIN32
    if (!::SetEvent(m_handle))
    {
        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, static_cast<int32_t>(::GetLastError()));
    }
#elif defined(__APPLE__)
    // 事件和计数共用系统等待队列，不能指定接收者。只补到登记人数，实际交付仍由各自谓词决定。
    uint32_t pending = m_hint.load();
    while (pending < sleepers)
    {
        if (m_hint.compare_exchange_weak(pending, sleepers))
        {
            for (; pending < sleepers; ++pending)
            {
                dispatch_semaphore_signal(static_cast<dispatch_semaphore_t>(m_handle));
            }
            break;
        }
    }
#endif
    return SemaphoreResult();
}

bool SemaphoreWake::canWaitAddress() const
{
#ifdef _WIN32
    return m_waitAddress != nullptr && m_wakeAddress != nullptr;
#elif defined(__EMSCRIPTEN__)
#ifdef __EMSCRIPTEN_PTHREADS__
    return true;
#else
    return false;
#endif
#elif defined(__linux__) || defined(__ANDROID__)
    return true;
#else
    return false;
#endif
}

SemaphoreResult SemaphoreWake::prepareSignalAndWait()
{
    if (m_initializationStatus != SEMAPHORE_OK)
    {
        return initializationResult();
    }
    if (!canBlock())
    {
        return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
    }
#ifdef _WIN32
    if (m_handle == nullptr)
    {
        HANDLE prepared = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (prepared == nullptr)
        {
            return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, static_cast<int32_t>(::GetLastError()));
        }
        m_handle = prepared;
        m_waitAddress = nullptr;
        m_wakeAddress = nullptr;
    }
#endif
    return SemaphoreResult();
}

bool SemaphoreWake::canSignalAndWait(const SemaphoreWake& waitOn) const
{
#ifdef _WIN32
    // 构造及静止期准备只在系统事件后端保留有效句柄。
    return m_handle != nullptr && waitOn.m_handle != nullptr;
#else
    (void)waitOn;
    return false;
#endif
}

SemaphoreResult SemaphoreWake::signalAndSleep(SemaphoreWake& waitOn, uint32_t expected, uint32_t milliseconds,
    const SemaphoreDeadline* deadline)
{
#ifdef _WIN32
    // 复位后检查提示字。检查后其他等待者仍可能清除共享事件，未命中时按有限片段补查交付状态。
    DWORD error = ERROR_GEN_FAILURE;
    if (::ResetEvent(waitOn.m_handle))
    {
        // 复位可能跨过原截止时间。即使不再阻塞，已发布的源许可仍需补提示。
        if (deadline != nullptr)
        {
            milliseconds = deadline->remaining(milliseconds);
        }
        if (milliseconds == 0 || waitOn.m_word.load() != expected)
        {
            return notify();
        }
        if (m_sleepers.load() != 0)
        {
            publishHint();
        }
        const DWORD waited = ::SignalObjectAndWait(m_handle, waitOn.m_handle, milliseconds, FALSE);
        if (waited == WAIT_OBJECT_0 || waited == WAIT_TIMEOUT)
        {
            return SemaphoreResult(waited == WAIT_OBJECT_0 ? SEMAPHORE_OK : SEMAPHORE_TIMEOUT);
        }
        if (waited == WAIT_FAILED)
        {
            error = ::GetLastError();
        }
    }
    else
    {
        error = ::GetLastError();
    }
    // 源许可已提交。保存原始错误再补提示，即使系统已提示也不会再次发布业务许可。
    notify();
    return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, static_cast<int32_t>(error));
#else
    (void)waitOn;
    (void)deadline;
    (void)expected;
    (void)milliseconds;
    return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
#endif
}

SemaphoreResult SemaphoreWake::enterWait()
{
    if (m_initializationStatus != SEMAPHORE_OK)
    {
        return initializationResult();
    }
    if (!canBlock())
    {
        return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
    }
    uint32_t sleepers = m_sleepers.load();
    do
    {
        if (sleepers == UINT32_MAX)
        {
            return SemaphoreResult(SEMAPHORE_CAPACITY);
        }
    } while (!m_sleepers.compare_exchange_weak(sleepers, sleepers + 1));
    return SemaphoreResult();
}

void SemaphoreWake::leaveWait()
{
    m_sleepers.fetch_sub(1);
}

SemaphoreResult SemaphoreWake::sleep(
    uint32_t expected, uint32_t milliseconds, std::atomic<uint32_t>* address, const SemaphoreDeadline* deadline)
{
#ifndef _WIN32
    (void)deadline;
#endif
    if (m_initializationStatus != SEMAPHORE_OK)
    {
        return initializationResult();
    }
    if (address != nullptr || canWaitAddress())
    {
        return sleepAddress(address != nullptr ? *address : m_word, expected, milliseconds);
    }
#ifdef _WIN32
    // 兼容后端先复位再比较。另一等待者可消除提示，按配置的有限片段补查谓词。
    if (!::ResetEvent(m_handle))
    {
        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, static_cast<int32_t>(::GetLastError()));
    }
    if (m_word.load() != expected)
    {
        return SemaphoreResult();
    }
    // 使用上层原期限扣除复位和期间停调的时间，不能再睡一个过期片段。
    if (deadline != nullptr)
    {
        milliseconds = deadline->remaining(milliseconds);
        if (milliseconds == 0)
        {
            return SemaphoreResult(SEMAPHORE_TIMEOUT);
        }
    }
    const DWORD result = ::WaitForSingleObject(m_handle, milliseconds);
    if (result == WAIT_OBJECT_0)
    {
        return SemaphoreResult();
    }
    return SemaphoreResult(result == WAIT_TIMEOUT ? SEMAPHORE_TIMEOUT : SEMAPHORE_SYSTEM_ERROR, false,
        result == WAIT_TIMEOUT ? 0 : static_cast<int32_t>(::GetLastError()));
#elif defined(__APPLE__)
    if (m_word.load() != expected)
    {
        return SemaphoreResult();
    }
    const long result = dispatch_semaphore_wait(static_cast<dispatch_semaphore_t>(m_handle),
        dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(milliseconds) * 1000000));
    if (result == 0)
    {
        m_hint.fetch_sub(1);
    }
    return SemaphoreResult(result == 0 ? SEMAPHORE_OK : SEMAPHORE_TIMEOUT);
#else
    return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
#endif
}

bool SemaphoreWake::canBlock()
{
#if defined(__EMSCRIPTEN__) && defined(__EMSCRIPTEN_PTHREADS__)
    return !emscripten_is_main_runtime_thread() && !emscripten_is_main_browser_thread();
#elif defined(__EMSCRIPTEN__)
    return false;
#else
    return true;
#endif
}

uint32_t SemaphoreWake::cleanupFailures()
{
    return s_cleanupFailures.load();
}

void SemaphoreWake::recordCleanupFailure()
{
    uint32_t current = s_cleanupFailures.load();
    while (current != UINT32_MAX && !s_cleanupFailures.compare_exchange_weak(current, current + 1))
    {

    }
}

void SemaphoreWake::loadAddressFunctions()
{
#ifdef _WIN32
    // Win8+公开地址等待API由KernelBase导出；Kernel32并不保证转发这些名称。
    // 仅借用进程已加载的系统模块，旧系统/缺失导出仍走事件后备。
    if (s_addressUnavailable.load(std::memory_order_relaxed) != 0)
    {
        return;
    }
    HMODULE kernel = ::GetModuleHandleW(L"kernelbase.dll");
    const bool primary = kernel != nullptr;
    if (!primary)
    {
        kernel = ::GetModuleHandleW(L"kernel32.dll");
    }
    if (kernel != nullptr)
    {
        m_waitAddress = reinterpret_cast<void*>(::GetProcAddress(kernel, "WaitOnAddress"));
        if (m_waitAddress != nullptr)
        {
            m_wakeAddress = reinterpret_cast<void*>(::GetProcAddress(kernel, "WakeByAddressSingle"));
        }
        if (primary && m_wakeAddress == nullptr && ::GetLastError() == ERROR_PROC_NOT_FOUND)
        {
            s_addressUnavailable.store(1, std::memory_order_relaxed);
        }
    }
    if (m_waitAddress != nullptr && m_wakeAddress != nullptr)
    {
        s_cachedWakeAddress.store(m_wakeAddress, std::memory_order_relaxed);
        s_cachedWaitAddress.store(m_waitAddress, std::memory_order_release);
        return;
    }
    m_waitAddress = nullptr;
    m_wakeAddress = nullptr;
#endif
}

void SemaphoreWake::publishHint()
{
    // 业务发布在前，登记读在后；等待方登记在前、谓词重查在后，全部seq_cst。
    // 因而两者不可能同时漏看对方：无人登记时无需更新提示字。
    // 比较字只用于发现睡眠前的变化。按无符号数循环，避免饱和后所有新通知都无法改变比较值。
    m_word.fetch_add(1);
}

SemaphoreResult SemaphoreWake::notifyAddress(std::atomic<uint32_t>& word)
{
    // 一个计数发布只增加一个许可；事件记录也只有一位等待者，eventAll由池逐条提示。
    // 每次只唤醒一人，避免无许可的线程一起恢复并重新争用计数。
#ifdef _WIN32
    if (m_wakeAddress == nullptr)
    {
        return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
    }
    typedef VOID(WINAPI * SemaphoreWakeAddressFunction)(PVOID address);
    reinterpret_cast<SemaphoreWakeAddressFunction>(m_wakeAddress)(&word);
#elif defined(__EMSCRIPTEN__)
#ifdef __EMSCRIPTEN_PTHREADS__
    const int32_t result = emscripten_futex_wake(&word, 1);
    if (result < 0)
    {
        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, -result);
    }
#else
    return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
#endif
#elif defined(__linux__) || defined(__ANDROID__)
    if (::syscall(SYS_futex, &word, FUTEX_WAKE_PRIVATE, 1, nullptr, nullptr, 0) < 0)
    {
        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
    }
#else
    return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
#endif
    return SemaphoreResult();
}

SemaphoreResult SemaphoreWake::sleepAddress(
    std::atomic<uint32_t>& word, uint32_t expected, uint32_t milliseconds)
{
#ifdef _WIN32
    if (m_waitAddress == nullptr)
    {
        return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
    }
    typedef BOOL(WINAPI * SemaphoreWaitAddressFunction)(volatile VOID* address, PVOID comparison, SIZE_T size, DWORD timeout);
    if (reinterpret_cast<SemaphoreWaitAddressFunction>(m_waitAddress)(
            &word, &expected, sizeof(expected), milliseconds))
    {
        return SemaphoreResult();
    }
    const DWORD error = ::GetLastError();
    return SemaphoreResult(error == ERROR_TIMEOUT ? SEMAPHORE_TIMEOUT : SEMAPHORE_SYSTEM_ERROR, false,
        error == ERROR_TIMEOUT ? 0 : static_cast<int32_t>(error));
#elif defined(__EMSCRIPTEN__)
#ifdef __EMSCRIPTEN_PTHREADS__
    const int32_t result = emscripten_futex_wait(&word, expected, milliseconds);
    if (result == 0 || result == -EWOULDBLOCK || result == -EINTR)
    {
        return SemaphoreResult();
    }
    return SemaphoreResult(
        result == -ETIMEDOUT ? SEMAPHORE_TIMEOUT : SEMAPHORE_SYSTEM_ERROR, false, result == -ETIMEDOUT ? 0 : -result);
#else
    return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
#endif
#elif defined(__linux__) || defined(__ANDROID__)
    // SYS_futex使用内核long布局的相对超时；32位libc的time64 timespec不能直接传入
    // futex 的纳秒字段必须小于一秒，32 位目标也要先取余再换算。
    const __kernel_long_t duration[2] = {static_cast<__kernel_long_t>(milliseconds / 1000),
        static_cast<__kernel_long_t>(milliseconds % 1000) * 1000000};
    if (::syscall(SYS_futex, &word, FUTEX_WAIT_PRIVATE, expected, duration, nullptr, 0) == 0)
    {
        return SemaphoreResult();
    }
    const int32_t error = errno;
    if (error == EAGAIN || error == EINTR)
    {
        return SemaphoreResult();
    }
    return SemaphoreResult(
        error == ETIMEDOUT ? SEMAPHORE_TIMEOUT : SEMAPHORE_SYSTEM_ERROR, false, error == ETIMEDOUT ? 0 : error);
#else
    return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
#endif
}