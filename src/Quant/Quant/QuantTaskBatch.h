#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <algorithm>
#include <memory>
#include <thread>
#include <vector>

// All submitted tasks have stopped before the caller can release their inputs.
template<class T>
bool runQuantBatch(const std::vector<std::shared_ptr<T>>& tasks)
{
    if (tasks.empty()) return true;
    CTaskThreadPoolConfig config;
    const size_t cores = (std::max)(1u, std::thread::hardware_concurrency());
    config.m_initialThreads = (std::min)(tasks.size(), cores * 2);
    config.m_maximumThreads = config.m_initialThreads;
    CTaskThreadPool pool;
    if (pool.initialize(config).m_status != CTaskThreadOk) return false;
    CTaskThreadAllocator allocator(pool);
    for (const auto& task : tasks)
    {
        uint32_t id = 0;
        std::shared_ptr<CTaskThread> worker;
        if (allocator.select(id, worker).m_status != CTaskThreadOk || !worker->postTask(task))
        {
            pool.shutdown(false);
            return false;
        }
    }
    return pool.shutdown(true).m_status == CTaskThreadOk;
}
