#include "HiRedisPoolWake.h"
#ifndef _WIN32
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#endif

HiRedisPoolWake::HiRedisPoolWake() :
m_waiters(0)
{
#ifdef _WIN32
    m_handles[0] = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_handles[1] = CreateEventW(nullptr, FALSE, FALSE, nullptr);
#else
    m_stopPipe[0] = m_stopPipe[1] = m_hintPipe[0] = m_hintPipe[1] = -1;
    if (!openPipe(m_stopPipe) || !openPipe(m_hintPipe))
    {
        dispose();
    }
#endif
}

HiRedisPoolWake::~HiRedisPoolWake()
{
#ifdef _WIN32
    for (unsigned i = 0; i < 2; ++i)
    {
        if (m_handles[i])
        {
            CloseHandle(m_handles[i]);
        }
    }
#else
    dispose();
#endif
}

uint64_t HiRedisPoolWake::milliseconds()
{
#ifdef _WIN32
    // VS2013 的 steady_clock 继承 system_clock，等待期限使用 Windows 的单调启动时钟。
    return GetTickCount64();
#else
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}

bool HiRedisPoolWake::ready() const
{
#ifdef _WIN32
    return m_handles[0] && m_handles[1];
#else
    return m_hintPipe[0] >= 0;
#endif
}

void HiRedisPoolWake::stop()
{
#ifdef _WIN32
    if (m_handles[0])
    {
        SetEvent(m_handles[0]);
    }
#else
    if (ready())
    {
        post(m_stopPipe[1]);
    }
#endif
}

void HiRedisPoolWake::signal()
{
    if (m_waiters.load() == 0)
    {
        return;
    }
#ifdef _WIN32
    SetEvent(m_handles[1]);
#else
    post(m_hintPipe[1]);
#endif
}

bool HiRedisPoolWake::wait(int32_t timeoutMs)
{
#ifdef _WIN32
    return WaitForMultipleObjects(2, m_handles, FALSE, timeoutMs < 0 ? INFINITE : static_cast<DWORD>(timeoutMs)) != WAIT_FAILED;
#else
    struct pollfd fds[2] = {{m_stopPipe[0], POLLIN, 0}, {m_hintPipe[0], POLLIN, 0}};
    int count = poll(fds, 2, timeoutMs);
    if (count < 0)
    {
        return errno == EINTR;
    }
    if (fds[1].revents & POLLIN)
    {
        char byte;
        // 多个等待者可同时观察到可读，其他线程已读走时返回 EAGAIN。
        (void)read(m_hintPipe[0], &byte, 1);
    }
    return true;
#endif
}

#ifndef _WIN32
void HiRedisPoolWake::post(int fd)
{
    const char byte = 1;
    ssize_t written;
    do
    {
        written = write(fd, &byte, 1);
    } while (written < 0 && errno == EINTR);
    // 非阻塞管道写满时已有未消费提示。
}

bool HiRedisPoolWake::openPipe(int (&fds)[2])
{
    if (pipe(fds) != 0)
    {
        return false;
    }
    for (unsigned i = 0; i < 2; ++i)
    {
        if (fcntl(fds[i], F_SETFD, FD_CLOEXEC) < 0 || fcntl(fds[i], F_SETFL, O_NONBLOCK) < 0)
        {
            return false;
        }
    }
    return true;
}

void HiRedisPoolWake::closeFd(int& fd)
{
    if (fd >= 0)
    {
        ::close(fd);
        fd = -1;
    }
}

void HiRedisPoolWake::dispose()
{
    for (unsigned i = 0; i < 2; ++i)
    {
        closeFd(m_stopPipe[i]);
        closeFd(m_hintPipe[i]);
    }
}
#endif