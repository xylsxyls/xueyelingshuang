#include "SemaphoreTestProcessMemory.h"
#include "SemaphoreTestHooks.h"
#include "SemaphoreWake.h"
#include <Windows.h>

SemaphoreProcessMemory::SemaphoreProcessMemory() :
m_words(nullptr),
m_handle(nullptr)
{

}

SemaphoreProcessMemory::~SemaphoreProcessMemory()
{
    if (close().status != SEMAPHORE_OK)
    {
        SemaphoreWake::recordCleanupFailure();
    }
}

int32_t SemaphoreProcessMemory::load(int32_t* value)
{
    return static_cast<int32_t>(::InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(value), 0, 0));
}

bool SemaphoreProcessMemory::compareExchange(int32_t* value, int32_t& expected, int32_t desired)
{
    // 34和35先由竞争者真实改变共享计数，再让原调用执行强CAS并读回新值。
    if ((desired > expected && SemaphoreTestFault(34) != 0) || (desired < expected && SemaphoreTestFault(35) != 0))
    {
        ::InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(value), desired, expected);
    }
    // 20和23仅强制控制流失败，保留原许可以单独检验零预算和竞争重试开关。
    if ((desired < expected && SemaphoreTestFault(20) != 0) || (desired > expected && SemaphoreTestFault(23) != 0))
    {
        return false;
    }
    const LONG previous = ::InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(value), desired, expected);
    if (previous == expected)
    {
        return true;
    }
    expected = static_cast<int32_t>(previous);
    return false;
}

SemaphoreResult SemaphoreProcessMemory::open(const std::string& logicalName, int32_t limit)
{
    // 仅桌面算法测试，不代表手机文件权限和生命周期已验证。
    const std::string nativeName = logicalName + ".s";
    m_handle = limit > 0 ? ::CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 2 * sizeof(int32_t),
                               nativeName.c_str())
                         : ::OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, nativeName.c_str());
    if (m_handle == nullptr)
    {
        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, static_cast<int32_t>(::GetLastError()));
    }
    const bool created = limit > 0 && ::GetLastError() != ERROR_ALREADY_EXISTS;
    m_words = static_cast<int32_t*>(::MapViewOfFile(m_handle, FILE_MAP_ALL_ACCESS, 0, 0, 2 * sizeof(int32_t)));
    if (m_words == nullptr)
    {
        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, static_cast<int32_t>(::GetLastError()));
    }
    if (created)
    {
        int32_t empty = 0;
        compareExchange(m_words + 1, empty, limit);
    }
    const int32_t maximum = load(m_words + 1);
    const int32_t count = load(m_words);
    return SemaphoreResult(maximum > 0 && count >= 0 && count <= maximum ? SEMAPHORE_OK : SEMAPHORE_INVALID);
}

SemaphoreResult SemaphoreProcessMemory::unlinkName()
{
    return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
}

SemaphoreResult SemaphoreProcessMemory::close()
{
    SemaphoreResult result;
    if (m_words != nullptr)
    {
        if (SemaphoreTestFault(21) != 0)
        {
            return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, ERROR_BUSY);
        }
        if (!::UnmapViewOfFile(m_words))
        {
            result = SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, static_cast<int32_t>(::GetLastError()));
        }
        else
        {
            m_words = nullptr;
        }
    }
    if (m_handle != nullptr)
    {
        const int32_t injected = SemaphoreTestFault(10);
        if (injected != 0)
        {
            return result.status == SEMAPHORE_OK ? SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, injected) : result;
        }
        if (!::CloseHandle(m_handle))
        {
            if (result.status == SEMAPHORE_OK)
            {
                result = SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, static_cast<int32_t>(::GetLastError()));
            }
        }
        else
        {
            m_handle = nullptr;
        }
    }
    return result;
}