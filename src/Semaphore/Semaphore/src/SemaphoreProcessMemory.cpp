#include "SemaphoreProcessMemory.h"
#include "SemaphoreWake.h"
#if defined(SEMAPHORE_SHARED_COUNTER) && !defined(_WIN32)
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <unistd.h>
#include <cerrno>
#endif

SemaphoreProcessMemory::SemaphoreProcessMemory() :
m_words(nullptr),
m_directoryDescriptor(-1),
m_descriptor(-1),
m_created(false)
{

}

SemaphoreProcessMemory::~SemaphoreProcessMemory()
{
    if (hasResources() && close().status != SEMAPHORE_OK)
    {
        SemaphoreWake::recordCleanupFailure();
#if defined(SEMAPHORE_SHARED_COUNTER) && !defined(_WIN32)
        // 析构后已无法重试撤名；记录错误后仍须释放保留的本地映射和描述符
        m_created = false;
        m_name.clear();
        if (close().status != SEMAPHORE_OK)
        {
            SemaphoreWake::recordCleanupFailure();
        }
#endif
    }
}

bool SemaphoreProcessMemory::hasResources() const
{
    return m_words != nullptr || m_descriptor >= 0 || m_directoryDescriptor >= 0 || m_created;
}

std::string& SemaphoreProcessMemory::directory()
{
    static std::string s_directory;
    return s_directory;
}

std::atomic<bool>& SemaphoreProcessMemory::directorySealed()
{
    static std::atomic<bool> s_sealed(false);
    return s_sealed;
}

int32_t SemaphoreProcessMemory::openDirectory(const std::string& path)
{
#if defined(SEMAPHORE_SHARED_COUNTER) && !defined(_WIN32)
    if (path.empty() || path[0] != '/' || path.find('\0') != std::string::npos)
    {
        errno = EINVAL;
        return -1;
    }
    const int32_t descriptor = ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (descriptor < 0)
    {
        return -1;
    }
    struct stat info = {};
    const int32_t inspected = ::fstat(descriptor, &info);
    if (inspected != 0 || !S_ISDIR(info.st_mode) || info.st_uid != ::geteuid())
    {
        const int32_t error = inspected != 0 ? errno : EACCES;
        if (::close(descriptor) != 0)
        {
            SemaphoreWake::recordCleanupFailure();
        }
        errno = error;
        return -1;
    }
    return descriptor;
#else
    (void)path;
    return -1;
#endif
}

#if defined(SEMAPHORE_SHARED_COUNTER) && !defined(_WIN32)
int32_t SemaphoreProcessMemory::load(int32_t* value)
{
    static_assert(__atomic_always_lock_free(sizeof(int32_t), 0), "IPC requires native lock-free 32-bit atomics");
    return __atomic_load_n(value, __ATOMIC_SEQ_CST);
}

bool SemaphoreProcessMemory::compareExchange(int32_t* value, int32_t& expected, int32_t desired)
{
    return __atomic_compare_exchange_n(value, &expected, desired, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}
#endif

SemaphoreResult SemaphoreProcessMemory::open(const std::string& logicalName, int32_t limit)
{
#if !defined(SEMAPHORE_SHARED_COUNTER) || defined(_WIN32)
    (void)logicalName;
    (void)limit;
    return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
#else
    if (hasResources() || limit < 0)
    {
        return SemaphoreResult(SEMAPHORE_INVALID);
    }
    m_name = "m_" + logicalName + ".s";
    m_directoryDescriptor = openDirectory(directory());
    if (m_directoryDescriptor < 0)
    {
        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
    }
    if (limit > 0)
    {
        m_descriptor =
            ::openat(m_directoryDescriptor, m_name.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        m_created = m_descriptor >= 0;
        if (!m_created && errno != EEXIST)
        {
            return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
        }
    }
    if (!m_created)
    {
        // 非阻塞打开已有文件再检查类型，错误的FIFO名称不能把调用者挂在openat内。
        m_descriptor = ::openat(m_directoryDescriptor, m_name.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    }
    if (m_descriptor < 0)
    {
        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
    }
    const size_t bytes = 2 * sizeof(int32_t);
    if (m_created)
    {
#ifdef __APPLE__
        fstore_t allocation = {};
        allocation.fst_flags = F_ALLOCATEALL;
        allocation.fst_posmode = F_PEOFPOSMODE;
        allocation.fst_length = static_cast<off_t>(bytes);
        if (::fcntl(m_descriptor, F_PREALLOCATE, &allocation) != 0)
        {
            return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
        }
        // Apple 的预留只分配空间，还要设置文件长度。
        if (::ftruncate(m_descriptor, static_cast<off_t>(bytes)) != 0)
        {
            return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
        }
#else
        // 新建文件从零开始，posix_fallocate 成功时已扩展到目标长度，下面仍统一核对。
        const int32_t allocated = ::posix_fallocate(m_descriptor, 0, static_cast<off_t>(bytes));
        if (allocated != 0)
        {
            return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, allocated);
        }
#endif
    }
    struct stat info = {};
    if (::fstat(m_descriptor, &info) != 0)
    {
        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
    }
    if (!S_ISREG(info.st_mode) || info.st_uid != ::geteuid() || info.st_size != static_cast<off_t>(bytes))
    {
        return SemaphoreResult(SEMAPHORE_INVALID);
    }
    void* address = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, m_descriptor, 0);
    if (address == MAP_FAILED)
    {
        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
    }
    m_words = static_cast<int32_t*>(address);
    // 加入者不修复上限为0的未知/未完成对象，只有独占创建者可发布布局。
    if (m_created)
    {
        int32_t empty = 0;
        compareExchange(m_words + 1, empty, limit);
    }
    const int32_t maximum = load(m_words + 1);
    const int32_t count = load(m_words);
    if (maximum <= 0 || count < 0 || count > maximum)
    {
        return SemaphoreResult(SEMAPHORE_INVALID);
    }
    // 加入者只保留映射，计数操作不再依赖文件及目录描述符。创建者撤名前须保留两者。
    if (!m_created)
    {
        m_name.clear();
        return closeDescriptors();
    }
    return SemaphoreResult();
#endif
}

SemaphoreResult SemaphoreProcessMemory::unlinkName()
{
#if defined(SEMAPHORE_SHARED_COUNTER) && !defined(_WIN32)
    if (!m_created || m_name.empty() || m_directoryDescriptor < 0)
    {
        return SemaphoreResult(SEMAPHORE_INVALID);
    }
    struct stat opened = {};
    struct stat named = {};
    if (::fstat(m_descriptor, &opened) != 0)
    {
        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
    }
    if (::fstatat(m_directoryDescriptor, m_name.c_str(), &named, AT_SYMLINK_NOFOLLOW) != 0)
    {
        if (errno != ENOENT)
        {
            return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
        }
    }
    else
    {
        if (opened.st_dev != named.st_dev || opened.st_ino != named.st_ino)
        {
            m_created = false;
            m_name.clear();
            if (closeDescriptors().status != SEMAPHORE_OK)
            {
                SemaphoreWake::recordCleanupFailure();
            }
            return SemaphoreResult(SEMAPHORE_INVALID);
        }
        if (::unlinkat(m_directoryDescriptor, m_name.c_str(), 0) != 0 && errno != ENOENT)
        {
            return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
        }
    }
    m_created = false;
    m_name.clear();
    // 撤名已生效。旧映射可继续使用，描述符释放失败也不能重试撤名。
    SemaphoreResult result = closeDescriptors();
    result.committed = true;
    return result;
#else
    return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
#endif
}

SemaphoreResult SemaphoreProcessMemory::close()
{
    SemaphoreResult result;
#if defined(SEMAPHORE_SHARED_COUNTER) && !defined(_WIN32)
    if (m_created)
    {
        result = unlinkName();
        result.committed = false;
    }
    if (m_words != nullptr)
    {
        if (::munmap(m_words, 2 * sizeof(int32_t)) != 0)
        {
            if (result.status == SEMAPHORE_OK)
            {
                result = SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
            }
        }
        else
        {
            m_words = nullptr;
        }
    }
    if (m_created)
    {
        // 撤名失败保留原名称及两个描述符，重试时仍能核对同一设备/inode
        // 映射已经单独尝试释放；不能丢掉撤名责任后把下一次关闭伪报成功
        return result;
    }
    if (m_descriptor >= 0 || m_directoryDescriptor >= 0)
    {
        const SemaphoreResult closed = closeDescriptors();
        if (result.status == SEMAPHORE_OK)
        {
            return closed;
        }
    }
#endif
    return result;
}

#if defined(SEMAPHORE_SHARED_COUNTER) && !defined(_WIN32)
SemaphoreResult SemaphoreProcessMemory::closeDescriptors()
{
    SemaphoreResult result;
    // close(EINTR)不能跨平台盲目重试同一fd，以免关闭后来复用的描述符。
    if (m_descriptor >= 0)
    {
        const int32_t descriptor = m_descriptor;
        m_descriptor = -1;
        if (::close(descriptor) != 0)
        {
            result = SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
        }
    }
    if (m_directoryDescriptor >= 0)
    {
        const int32_t descriptor = m_directoryDescriptor;
        m_directoryDescriptor = -1;
        if (::close(descriptor) != 0 && result.status == SEMAPHORE_OK)
        {
            result = SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
        }
    }
    return result;
}
#endif