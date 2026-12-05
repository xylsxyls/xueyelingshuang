#include "NetObjectPoolTest.h"
#include "NetInterface/NetObjectPool.h"
#include <thread>
#include <vector>
#include <stdexcept>
#include <cstdio>
#include <chrono>
#include <cstring>
#include <new>

NetObjectPoolTestThreads::NetObjectPoolTestThreads(std::atomic<uint32_t>& completed) :
m_count(0),
m_ready(0),
m_start(false),
m_stop(false),
m_completed(&completed)
{

}

NetObjectPoolTestThreads::~NetObjectPoolTestThreads()
{
    m_stop.store(true);
    m_start.store(true);
    join();
}

void NetObjectPoolTestThreads::start(const std::function<void(uint32_t)>& action, uint32_t producer)
{
    if (m_count == 16 || m_start.load())
    {
        throw std::runtime_error("Object pool test thread registration state");
    }
    const uint32_t slot = m_count;
    // 每个槽只接收一条线程；回调复制/线程创建可抛异常，成功后的thread移动赋值不抛异常。
    // 回调借用的数据由外层拥有，异常保存在本线程独占槽，完成计数不冒充join。
    // 无参数、无返回值；发布就绪后等待统一起跑，执行捕获的 action(producer)，保存异常并最终递增完成数。
    m_threads[slot] = std::thread([this, action, producer, slot]()
    {
        m_ready.fetch_add(1);
        while (!m_start.load())
        {
            std::this_thread::yield();
        }
        try
        {
            if (!m_stop.load())
            {
                action(producer);
            }
        }
        catch (...)
        {
            m_failures[slot] = std::current_exception();
        }
        m_completed->fetch_add(1);
    });
    ++m_count;
}

void NetObjectPoolTestThreads::waitReady()
{
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (m_ready.load() != m_count)
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            throw std::runtime_error("Object pool test thread readiness timeout");
        }
        std::this_thread::yield();
    }
    if (std::chrono::steady_clock::now() >= deadline)
    {
        throw std::runtime_error("Object pool test thread readiness timeout");
    }
}

void NetObjectPoolTestThreads::finish()
{
    waitReady();
    m_start.store(true);
    join();
    for (uint32_t index = 0; index < m_count; ++index)
    {
        if (m_failures[index])
        {
            std::rethrow_exception(m_failures[index]);
        }
    }
}

void NetObjectPoolTestThreads::join()
{
    for (uint32_t index = 0; index < m_count; ++index)
    {
        if (m_threads[index].joinable())
        {
            m_threads[index].join();
        }
    }
}

NetObjectPoolTestCopyFault::NetObjectPoolTestCopyFault(std::atomic<bool>& enabled,
    std::atomic<uint32_t>& throws, std::atomic<uint32_t>& calls) :
m_enabled(&enabled),
m_throws(&throws),
m_calls(&calls)
{

}

NetObjectPoolTestCopyFault::NetObjectPoolTestCopyFault(const NetObjectPoolTestCopyFault& other) :
m_enabled(other.m_enabled),
m_throws(other.m_throws),
m_calls(other.m_calls)
{
    if (m_enabled->load())
    {
        // 仅测试回调复制时触发；不替换生产分配器或线程API。
        m_throws->fetch_add(1);
        throw std::bad_alloc();
    }
}

void NetObjectPoolTestCopyFault::operator()(uint32_t producer) const
{
    (void)producer;
    m_calls->fetch_add(1);
}

NetObjectPoolTestValue::NetObjectPoolTestValue(std::atomic<uint32_t>& live, uint64_t value) :
m_live(&live),
m_value(value)
{
    m_live->fetch_add(1);
}

NetObjectPoolTestValue::~NetObjectPoolTestValue()
{
    m_live->fetch_sub(1);
}

void NetObjectPoolTest::run()
{
    threadFailures();
    concurrentGrowth();
    std::atomic<uint32_t> live(0);
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 8;
    config.maximumCapacity = 32;
    config.directoryCapacity = 8;
    config.protectionRecordCount = 16;
    config.lookupCacheCapacity = 0;
    NetObjectPool<NetObjectPoolTestValue> pool(config);
    if (pool.status() != NI_OK)
    {
        throw std::runtime_error("Object pool initialization");
    }
    std::vector<NetObjectReference<NetObjectPoolTestValue>> references(32);
    for (uint32_t index = 0; index < references.size(); ++index)
    {
        if (pool.create(references[index], live, index) != NI_OK || references[index]->m_value != index ||
            pool.create(references[index], live, index) != NI_INVALID_ARGUMENT)
        {
            throw std::runtime_error("Object pool allocation or nonempty output");
        }
    }
    NetObjectReference<NetObjectPoolTestValue> extra;
    if (pool.create(extra, live, 33) != NI_LIMIT_EXCEEDED || extra || live != 32 ||
        pool.statistics().capacity != 32 || pool.statistics().successfulGrowCount == 0)
    {
        throw std::runtime_error("Object pool growth or capacity");
    }
    NetObjectReference<NetObjectPoolTestValue> copy(references[0]);
    references[0].reset();
    if (live != 32 || pool.create(extra, live, 33) != NI_LIMIT_EXCEEDED)
    {
        throw std::runtime_error("Object pool returned a still borrowed slot");
    }
    NetObjectReference<NetObjectPoolTestValue> moved(std::move(copy));
    if (copy || !moved || moved->m_value != 0)
    {
        throw std::runtime_error("Object pool move");
    }
    void* detached = moved.storage();
    NetObjectPoolTestValue* borrowed = moved.release();
    if (moved || borrowed->m_value != 0 || pool.create(extra, live, 33) != NI_LIMIT_EXCEEDED)
    {
        throw std::runtime_error("Object pool detached ownership");
    }
    pool.release(detached);
    if (live != 31 || pool.create(extra, live, 33) != NI_OK)
    {
        throw std::runtime_error("Object pool exact final release or reuse");
    }
    references.clear();
    extra.reset();
    std::atomic<uint32_t> errors(0), completed(0);
    NetObjectPoolTestThreads threads(completed);
    for (uint32_t producer = 0; producer < 4; ++producer)
    {
        // 各线程持有不同引用；反复构造、复制、移动、释放同一池中的对象
        // producer 为独立生产者编号；无返回值，反复创建、复制及移动真实池引用，将失败累计到 errors。
        threads.start([&pool, &live, &errors](uint32_t producer)
        {
            for (uint32_t index = 0; index < 20000; ++index)
            {
                NetObjectReference<NetObjectPoolTestValue> value;
                if (pool.create(value, live, static_cast<uint64_t>(producer) * 20000 + index) != NI_OK)
                {
                    errors.fetch_add(1);
                    continue;
                }
                NetObjectReference<NetObjectPoolTestValue> a(value);
                NetObjectReference<NetObjectPoolTestValue> b;
                b = a;
                a = std::move(value);
                if (value || b.get() != a.get())
                {
                    errors.fetch_add(1);
                }
            }
        }, producer);
    }
    threads.finish();
    if (completed != 4 || errors != 0 || live != 0 || pool.statistics().occupied != 0 ||
        pool.statistics().capacity != 32 || pool.statistics().activeProtectionRecords > 1)
    {
        throw std::runtime_error("Object pool concurrent ownership or resource leak");
    }
    config.maximumCapacity = -2;
    NetObjectPool<NetObjectPoolTestValue> invalid(config);
    if (invalid.status() != NI_INVALID_ARGUMENT || invalid.create(extra, live, 0) != NI_INVALID_ARGUMENT || extra)
    {
        throw std::runtime_error("Object pool invalid configuration");
    }
}

void NetObjectPoolTest::concurrentGrowth()
{
    for (uint32_t round = 0; round < 20; ++round)
    {
        LockFreeHashMapPoolConfig config;
        config.initialCapacity = 0;
        config.maximumCapacity = 8192;
        config.directoryCapacity = 128;
        config.lookupCacheCapacity = 0;
        std::atomic<uint32_t> live(0), errors(0), completed(0);
        NetObjectPool<NetObjectPoolTestValue> pool(config);
        std::vector<NetObjectReference<NetObjectPoolTestValue>> references(4096);
        NetObjectPoolTestThreads threads(completed);
        for (uint32_t producer = 0; producer < 16; ++producer)
        {
            // 各生产者拥有独立输出槽；全员就绪后同时首次申请，消费在全部提交后开始
            // producer 为独立生产者编号；无返回值，在该生产者的256个独立槽内创建真实池对象并累计错误。
            threads.start([&pool, &references, &live, &errors](uint32_t producer)
            {
                for (uint32_t offset = 0; offset < 256; ++offset)
                {
                    const size_t index = producer * 256 + offset;
                    if (pool.create(references[index], live, index) != NI_OK)
                    {
                        errors.fetch_add(1);
                    }
                }
            }, producer);
        }
        threads.finish();
        if (completed != 16 || errors != 0 || live != 4096)
        {
            throw std::runtime_error("Object pool concurrent cold growth falsely exhausted capacity");
        }
        for (size_t index = 0; index < references.size(); ++index)
        {
            if (references[index]->m_value != index)
            {
                throw std::runtime_error("Object pool concurrent cold growth ownership");
            }
        }
        references.clear();
        if (live != 0 || pool.statistics().occupied != 0)
        {
            throw std::runtime_error("Object pool concurrent cold growth reclamation");
        }
    }
}

void NetObjectPoolTest::threadFailures()
{
    const uint32_t kStartedCounts[] = { 0, 1, 3, 15 };
    for (size_t scenario = 0; scenario < sizeof(kStartedCounts) / sizeof(kStartedCounts[0]); ++scenario)
    {
        std::atomic<uint32_t> completed(0), work(0), throws(0), calls(0);
        std::atomic<bool> enabled(false);
        const NetObjectPoolTestCopyFault fault(enabled, throws, calls);
        const std::function<void(uint32_t)> action(fault);
        bool caught = false;
        try
        {
            NetObjectPoolTestThreads threads(completed);
            for (uint32_t index = 0; index < kStartedCounts[scenario]; ++index)
            {
                // 闸门未放行时工作计数必须保持0，异常展开只允许退出和join。
                // producer 为生产者编号，本回调不使用；无返回值，原子递增实际执行次数。
                threads.start([&work](uint32_t producer)
                {
                    (void)producer;
                    work.fetch_add(1);
                }, index);
            }
            threads.waitReady();
            enabled.store(true);
            threads.start(action, kStartedCounts[scenario]);
        }
        catch (const std::bad_alloc&)
        {
            caught = true;
        }
        if (!caught || throws != 1 || calls != 0 || work != 0 || completed != kStartedCounts[scenario])
        {
            throw std::runtime_error("Object pool test partial thread startup cleanup");
        }
    }
    std::atomic<uint32_t> live(0), completed(0), entered(0), injected(0);
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = config.maximumCapacity = 8;
    NetObjectPool<NetObjectPoolTestValue> pool(config);
    bool caught = false;
    try
    {
        NetObjectPoolTestThreads threads(completed);
        for (uint32_t producer = 0; producer < 4; ++producer)
        {
            // 各worker持有真实池引用；生产者0的受控异常必须触发引用析构并被主线程观察。
            // producer 为独立生产者编号；无返回值，创建池对象后记录进入，0号生产者抛受控异常以验证回收。
            threads.start([&pool, &live, &entered, &injected](uint32_t producer)
            {
                NetObjectReference<NetObjectPoolTestValue> value;
                if (pool.create(value, live, producer) != NI_OK)
                {
                    throw std::runtime_error("Object pool worker failure fixture allocation");
                }
                entered.fetch_add(1);
                if (producer == 0)
                {
                    injected.fetch_add(1);
                    throw std::runtime_error("Controlled object pool worker exception");
                }
            }, producer);
        }
        threads.finish();
    }
    catch (const std::runtime_error& error)
    {
        caught = std::strcmp(error.what(), "Controlled object pool worker exception") == 0;
    }
    if (!caught || injected != 1 || entered != 4 || completed != 4 || live != 0 || pool.statistics().occupied != 0)
    {
        throw std::runtime_error("Object pool test worker exception propagation or reclamation");
    }
    std::puts("OBJECT_POOL_THREAD_FAILURES startup=4 worker=1 cleanup=PASS");
}

#ifdef NET_OBJECT_POOL_TEST_STANDALONE
/** 独立执行当前对象池契约，捕获测试异常并以非零状态报告
@return 全部通过为0，出现测试异常为1
*/
int main()
{
    try
    {
        NetObjectPoolTest::run();
        std::puts("Object pool tests passed");
        return 0;
    }
    catch (const std::exception& error)
    {
        std::printf("Object pool tests failed: %s\n", error.what());
        return 1;
    }
}
#endif