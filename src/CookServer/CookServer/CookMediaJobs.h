#pragma once
#include "LockFreeHashMap/LockFreeHashMapAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>

// Coalesce concurrent producers of the same immutable media version. Different
// keys never wait for one another. The last reader owns the published result.
template<class T>
class CookMediaJobs
{
    struct Job
    {
        Job() : done(false), abandoned(false) {}
        std::atomic<bool> done;
        bool abandoned;
        T result;
        std::exception_ptr failure;
        Semaphore finished;
    };
    typedef LockFreeHashMap<std::string, std::shared_ptr<Job>> Table;
    Table m_jobs;
public:
    template<class Cancel, class Produce>
    bool get(const std::string& key, Cancel cancelled, Produce produce, T& result)
    {
        while (!cancelled())
        {
            auto job = std::make_shared<Job>();
            if (job->finished.initializationResult().status != SEMAPHORE_OK) return false;
            typename Table::Snapshot entry;
            const auto inserted = m_jobs.insertIfAbsent(key, job, entry);
            if (inserted.m_committed)
            {
                try { job->result = produce(); }
                catch (...) { job->failure = std::current_exception(); }
                job->abandoned = cancelled();
                // Disk publication precedes removal. A new producer rechecks disk.
                m_jobs.eraseIf(key, entry.m_version);
                job->done.store(true, std::memory_order_release);
                job->finished.signal();
            }
            else if (inserted.m_status == LockFreeHashMapExists && entry.m_value)
            {
                job = *entry.m_value;
                while (!job->done.load(std::memory_order_acquire))
                {
                    if (cancelled()) return false;
                    if (job->finished.wait(50)) job->finished.signal();
                }
                if (job->abandoned) continue;
            }
            else return false;
            if (job->failure) std::rethrow_exception(job->failure);
            result = job->result;
            return true;
        }
        return false;
    }
};
