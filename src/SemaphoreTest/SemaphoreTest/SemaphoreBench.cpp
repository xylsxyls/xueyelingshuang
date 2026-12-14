#include "SemaphoreTest.h"
#include "SemaphoreTests.h"
#include "SemaphoreTestProcess.h"
#include "PlatformTest/PlatformTestAPI.h"
#include <atomic>
#include <algorithm>
#include <cstdio>
#include <stdexcept>

/** 用公共接口执行固定工作量的往返和积存烟测
*/
int32_t SemaphoreBench()
{
    /** 读取性能测量的共享单调时钟
    @return 微秒
    */
    auto now = []() -> double
    {
        return SemaphoreTestProcess::now() * 1000.0;
    };
    try
    {
        Semaphore request;
        Semaphore reply;
        double latency[1000] = {};
        std::atomic<bool> failed(false);
        SemaphoreTestThreads worker;
        worker.start(
            /** 执行当前测试的线程步骤，捕获状态必须活到线程回收
            */
            [&]()
            {
                try
                {
                    for (int32_t index = 0; index < 1000; ++index)
                    {
                        if (!request.wait(5000))
                        {
                            failed.store(true);
                            break;
                        }
                        if (!reply.signal())
                        {
                            failed.store(true);
                            return;
                        }
                    }
                }
                catch (...)
                {
                    failed.store(true);
                }
            });
        try
        {
            for (int32_t index = 0; index < 1000; ++index)
            {
                const double started = now();
                if (!request.signal() || !reply.wait(5000))
                {
                    failed.store(true);
                    break;
                }
                latency[index] = now() - started;
            }
        }
        catch (...)
        {
            failed.store(true);
        }
        worker.join();
        if (failed.load() || !SemaphoreTests::countEmpty(request) || !SemaphoreTests::countEmpty(reply))
        {
            return 1;
        }
        std::sort(latency, latency + 1000);
        const double started = now();
        for (int32_t index = 0; index < 50000; ++index)
        {
            if (!request.signal())
            {
                return 1;
            }
        }
        for (int32_t index = 0; index < 50000; ++index)
        {
            if (!request.wait(0))
            {
                return 2;
            }
        }
        const double elapsed = now() - started;
        if (elapsed <= 0 || !SemaphoreTests::countEmpty(request))
        {
            return 3;
        }
        // 固定轮数只用于烟测。另由统一计时器校准批量，输出九轮原值和四分位数。
        LibraryBenchmark::run("local_signal_wait_pair",
            /** 对同一空实例交替发布和消费，按完整许可对计时
            @param [in] count 本批许可对数
            @return 各次成功消费的总数
            */
            [&](uint32_t count) -> uint64_t
            {
                uint32_t completed = 0;
                for (uint32_t i = 0; i < count; ++i)
                {
                    if (!request.signal() || !request.wait(0))
                    {
                        throw std::runtime_error("local pair failed");
                    }
                    ++completed;
                }
                if (!SemaphoreTests::countEmpty(request))
                {
                    throw std::runtime_error("local batch balance");
                }
                return completed;
            });
        std::printf("SMOKE bulk_permits_per_second=%.0f roundtrip_us p50=%.3f p95=%.3f p99=%.3f\n",
            50000000000.0 / elapsed, latency[499], latency[949], latency[989]);
        return SemaphoreTests::countEmpty(request) ? 0 : 3;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}