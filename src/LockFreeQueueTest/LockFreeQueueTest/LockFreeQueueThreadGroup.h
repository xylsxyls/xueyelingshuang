#pragma once
#include <atomic>
#include <stddef.h>
#include <thread>
#include <vector>

// All test threads are joined even if checks/allocations throw.
class LockFreeQueueTestThreads
{
public:
    // Owned worker threads joined before their borrowed state is destroyed
    std::vector<std::thread> m_threads;

    /** Join any remaining threads
    */
    ~LockFreeQueueTestThreads();

    /** Join each started thread once
    */
    void join();
};

// Test-only cleanup for partial thread creation or main-thread exceptions.
class LockFreeQueueThreadGroup : public LockFreeQueueTestThreads
{
public:
    /** Stop/release flags outlive this group
    @param [in,out] stop Borrowed cancellation flag; must outlive this thread group
    @param [in,out] start Optional borrowed start gate, null if absent; must outlive this group
    */
    explicit LockFreeQueueThreadGroup(std::atomic<bool>& stop, std::atomic<bool>* start = nullptr);

    /** Signal cancellation and join every successfully created thread
    */
    ~LockFreeQueueThreadGroup();

    /** Cancel producers and keep the sole consumer returning capacity until every worker exits.
    @param [in,out] queue Queue with a nonthrowing discard path; caller is its only consumer
    @param [in] completed Each worker increments exactly once after its final queue operation
    */
    template <class Queue>
    void cancelAndDrain(Queue& queue, const std::atomic<size_t>& completed);
private:
    // Borrowed cancellation flag, valid until this group is destroyed
    std::atomic<bool>* m_stop;
    // Optional borrowed start gate, valid until this group is destroyed
    std::atomic<bool>* m_start;

    /** One owner for joins
    @param [in] other Source object borrowed for this operation
    */
    LockFreeQueueThreadGroup(const LockFreeQueueThreadGroup& other) = delete;

    /** One owner for joins
    @param [in] other Source object borrowed for this operation
    @return Unavailable because assignment is deleted
    */
    LockFreeQueueThreadGroup& operator=(const LockFreeQueueThreadGroup& other) = delete;
};
#include "LockFreeQueueThreadGroup.inl"