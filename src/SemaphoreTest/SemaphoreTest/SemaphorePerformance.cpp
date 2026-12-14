#include "SemaphorePerformance.h"
#include "SemaphoreTests.h"
#include "SemaphoreTestProcess.h"
#ifdef SEMAPHORE_TEST_NATIVE_CONTROL
#include "SemaphoreNativeIpc.h"
#endif
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>

// 仅对照端点使用派生夹具，环境记录始终按生产类型核对对象大小。
#ifdef SEMAPHORE_TEST_NATIVE_CONTROL
typedef SemaphoreNativeIpc SemaphoreBenchmarkEndpoint;
#else
typedef Semaphore SemaphoreBenchmarkEndpoint;
#endif

// 计时程序不启用分配器覆盖或故障钩子；申请统计使用独立配置
#ifdef SEMAPHORE_PERF_ALLOCATION
static std::atomic<bool> s_trackAllocations(false);
static std::atomic<size_t> s_allocationCalls(0);
static std::atomic<size_t> s_allocationBytes(0);

/** 仅在独立申请统计配置中替换分配器；正式计时配置不启用
@param [in] bytes 请求字节数，0按一个字节申请
@return 分配内存，失败抛bad_alloc由测试边界处理
*/
void* operator new(size_t bytes)
{
    void* value = std::malloc(bytes == 0 ? 1 : bytes);
    if (value == nullptr)
    {
        throw std::bad_alloc();
    }
    if (s_trackAllocations.load())
    {
        s_allocationCalls.fetch_add(1);
        s_allocationBytes.fetch_add(bytes);
    }
    return value;
}

/** 释放申请统计配置中的内存，不改变累计申请指标
@param [in] value 本分配器产生的内存，允许为空
*/
void operator delete(void* value) throw()
{
    std::free(value);
}

/** 数组申请共用统计入口
@param [in] bytes 请求字节数
@return 分配内存，失败抛bad_alloc
*/
void* operator new[](size_t bytes)
{
    return ::operator new(bytes);
}

/** 数组释放共用普通释放入口
@param [in] value 数组申请入口返回的内存，允许为空
*/
void operator delete[](void* value) throw()
{
    ::operator delete(value);
}
#endif

// 线程启动前初始化，全部计时工作量运行期间保持只读
static double s_microsecondsPerTick = 0;
// 一轮开始前确定接口模式，工作线程启动后保持只读
static bool s_combined = false;
// 析构无法返回的系统清理错误，由整轮结果统一检查
static std::atomic<int32_t> s_cleanupFailures(0);
// 每个性能进程只运行一项。即使主线程先从准备阶段退出，也保留子线程失败的原始原因。
static std::atomic<bool> s_workerFailure(false);

SemaphorePerformanceThreads::SemaphorePerformanceThreads() :
m_gate(nullptr),
m_cancelled(false),
m_ready(0)
{
    // 先完成容器构造和最大负载的预留，分配失败时尚未持有系统事件。
    m_threads.reserve(32);
    m_gate = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    SemaphorePerformance::require(m_gate != nullptr, "create start gate");
}

SemaphorePerformanceThreads::~SemaphorePerformanceThreads()
{
    m_cancelled.store(true);
    if (!::SetEvent(m_gate))
    {
        s_cleanupFailures.fetch_add(1);
    }
    if (!SemaphoreTestThreads::collect(m_threads))
    {
        s_cleanupFailures.fetch_add(1);
    }
    if (!::CloseHandle(m_gate))
    {
        s_cleanupFailures.fetch_add(1);
    }
}

void SemaphorePerformanceThreads::add(const std::function<void()>& task)
{
    m_threads.emplace_back(
        /** 执行当前测试的线程步骤，捕获状态必须活到线程回收
        */
        [this, task]()
        {
            try
            {
                m_ready.fetch_add(1);
                if (waitForStart())
                {
                    task();
                }
            }
            catch (const std::exception& error)
            {
                std::fprintf(stderr, "WORKER: %s\n", error.what());
                s_workerFailure.store(true);
                m_cancelled.store(true);
            }
            catch (...)
            {
                std::fprintf(stderr, "WORKER: unknown exception\n");
                s_workerFailure.store(true);
                m_cancelled.store(true);
            }
        });
}

void SemaphorePerformanceThreads::prepare()
{
    const ULONGLONG deadline = ::GetTickCount64() + 5000;
    while (m_ready.load() != m_threads.size())
    {
        SemaphorePerformance::require(::GetTickCount64() < deadline && !m_cancelled.load(), "worker readiness");
        ::Sleep(1);
    }
}

bool SemaphorePerformanceThreads::waitForStart() const
{
    SemaphorePerformance::require(::WaitForSingleObject(m_gate, 10000) == WAIT_OBJECT_0, "start gate timeout");
    return !cancelled();
}

void SemaphorePerformanceThreads::resetStart()
{
    SemaphorePerformance::require(::ResetEvent(m_gate) != FALSE, "reset event round gate");
}

void SemaphorePerformanceThreads::start()
{
    SemaphorePerformance::require(::SetEvent(m_gate) != FALSE, "start gate release");
}

void SemaphorePerformanceThreads::join()
{
    SemaphorePerformance::require(SemaphoreTestThreads::collect(m_threads), "thread join failed");
    SemaphorePerformance::require(!s_workerFailure.load(), "worker failed");
}

bool SemaphorePerformanceThreads::cancelled() const
{
    return m_cancelled.load();
}

void SemaphorePerformance::require(bool value, const char* message)
{
    if (!value)
    {
        throw std::runtime_error(message);
    }
}

__declspec(noinline) uint32_t SemaphorePerformance::stackAlignment(uint32_t depth)
{
    Semaphore sem;
    const uintptr_t address = reinterpret_cast<uintptr_t>(&sem);
    uint32_t failures = address % sizeof(uint64_t) == 0 ? 0 : 1;
#ifdef STATIC_LIB
    SemaphorePoolConfig config;
    config.initialCapacity = 0;
    config.maxCapacity = 0;
    SemaphoreEventPool pool(config);
    SemaphoreTests::checkPool(pool, config.initialCapacity);
    const uintptr_t poolAddress = reinterpret_cast<uintptr_t>(&pool);
    failures += poolAddress % sizeof(uint64_t) == 0 ? 0 : 1;
    std::printf("LAYOUT pool depth=%u address=%p mod8=%u\n", depth, static_cast<void*>(&pool),
        static_cast<unsigned>(poolAddress % 8));
#endif
    std::printf("LAYOUT depth=%u address=%p mod8=%u mod64=%u\n", depth, static_cast<void*>(&sem),
        static_cast<unsigned>(address % 8), static_cast<unsigned>(address % 64));
    if (depth != 0)
    {
        failures += stackAlignment(depth - 1);
    }
    // 递归返回后仍使用本层实例，防止尾递归或生命周期合并掩盖真实布局
    require(sem.signal(), "sem signal");
    require(sem.wait(0) && SemaphoreTests::countEmpty(sem), "alignment count exact");
    return failures;
}

void SemaphorePerformance::alignment()
{
    uint32_t failures = stackAlignment(15);
    std::atomic<uint32_t> workerFailures(0);
    SemaphorePerformanceThreads threads;
    for (uint32_t i = 0; i < 4; ++i)
    {
        threads.add(
            /** 检查当前工作线程的16层栈，失败数只用于独立测试判定
            */
            [&]()
            {
                workerFailures.fetch_add(stackAlignment(15));
            });
    }
    threads.start();
    threads.join();
    failures += workerFailures.load();
    // DLL只消费公开Semaphore接口；内部池的真实栈对齐由静态和白盒配置覆盖。
#ifdef STATIC_LIB
    const uint32_t objects = 160;
#else
    const uint32_t objects = 80;
#endif
    std::printf("METRIC {\"name\":\"stack_alignment\",\"objects\":%u,\"misaligned\":%u}\n", objects, failures);
    require(failures == 0, "64-bit atomic stack alignment");
}

double SemaphorePerformance::now()
{
    LARGE_INTEGER ticks;
    require(::QueryPerformanceCounter(&ticks) != FALSE, "QPC");
    return ticks.QuadPart * s_microsecondsPerTick;
}

double SemaphorePerformance::cpu()
{
    FILETIME created, ended, kernel, user;
    require(::GetProcessTimes(::GetCurrentProcess(), &created, &ended, &kernel, &user) != FALSE, "process CPU");
    const uint64_t k = (uint64_t(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime;
    const uint64_t u = (uint64_t(user.dwHighDateTime) << 32) | user.dwLowDateTime;
    return (k + u) / 10000.0;
}

void SemaphorePerformance::latency(const char* name, std::vector<double>& samples)
{
    require(!samples.empty() && *std::min_element(samples.begin(), samples.end()) >= 0 &&
        *std::max_element(samples.begin(), samples.end()) > 0, "latency sample set");
    std::printf("SAMPLES %s [", name);
    for (size_t i = 0; i < samples.size(); ++i)
    {
        std::printf("%s%.3f", i == 0 ? "" : ",", samples[i]);
    }
    std::printf("]\n");
    std::sort(samples.begin(), samples.end());
    const size_t n = samples.size();
    std::printf(
        "METRIC {\"name\":\"%s\",\"samples\":%u,\"p50_us\":%.3f,\"p95_us\":%.3f,\"p99_us\":%.3f,\"max_us\":%.3f}\n",
        name, static_cast<unsigned>(n), samples[(n * 50 + 99) / 100 - 1], samples[(n * 95 + 99) / 100 - 1],
        samples[(n * 99 + 99) / 100 - 1], samples.back());
    std::fflush(stdout);
}

void SemaphorePerformance::bulk()
{
    Semaphore sem;
    std::printf("LAYOUT bulk address=%p mod8=%u mod64=%u\n", static_cast<void*>(&sem),
        static_cast<unsigned>(reinterpret_cast<uintptr_t>(&sem) % 8),
        static_cast<unsigned>(reinterpret_cast<uintptr_t>(&sem) % 64));
    const int32_t count = 20000000;
    for (int32_t i = 0; i < 10000; ++i)
    {
        require(sem.signal(), "sem signal");
        require(sem.wait(0), "bulk warmup");
    }
    const double started = now();
    for (int32_t i = 0; i < count; ++i)
    {
        require(sem.signal(), "sem signal");
    }
    for (int32_t i = 0; i < count; ++i)
    {
        require(sem.wait(0), "bulk permit");
    }
    const double elapsed = now() - started;
    require(elapsed > 0 && SemaphoreTests::countEmpty(sem), "bulk no surplus");
    std::printf("METRIC {\"name\":\"bulk\",\"permits\":%d,\"permits_per_second\":%.3f,\"elapsed_ms\":%.3f}\n", count,
        count * 1000000.0 / elapsed, elapsed / 1000);
}

void SemaphorePerformance::contention(const char* name, int32_t producers, int32_t consumers)
{
    Semaphore sem;
    std::printf("LAYOUT %s address=%p mod8=%u mod64=%u\n", name, static_cast<void*>(&sem),
        static_cast<unsigned>(reinterpret_cast<uintptr_t>(&sem) % 8),
        static_cast<unsigned>(reinterpret_cast<uintptr_t>(&sem) % 64));
    std::atomic<int32_t> consumed(0);
    const int32_t count = 4000000;
    SemaphorePerformanceThreads threads;
    require(producers > 0 && consumers > 0 && count % producers == 0 && count % consumers == 0,
        "contention workload division");
    const int32_t publishCount = count / producers;
    const int32_t consumeCount = count / consumers;
    for (int32_t p = 0; p < producers; ++p)
    {
        threads.add(
            /** 执行当前测试的线程步骤，捕获状态必须活到线程回收
            */
            [&, publishCount]()
            {
                for (int32_t i = 0; i < publishCount && !threads.cancelled(); ++i)
                {
                    require(sem.signal(), "sem signal");
                }
            });
    }
    for (int32_t c = 0; c < consumers; ++c)
    {
        threads.add(
            /** 执行当前测试的线程步骤，捕获状态必须活到线程回收
            */
            [&, consumeCount]()
            {
                int32_t local = 0;
                for (; local < consumeCount && !threads.cancelled(); ++local)
                {
                    require(sem.wait(5000), "contended wait");
                }
                consumed.fetch_add(local);
            });
    }
    threads.prepare();
    const double cpuBefore = cpu();
    const double started = now();
    threads.start();
    threads.join();
    const double elapsed = now() - started;
    const double cpuUsed = cpu() - cpuBefore;
    DWORD_PTR affinity = 0, available = 0;
    require(::GetProcessAffinityMask(::GetCurrentProcess(), &affinity, &available) != FALSE &&
        SemaphoreTests::cpuTimeValid(cpuUsed, elapsed / 1000, affinity), "contended process CPU time");
    require(elapsed > 0 && consumed.load() == count && SemaphoreTests::countEmpty(sem), "contended count exact");
    std::printf(
        "METRIC {\"name\":\"%s\",\"permits\":%d,\"permits_per_second\":%.3f,\"elapsed_ms\":%.3f,\"cpu_ms\":%.3f}\n",
        name, count, count * 1000000.0 / elapsed, elapsed / 1000, cpuUsed);
}

void SemaphorePerformance::handoff(bool cold, bool prepared)
{
    Semaphore request, reply, ready;
    if (prepared)
    {
        require(request.prepareSignalAndWait().status == SEMAPHORE_OK &&
                reply.prepareSignalAndWait().status == SEMAPHORE_OK,
            "local handoff preparation");
    }
    const int32_t measured = cold ? 300 : 20000;
    const int32_t warmup = cold ? 10 : 1000;
    std::vector<double> samples(measured);
    double observed = 0;
    SemaphorePerformanceThreads threads;
    threads.add(
        /** 执行当前测试的线程步骤，捕获状态必须活到线程回收
        */
        [&]()
        {
            for (int32_t i = 0; i < measured + warmup && !threads.cancelled(); ++i)
            {
                if (cold)
                {
                    require(ready.signal(), "ready signal");
                }
                require(request.wait(5000), "handoff request");
                if (cold)
                {
                    observed = now();
                }
                require(reply.signal(), "reply signal");
            }
        });
    threads.prepare();
    threads.start();
    for (int32_t i = 0; i < measured + warmup; ++i)
    {
        if (cold)
        {
            require(ready.wait(5000), "cold ready");
            // Sleep 可能在下一次时钟滴答时提前返回，按实际静置时间补足。
            const double settled = now() + 5000;
            ::Sleep(5);
            while (now() < settled)
            {
                ::Sleep(1);
            }
        }
        const double started = now();
        if (s_combined)
        {
            const SemaphoreSignalWaitResult result = request.signalAndWaitResult(reply, 5000);
            require(result.status == SEMAPHORE_OK && result.signalState == SEMAPHORE_COMMIT_DONE &&
                    result.waitState == SEMAPHORE_COMMIT_DONE,
                "local handoff reply");
        }
        else
        {
            require(request.signal(), "request signal");
            require(reply.wait(5000), "handoff reply");
        }
        const double elapsed = (cold ? observed : now()) - started;
        if (i >= warmup)
        {
            samples[i - warmup] = elapsed;
        }
    }
    threads.join();
    require(SemaphoreTests::countEmpty(request) && SemaphoreTests::countEmpty(reply) && SemaphoreTests::countEmpty(ready), "handoff leaves no surplus permits");
    // 就绪到发布之间静置，公开接口无法观测内核是否已经挂起线程。
    const char* metric = cold ? "idle5ms_publish_to_observe" : "warm_roundtrip";
    if (prepared != s_combined)
    {
        metric = prepared ? (cold ? "idle5ms_prepared_split" : "warm_prepared_split") :
            (cold ? "idle5ms_default_combined" : "warm_default_combined");
    }
    latency(metric, samples);
}

double SemaphorePerformance::eventDelay(const std::vector<double>& values, double start)
{
    if (values.empty() || !std::isfinite(start))
    {
        return -1;
    }
    double last = start;
    for (size_t i = 0; i < values.size(); ++i)
    {
        if (!std::isfinite(values[i]) || values[i] < start)
        {
            return -1;
        }
        last = (std::max)(last, values[i]);
    }
    const double elapsed = last - start;
    return std::isfinite(elapsed) ? elapsed : -1;
}

void SemaphorePerformance::events(int32_t count, bool prepared, int32_t expectedMisses)
{
    Semaphore event, ready, reply;
    if (prepared)
    {
        require(event.prepareSignalAndWait().status == SEMAPHORE_OK, "event backend preparation");
    }
    std::atomic<int32_t> generation(0);
    std::atomic<int32_t> rescueTimeouts(0);
    const int32_t measured = 200, warmup = 10;
    std::vector<double> observations(count), samples(measured);
    SemaphorePerformanceThreads threads;
    for (int32_t w = 0; w < count; ++w)
    {
        threads.add(
            /** 执行当前测试的线程步骤，捕获状态必须活到线程回收
            */
            [&, w]()
            {
                for (int32_t round = 1; round <= measured + warmup && !threads.cancelled(); ++round)
                {
                    // 等主线程取完上一轮所有观测值，避免早返回者提前访问同一事件池。
                    if (round > 1 && !threads.waitForStart())
                    {
                        return;
                    }
                    require(ready.signal(), "ready signal");
                    const double waiting = now();
                    // 每轮必须实际消费事件；代次标记仅校验归属，不能替代通知。
                    const SemaphoreResult received = event.eventWaitResult(1000);
                    const double observed = now();
                    if (received.status == SEMAPHORE_TIMEOUT && !received.committed)
                    {
                        // 把真实超时也交给主线程判定；其余等待者仍能报告同一轮的结果。
                        require(observed - waiting >= 990000, "event wait timed out too early");
                        rescueTimeouts.fetch_add(1);
                        require(reply.signal(), "event timeout acknowledgement");
                        return;
                    }
                    if (received.status != SEMAPHORE_OK || !received.committed)
                    {
                        std::fprintf(stderr, "WORKER: event status=%d native=%d committed=%d\n",
                            static_cast<int32_t>(received.status), received.nativeError, received.committed ? 1 : 0);
                        throw std::runtime_error("event wait failed");
                    }
                    require(generation.load() == round && observed - waiting < 5000000, "event belongs to another round");
                    observations[w] = observed;
                    require(reply.signal(), "reply signal");
                }
            });
    }
    threads.prepare();
    for (int32_t round = 1; round <= measured + warmup; ++round)
    {
        threads.start();
        for (int32_t w = 0; w < count; ++w)
        {
            require(ready.wait(5000), "event ready");
        }
        // 收齐本轮就绪后才能复位手动事件。异常退出由线程所有者设置取消并统一放行。
        threads.resetStart();
        // 就绪信号发生在登记前。等池占用后再静置，仍须由每个等待者确认真实交付。
        const double readyLimit = now() + 500000;
        for (;;)
        {
            const SemaphorePoolStats state = event.eventPoolStatistics();
            if (state.capacity == state.freeCapacity + state.retiredCapacity + static_cast<size_t>(count))
            {
                break;
            }
            require(now() < readyLimit && !threads.cancelled(), "INVALID_SAMPLE event setup not confirmed");
            ::Sleep(1);
        }
        ::Sleep(5);
        generation.store(round);
        const double started = now();
        if (expectedMisses != count)
        {
            const SemaphoreResult notified = event.tryEvent(count - expectedMisses > 1, true, true);
            require(notified.status == SEMAPHORE_OK, "event publication error");
            require(notified.committed, "INVALID_SAMPLE event registration not confirmed");
        }
        for (int32_t w = 0; w < count; ++w)
        {
            require(reply.wait(5000), "event completion missing");
        }
        const int32_t missed = rescueTimeouts.load();
        require(expectedMisses == 0 || missed == expectedMisses, "unexpected negative event delivery count");
        require(missed == 0, expectedMisses == count ? "event reply" : "INVALID_SAMPLE event registration or delivery unconfirmed");
        const double elapsed = eventDelay(observations, started);
        require(elapsed >= 0, "event observation precedes publication");
        if (round > warmup)
        {
            samples[round - warmup - 1] = elapsed;
        }
    }
    threads.join();
    require(SemaphoreTests::countEmpty(ready) && SemaphoreTests::countEmpty(reply) &&
        SemaphoreTests::countEmpty(event), "event workload leaves no count permits");
    latency(count == 1 ? "event_one_observed" : "event_all_8_observed", samples);
    std::printf("METRIC {\"name\":\"%s\",\"rescue_timeouts\":%d}\n",
        count == 1 ? "event_one_boundary" : "event_all_boundary", rescueTimeouts.load());
}

void SemaphorePerformance::idle()
{
    Semaphore sem;
    const double cpuBefore = cpu(), started = now();
    const SemaphoreResult idleResult = sem.waitResult(2000);
    require(idleResult.status == SEMAPHORE_TIMEOUT && !idleResult.committed, "idle timeout");
    const double elapsed = now() - started, used = cpu() - cpuBefore;
    require(elapsed >= 1900000 && elapsed < 4000000 && used >= 0 && used * 1000 < elapsed * 0.20,
        "idle budget and CPU usage");
    std::printf("METRIC {\"name\":\"idle\",\"wall_ms\":%.3f,\"cpu_ms\":%.3f,\"one_core_percent\":%.6f}\n",
        elapsed / 1000, used, used * 100000.0 / elapsed);
}

void SemaphorePerformance::lifecycle()
{
    const int32_t count = 10000000;
    for (int32_t i = 0; i < 1000; ++i)
    {
        Semaphore sem;
        require(sem.signal(), "sem signal");
        require(sem.wait(0), "lifecycle warmup");
        require(SemaphoreTests::countEmpty(sem), "lifecycle warmup balance");
    }
    DWORD handlesBefore = 0;
    require(::GetProcessHandleCount(::GetCurrentProcess(), &handlesBefore) != FALSE, "lifecycle handles before");
    const double started = now();
    for (int32_t i = 0; i < count; ++i)
    {
        Semaphore sem;
        require(sem.signal(), "sem signal");
        require(sem.wait(0), "lifecycle permit");
    }
    const double elapsed = now() - started;
    DWORD handlesAfter = 0;
    require(::GetProcessHandleCount(::GetCurrentProcess(), &handlesAfter) != FALSE, "lifecycle handles after");
    require(elapsed > 0, "positive lifecycle interval");
    if (handlesBefore == 0 || handlesAfter != handlesBefore)
    {
        std::fprintf(stderr, "RESOURCE_CHECK lifecycle handles_before=%lu handles_after=%lu\n", handlesBefore, handlesAfter);
        require(false, "lifecycle handles returned");
    }
    std::printf("METRIC {\"name\":\"lifecycle\",\"iterations\":%d,\"elapsed_ms\":%.3f,\"cycle_us\":%.3f,\"object_bytes\":%u}\n",
        count, elapsed / 1000, elapsed / count, static_cast<unsigned>(sizeof(Semaphore)));
    std::printf("METRIC {\"name\":\"lifecycle_resources\",\"handles_before\":%lu,\"handles_after\":%lu}\n",
        handlesBefore, handlesAfter);
}

void SemaphorePerformance::allocations()
{
#ifdef SEMAPHORE_PERF_ALLOCATION
    s_allocationCalls.store(0);
    s_allocationBytes.store(0);
    s_trackAllocations.store(true);
    try
    {
        Semaphore sem;
        s_trackAllocations.store(false);
        require(s_allocationCalls.load() == 0 && s_allocationBytes.load() == 0, "default construction allocated");
        std::printf("METRIC {\"name\":\"allocation_constructor\",\"calls\":%u,\"bytes\":%u,\"object_bytes\":%u}\n",
            static_cast<unsigned>(s_allocationCalls.load()), static_cast<unsigned>(s_allocationBytes.load()),
            static_cast<unsigned>(sizeof(Semaphore)));
        const char* phases[] = {"allocation_count_hot", "allocation_event_first", "allocation_event_reuse"};
        for (int32_t phase = 0; phase < 3; ++phase)
        {
            s_allocationCalls.store(0);
            s_allocationBytes.store(0);
            if (phase == 0)
            {
                s_trackAllocations.store(true);
                for (int32_t i = 0; i < 10000; ++i)
                {
                    require(sem.signal(), "sem signal");
                    require(sem.wait(0), "allocation count permit");
                }
            }
            else if (phase == 1)
            {
                // 第一次只验证建池成本和无人发布的超时，不用超时推断曾经入链。
                s_trackAllocations.store(true);
                const SemaphoreResult waited = sem.eventWaitResult(1);
                require(waited.status == SEMAPHORE_TIMEOUT && !waited.committed, "allocation event timeout");
            }
            else
            {
                // 辅助线程准备好后才开启统计。双方必须完成同一次事件交付，单纯超时不算复用。
                SemaphoreResult sent;
                SemaphorePerformanceThreads publisher;
                /** 首次提示过早时短暂休眠，等待真实登记，提交后绝不重复发布
                */
                publisher.add([&]()
                {
                    const ULONGLONG deadline = ::GetTickCount64() + 5000;
                    while (!publisher.cancelled() && ::GetTickCount64() < deadline)
                    {
                        sent = sem.tryEvent();
                        if (sent.status != SEMAPHORE_OK || sent.committed)
                        {
                            return;
                        }
                        ::Sleep(1);
                    }
                });
                publisher.prepare();
                s_trackAllocations.store(true);
                publisher.start();
                const SemaphoreResult waited = sem.eventWaitResult(5000);
                publisher.join();
                require(sent.status == SEMAPHORE_OK && sent.committed && waited.status == SEMAPHORE_OK && waited.committed,
                    "allocation event reuse requires actual delivery");
            }
            s_trackAllocations.store(false);
            if (phase == 2)
            {
                // 通知与等待可能同时持有记录，等双方结束后排出暂不能复用的退役项。
                size_t released = 0;
                require(sem.maintainEventPool(released).status == SEMAPHORE_OK && released == 0,
                    "allocation event cleanup");
            }
            if (phase == 0)
            {
                require(SemaphoreTests::countEmpty(sem), "allocation count leaves no surplus permits");
            }
            if (phase == 1)
            {
                // 首次建立默认池必有一个池对象和16次记录申请，防止失效的计数器把所有路径报成零。
                require(s_allocationCalls.load() >= 17 && s_allocationBytes.load() >= sem.eventPoolStatistics().retainedBytes,
                    "allocation observer missed initial event pool");
            }
            else
            {
                // 独立执行也要拒绝计数热路径和事件复用中的申请，不能只依赖父进程复核日志。
                require(s_allocationCalls.load() == 0 && s_allocationBytes.load() == 0, phases[phase]);
            }
            std::printf("METRIC {\"name\":\"%s\",\"calls\":%u,\"bytes\":%u}\n", phases[phase],
                static_cast<unsigned>(s_allocationCalls.load()), static_cast<unsigned>(s_allocationBytes.load()));
        }
        const SemaphorePoolStats stats = sem.eventPoolStatistics();
        require(stats.capacity == 16 && stats.freeCapacity == 16 && stats.retiredCapacity == 0 &&
                stats.reservedCapacity == 0 && stats.successfulGrowCount == 0,
            "allocation event pool initialized and fully returned");
        std::printf("METRIC {\"name\":\"event_pool_retained\",\"capacity\":%u,\"free\":%u,\"retired\":%u,\"bytes\":%u}\n",
            static_cast<unsigned>(stats.capacity), static_cast<unsigned>(stats.freeCapacity),
            static_cast<unsigned>(stats.retiredCapacity), static_cast<unsigned>(stats.retainedBytes));
        // 仅在独立分配统计配置下复用固定池负载，正式计时不安装分配器。
        poolCycles(1);
        poolCycles(8);
        poolCycles(64);
        poolCycles(8, true);
        poolCycles(64, true);
    }
    catch (...)
    {
        s_trackAllocations.store(false);
        throw;
    }
    s_trackAllocations.store(false);
#endif
}

void SemaphorePerformance::poolCycles(size_t count, bool single)
{
#if defined(SEMAPHORE_TEST_POOL_PERFORMANCE) || defined(SEMAPHORE_PERF_ALLOCATION)
    require(count == 1 || count == 8 || count == 64, "pool cycle batch size");
    SemaphorePoolConfig config;
    config.initialCapacity = count;
    config.maxCapacity = count;
    SemaphoreEventPool pool(config);
    SemaphoreTests::checkPool(pool, config.initialCapacity);
    const size_t repetitions = 1000 / count;
    // 每次登记都会覆盖对应指针。数组只在计时前初始化，避免小批次反复支付整组清零的成本。
    SemaphoreEventRecord* records[64] = {};
#ifdef SEMAPHORE_PERF_ALLOCATION
    s_allocationCalls.store(0);
    s_allocationBytes.store(0);
    s_trackAllocations.store(true);
    const size_t batches = 1;
#else
    std::vector<double> samples(300);
    const size_t batches = samples.size() + 30;
#endif
    // 用循环下标兼作尚未归还的数量，计时区不使用白盒跟踪表。
    size_t held = 0;
    try
    {
        for (size_t batch = 0; batch < batches; ++batch)
        {
#ifndef SEMAPHORE_PERF_ALLOCATION
            const double start = now();
#endif
            for (size_t i = 0; i < repetitions; ++i)
            {
                for (; held < count; ++held)
                {
                    require(pool.begin(records[held]).status == SEMAPHORE_OK &&
                        records[held] != nullptr, "pool cycle registration");
                }
                const size_t calls = single ? count : 1;
                for (size_t call = 0; call < calls; ++call)
                {
                    const SemaphoreResult result = pool.notify(!single);
                    require(result.status == SEMAPHORE_OK && result.committed, "pool cycle notification");
                }
                while (held != 0)
                {
                    require(pool.finish(records[--held]), "pool cycle notified record release");
                }
            }
#ifndef SEMAPHORE_PERF_ALLOCATION
            const double duration = now() - start;
            if (batch >= 30)
            {
                samples[batch - 30] = duration / (repetitions * count);
            }
#endif
        }
    }
    catch (...)
    {
#ifdef SEMAPHORE_PERF_ALLOCATION
        s_trackAllocations.store(false);
#endif
        while (held != 0)
        {
            pool.finish(records[--held]);
        }
        throw;
    }
#ifdef SEMAPHORE_PERF_ALLOCATION
    s_trackAllocations.store(false);
    require(s_allocationCalls.load() == 0 && s_allocationBytes.load() == 0, "fixed pool made a temporary allocation");
    std::printf("METRIC {\"name\":\"allocation_pool_%s%u\",\"calls\":%u,\"bytes\":%u}\n",
        single ? "single_" : "", static_cast<unsigned>(count), static_cast<unsigned>(s_allocationCalls.load()),
        static_cast<unsigned>(s_allocationBytes.load()));
#endif
    const SemaphorePoolStats stats = pool.statistics();
    require(stats.capacity == count && stats.freeCapacity == count && stats.retiredCapacity == 0 &&
            stats.reservedCapacity == 0 && stats.successfulGrowCount == 0,
        "pool cycle capacity and references return without growth");
#ifndef SEMAPHORE_PERF_ALLOCATION
    std::printf("METRIC {\"name\":\"pool_work_%s%u\",\"record_bytes\":%u,\"retained_bytes\":%u,"
        "\"records_per_sample\":%u,\"batch_records\":%u,\"repetitions\":%u}\n",
        single ? "single_" : "", static_cast<unsigned>(count), static_cast<unsigned>(sizeof(SemaphoreEventRecord)),
        static_cast<unsigned>(stats.retainedBytes), static_cast<unsigned>(repetitions * count),
        static_cast<unsigned>(count), static_cast<unsigned>(repetitions));
    const char* broadcast = count == 1 ? "event_pool_cycle" : (count == 8 ? "event_pool_batch_8" : "event_pool_batch_64");
    latency(single ? (count == 8 ? "event_pool_single_8" : "event_pool_single_64") : broadcast, samples);
#endif
#else
    (void)single;
    (void)count;
#endif
}

int32_t SemaphorePerformance::peer(const char* name, bool combined)
{
    try
    {
        {
            SemaphoreBenchmarkEndpoint request, reply;
            require(request.tryOpenProcessSemaphore(name), "peer open request");
            require(reply.tryOpenProcessSemaphore(std::string(name) + "r"), "peer open reply");
            require(reply.tryProcessSignal() == 0, "peer ready");
            require(request.processWait(5000), "peer first request");
            for (int32_t i = 0; i < 2100; ++i)
            {
                if (combined && i != 2099)
                {
                    const SemaphoreSignalWaitResult result = reply.processSignalAndWaitResult(request, 5000);
                    require(result.status == SEMAPHORE_OK && result.signalState == SEMAPHORE_COMMIT_DONE &&
                            result.waitState == SEMAPHORE_COMMIT_DONE,
                        "peer reply and next request");
                }
                else
                {
                    require(reply.tryProcessSignal() == 0, "peer reply");
                    if (i != 2099)
                    {
                        require(request.processWait(5000), "peer request");
                    }
                }
            }
        }
        // 对端对象析构后再判定清理结果，不能在return表达式求值时提前宣布成功。
#ifdef SEMAPHORE_TEST_NATIVE_CONTROL
        require(SemaphoreNativeIpc::nativeCleanupFailures() == 0, "peer native cleanup errors");
#endif
        require(Semaphore::cleanupFailures() == 0, "peer Semaphore cleanup errors");
        return 0;
    }
    catch (...)
    {
        return 1;
    }
}

#ifndef SEMAPHORE_TEST_NATIVE_CONTROL
/** 先独占创建空端点，交给公开接口打开后立即释放夹具引用，不计入往返时间
@param [in,out] endpoint 接收新建端点的对象
@param [in] name 当前子进程独占的端点名称
@return 仅当名称未占用且打开、关闭均成功时返回真
*/
static bool OpenFreshEndpoint(Semaphore& endpoint, const std::string& name)
{
    HANDLE fixture = ::CreateSemaphoreA(nullptr, 0, 2, name.c_str());
    if (fixture == nullptr)
    {
        return false;
    }
    bool opened = false;
    try
    {
        opened = ::GetLastError() != ERROR_ALREADY_EXISTS && endpoint.openProcessResult(name).status == SEMAPHORE_OK;
    }
    catch (...)
    {
        if (!::CloseHandle(fixture))
        {
            s_cleanupFailures.fetch_add(1);
        }
        throw;
    }
    return ::CloseHandle(fixture) != FALSE && opened;
}
#endif

void SemaphorePerformance::ipc()
{
    SemaphoreBenchmarkEndpoint request, reply;
    char name[48];
    std::sprintf(name, "SPPerf%lu_%08x", ::GetCurrentProcessId(), static_cast<unsigned>(::GetTickCount()));
#ifdef SEMAPHORE_TEST_NATIVE_CONTROL
    request.createProcessSemaphore(name, 2);
    reply.createProcessSemaphore(std::string(name) + "r", 2);
#else
    require(OpenFreshEndpoint(request, name) && OpenFreshEndpoint(reply, std::string(name) + "r"), "fresh IPC pair");
#endif
    const std::string executable = SemaphoreTestProcess::executable();
    const std::string command = std::string("\"") + executable +
        (s_combined ? "\" --performance-peer-combined " : "\" --performance-peer ") + name + " " +
        SemaphoreTestProcess::peerIdentity();
    std::vector<char> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(0);
    std::vector<double> samples(2000);
    STARTUPINFOA startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    require(::CreateProcessA(nullptr, &mutableCommand[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                &startup, &process) != FALSE,
        "spawn IPC peer");
    try
    {
        require(reply.processWait(5000), "IPC ready");
        for (int32_t i = 0; i < 2100; ++i)
        {
            const double started = now();
            if (s_combined)
            {
                const SemaphoreSignalWaitResult result = request.processSignalAndWaitResult(reply, 5000);
                require(result.status == SEMAPHORE_OK && result.signalState == SEMAPHORE_COMMIT_DONE &&
                        result.waitState == SEMAPHORE_COMMIT_DONE,
                    "IPC roundtrip");
            }
            else
            {
                require(request.tryProcessSignal() == 0 && reply.processWait(5000), "IPC roundtrip");
            }
            const double elapsed = now() - started;
            if (i >= 100)
            {
                samples[i - 100] = elapsed;
            }
        }
        require(::WaitForSingleObject(process.hProcess, 5000) == WAIT_OBJECT_0, "IPC peer exit");
        DWORD status = 1;
        require(::GetExitCodeProcess(process.hProcess, &status) != FALSE && status == 0, "IPC peer status");
    }
    catch (...)
    {
        // 等待失败也不能当作对端已退出，清理只针对本次成功创建的子进程。
        const DWORD observed = ::WaitForSingleObject(process.hProcess, 0);
        if (observed != WAIT_OBJECT_0)
        {
            if (observed == WAIT_FAILED)
            {
                const DWORD error = ::GetLastError();
                std::fprintf(stderr, "FAIL IPC peer cleanup wait error=%lu\n", static_cast<unsigned long>(error));
                s_cleanupFailures.fetch_add(1);
            }
            const bool stopped = ::TerminateProcess(process.hProcess, 91) != FALSE;
            if (::WaitForSingleObject(process.hProcess, 5000) != WAIT_OBJECT_0 || !stopped)
            {
                std::fprintf(stderr, "FAIL IPC peer termination or reap\n");
                s_cleanupFailures.fetch_add(1);
            }
        }
        if (!::CloseHandle(process.hThread))
        {
            s_cleanupFailures.fetch_add(1);
        }
        if (!::CloseHandle(process.hProcess))
        {
            s_cleanupFailures.fetch_add(1);
        }
        throw;
    }
    const bool threadClosed = ::CloseHandle(process.hThread) != FALSE;
    const bool processClosed = ::CloseHandle(process.hProcess) != FALSE;
    require(threadClosed && processClosed, "IPC process handles closed");
#ifdef SEMAPHORE_TEST_NATIVE_CONTROL
    require(!request.processWait(0) && !reply.processWait(0), "IPC workload leaves no surplus permits");
#else
    const SemaphoreResult remainingRequest = request.processWaitResult(0);
    const SemaphoreResult remainingReply = reply.processWaitResult(0);
    require(remainingRequest.status == SEMAPHORE_TIMEOUT && !remainingRequest.committed &&
        remainingReply.status == SEMAPHORE_TIMEOUT && !remainingReply.committed, "empty IPC endpoints");
#endif
    latency("ipc_roundtrip", samples);
}

int32_t SemaphorePerformance::run(int32_t id, bool combined)
{
    try
    {
        LARGE_INTEGER frequency;
        require(::QueryPerformanceFrequency(&frequency) != FALSE && frequency.QuadPart > 0, "QPC frequency");
        s_microsecondsPerTick = 1000000.0 / frequency.QuadPart;
#ifdef SEMAPHORE_PERF_ALLOCATION
        s_combined = false;
#else
        // 58 固定组合，72 的组合模式表示实际预备事件后端。其他不支持切换的负载固定为分步。
        s_combined = id == 58 || (combined && (id == 55 || id == 66 || id == 72 || id == 74));
#endif
        DWORD_PTR affinity = 0, systemAffinity = 0;
        const DWORD priority = ::GetPriorityClass(::GetCurrentProcess());
        require(priority != 0 && ::GetProcessAffinityMask(::GetCurrentProcess(), &affinity, &systemAffinity),
            "read actual benchmark scheduling configuration");
        std::printf("ENV pid=%lu logical_processors=%u sizeof_semaphore=%u affinity=%I64x priority=%lu combined=%d\n",
            ::GetCurrentProcessId(), std::thread::hardware_concurrency(), static_cast<unsigned>(sizeof(Semaphore)),
            static_cast<unsigned long long>(affinity), priority, s_combined ? 1 : 0);
        // 负向自检把两个流写入同一日志，先写完环境行再启动可能输出错误的线程。
        if (id < 0)
        {
            require(std::fflush(stdout) == 0, "flush negative test environment");
        }
        if (id == -74)
        {
            // 反向自检让工作线程先失败，再由主线程模拟准备失败，验证真实错误优先。
            SemaphorePerformanceThreads threads;
            threads.add([]()
            {
                throw std::runtime_error("worker fixture failure");
            });
            threads.start();
            const double deadline = now() + 5000000;
            while (!threads.cancelled() && now() < deadline)
            {
                ::Sleep(1);
            }
            throw std::runtime_error("INVALID_SAMPLE worker fixture");
        }
        if (id == -72 || id == -73 || id == -75)
        {
            const int32_t count = id == -72 ? 1 : 8;
            events(count, false, id == -75 ? 7 : count);
        }
#ifdef SEMAPHORE_PERF_ALLOCATION
        else if (id == 55)
        {
            allocations();
        }
        else
        {
            return 77;
        }
#else
        else if (id == 79)
        {
#ifdef SEMAPHORE_TEST_POOL_PERFORMANCE
            poolCycles(1);
            poolCycles(8);
            poolCycles(64);
            poolCycles(8, true);
            poolCycles(64, true);
#else
            return 77;
#endif
        }
        else if (id == 71)
        {
            alignment();
        }
        else if (id == 72)
        {
            events(1, s_combined);
            events(8, s_combined);
        }
        else if (id == 55 || id == 73)
        {
            // 先测无工作线程的生命周期，避免前一组CRT线程延迟清理污染全进程句柄基线。
            lifecycle();
            bulk();
            contention("spsc_1p1c", 1, 1);
            contention("mpsc_4p1c", 4, 1);
            contention("mpmc_4p4c", 4, 4);
            contention("mpmc_8p8c", 8, 8);
            contention("mpmc_16p16c", 16, 16);
            if (id == 55)
            {
                handoff(false, s_combined);
                handoff(true, s_combined);
                events(1, s_combined);
                events(8, s_combined);
                ipc();
                idle();
            }
        }
        else if (id == 57 || id == 58 || id == 74)
        {
            ipc();
        }
        else
        {
            // 每次独立测量两个后端，先测默认后端，再测已准备后端，保持分步和组合的执行次序一致。
            handoff(false, false);
            handoff(true, false);
            handoff(false, true);
            handoff(true, true);
            ipc();
            idle();
        }
#endif
#ifdef SEMAPHORE_TEST_NATIVE_CONTROL
        require(SemaphoreNativeIpc::nativeCleanupFailures() == 0, "native cleanup errors");
#endif
        require(s_cleanupFailures.load() == 0, "benchmark cleanup errors");
        require(Semaphore::cleanupFailures() == 0, "Semaphore cleanup errors");
        std::printf("DETAIL id=%d all performance workload invariants\n", id);
        return 0;
    }
    catch (const std::exception& error)
    {
        // 异常展开已完成。负向用例也要拒绝混入清理故障的预期失败。
        if (s_cleanupFailures.load() != 0 || Semaphore::cleanupFailures() != 0
#ifdef SEMAPHORE_TEST_NATIVE_CONTROL
            || SemaphoreNativeIpc::nativeCleanupFailures() != 0
#endif
            )
        {
            std::fprintf(stderr, "FAIL id=%d cleanup failure, main=%s\n", id, error.what());
            return 1;
        }
        if (s_workerFailure.load())
        {
            std::fprintf(stderr, "FAIL id=%d worker failure; main=%s\n", id, error.what());
            return 1;
        }
        if (std::strncmp(error.what(), "INVALID_SAMPLE ", 15) == 0)
        {
            std::fprintf(stderr, "INVALID id=%d %s\n", id, error.what());
            return 125;
        }
        std::fprintf(stderr, "FAIL id=%d %s\n", id, error.what());
        return 1;
    }
}