#include "LockFreeMapTestThread.h"
#include <thread>

std::atomic<size_t> LockFreeMapTestThread::m_errors(0);

LockFreeMapThreadWork::LockFreeMapThreadWork(std::function<void()> function) :
m_function(std::move(function)),
m_finished(false)
{

}

LockFreeMapTestThread::LockFreeMapTestThread() :
m_handle(),
m_work(nullptr)
{

}

LockFreeMapTestThread::LockFreeMapTestThread(LockFreeMapTestThread&& other) throw() :
m_handle(other.m_handle),
m_work(other.m_work)
{
    other.m_work = nullptr;
}

LockFreeMapTestThread& LockFreeMapTestThread::operator=(LockFreeMapTestThread&& other) throw()
{
    if (this != &other)
    {
        join();
        m_handle = other.m_handle;
        m_work = other.m_work;
        other.m_work = nullptr;
    }
    return *this;
}

LockFreeMapTestThread::~LockFreeMapTestThread()
{
    join();
}

bool LockFreeMapTestThread::start(LockFreeMapThreadWork* work)
{
#ifdef _WIN32
    m_handle = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, &entry, work, 0, nullptr));
    if (m_handle == nullptr)
    {
        return false;
    }
#else
    if (pthread_create(&m_handle, nullptr, &entry, work) != 0)
    {
        return false;
    }
#endif
    m_work = work;
    return true;
}

#ifdef _WIN32
unsigned __stdcall LockFreeMapTestThread::entry(void* context)
#else
void* LockFreeMapTestThread::entry(void* context)
#endif
{
    LockFreeMapThreadWork* work = static_cast<LockFreeMapThreadWork*>(context);
    try
    {
        work->m_function();
    }
    catch (...)
    {
        m_errors.fetch_add(1);
    }
    work->m_function = nullptr;
    work->m_finished.store(true, std::memory_order_release);
    return 0;
}

bool LockFreeMapTestThread::join()
{
    if (m_work == nullptr)
    {
        return true;
    }
#ifdef _WIN32
    const bool waited = WaitForSingleObject(m_handle, INFINITE) == WAIT_OBJECT_0;
#else
    const bool waited = pthread_join(m_handle, nullptr) == 0;
#endif
    if (!waited)
    {
        // 系统等待失败不能解除栈变量的借用。先等工作函数及捕获析构，再报告基础设施失败。
        while (!m_work->m_finished.load(std::memory_order_acquire))
        {
            std::this_thread::yield();
        }
#ifndef _WIN32
        pthread_detach(m_handle);
#endif
    }
#ifdef _WIN32
    const bool closed = CloseHandle(m_handle) != 0;
    const bool passed = waited && closed;
#else
    const bool passed = waited;
#endif
    delete m_work;
    m_work = nullptr;
    if (!passed)
    {
        m_errors.fetch_add(1);
    }
    return passed;
}

LockFreeMapTestThreadGroup::LockFreeMapTestThreadGroup(std::vector<LockFreeMapTestThread>& threads, std::atomic<bool>* gate) :
m_threads(&threads),
m_gate(gate)
{

}

LockFreeMapTestThreadGroup::~LockFreeMapTestThreadGroup()
{
    if (m_gate != nullptr)
    {
        m_gate->store(true);
    }
    for (size_t index = 0; index < m_threads->size(); ++index)
    {
        (*m_threads)[index].join();
    }
}