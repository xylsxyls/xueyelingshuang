#pragma once

#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include "CSystem/CSystemAPI.h"
#include <atomic>
#include <exception>
#include <stdexcept>
#include <type_traits>

// State contains related indexes and transactional updates. Only this worker
// accesses them. The caller owns its arguments until this individual task returns.
class CookTaskOwner
{
    class Work : public CTask
    {
    public:
        explicit Work(const std::function<void()>& action) : m_action(action) {}
        void doTask() override
        {
            try { m_action(); }
            catch (...) { m_failure = std::current_exception(); }
            m_done.signal();
        }
        std::function<void()> m_action;
        std::exception_ptr m_failure;
        Semaphore m_done;
    };

public:
    CookTaskOwner() : m_workerId(0), m_threadId(0) {}
    bool start()
    {
        if (m_thread) return true;
        m_threadId = CTaskThreadManager::instance().init();
        if (m_threadId) m_thread = CTaskThreadManager::instance().getThreadInterface(m_threadId);
        return !!m_thread;
    }
    ~CookTaskOwner() { stop(); }
    void stop()
    {
        if (m_threadId) CTaskThreadManager::instance().waitForEnd(m_threadId);
        m_workerId.store(0);
        m_thread.reset();
        m_threadId = 0;
    }

    bool ready() const { return !!m_thread; }
    bool current() const { return m_workerId.load() == CSystem::SystemThreadId(); }

    template<class F>
    typename std::enable_if<!std::is_void<typename std::result_of<F()>::type>::value,
        typename std::result_of<F()>::type>::type run(const F& action)
    {
        if (current()) return action();
        typename std::result_of<F()>::type result;
        invoke([&] { result = action(); });
        return result;
    }

    template<class F>
    typename std::enable_if<std::is_void<typename std::result_of<F()>::type>::value>::type run(const F& action)
    {
        if (current()) action();
        else invoke(action);
    }
private:
    void invoke(const std::function<void()>& action)
    {
        std::shared_ptr<Work> work(new Work([&] { m_workerId.store(CSystem::SystemThreadId()); action(); }));
        if (!m_thread || work->m_done.initializationResult().status != SEMAPHORE_OK ||
            !m_thread->postTask(work, 1)) throw std::runtime_error("Cook state worker unavailable");
        // No early return: the accepted work borrows the calling request.
        while (!work->m_done.wait()) {}
        if (work->m_failure) std::rethrow_exception(work->m_failure);
    }

    std::atomic<uint32_t> m_workerId;
    uint32_t m_threadId;
    std::shared_ptr<CTaskThread> m_thread;
};

template<class State>
class CookStateOwner : public CookTaskOwner
{
public:
    template<class F>
    typename std::result_of<F(State&)>::type call(const F& action)
    {
        return run([&] { return action(m_store); });
    }
private:
    State m_store;
};
