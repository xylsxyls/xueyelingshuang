#include "SemaphoreTests.h"
#include "SemaphoreTestHooks.h"
#include "SemaphoreRetryTests.h"
#include "SemaphoreTestProcess.h"
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
#include "SemaphoreRetry.h"
#include "SemaphoreDeadline.h"
#endif
#if defined(_WIN32) && defined(PROCESS_WORK_PORTABLE_NOTIFY)
#include "SemaphoreTestProcessMemory.h"
#elif !defined(_WIN32)
#include "SemaphoreProcessMemory.h"
#endif
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <stdexcept>
#include <system_error>
#include <limits>
#include <memory>
#include <new>
#ifdef _WIN32
#include <Windows.h>
#else
#include <unistd.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <signal.h>
#ifndef SEMAPHORE_TEST_EXTERNAL_LAUNCH
#include <spawn.h>
extern char** environ;
#endif
#endif

#if defined(_WIN32) && (defined(SEMAPHORE_TEST_POSIX_NAME) || defined(PROCESS_WORK_PORTABLE_NOTIFY))
int nanosleep(const timespec* requested, timespec* remaining)
{
    if (requested == nullptr || requested->tv_sec != 0 || requested->tv_nsec < 0 ||
        requested->tv_nsec >= 1000000000)
    {
        errno = EINVAL;
        return -1;
    }
    ::Sleep(static_cast<DWORD>((requested->tv_nsec + 999999) / 1000000));
    if (remaining != nullptr)
    {
        remaining->tv_sec = 0;
        remaining->tv_nsec = 0;
    }
    return 0;
}
#endif

#ifdef SEMAPHORE_TEST_INSTRUMENTATION
// 夹具兜底归还不能把漏掉显式 finish 的正常用例判为通过。
static std::atomic<bool> s_missingFinish(false);

SemaphoreTestRecords::SemaphoreTestRecords(SemaphoreEventPool* events, SemaphoreCount* counts, std::atomic<uint64_t>* state) :
m_events(events),
m_counts(counts),
m_state(state)
{
    for (size_t i = 0; i < sizeof(m_slots) / sizeof(m_slots[0]); ++i)
    {
        std::atomic_init(&m_slots[i], static_cast<SemaphoreEventRecord*>(nullptr));
    }
}

SemaphoreTestRecords::~SemaphoreTestRecords()
{
    for (size_t i = sizeof(m_slots) / sizeof(m_slots[0]); i != 0; --i)
    {
        SemaphoreEventRecord* record = m_slots[i - 1].load();
        if (record != nullptr)
        {
            s_missingFinish.store(true);
            release(record);
        }
    }
    if (m_counts != nullptr)
    {
        m_counts->clear(*m_state);
    }
}

void SemaphoreTestRecords::remember(SemaphoreEventRecord* record)
{
    if (record == nullptr)
    {
        return;
    }
    for (size_t i = 0; i < sizeof(m_slots) / sizeof(m_slots[0]); ++i)
    {
        SemaphoreEventRecord* empty = nullptr;
        if (m_slots[i].compare_exchange_strong(empty, record))
        {
            return;
        }
    }
    release(record);
    throw std::runtime_error("too many concurrent test registrations");
}

bool SemaphoreTestRecords::finish(SemaphoreEventRecord* record)
{
    if (record != nullptr)
    {
        for (size_t i = 0; i < sizeof(m_slots) / sizeof(m_slots[0]); ++i)
        {
            SemaphoreEventRecord* expected = record;
            if (m_slots[i].compare_exchange_strong(expected, nullptr))
            {
                return release(record);
            }
        }
    }
    throw std::runtime_error("unknown test registration");
}

bool SemaphoreTestRecords::release(SemaphoreEventRecord* record)
{
    return m_events != nullptr ? m_events->finish(record) : m_counts->finish(*m_state, record);
}

SemaphoreTestEventPool::SemaphoreTestEventPool(const SemaphorePoolConfig& config) :
SemaphoreEventPool(config),
m_records(this, nullptr, nullptr)
{

}

SemaphoreResult SemaphoreTestEventPool::begin(SemaphoreEventRecord*& record, const SemaphoreDeadline* deadline)
{
    const SemaphoreResult result = SemaphoreEventPool::begin(record, deadline);
    m_records.remember(record);
    return result;
}

bool SemaphoreTestEventPool::finish(SemaphoreEventRecord* record)
{
    return m_records.finish(record);
}

SemaphoreTestCountPool::SemaphoreTestCountPool(std::atomic<uint64_t>& state, const SemaphorePoolConfig& config) :
SemaphoreCount(config),
m_state(&state),
m_records(nullptr, this, &state)
{

}

SemaphoreResult SemaphoreTestCountPool::begin(SemaphoreEventRecord*& record, bool probe,
    const SemaphoreDeadline* deadline, const SemaphoreWaitPolicy* policy)
{
    const SemaphoreResult result = SemaphoreCount::begin(*m_state, record, probe, deadline, policy);
    m_records.remember(record);
    return result;
}

bool SemaphoreTestCountPool::finish(SemaphoreEventRecord* record)
{
    return m_records.finish(record);
}
#endif

static std::atomic<SemaphoreTestGate*> s_gate(nullptr);
// 每个原生用例独占一个进程。插桩内只记录失败，避免异常跳过被测库的读者退出。
static std::atomic<bool> s_gateExpired(false);
static std::atomic<int32_t> s_faultPoint(0);
static std::atomic<int32_t> s_faultCountdown(0);
// 已完成事件入链的次数，与计数入口及计数入链分开统计。
static std::atomic<uint32_t> s_eventRegistrations(0);
// 仅白盒清理路径计入扫描的节点数，正式库不插桩。
static std::atomic<uint32_t> s_sweepVisits(0);
static std::atomic<uint32_t> s_countAdmissions(0);
// 记录惰性建池的成功发布次数，避免只用最终容量推断并发交错。
static std::atomic<uint32_t> s_poolPublications(0);
// 非空批次开始分配前的边界，运行期扩容到达时已原子预留容量。
static std::atomic<uint32_t> s_poolBatches(0);
static Semaphore* s_seedObject = nullptr;
static uint64_t s_seedValue = 0;
static std::atomic<uint64_t> s_largeSeed(0);
static std::atomic<int32_t> s_spuriousWakes(0);
static double s_spuriousUntil = 0;
static std::atomic<uint32_t> s_publishAttempts(0);
// 仅在组合等待的目标复位或系统组合操作失败时核对源端补提示次数
static std::atomic<uint32_t> s_recoveryHints(0);
// 本地组合系统调用尝试次数和成功发出系统事件的次数
static std::atomic<uint32_t> s_nativeExchanges(0);
static std::atomic<uint32_t> s_nativeHints(0);
// Windows 本地事件复位并核对期限后实际进入单对象等待的次数
static std::atomic<uint32_t> s_nativeSleeps(0);

// UINT32_MAX关闭记录，0等待下一次实际睡眠参数。
static std::atomic<uint32_t> s_observedSlice(UINT32_MAX);

// 本轮退避采用的提示次数，配置用例在同一线程读取。
static std::atomic<uint32_t> s_observedPauses(0);
// 相邻两轮可能都达到暂停上限，另记调用次数以识别错位的竞争注入。
static std::atomic<uint32_t> s_pauseCalls(0);
// 只统计触发退让时已执行的让步调用，不能据此判断 OS 选中了哪个线程。
static std::atomic<uint32_t> s_observedYields(0);

// 仅参数用例在独占阶段设置，其他用例不注入消费竞争。
static std::atomic<uint32_t> s_lostConsumptions(0);

bool SemaphoreTestLostConsumption()
{
    uint32_t remaining = s_lostConsumptions.load();
    return remaining != 0 && s_lostConsumptions.compare_exchange_strong(remaining, remaining - 1);
}

// 独占单线程用例启动序列，其余用例只读零值
static int32_t s_retryStep = 0;
// 下一次发布入口保存上一轮的观测，防止仅验证最后一次退让
static uint32_t s_firstPauses = 0;
static uint32_t s_secondPauses = 0;

int32_t SemaphoreTestRetryStep()
{
    if (s_retryStep == 0)
    {
        return 0;
    }
    const uint32_t pauses = s_observedPauses.exchange(UINT32_MAX);
    if (s_retryStep == 3)
    {
        s_firstPauses = pauses;
    }
    if (s_retryStep == 2)
    {
        s_secondPauses = pauses;
    }
    return s_retryStep--;
}

void SemaphoreTestObserveYield()
{
    ++s_observedYields;
    if (s_faultPoint.load() == 37)
    {
        SemaphoreTestHook(37, nullptr);
    }
}

void SemaphoreTestObservePauses(uint32_t pauses)
{
    s_observedPauses.store(pauses);
    s_pauseCalls.fetch_add(1);
}

// 仅在跨秒用例中开启首个内核等待参数采样，其他并发用例保持关闭。
static std::atomic<int64_t> s_firstFutex(-1);

void SemaphoreTestObserveFutex(int64_t seconds, int64_t nanos)
{
    int64_t expected = 0;
    const int64_t value = seconds == 1 && nanos >= 0 && nanos < 1000000000 ? 1000000000 + nanos : -2;
    s_firstFutex.compare_exchange_strong(expected, value);
}

void SemaphoreTestObserveSlice(uint32_t milliseconds)
{
    uint32_t expected = 0;
    s_observedSlice.compare_exchange_strong(expected, milliseconds);
}

uint32_t SemaphoreTestPublishAttempts(bool reset)
{
    return reset ? s_publishAttempts.exchange(0) : s_publishAttempts.load();
}

bool SemaphoreTestSpuriousWake()
{
    if (s_spuriousUntil == 0 || SemaphoreTests::now() >= s_spuriousUntil)
    {
        return false;
    }
    SemaphoreTests::pause(1);
    s_spuriousWakes.fetch_add(1);
    return true;
}

void SemaphoreTestBackend(bool addressWait)
{
    static std::atomic<bool> s_reported(false);
    if (!s_reported.exchange(true))
    {
        std::printf("BACKEND %s\n", addressWait ? "WaitOnAddress" : "manual-reset-event");
        // 负向测试随后可能向同一文件写标准错误，入口统一检查各流的错误标志。
        std::fflush(stdout);
    }
}

#ifdef SEMAPHORE_TEST_INSTRUMENTATION
static std::atomic<int32_t> s_allocationCountdown(0);
static std::atomic<int32_t> s_allocationCalls(0);
// 真实成功申请减释放次数，用于反复构造、池销毁和映射收尾的回落检查
static std::atomic<int32_t> s_liveAllocations(0);

/** 测试专用申请入口，注入失败并统计活跃分配，不编入生产库
@param [in] size 请求字节数，0按一个字节申请
@return 已申请内存；注入或真实失败抛bad_alloc交给测试边界
*/
void* operator new(size_t size)
{
    s_allocationCalls.fetch_add(1);
    if (s_allocationCountdown.load() > 0 && s_allocationCountdown.fetch_sub(1) == 1)
    {
        throw std::bad_alloc();
    }
    void* result = std::malloc(size == 0 ? 1 : size);
    if (result == nullptr)
    {
        throw std::bad_alloc();
    }
    s_liveAllocations.fetch_add(1);
    return result;
}

/** 释放测试分配并更新活跃计数
@param [in] value 本分配器产生的内存，允许为空
*/
void operator delete(void* value) throw()
{
    if (value != nullptr)
    {
        s_liveAllocations.fetch_sub(1);
    }
    std::free(value);
}

/** 数组申请共用测试分配与失败注入入口
@param [in] size 请求字节数
@return 分配内存；失败抛bad_alloc
*/
void* operator new[](size_t size)
{
    return ::operator new(size);
}

/** 数组释放共用测试活跃计数
@param [in] value 数组申请入口返回的内存，允许为空
*/
void operator delete[](void* value) throw()
{
    ::operator delete(value);
}

/** 显式调用可替换的分配函数，避免编译器省略配对的 new 和 delete 表达式。
构造异常时释放原始存储，再交给调用者验证异常类型。
*/
static void ExerciseHeapConstruction()
{
    void* storage = ::operator new(sizeof(Semaphore));
    try
    {
        Semaphore* instance = ::new (storage) Semaphore;
        instance->~Semaphore();
    }
    catch (...)
    {
        ::operator delete(storage);
        throw;
    }
    ::operator delete(storage);
}
#endif

int32_t SemaphoreTestFault(int32_t point)
{
    // 广播在指定提示及后续提示连续失败，用不同错误码验证首错不会被覆盖。
    if (point == 2 && s_faultPoint.load() == 41)
    {
        const int32_t remaining = s_faultCountdown.fetch_sub(1);
        return remaining > 1 ? 0 : (remaining == 1 ? 123 : 124);
    }
    if (s_faultPoint.load() == point && s_faultCountdown.fetch_sub(1) == 1)
    {
        return 123;
    }
    return 0;
}

uint32_t SemaphoreTestCountAdmissions()
{
    return s_countAdmissions.load();
}

void SemaphoreTestHook(int32_t point, Semaphore* object)
{
    if (point == 34)
    {
        s_nativeSleeps.fetch_add(1);
        return;
    }
    if (point == 32)
    {
        s_nativeExchanges.fetch_add(1);
        return;
    }
    if (point == 33)
    {
        s_nativeHints.fetch_add(1);
        return;
    }
    if (point == 31)
    {
        s_recoveryHints.fetch_add(1);
        return;
    }
    if (point == 27)
    {
        s_poolPublications.fetch_add(1);
    }
    if (point == 8)
    {
        s_countAdmissions.fetch_add(1);
    }
    if (point == 10)
    {
        s_publishAttempts.fetch_add(1);
    }
    if (point == 1)
    {
        s_eventRegistrations.fetch_add(1);
    }
    SemaphoreTestGate* gate = s_gate.load();
    if (gate != nullptr)
    {
        gate->hit(point);
    }
}

void SemaphoreTestPoolHook(int32_t point, SemaphoreEventPool* pool)
{
    // 80 号在访问第二个节点时暂停一位退出者，另一位退出者可独立摘掉它的前驱。
    if (point == 12 && s_sweepVisits.fetch_add(1) != 1)
    {
        return;
    }
    if (point == 4)
    {
        s_poolBatches.fetch_add(1);
    }
    SemaphoreTestGate* gate = s_gate.load();
    if (gate != nullptr)
    {
        gate->hit(point + 100);
    }
}

void SemaphoreTestWakeHook()
{
    SemaphoreTestGate* gate = s_gate.load();
    if (gate != nullptr)
    {
        gate->hit(6);
    }
}

bool SemaphoreTestCountSeed(Semaphore* object, uint64_t& value)
{
    value = s_seedValue;
    if (object == s_seedObject && value > (UINT64_MAX >> 1))
    {
        s_largeSeed.store(value);
    }
    return object == s_seedObject;
}

uint64_t SemaphoreTestLargeCount(uint64_t value)
{
    const uint64_t seed = s_largeSeed.exchange(0);
    return seed == 0 ? value : seed;
}

SemaphoreTestThreads::SemaphoreTestThreads() :
m_errors(0)
{
    m_threads.reserve(32);
}

SemaphoreTestThreads::~SemaphoreTestThreads()
{
    collect(m_threads);
}

bool SemaphoreTestThreads::collect(std::vector<std::thread>& threads)
{
    bool success = true;
    for (size_t i = 0; i < threads.size(); ++i)
    {
        while (threads[i].joinable())
        {
            try
            {
                threads[i].join();
            }
            catch (...)
            {
                // 不能分离仍在使用栈上数据的线程，也不能让可连接线程进入析构。
                if (success)
                {
                    std::fprintf(stderr, "WORKER: thread join failed\n");
                    std::fflush(stderr);
                    success = false;
                }
#ifdef _WIN32
                ::Sleep(10);
#else
                ::usleep(10000);
#endif
            }
        }
    }
    return success;
}

void SemaphoreTestThreads::start(const std::function<void()>& task)
{
    m_threads.emplace_back(
        /** 执行当前测试的线程步骤，捕获状态必须活到线程回收
        */
        [this, task]()
        {
            try
            {
                task();
            }
            catch (const std::exception& error)
            {
                std::fprintf(stderr, "WORKER: %s\n", error.what());
                m_errors.fetch_add(1);
            }
            catch (...)
            {
                m_errors.fetch_add(1);
            }
        });
}

void SemaphoreTestThreads::join()
{
    SemaphoreTests::check(collect(m_threads), "thread join failed");
    if (s_gateExpired.load())
    {
        std::fprintf(stderr, "WORKER: pause gate expired before release\n");
        SemaphoreTests::check(false, "pause gate failure");
    }
    SemaphoreTests::check(m_errors.load() == 0, "worker exception");
}

SemaphoreTestGate::SemaphoreTestGate(int32_t point) :
m_point(point),
m_arrived(false),
m_released(false)
{
    s_gate.store(this);
}

SemaphoreTestGate::~SemaphoreTestGate()
{
    release();
    s_gate.store(nullptr);
}

void SemaphoreTestGate::hit(int32_t point)
{
    try
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        if (point != m_point || m_arrived || m_released)
        {
            return;
        }
        m_arrived = true;
        m_changed.notify_all();
        const bool released = m_changed.wait_for(lock, std::chrono::seconds(5),
            /** 检查暂停门的受保护状态
            @return 本轮是否已经放行
            */
            [this]()
            {
                return m_released;
            });
        if (!released)
        {
            s_gateExpired.store(true);
        }
    }
    catch (...)
    {
        s_gateExpired.store(true);
    }
}

bool SemaphoreTestGate::reached()
{
    std::unique_lock<std::mutex> lock(m_mutex);
    return m_changed.wait_for(lock, std::chrono::seconds(5),
        /** 检查暂停门的受保护状态
        @return 本轮是否已经有线程到达
        */
        [this]()
        {
            return m_arrived;
        });
}

void SemaphoreTestGate::release()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_released = true;
    m_changed.notify_all();
}

void SemaphoreTests::check(bool ok, const char* text)
{
    if (!ok)
    {
        throw std::runtime_error(text);
    }
}

double SemaphoreTests::now()
{
    return SemaphoreTestProcess::now();
}

void SemaphoreTests::pause(int32_t ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

bool SemaphoreTests::cpuTimeValid(double cpuMs, double elapsedMs, uint64_t affinity)
{
    uint32_t processors = 0;
    while (affinity != 0)
    {
        affinity &= affinity - 1;
        ++processors;
    }
    // CPU 采样包住墙钟区间。每个逻辑处理器放宽 50 毫秒，容纳进程计时粒度和两侧读数偏差。
    return processors != 0 && std::isfinite(cpuMs) && std::isfinite(elapsedMs) && elapsedMs > 0 &&
        cpuMs >= 0 && cpuMs <= (elapsedMs + 50.0) * processors;
}

bool SemaphoreTests::countEmpty(Semaphore& sem)
{
    const SemaphoreResult result = sem.waitResult(0);
    return result.status == SEMAPHORE_TIMEOUT && !result.committed;
}

bool SemaphoreTests::processMissing(Semaphore& endpoint, const std::string& logicalName)
{
    const SemaphoreResult result = endpoint.openProcessResult(logicalName);
#if defined(_WIN32) && !defined(SEMAPHORE_TEST_POSIX_NAME)
    const int32_t missing = ERROR_FILE_NOT_FOUND;
#else
    const int32_t missing = ENOENT;
#endif
    return result.status == SEMAPHORE_SYSTEM_ERROR && !result.committed && result.nativeError == missing;
}

std::string SemaphoreTests::name(int32_t suffix)
{
    char buffer[64];
#ifdef _WIN32
    const unsigned long pid = ::GetCurrentProcessId();
#else
    const unsigned long pid = static_cast<unsigned long>(::getpid());
#endif
    // 一次独立测试进程中同名重开要稳定，PID 复用时则用启动时间低位隔离遗留名称。
    static const uint32_t s_stamp = static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    std::sprintf(buffer, "S%08lx%08x%03x", pid, static_cast<unsigned>(s_stamp), static_cast<unsigned>(suffix));
    return buffer;
}

/** 核对本地事件等待在无通知时只报告超时
@param [in,out] sem 有效实例
@param [in] milliseconds 正值为等待预算（毫秒），非正值立即返回且不登记
@return 报告超时且未消费事件时为真
*/
static bool EventTimeout(Semaphore& sem, int32_t milliseconds)
{
    const SemaphoreResult result = sem.eventWaitResult(milliseconds);
    return result.status == SEMAPHORE_TIMEOUT && !result.committed;
}

/** 验证明确定时探测为空，连接失效和系统异常均为失败
@param [in,out] endpoint 本轮持有的已连接对象
@return 零预算未消费且返回超时时为真
*/
static bool ProcessEmpty(Semaphore& endpoint)
{
    const SemaphoreResult result = endpoint.processWaitResult(0);
    return result.status == SEMAPHORE_TIMEOUT && !result.committed;
}

/** 逐字段验证拒绝非法配置后原策略保持不变
@param [in] left 提交前的有效策略
@param [in] right 操作后查询的策略
@return 所有策略字段相等时为真
*/
static bool SamePolicy(const SemaphoreWaitPolicy& left, const SemaphoreWaitPolicy& right)
{
    return left.m_promotionMilliseconds == right.m_promotionMilliseconds && left.m_localSlice == right.m_localSlice &&
        left.m_mobileSlice == right.m_mobileSlice && left.m_posixSlice == right.m_posixSlice &&
        left.m_capacityAttempts == right.m_capacityAttempts && left.m_capacitySleep == right.m_capacitySleep &&
        left.m_contentionYieldInterval == right.m_contentionYieldInterval && left.m_initialPauses == right.m_initialPauses &&
        left.m_maximumPauses == right.m_maximumPauses;
}

/** 在创建端等待对端就绪，逐次核对发布与回执；两端只使用公开命名通知接口。
@param [in,out] request 已打开的请求对象
@param [in,out] response 已打开的响应对象
@param [in] combined true时完成200次组合往返，false时完成一次分步往返
@param [in] readyTimeout 等待对端启动的毫秒数
@return 在预算内交付并确认全部请求
*/
static bool ExchangeRequests(Semaphore& request, Semaphore& response, bool combined, int32_t readyTimeout)
{
    if (!response.processWait(readyTimeout))
    {
        return false;
    }
#ifndef _WIN32
    // 就绪回执证明对端已打开两条通道。创建者尽早撤名，现有引用仍完成本轮握手。
    if (!request.unlinkProcessName() || !response.unlinkProcessName())
    {
        return false;
    }
#endif
    for (int32_t i = 0; i < (combined ? 200 : 1); ++i)
    {
        if (combined)
        {
            const SemaphoreSignalWaitResult result = request.processSignalAndWaitResult(response, 5000);
            // 串行协议下，下一轮请求尚未发布。逐轮查空，不能让不同轮次的多发、漏发相抵。
            if (result.status != SEMAPHORE_OK || result.signalState != SEMAPHORE_COMMIT_DONE ||
                result.waitState != SEMAPHORE_COMMIT_DONE || !ProcessEmpty(request) || !ProcessEmpty(response))
            {
                return false;
            }
        }
        else
        {
            const SemaphoreResult sent = request.processSignalResult();
            if (sent.status != SEMAPHORE_OK || !sent.committed || !response.processWait(5000))
            {
                return false;
            }
        }
    }
    return ProcessEmpty(request) && ProcessEmpty(response);
}

int32_t SemaphoreTests::session(int32_t id, const std::string& role, const std::string& logicalName)
{
    if ((id != 41 && id != 60) || logicalName.empty() || logicalName.size() > 29)
    {
        return 2;
    }
    // 宿主须核对两份输出中的进程号不同，并检查两个角色的最终退出码。
#ifdef _WIN32
    const unsigned long sessionPid = ::GetCurrentProcessId();
#else
    const unsigned long sessionPid = static_cast<unsigned long>(::getpid());
#endif
    std::printf("IPC_SESSION id=%d role=%s pid=%lu\n", id, role.c_str(), sessionPid);
    if (role == "peer")
    {
        return peer(logicalName, id == 60, 30000);
    }
    if (role != "owner")
    {
        return 2;
    }
    Semaphore request, response;
    check(processMissing(request, logicalName) && processMissing(response, logicalName + "r"),
        "reject reused external IPC names");
    check(request.createProcessResult(logicalName).status == SEMAPHORE_OK, "external owner creates request");
    check(response.createProcessResult(logicalName + "r").status == SEMAPHORE_OK, "external owner creates response");
    std::printf("READY id=%d name=%s\n", id, logicalName.c_str());
    std::fflush(stdout);
    check(ExchangeRequests(request, response, id == 60, 30000), "external IPC exchange and permit balance");
    check(response.closeProcessResult().status == SEMAPHORE_OK, "external owner closes response");
    check(request.closeProcessResult().status == SEMAPHORE_OK, "external owner closes request");
    return 0;
}

int32_t SemaphoreTests::peer(const std::string& logicalName, bool exchange, int32_t firstTimeout)
{
    try
    {
        Semaphore request;
        Semaphore response;
        check(request.openProcessResult(logicalName).status == SEMAPHORE_OK, "child open request");
        check(response.openProcessResult(logicalName + "r").status == SEMAPHORE_OK, "child open response");
        const SemaphoreResult ready = response.processSignalResult();
        check(ready.status == SEMAPHORE_OK && ready.committed, "child ready");
        const SemaphoreResult first = request.processWaitResult(firstTimeout);
        check(first.status == SEMAPHORE_OK && first.committed, "child receives first request");
        if (exchange)
        {
            for (int32_t i = 0; i < 199; ++i)
            {
                // 对端收到本轮回复后才可发布下一请求，本轮回复之前两条通道都应为空。
                check(ProcessEmpty(request) && ProcessEmpty(response), "child balance before each reply");
                const SemaphoreSignalWaitResult result = response.processSignalAndWaitResult(request, 5000);
                check(result.status == SEMAPHORE_OK && result.signalState == SEMAPHORE_COMMIT_DONE &&
                        result.waitState == SEMAPHORE_COMMIT_DONE,
                    "child combined reply and next request");
            }
        }
        check(ProcessEmpty(request) && ProcessEmpty(response), "child balance before final reply");
        const SemaphoreResult sent = response.processSignalResult();
        check(sent.status == SEMAPHORE_OK && sent.committed, "child reply");
        check(request.closeProcessResult().status == SEMAPHORE_OK, "child close request");
        check(response.closeProcessResult().status == SEMAPHORE_OK, "child close reply");
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "PEER: %s\n", error.what());
        return 1;
    }
}

/** 核对等待者占用的记录数量。计数池在本组没有大计数记录
@param [in] stats 即时容量读数
@param [in] count 期望占用的条数
@return 占用数相符时为真，记录可能尚未完成入链
*/
static bool RecordsInUse(const SemaphorePoolStats& stats, size_t count)
{
    return stats.capacity == stats.freeCapacity + stats.retiredCapacity + count;
}

void SemaphoreTests::awaitEventGroup(Semaphore& sem, double limit)
{
    for (;;)
    {
        bool ready = RecordsInUse(sem.eventPoolStatistics(), 4);
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        ready = ready && s_eventRegistrations.load() == 4;
#endif
        if (ready)
        {
#ifndef SEMAPHORE_TEST_INSTRUMENTATION
            // 公开接口只能观测占用。留出调度机会，不把延时当作已入链的证据。
            pause(10);
#endif
            return;
        }
        check(now() < limit, "four event waiters did not arrive");
        pause(1);
    }
}

SemaphoreResult SemaphoreTests::publishOne(Semaphore& sem)
{
    SemaphoreResult result = sem.tryEvent(false, true);
#ifndef SEMAPHORE_TEST_INSTRUMENTATION
    // 公开占用统计先于登记发布。仅在明确没有提交时重试，不能给已提交的单发再补一次。
    if (result.status == SEMAPHORE_OK && !result.committed)
    {
        const double end = now() + 250;
        for (;;)
        {
            pause(1);
            if (now() >= end)
            {
                break;
            }
            result = sem.tryEvent(false, true);
            if (result.status != SEMAPHORE_OK || result.committed)
            {
                break;
            }
        }
    }
#endif
    return result;
}

void SemaphoreTests::mixedWait(bool prepared, bool eventFirst)
{
    SemaphoreConfig config;
    SemaphoreWaitPolicy policy;
    policy.m_promotionMilliseconds = 0;
    check(config.setWaitPolicy(policy).status == SEMAPHORE_OK, "configure immediate priority");
    Semaphore sem(config);
    check(!prepared || sem.prepareSignalAndWait().status == SEMAPHORE_OK, "prepare mixed waits");
    s_eventRegistrations.store(0);
    s_countAdmissions.store(0);
    std::atomic<bool> counted(false), received(false);
    SemaphoreTestThreads workers;
    /** 仅消费一条计数，记录实际完成状态
    */
    workers.start([&]()
    {
        const SemaphoreResult result = sem.waitResult(3000);
        counted.store(result.status == SEMAPHORE_OK && result.committed);
    });
    /** 同一对象上只等事件，不允许把竞态超时当成成功
    */
    workers.start([&]()
    {
        const SemaphoreResult result = sem.eventWaitResult(3000);
        received.store(result.status == SEMAPHORE_OK && result.committed);
    });
    const double start = now();
    for (;;)
    {
        bool both = RecordsInUse(sem.countPoolStatistics(), 1) && RecordsInUse(sem.eventPoolStatistics(), 1);
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        both = both && s_eventRegistrations.load() == 1 && s_countAdmissions.load() == 1;
#endif
        if (both)
        {
            break;
        }
        check(now() - start < 1000, "count and event did not overlap");
        pause(1);
    }
#ifndef SEMAPHORE_TEST_INSTRUMENTATION
    pause(10);
#endif
    const SemaphoreResult first = eventFirst ? publishOne(sem) : sem.trySignal(true);
    check(first.status == SEMAPHORE_OK && first.committed, "mixed first publication");
    while (!counted.load() && !received.load() && now() - start < 2000)
    {
        pause(1);
    }
    check(counted.load() == !eventFirst && received.load() == eventFirst, "first delivery targets its own kind");
    // 无接收者时事件也能正常返回。必须确认第二次独立交付，排除首发同时唤醒两种等待的情况。
    const SemaphoreResult second = eventFirst ? sem.trySignal(true) : publishOne(sem);
    check(second.status == SEMAPHORE_OK && second.committed, "mixed second publication");
    workers.join();
    check(counted.load() && received.load() && countEmpty(sem) && EventTimeout(sem, 10),
        "mixed recipients both completed without a leftover notification");
}

void SemaphoreTests::longSliceWake(int32_t mode)
{
    SemaphoreConfig config;
    SemaphoreWaitPolicy policy;
    policy.m_localSlice = UINT32_MAX - 1;
    policy.m_promotionMilliseconds = mode == 0 ? UINT32_MAX - 1 : 0;
    check(config.setWaitPolicy(policy).status == SEMAPHORE_OK, "configure long active wake");
    Semaphore sem(config);
    std::atomic<bool> started(false);
    SemaphoreResult result;
    double elapsed = 0;
    SemaphoreTestThreads worker;
    s_observedSlice.store(0);
    /** 只等一次，用工作线程自己的耗时排除总预算到期才观察到提交
    */
    worker.start([&]()
    {
        const double begin = now();
        started.store(true);
        result = mode == 2 ? sem.eventWaitResult(2000) : sem.waitResult(2000);
        elapsed = now() - begin;
    });
    const double limit = now() + 1000;
    for (;;)
    {
        bool ready = started.load();
        if (mode != 0)
        {
            ready = ready && RecordsInUse(mode == 2 ? sem.eventPoolStatistics() : sem.countPoolStatistics(), 1);
        }
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        ready = ready && s_observedSlice.load() >= 1000 && s_observedSlice.load() <= 2000;
#endif
        if (ready)
        {
            break;
        }
        check(now() < limit, "long slice wait not reached");
        pause(1);
    }
    // 白盒能确认已到系统等待边界，公开接口仅能确认线程已启动或在占用记录。
    pause(20);
    if (mode == 2)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        check(sem.event(), "long slice event publication");
#else
        const SemaphoreResult published = publishOne(sem);
        check(published.status == SEMAPHORE_OK && published.committed, "long slice event submission");
#endif
    }
    else
    {
        check(sem.signal(), "long slice single publication");
    }
    worker.join();
    s_observedSlice.store(UINT32_MAX);
    check(result.status == SEMAPHORE_OK && result.committed && elapsed < 1750 && countEmpty(sem) &&
        EventTimeout(sem, 10), "wake before deadline fallback and leave no permit");
}

bool SemaphoreTests::runCase(int32_t id)
{
    const CaseFunction execute = handler(id);
    check(execute != nullptr, "missing native test handler");
    const bool executed = execute(id);
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
    check(!s_missingFinish.load(), "test did not return all registrations");
#endif
    return executed;
}

SemaphoreTests::CaseFunction SemaphoreTests::handler(int32_t id)
{
    if (id == 91 || id == 92)
    {
        return &exchangeDeadlineCases;
    }
    if (id == 90)
    {
        return &longSliceCase;
    }
    if (id == 89)
    {
        return &policyCase;
    }
    if (id == 88)
    {
        return &retryCase;
    }
    if (id >= 82 && id <= 86)
    {
        return &progressCases;
    }
    if (id >= 25 && id <= 29)
    {
        return &countCases;
    }
    if ((id >= 30 && id <= 33) || id == 63)
    {
        return &eventCases;
    }
    if (id >= 34 && id <= 38)
    {
        return &poolCases;
    }
    if (id == 39)
    {
        return &faultCase;
    }
    if ((id >= 40 && id <= 43) || id == 60)
    {
        return &processCases;
    }
    if ((id >= 44 && id <= 46) || id == 50 || id == 51 || id == 53 || id == 54 || id == 56 || id == 70)
    {
        return &resourceCases;
    }
    if (id == 59 || id == 61)
    {
        return &processExchangeCases;
    }
    if (id == 62 || id == 64)
    {
        return &localExchangeCases;
    }
    if (id == 75)
    {
        return &recordCases;
    }
    if (id == 76)
    {
        return &recordReuseCase;
    }
    if (id == 65 || id == 77 || id == 78 || id == 80 || id == 81)
    {
        return &backEndCases;
    }
    return nullptr;
}

bool SemaphoreTests::exchangeDeadlineCases(int32_t id)
{
    if (id == 91 || id == 92)
    {
#ifndef SEMAPHORE_TEST_INSTRUMENTATION
        if (id == 92)
        {
            return false;
        }
#endif
        for (int32_t scenario = 0; scenario < (id == 92 ? 8 : 2); ++scenario)
        {
            const bool prepared = (scenario & 1) != 0;
            Semaphore sender, receiver;
            if (prepared)
            {
                check(sender.prepareSignalAndWait().status == SEMAPHORE_OK &&
                    receiver.prepareSignalAndWait().status == SEMAPHORE_OK, "prepare both endpoints");
            }
            if (id == 91)
            {
                const SemaphoreSignalWaitResult result = sender.signalAndWaitResult(receiver, 0);
                check(result.status == SEMAPHORE_TIMEOUT && result.signalState == SEMAPHORE_COMMIT_DONE &&
                    result.waitState == SEMAPHORE_COMMIT_NONE && sender.wait(0) && SemaphoreTests::countEmpty(sender) &&
                    receiver.countPoolStatistics().capacity == 0, "empty zero-budget reply must not create a pool");
                const SemaphoreResult probe = receiver.waitResult(0);
                check(probe.status == SEMAPHORE_TIMEOUT && !probe.committed, "no fabricated reply");
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
                s_nativeHints.store(0);
                s_nativeExchanges.store(0);
#endif
                const SemaphoreSignalWaitResult same = sender.signalAndWaitResult(sender, 0);
                check(same.status == SEMAPHORE_OK && same.signalState == SEMAPHORE_COMMIT_DONE &&
                    same.waitState == SEMAPHORE_COMMIT_DONE && countEmpty(sender), "zero budget self exchange");
                for (int32_t step = 0; step < 2; ++step)
                {
                    const SemaphoreSignalWaitResult local = step == 0 ?
                        sender.signalAndWaitResult(sender, 500) : sender.signalAndWaitResult(sender);
                    check(local.status == SEMAPHORE_OK && local.signalState == SEMAPHORE_COMMIT_DONE &&
                        local.waitState == SEMAPHORE_COMMIT_DONE && countEmpty(sender), "self exchange consumes one permit");
                }
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
                check(s_nativeHints.load() == 0 && s_nativeExchanges.load() == 0,
                    "self exchange must not request a system event or a native exchange");
#endif
            }
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
            else
            {
                // 位0选择后端，位1选择预算，位2选择计数边界，分别验证所有组合。
                const bool finite = (scenario & 2) != 0;
                const bool boundary = (scenario & 4) != 0;
                if (boundary)
                {
                    s_seedObject = &sender;
                    s_seedValue = (UINT64_MAX >> 1) - 1;
                    sender.reset();
                    s_seedObject = nullptr;
                    s_seedValue = 0;
                }
                check(receiver.signal(), "prepare a reply before the losing send");
                SemaphoreTestGate gate(23);
                SemaphoreSignalWaitResult result;
                SemaphoreTestThreads threads;
                /** 捕获两端与结果，等待竞争者先更新源计数；主线程在回收后检查结果
                */
                threads.start([&]()
                {
                    result = sender.signalAndWaitResult(receiver, finite ? 10 : 0);
                });
                const bool reached = gate.reached();
                const bool other = sender.signal();
                if (finite)
                {
                    pause(30);
                }
                gate.release();
                threads.join();
                check(reached && other && result.status == SEMAPHORE_TIMEOUT &&
                    result.signalState == SEMAPHORE_COMMIT_NONE && result.waitState == SEMAPHORE_COMMIT_NONE &&
                    sender.countPoolStatistics().capacity == 0 && receiver.wait(0) && SemaphoreTests::countEmpty(receiver),
                    "expired combined send must not retry a lost CAS or consume a reply");
                if (boundary)
                {
                    // 再加恰好一个许可才进入大计数，减去一个即释放大计数正文，双向确认边界值。
                    const SemaphoreResult extra = sender.trySignal();
                    const SemaphorePoolStats large = sender.countPoolStatistics();
                    size_t released = 0;
                    check(extra.status == SEMAPHORE_OK && extra.committed && large.capacity == large.freeCapacity + 1 &&
                            sender.wait(0) && sender.maintainCountPool(released).status == SEMAPHORE_OK &&
                            released == 0 && sender.countPoolStatistics().freeCapacity == large.capacity,
                        "losing send leaves exactly the largest direct count");
                }
                else
                {
                    check(sender.wait(0) && SemaphoreTests::countEmpty(sender), "only the competing sender committed");
                }
                sender.reset();
            }
#endif
        }
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        // 首次发送返回竞争时还有预算。在让步返回处独立控制是否耗尽预算，检验下一次发送的许可。
        for (int32_t scenario = 0; id == 92 && scenario < 4; ++scenario)
        {
            const bool expire = (scenario & 2) != 0;
            SemaphoreConfig startup;
            SemaphoreWaitPolicy policy;
            policy.m_contentionYieldInterval = 1;
            check(startup.setWaitPolicy(policy).status == SEMAPHORE_OK, "yield on the first lost send");
            Semaphore sender(startup), receiver;
            if ((scenario & 1) != 0)
            {
                check(sender.prepareSignalAndWait().status == SEMAPHORE_OK &&
                    receiver.prepareSignalAndWait().status == SEMAPHORE_OK, "prepare backoff pair");
            }
            check(receiver.signal(), "ready reply before send retry");
            SemaphoreTestGate gate(37);
            SemaphoreSignalWaitResult result;
            SemaphoreTestThreads workers;
            s_faultCountdown.store(1);
            s_faultPoint.store(37);
            /** 仅注入一次竞争，后续发布仍经过真实计数和组合等待
            */
            workers.start([&]()
            {
                result = sender.signalAndWaitResult(receiver, expire ? 100 : 2000);
            });
            const bool reached = gate.reached();
            if (expire)
            {
                pause(130);
            }
            gate.release();
            workers.join();
            s_faultPoint.store(0);
            check(reached && s_faultCountdown.load() == (expire ? 0 : -1), "exact number of send attempts after backoff");
            if (expire)
            {
                check(result.status == SEMAPHORE_TIMEOUT && result.signalState == SEMAPHORE_COMMIT_NONE &&
                    result.waitState == SEMAPHORE_COMMIT_NONE && countEmpty(sender) && receiver.wait(0) &&
                    countEmpty(receiver), "deadline during yield prevents a second publish");
            }
            else
            {
                check(result.status == SEMAPHORE_OK && result.signalState == SEMAPHORE_COMMIT_DONE &&
                    result.waitState == SEMAPHORE_COMMIT_DONE && sender.wait(0) && countEmpty(sender) &&
                    countEmpty(receiver), "remaining budget allows exactly one successful retry");
            }
        }
        for (int32_t prepared = 0; id == 92 && prepared < 2; ++prepared)
        {
            // 暂停第一次发送 CAS，放行后仍可提交，但不得给接收阶段一份新的等待预算。
            Semaphore sender, receiver;
            if (prepared != 0)
            {
                check(sender.prepareSignalAndWait().status == SEMAPHORE_OK &&
                    receiver.prepareSignalAndWait().status == SEMAPHORE_OK, "prepare delayed send endpoints");
            }
            SemaphoreTestGate gate(23);
            SemaphoreSignalWaitResult result;
            SemaphoreTestThreads workers;
            s_observedSlice.store(0);
            /** 受控消耗发送预算，保留两个阶段的最终状态
            */
            workers.start([&]()
            {
                result = sender.signalAndWaitResult(receiver, 50);
            });
            const bool reached = gate.reached();
            pause(80);
            gate.release();
            workers.join();
            check(reached && result.status == SEMAPHORE_TIMEOUT && result.signalState == SEMAPHORE_COMMIT_DONE &&
                result.waitState == SEMAPHORE_COMMIT_NONE && s_observedSlice.exchange(UINT32_MAX) == 0 &&
                receiver.countPoolStatistics().capacity == 0 && sender.wait(0) && SemaphoreTests::countEmpty(sender) && SemaphoreTests::countEmpty(receiver),
                "committed send consumes the pending reply budget");
        }
#endif
#if defined(_WIN32) && defined(PROCESS_WORK_PORTABLE_NOTIFY) && defined(SEMAPHORE_TEST_INSTRUMENTATION)
        if (id == 92)
        {
            Semaphore sender, receiver;
            check(sender.createProcessResult(name(id)).status == SEMAPHORE_OK &&
                receiver.createProcessResult(name(id) + "r").status == SEMAPHORE_OK && receiver.processSignal(),
                "prepare shared counter reply");
            s_faultCountdown.store(1);
            s_faultPoint.store(23);
            const SemaphoreSignalWaitResult result = sender.processSignalAndWaitResult(receiver, 0);
            s_faultPoint.store(0);
            check(s_faultCountdown.load() == 0 && result.status == SEMAPHORE_TIMEOUT &&
                result.signalState == SEMAPHORE_COMMIT_NONE && result.waitState == SEMAPHORE_COMMIT_NONE && ProcessEmpty(sender) &&
                receiver.processWait(0) && ProcessEmpty(receiver), "expired mobile send leaves the reply untouched");
        }
#endif
        return true;
    }
    throw std::runtime_error("Missing native test dispatch");
}

bool SemaphoreTests::longSliceCase(int32_t id)
{
    if (id == 90)
    {
        SemaphoreConfig config;
        SemaphoreWaitPolicy policy;
        policy.m_localSlice = UINT32_MAX - 1;
        policy.m_promotionMilliseconds = UINT32_MAX - 1;
        check(config.setWaitPolicy(policy).status == SEMAPHORE_OK, "accept maximum finite local slice");
        Semaphore sem(config);
        for (int32_t mode = 0; mode < 2; ++mode)
        {
            const double started = now();
            s_observedSlice.store(0);
            s_firstFutex.store(0);
            const SemaphoreResult result = mode == 0 ? sem.waitResult(1250) : sem.eventWaitResult(1250);
            const double elapsed = now() - started;
            check(result.status == SEMAPHORE_TIMEOUT && !result.committed && elapsed >= 1240 && elapsed < 2500,
                "multi-second slice respects the finite count or event deadline");
            check(sem.countPoolStatistics().capacity == 0, "long promotion threshold prevents early admission");
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
            const uint32_t firstSlice = s_observedSlice.exchange(UINT32_MAX);
            check(firstSlice >= 1000 && firstSlice <= 1250, "first local slice spans a second within the budget");
#if defined(__linux__) || defined(__ANDROID__)
            check(s_firstFutex.exchange(-1) == static_cast<int64_t>(firstSlice) * 1000000,
                "futex uses the requested seconds and nanoseconds");
#endif
#endif
        }
        check(sem.signal(), "publish sem.signal()");
        check(sem.wait(0) && SemaphoreTests::countEmpty(sem), "long timeout leaves the next permit usable exactly once");
        for (int32_t mode = 0; mode < 3; ++mode)
        {
            longSliceWake(mode);
        }
        return true;
    }
    throw std::runtime_error("Missing native test dispatch");
}

bool SemaphoreTests::policyCase(int32_t id)
{
    if (id == 89)
    {
        SemaphoreConfig config;
        SemaphorePoolConfig limits;
        check(limits.valid() && limits.initialCapacity == 16 && limits.maxCapacity == -1 &&
            limits.freeThreshold == 0 && limits.m_maintenanceBudget == 64 && !limits.grow && !limits.shrink,
            "default pool policy and unbounded maximum");
        limits.m_maintenanceBudget = 0;
        check(!limits.valid(), "empty maintenance budget");
        limits.m_maintenanceBudget = 65;
        check(!limits.valid(), "maintenance budget above maximum");
        limits.m_maintenanceBudget = 1;
        limits.initialCapacity = 0;
        limits.maxCapacity = 0;
        check(limits.valid(), "disabled pool is valid");
        limits.maxCapacity = -2;
        check(!limits.valid(), "invalid negative maximum");
        limits.maxCapacity = -1;
        limits.initialCapacity = (std::numeric_limits<size_t>::max)();
        check(!limits.valid(), "reject an unrepresentable initial capacity without allocating");
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        limits.initialCapacity = ((std::numeric_limits<size_t>::max)() - sizeof(SemaphoreEventPool)) /
            sizeof(SemaphoreEventRecord);
        check(limits.valid(), "largest addressable initial capacity");
        ++limits.initialCapacity;
        check(!limits.valid(), "one record beyond addressable capacity");
#endif
        Semaphore lazy(config);
        const SemaphoreWaitPolicy defaults = lazy.waitPolicy();
        check(defaults.m_promotionMilliseconds == 32 && defaults.m_localSlice == 32 && defaults.m_mobileSlice == 1 &&
            defaults.m_posixSlice == 2 && defaults.m_capacityAttempts == 4096 && defaults.m_capacitySleep == 1 && defaults.m_contentionYieldInterval == 16 &&
            defaults.m_initialPauses == 16 && defaults.m_maximumPauses == 256 &&
            lazy.eventPoolStatistics().capacity == 0 && lazy.countPoolStatistics().capacity == 0, "lazy defaults");
        SemaphoreWaitPolicy policy;
        policy.m_promotionMilliseconds = 0;
        policy.m_localSlice = 3;
        policy.m_mobileSlice = 4;
        policy.m_posixSlice = 5;
        policy.m_capacityAttempts = 0;
        policy.m_capacitySleep = 2;
        policy.m_contentionYieldInterval = 2;
        policy.m_initialPauses = 0;
        policy.m_maximumPauses = 0;
        check(config.setWaitPolicy(policy).status == SEMAPHORE_OK, "custom wait policy");
        SemaphoreWaitPolicy invalid = policy;
        invalid.m_localSlice = 0;
        check(config.setWaitPolicy(invalid).status == SEMAPHORE_INVALID && SamePolicy(policy, config.waitPolicy()), "zero sleep rejected");
        // 逐字段拒绝非法参数，每次都从同一有效配置出发，避免上一次错误掩盖下一项。
        for (int32_t field = 0; field < 10; ++field)
        {
            invalid = policy;
            switch (field)
            {
            case 0:
            {
                invalid.m_promotionMilliseconds = UINT32_MAX;
                break;
            }
            case 1:
            {
                invalid.m_localSlice = UINT32_MAX;
                break;
            }
            case 2:
            {
                invalid.m_mobileSlice = 0;
                break;
            }
            case 3:
            {
                invalid.m_mobileSlice = 1000;
                break;
            }
            case 4:
            {
                invalid.m_posixSlice = 0;
                break;
            }
            case 5:
            {
                invalid.m_posixSlice = 1000;
                break;
            }
            case 6:
            {
                invalid.m_capacitySleep = 0;
                break;
            }
            case 7:
            {
                invalid.m_contentionYieldInterval = 0;
                break;
            }
            case 8:
            {
                invalid.m_initialPauses = 1;
                break;
            }
            case 9:
            {
                invalid.m_capacitySleep = UINT32_MAX;
                break;
            }
            }
            check(config.setWaitPolicy(invalid).status == SEMAPHORE_INVALID && SamePolicy(policy, config.waitPolicy()), "invalid policy field");
        }
        invalid = policy;
        invalid.m_maximumPauses = 1025;
        check(config.setWaitPolicy(invalid).status == SEMAPHORE_INVALID && SamePolicy(policy, config.waitPolicy()) && config.eventPool() == nullptr &&
            config.countPool() == nullptr && config.waitPolicy().m_localSlice == 3, "policy errors preserve configuration");
        SemaphoreWaitPolicy maximum;
        maximum.m_mobileSlice = 999;
        maximum.m_posixSlice = 999;
        maximum.m_capacitySleep = UINT32_MAX - 1;
        maximum.m_capacityAttempts = UINT32_MAX;
        maximum.m_contentionYieldInterval = UINT32_MAX;
        maximum.m_initialPauses = 1024;
        maximum.m_maximumPauses = 1024;
        SemaphoreConfig upper;
        check(upper.setWaitPolicy(maximum).status == SEMAPHORE_OK, "accepted policy upper limits");
        Semaphore upperInstance(upper);
        const SemaphoreWaitPolicy copied = upperInstance.waitPolicy();
        check(upperInstance.initializationResult().status == SEMAPHORE_OK &&
            copied.m_mobileSlice == 999 && copied.m_posixSlice == 999 && copied.m_capacitySleep == UINT32_MAX - 1 &&
            copied.m_capacityAttempts == UINT32_MAX && copied.m_contentionYieldInterval == UINT32_MAX &&
            copied.m_initialPauses == 1024 && copied.m_maximumPauses == 1024, "maximum policy preserved");
        SemaphoreConfig priority;
        check(priority.setWaitPolicy(policy).status == SEMAPHORE_OK, "zero promotion setup");
        priority.configureCountPool().initialCapacity = 0;
        priority.configureCountPool().maxCapacity = 0;
        Semaphore denied(priority);
        s_observedSlice.store(0);
        check(denied.waitResult(1000).status == SEMAPHORE_CAPACITY, "zero promotion reaches configured empty count pool");
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        check(s_observedSlice.exchange(UINT32_MAX) == 0, "immediate priority cannot enter competitive sleep");
        std::atomic<uint64_t> available(1);
        SemaphoreTestCountPool countPool(available);
        SemaphoreTests::checkPool(countPool, SemaphorePoolConfig().initialCapacity);
        SemaphoreEventRecord* record = nullptr;
        const SemaphoreDeadline expired(false, 0);
        s_faultCountdown.store(1);
        s_faultPoint.store(22);
        const SemaphoreResult lost = countPool.begin(record, true, &expired);
        s_faultPoint.store(0);
        check(lost.status == SEMAPHORE_TIMEOUT && !lost.committed && record == nullptr && available.load() == 1,
            "no second CAS after losing a probe at its deadline");
#if !defined(_WIN32) && defined(SEMAPHORE_SHARED_COUNTER)
        // 使用真实移动端原子实现。失败必须更新比较值且不得写目标。
        int32_t sharedValue = 2;
        int32_t stale = 1;
        check(!SemaphoreProcessMemory::compareExchange(&sharedValue, stale, 3) && stale == 2 && sharedValue == 2,
            "failed shared CAS returns current value without writing");
        check(SemaphoreProcessMemory::compareExchange(&sharedValue, stale, 3) && stale == 2 && sharedValue == 3,
            "shared CAS succeeds with refreshed expected value");
#endif
        // 最大让步周期的前一轮不能提前让步，到上限时须准确回零。
        uint32_t attempts = UINT32_MAX - 2;
        s_observedYields.store(0);
        SemaphoreRetry::contention(attempts, copied);
        check(attempts == UINT32_MAX - 1 && s_observedYields.load() == 0, "last round before maximum yield");
        SemaphoreRetry::contention(attempts, copied);
        check(attempts == 0 && s_observedYields.exchange(0) == 1, "maximum yield period resets without overflow");
        s_observedPauses.store(UINT32_MAX);
        SemaphoreRetry::contention(attempts, policy);
        check(attempts == 1 && s_observedYields.load() == 0, "first contention round");
        SemaphoreRetry::contention(attempts, policy);
        check(attempts == 0 && s_observedYields.exchange(0) == 1, "custom contention yield period");
        SemaphoreWaitPolicy minimum = denied.waitPolicy();
        check(SemaphoreRetryTests::immediateCapacity(minimum.m_capacityAttempts, minimum.m_capacitySleep),
            "zero fast attempts sleeps once for two milliseconds");
        minimum.m_contentionYieldInterval = 1;
        SemaphoreConfig everyRound;
        check(everyRound.setWaitPolicy(minimum).status == SEMAPHORE_OK, "minimum yield interval");
        Semaphore frequent(everyRound);
        for (uint32_t round = 1; round <= 2; ++round)
        {
            SemaphoreRetry::contention(attempts, frequent.waitPolicy());
            check(attempts == 0 && s_observedYields.load() == round, "yield every round without carrying attempts");
        }
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
        check(s_observedPauses.load() == 0, "configured zero disables processor pauses");
        SemaphoreConfig backoff;
        SemaphoreWaitPolicy tuned;
        tuned.m_promotionMilliseconds = 0;
        tuned.m_initialPauses = 0;
        tuned.m_maximumPauses = 7;
        check(backoff.setWaitPolicy(tuned).status == SEMAPHORE_OK, "zero initial pauses with nonzero limit");
        Semaphore zeroInitial(backoff);
        check(zeroInitial.signal(), "zero backoff probe");
        s_observedPauses.store(UINT32_MAX);
        s_lostConsumptions.store(3);
        const SemaphoreResult zeroResult = zeroInitial.waitResult(2000);
        check(zeroResult.status == SEMAPHORE_OK && zeroResult.committed && s_lostConsumptions.load() == 0 &&
            s_observedPauses.load() == 0 && countEmpty(zeroInitial), "zero initial pauses survive priority admission");
        tuned.m_promotionMilliseconds = 1000;
        tuned.m_initialPauses = 3;
        tuned.m_contentionYieldInterval = 4;
        check(backoff.setWaitPolicy(tuned).status == SEMAPHORE_OK, "configure processor backoff");
        Semaphore tunedInstance(backoff);
        const uint32_t expected[] = {3, 6, 7, 7, 3};
        for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i)
        {
            s_observedPauses.store(UINT32_MAX);
            SemaphoreRetry::contention(attempts, tunedInstance.waitPolicy());
            check(s_observedPauses.load() == expected[i], "backoff follows initial, cap and yield reset");
            // 正超时在登记路径先尝试消费一次，随后在同一次竞争等待里连续失败i+1次。
            check(tunedInstance.signal(), "prepare consumption backoff probe");
            s_observedPauses.store(UINT32_MAX);
            s_pauseCalls.store(0);
            s_lostConsumptions.store(static_cast<uint32_t>(i) + 2);
            const SemaphoreResult consumed = tunedInstance.waitResult(2000);
            check(consumed.status == SEMAPHORE_OK && consumed.committed && s_lostConsumptions.load() == 0 &&
                    s_pauseCalls.load() == i + 1 && s_observedPauses.load() == expected[i] &&
                    SemaphoreTests::countEmpty(tunedInstance),
                "consumption keeps contention history across failed attempts");
            available.store(1);
            s_observedPauses.store(UINT32_MAX);
            s_lostConsumptions.store(static_cast<uint32_t>(i) + 1);
            const SemaphoreDeadline admission(false, 2000);
            const SemaphoreResult admitted = countPool.begin(record, false, &admission, &tuned);
            check(admitted.status == SEMAPHORE_OK && admitted.committed && record == nullptr &&
                    available.load() == 0 && s_lostConsumptions.load() == 0 && s_observedPauses.load() == expected[i],
                "priority admission applies configured consumption backoff");
            s_observedPauses.store(UINT32_MAX);
            s_lostConsumptions.store(static_cast<uint32_t>(i) + 1);
            const SemaphoreResult queued = countPool.begin(record, false, &admission, &tuned);
            const bool cancelled = record != nullptr && !countPool.finish(record);
            check(queued.status == SEMAPHORE_OK && !queued.committed && cancelled && available.load() == 0 &&
                    s_lostConsumptions.load() == 0 && s_observedPauses.load() == expected[i],
                "priority registration retries use the same policy");
            SemaphoreWake wake;
            check(wake.initializationResult().status == SEMAPHORE_OK, "test wake initialization");
            available.store(UINT64_MAX >> 1);
            check(countPool.signal(available, wake, false).committed, "publish across direct limit");
            s_observedPauses.store(UINT32_MAX);
            s_lostConsumptions.store(static_cast<uint32_t>(i) + 1);
            const SemaphoreResult large = countPool.begin(record, true, &admission, &tuned);
            check(large.status == SEMAPHORE_OK && large.committed && available.load() == (UINT64_MAX >> 1) &&
                    s_lostConsumptions.load() == 0 && s_observedPauses.load() == expected[i],
                "large count retries use the same policy");
            countPool.clear(available);
            // 从公开入口跨过直接计数上限，验证极大许可竞争也收到实例策略。
            s_seedObject = &tunedInstance;
            s_seedValue = UINT64_MAX >> 1;
            tunedInstance.reset();
            s_seedObject = nullptr;
            s_seedValue = 0;
            check(tunedInstance.signal(), "enter public large count");
            s_observedPauses.store(UINT32_MAX);
            s_lostConsumptions.store(static_cast<uint32_t>(i) + 1);
            const SemaphoreResult publicLarge = tunedInstance.waitResult(2000);
            check(publicLarge.status == SEMAPHORE_OK && publicLarge.committed && s_lostConsumptions.load() == 0 &&
                s_observedPauses.load() == expected[i], "public large count uses the instance policy");
            tunedInstance.reset();
#ifdef SEMAPHORE_SHARED_COUNTER
            Semaphore mobile(backoff);
            check(mobile.createProcessResult(name(890 + static_cast<int32_t>(i)), 1).status == SEMAPHORE_OK &&
                mobile.tryProcessSignal() == 0, "prepare shared counter retries");
            s_observedPauses.store(UINT32_MAX);
            s_lostConsumptions.store(static_cast<uint32_t>(i) + 1);
            const SemaphoreResult shared = mobile.processWaitResult(2000);
            check(shared.status == SEMAPHORE_OK && shared.committed && s_lostConsumptions.load() == 0 &&
                s_observedPauses.load() == expected[i] && ProcessEmpty(mobile), "shared counter backoff");
#endif
        }
#endif
#endif
        SemaphorePoolConfig& events = config.configureEventPool();
        events.initialCapacity = 0;
        events.freeThreshold = 1;
        events.maxCapacity = -1;
        events.m_maintenanceBudget = 1;
        // 回调返回固定数量，便于从公开统计独立检查增长和维护预算。
        /** 以固定增长量验证配置在真正申请记录时被调用
        @param [in] context 当前池的增长快照
        @return 单批新增三条记录
        */
        events.grow = [](const SemaphoreGrowContext& context) -> size_t
        {
            return context.initialCapacity == 0 ? 3 : 0;
        };
        /** 空闲满一毫秒后请求缩减全部空闲容量，用每次实际释放量校验维护预算
        @param [in] context 当前池的缩减快照
        @return 缩减申请及空闲期限
        */
        events.shrink = [](const SemaphoreShrinkContext& context) -> SemaphoreShrinkDecision
        {
            const SemaphoreShrinkDecision decision = {context.freeCapacity, 1};
            return decision;
        };
        SemaphorePoolConfig& counts = config.configureCountPool();
        counts.initialCapacity = 2;
        counts.maxCapacity = 2;
        Semaphore configured(config);
        const SemaphoreWaitPolicy applied = configured.waitPolicy();
        check(configured.initializationResult().status == SEMAPHORE_OK && configured.countPoolStatistics().capacity == 2 &&
            applied.m_promotionMilliseconds == 0 && applied.m_localSlice == 3 && applied.m_mobileSlice == 4 &&
            applied.m_posixSlice == 5 && applied.m_capacityAttempts == 0 && applied.m_capacitySleep == 2 && applied.m_contentionYieldInterval == 2 &&
            applied.m_initialPauses == 0 && applied.m_maximumPauses == 0, "instance policy");
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
#if defined(PROCESS_WORK_PORTABLE_NOTIFY) || defined(SEMAPHORE_TEST_POSIX_NAME) || !defined(_WIN32)
        {
            Semaphore owner(config);
            check(owner.createProcessResult(name(id + 100), 1).status == SEMAPHORE_OK, "slice owner");
            s_observedSlice.store(0);
            const SemaphoreResult empty = owner.processWaitResult(60);
#if defined(SEMAPHORE_SHARED_COUNTER) || defined(PROCESS_WORK_PORTABLE_NOTIFY)
            const uint32_t expectedSlice = applied.m_mobileSlice;
#else
            const uint32_t expectedSlice = applied.m_posixSlice;
#endif
            check(empty.status == SEMAPHORE_TIMEOUT && s_observedSlice.exchange(UINT32_MAX) == expectedSlice &&
                owner.closeProcessResult().status == SEMAPHORE_OK, "configured named sleep slice");
        }
#endif
        s_observedSlice.store(0);
#endif
        check(configured.eventWaitResult(60).status == SEMAPHORE_TIMEOUT && configured.eventPoolStatistics().capacity == 3,
            "configured pool grows by callback");
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        check(s_observedSlice.exchange(UINT32_MAX) == applied.m_localSlice, "configured local sleep slice");
#endif
        size_t released = 0;
        pause(5);
        for (size_t remaining = 3; remaining != 0; --remaining)
        {
            check(configured.eventPoolStatistics().capacity == remaining &&
                configured.maintainEventPool(released).status == SEMAPHORE_OK && released == 1 &&
                configured.eventPoolStatistics().capacity == remaining - 1, "event maintenance budget from first call");
        }
        // 用另一个实例复用策略，只配置计数池。增长、上限和每次缩减量通过公开接口观测。
        SemaphorePoolConfig& countPolicy = priority.configureCountPool();
        countPolicy = events;
        countPolicy.maxCapacity = 2;
        countPolicy.freeThreshold = 0;
        Semaphore countOnly(priority);
        check(countOnly.initializationResult().status == SEMAPHORE_OK && countOnly.countPoolStatistics().capacity == 0 &&
            countOnly.waitResult(60).status == SEMAPHORE_TIMEOUT && countOnly.countPoolStatistics().capacity == 2 &&
            countOnly.eventPoolStatistics().capacity == 0, "count pool callback growth and cap");
        pause(5);
        for (size_t remaining = 2; remaining != 0; --remaining)
        {
            check(countOnly.countPoolStatistics().capacity == remaining &&
                countOnly.maintainCountPool(released).status == SEMAPHORE_OK && released == 1 &&
                countOnly.countPoolStatistics().capacity == remaining - 1, "count maintenance budget from first call");
        }
        // 池仍有空闲记录时，只有正阈值会触发提前增长。两个实例的选择互不影响。
        countPolicy = SemaphorePoolConfig();
        countPolicy.initialCapacity = 2;
        countPolicy.maxCapacity = 4;
        Semaphore onExhaustion(priority);
        countPolicy.freeThreshold = 1;
        Semaphore atThreshold(priority);
        check(onExhaustion.initializationResult().status == SEMAPHORE_OK && atThreshold.initializationResult().status == SEMAPHORE_OK,
            "preallocate independent count pools");
        check(onExhaustion.waitResult(60).status == SEMAPHORE_TIMEOUT && atThreshold.waitResult(60).status == SEMAPHORE_TIMEOUT,
            "single wait uses one record in each count pool");
        const SemaphorePoolStats exhausted = onExhaustion.countPoolStatistics();
        const SemaphorePoolStats early = atThreshold.countPoolStatistics();
        check(exhausted.capacity == 2 && exhausted.successfulGrowCount == 0 && early.capacity == 4 && early.successfulGrowCount == 1,
            "count free threshold controls growth before exhaustion");
        check(configured.signal() && configured.configureCountPool(countPolicy).status == SEMAPHORE_INVALID &&
            configured.countPoolStatistics().capacity == 2 && configured.wait(0) && SemaphoreTests::countEmpty(configured),
            "nonempty count cannot be reconfigured or lose its permit");
        // 先验证合法配置确实创建两个池，再验证第二池参数越界时整体拒绝且独立实例不受影响。
        events.initialCapacity = 2;
        Semaphore validPair(config);
        check(validPair.initializationResult().status == SEMAPHORE_OK &&
            validPair.eventPoolStatistics().capacity == 2 && validPair.countPoolStatistics().capacity == 2,
            "both pools own records before the invalid count configuration");
        counts.initialCapacity = 3;
        Semaphore failed(config);
        check(failed.initializationResult().status == SEMAPHORE_INVALID && !failed.initializationResult().committed &&
            failed.eventPoolStatistics().capacity == 0 &&
            failed.countPoolStatistics().capacity == 0 && validPair.eventPoolStatistics().capacity == 2 &&
            validPair.countPoolStatistics().capacity == 2 && !failed.signal() && configured.signal() &&
            configured.wait(0) && lazy.eventPoolStatistics().capacity == 0,
            "invalid count configuration is rejected and existing instances are independent");
        counts.initialCapacity = 2;
        events.m_maintenanceBudget = 65;
        Semaphore invalidBudget(config);
        check(invalidBudget.initializationResult().status == SEMAPHORE_INVALID, "invalid maintenance budget");
#if defined(_WIN32) && defined(PROCESS_WORK_PORTABLE_NOTIFY) && defined(SEMAPHORE_TEST_INSTRUMENTATION)
        check(configured.createProcessResult(name(id), 1).status == SEMAPHORE_OK && configured.processSignal(),
            "mobile fixture posted permit");
        s_faultCountdown.store(1);
        s_faultPoint.store(20);
        const SemaphoreResult poll = configured.processWaitResult(0);
        s_faultPoint.store(0);
        check(poll.status == SEMAPHORE_TIMEOUT && !poll.committed && configured.processWait(0),
            "expired budget after lost CAS preserves permit");
        s_faultCountdown.store(1);
        s_faultPoint.store(23);
        const int32_t busy = configured.tryProcessSignal(false, false);
        s_faultPoint.store(0);
        check(busy == 2 && ProcessEmpty(configured), "shared counter busy result without publication");
        s_faultCountdown.store(1);
        s_faultPoint.store(34);
        const SemaphoreResult fullAfterRace = configured.tryProcessSignalResult();
        s_faultPoint.store(0);
        check(s_faultCountdown.load() == 0 && fullAfterRace.status == SEMAPHORE_OVERFLOW &&
            !fullAfterRace.committed, "failed publish CAS reports the observed full counter");
        s_faultCountdown.store(1);
        s_observedPauses.store(UINT32_MAX);
        s_observedSlice.store(0);
        s_faultPoint.store(35);
        const double lossStarted = now();
        const SemaphoreResult emptied = configured.processWaitResult(20);
        const double lossElapsed = now() - lossStarted;
        s_faultPoint.store(0);
        const uint32_t sliceAfterLoss = s_observedSlice.exchange(UINT32_MAX);
        check(s_faultCountdown.load() == 0 && emptied.status == SEMAPHORE_TIMEOUT && !emptied.committed &&
            sliceAfterLoss > 0 && sliceAfterLoss <= 4 && lossElapsed >= 19 && lossElapsed < 300 &&
            s_observedPauses.load() == UINT32_MAX && ProcessEmpty(configured),
            "observed zero after competing consumption skips contention backoff");
        s_faultCountdown.store(1);
        s_faultPoint.store(21);
        const SemaphoreResult partial = configured.closeProcessResult();
        s_faultPoint.store(0);
        check(partial.status == SEMAPHORE_SYSTEM_ERROR && configured.processWaitResult(0).status == SEMAPHORE_NOT_OPEN &&
            !configured.tryOpenProcessSemaphore(name(id)) && configured.openProcessResult(name(id)).status == SEMAPHORE_INVALID &&
            configured.closeProcessResult().status == SEMAPHORE_OK,
            "partial close only permits cleanup retry");
#endif
        return true;
    }
    throw std::runtime_error("Missing native test dispatch");
}

bool SemaphoreTests::retryCase(int32_t id)
{
    if (id == 88)
    {
        check(SemaphoreRetryTests::run(), "retry options, capacity release and saturated backoff");
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        {
            Semaphore endpoint;
            check(endpoint.createProcessResult(name(id), 1).status == SEMAPHORE_OK && ProcessEmpty(endpoint),
                "empty endpoint for publish failure");
            SemaphoreTestPublishAttempts(true);
            s_faultCountdown.store(1);
            s_faultPoint.store(11);
            const SemaphoreResult result = endpoint.tryProcessSignalResult(true, true);
            s_faultPoint.store(0);
            check(result.status == SEMAPHORE_SYSTEM_ERROR && !result.committed && result.nativeError == 123 &&
                SemaphoreTestPublishAttempts() == 1 && ProcessEmpty(endpoint), "never retry a failed system publish");
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
            // 容量重试会中断连续竞争，随后一次竞争须从初始暂停次数重新开始。
            s_retryStep = 4;
            const SemaphoreResult published = endpoint.tryProcessSignalResult(true, true);
            check(published.status == SEMAPHORE_OK && published.committed && s_retryStep == 0 &&
                s_firstPauses == 16 && s_secondPauses == 32 && s_observedPauses.load() == 16 &&
                endpoint.processWait(0) && ProcessEmpty(endpoint), "restart IPC contention after capacity failure");
            check(endpoint.configureEventPool(SemaphorePoolConfig()).status == SEMAPHORE_OK, "prepare event retry");
            s_retryStep = 4;
            const SemaphoreResult empty = endpoint.tryEvent(false, true, true);
            check(empty.status == SEMAPHORE_OK && !empty.committed && s_retryStep == 0 &&
                s_firstPauses == 16 && s_secondPauses == 32 && s_observedPauses.load() == 16 &&
                EventTimeout(endpoint, 10), "restart event contention after capacity without event debt");
#endif
        }
        for (int32_t mode = 0; mode < 4; ++mode)
        {
            const bool retry = (mode & 1) != 0;
            const bool capacity = (mode & 2) != 0;
            Semaphore sem;
            // 先短暂拒绝一次，再由真实的发布入口决定是否继续。
            s_faultCountdown.store(1);
            s_faultPoint.store(36);
            const SemaphoreResult retryable = sem.trySignal(retry, capacity);
            s_faultPoint.store(0);
            check(s_faultCountdown.load() == (capacity ? -1 : 0) && retryable.committed == capacity &&
                retryable.status == (capacity ? SEMAPHORE_OK : SEMAPHORE_RETRY) &&
                (!capacity || sem.wait(0)) && countEmpty(sem), "local count temporary capacity matrix");
            {
                SemaphoreConfig startup;
                SemaphorePoolConfig& disabled = startup.configureCountPool();
                disabled.initialCapacity = 0;
                disabled.maxCapacity = 0;
                SemaphoreWaitPolicy immediate;
                immediate.m_capacityAttempts = 0;
                check(startup.setWaitPolicy(immediate).status == SEMAPHORE_OK, "force capacity sleep");
                Semaphore bounded(startup);
                s_seedObject = &bounded;
                s_seedValue = UINT64_MAX >> 1;
                bounded.reset();
                s_seedObject = nullptr;
                s_seedValue = 0;
                const SemaphoreResult full = bounded.trySignal(retry, false);
                check(full.status == SEMAPHORE_CAPACITY && !full.committed, "full direct count with disabled pool");
                if (capacity)
                {
                    SemaphoreTestGate gate(24);
                    SemaphoreResult resumed;
                    SemaphoreTestThreads publisher;
                    /** 在容量退让入口暂停，让主线程恰好腾出一个直接计数名额
                    */
                    publisher.start([&]()
                    {
                        resumed = bounded.trySignal(retry, true);
                    });
                    const bool arrived = gate.reached();
                    const bool consumed = bounded.wait(0);
                    if (!consumed)
                    {
                        const SemaphoreResult rescue = bounded.waitResult(100);
                        std::fprintf(stderr, "direct capacity release failed, recovery status=%d committed=%d\n",
                            static_cast<int32_t>(rescue.status), rescue.committed ? 1 : 0);
                        std::fflush(stderr);
                    }
                    gate.release();
                    publisher.join();
                    const SemaphoreResult again = bounded.trySignal();
                    check(arrived && consumed && resumed.status == SEMAPHORE_OK && resumed.committed &&
                        again.status == SEMAPHORE_CAPACITY && !again.committed, "local count capacity resumes once");
                }
                bounded.reset();
            }
            {
                SemaphoreTestGate gate(23);
                SemaphoreResult lost;
                SemaphoreTestThreads publisher;
                /** 让主线程在比较交换之前先修改计数
                */
                publisher.start([&]()
                {
                    lost = sem.trySignal(retry, capacity);
                });
                const bool arrived = gate.reached();
                const SemaphoreResult first = sem.trySignal();
                gate.release();
                publisher.join();
                check(arrived && first.status == SEMAPHORE_OK && first.committed &&
                    lost.status == (retry ? SEMAPHORE_OK : SEMAPHORE_BUSY) && lost.committed == retry &&
                    sem.wait(0) && (!retry || sem.wait(0)), "local count contention retry matrix");
                const SemaphoreResult remaining = sem.waitResult(0);
                check(remaining.status == SEMAPHORE_TIMEOUT && !remaining.committed, "count retry leaves no permit");
            }
            SemaphorePoolConfig config;
            check(sem.configureEventPool(config).status == SEMAPHORE_OK, "event retry fixture pool");
            s_faultCountdown.store(1);
            s_faultPoint.store(28);
            const SemaphoreResult empty = sem.tryEvent(false, retry, capacity);
            s_faultPoint.store(0);
            check(s_faultCountdown.load() == (capacity ? -1 : 0) && !empty.committed &&
                empty.status == (capacity ? SEMAPHORE_OK : SEMAPHORE_CAPACITY) && EventTimeout(sem, 10),
                "event capacity retry matrix");

            // 登记者已存在时容量恢复必须真实交付。单发和广播分别核对收件人数。
            for (int32_t broadcast = 0; broadcast < 2; ++broadcast)
            {
                s_eventRegistrations.store(0);
                SemaphoreTestThreads recipients;
                for (int32_t i = 0; i < 2; ++i)
                {
                    /** 只接受一次提交，多余或缺失的通知由发布端和余量探测共同判定
                    */
                    recipients.start([&]()
                    {
                        const SemaphoreResult delivered = sem.eventWaitResult(5000);
                        check(delivered.status == SEMAPHORE_OK && delivered.committed, "event capacity delivery");
                    });
                }
                const double limit = now() + 2000;
                while (s_eventRegistrations.load() < 2 && now() < limit)
                {
                    pause(1);
                }
                check(s_eventRegistrations.load() == 2, "registered before capacity fault");
                s_faultCountdown.store(1);
                s_faultPoint.store(28);
                const SemaphoreResult sent = sem.tryEvent(broadcast != 0, retry, capacity);
                s_faultPoint.store(0);
                const int32_t attemptsLeft = s_faultCountdown.load();
                const SemaphoreResult next = sem.tryEvent();
                const SemaphoreResult last = sem.tryEvent();
                recipients.join();
                check(attemptsLeft == (capacity ? -1 : 0) && sent.status == (capacity ? SEMAPHORE_OK : SEMAPHORE_CAPACITY) &&
                    sent.committed == capacity && next.status == SEMAPHORE_OK && next.committed == (!capacity || !broadcast) &&
                    last.status == SEMAPHORE_OK && last.committed == !capacity && EventTimeout(sem, 10) && countEmpty(sem),
                    "capacity recovery honors single and broadcast delivery");
            }
            SemaphoreTestGate gate(102);
            s_eventRegistrations.store(0);
            SemaphoreResult lost;
            SemaphoreTestThreads waiters, publisher;
            for (int32_t i = 0; i < 2; ++i)
            {
                /** 每位等待者只能收到一次，最后的收尾通知按是否重试分别判定
                */
                waiters.start([&]()
                {
                    const SemaphoreResult result = sem.eventWaitResult(5000);
                    check(result.status == SEMAPHORE_OK && result.committed, "event retry delivery");
                });
            }
            const double end = now() + 2000;
            while (s_eventRegistrations.load() < 2 && now() < end)
            {
                pause(1);
            }
            check(s_eventRegistrations.load() == 2, "two registered event waiters");
            /** 暂停首个发布者，主线程先把同一个目标置为已交付
            */
            publisher.start([&]()
            {
                lost = sem.tryEvent(false, retry, capacity);
            });
            const bool arrived = gate.reached();
            const SemaphoreResult first = sem.tryEvent();
            gate.release();
            publisher.join();
            const SemaphoreResult cleanup = sem.tryEvent();
            waiters.join();
            check(arrived && first.status == SEMAPHORE_OK && first.committed &&
                lost.status == (retry ? SEMAPHORE_OK : SEMAPHORE_BUSY) && lost.committed == retry &&
                cleanup.status == SEMAPHORE_OK && cleanup.committed == !retry && SemaphoreTests::countEmpty(sem) && EventTimeout(sem, 10),
                "event contention retry matrix and exact delivery");
        }
#endif
#if defined(_WIN32) && defined(PROCESS_WORK_PORTABLE_NOTIFY) && defined(SEMAPHORE_TEST_INSTRUMENTATION)
        Semaphore contested;
        check(contested.createProcessResult(name(id), 1).status == SEMAPHORE_OK, "create contention probe");
        for (int32_t mode = 0; mode < 4; ++mode)
        {
            const bool retry = (mode & 1) != 0;
            s_faultCountdown.store(1);
            s_faultPoint.store(23);
            const SemaphoreResult result = contested.tryProcessSignalResult(retry, (mode & 2) != 0);
            s_faultPoint.store(0);
            check(s_faultCountdown.load() <= 0 && result.status == (retry ? SEMAPHORE_OK : SEMAPHORE_BUSY) &&
                result.committed == retry && (!retry || contested.processWait(0)) && ProcessEmpty(contested),
                "only contention retry controls a lost publication CAS");
        }
#endif
        return true;
    }
    throw std::runtime_error("Missing native test dispatch");
}

bool SemaphoreTests::progressCases(int32_t id)
{
    if (id >= 82 && id <= 86 && id != 85)
    {
        return fairness(id);
    }
    if (id == 85)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        const int32_t liveBefore = s_liveAllocations.load();
        {
            // 容量只够一条现值和一条候选。连续未提交的竞争不能耗尽本次调用自己的候选。
            {
                SemaphorePoolConfig limited;
                limited.initialCapacity = 2;
                limited.maxCapacity = 2;
                const uint64_t limit = UINT64_MAX >> 1;
                std::atomic<uint64_t> count(limit);
                SemaphoreTestCountPool pool(count, limited);
                SemaphoreTests::checkPool(pool, limited.initialCapacity);
                SemaphoreWake wake;
                check(wake.initializationResult().status == SEMAPHORE_OK, "test wake initialization");
                check(pool.signal(count, wake, false).committed && pool.signal(count, wake, false).committed,
                    "seed a two-record count above the direct range");
                SemaphoreEventRecord* unused = nullptr;
                // 模拟首次替换竞争未提交，下一次观察为空。确认候选归还且原许可仍可用。
                const SemaphoreWaitPolicy policy;
                const SemaphoreDeadline emptyDeadline(false, 2000);
                s_lostConsumptions.store(1);
                s_faultCountdown.store(1);
                s_faultPoint.store(38);
                const SemaphoreResult empty = pool.begin(unused, true, &emptyDeadline, &policy);
                s_faultPoint.store(0);
                size_t reclaimed = 0;
                check(s_faultCountdown.load() == 0 && s_lostConsumptions.load() == 0 && unused == nullptr &&
                        empty.status == SEMAPHORE_TIMEOUT && !empty.committed &&
                        pool.maintain(reclaimed).status == SEMAPHORE_OK && reclaimed == 0 &&
                        pool.statistics().freeCapacity == 1 && pool.statistics().retiredCapacity == 0,
                    "empty probe returns an unpublished large-count candidate");
                s_lostConsumptions.store(8);
                const SemaphoreDeadline deadline(false, 2000);
                const SemaphoreResult retried = pool.begin(unused, true, &deadline, &policy);
                const bool exhausted = s_lostConsumptions.exchange(0) == 0;
                const bool exact = retried.status == SEMAPHORE_OK && retried.committed && exhausted &&
                    unused == nullptr && pool.begin(unused, true).committed && count.load() == limit;
                pool.clear(count);
                size_t released = 0;
                check(exact && pool.maintain(released).status == SEMAPHORE_OK && released == 0 &&
                        pool.statistics().freeCapacity == 2 && pool.statistics().successfulGrowCount == 0,
                    "large retries reuse an unpublished candidate and return both records");
            }
            for (int32_t boundary = 0; boundary < 2; ++boundary)
            {
                std::atomic<uint64_t> count(boundary == 0 ? 0 : (UINT64_MAX >> 1));
                SemaphoreTestCountPool pool(count);
                SemaphoreTests::checkPool(pool, SemaphorePoolConfig().initialCapacity);
                SemaphoreWake wake;
                check(wake.initializationResult().status == SEMAPHORE_OK, "test wake initialization");
                s_faultPoint.store(2);
                s_faultCountdown.store(1);
                const SemaphoreResult published = pool.signal(count, wake);
                s_faultPoint.store(0);
                check(published.status == SEMAPHORE_SYSTEM_ERROR && published.committed,
                    "slow count accumulation still notifies competitive waiters and preserves commit on hint failure");
                SemaphoreEventRecord* unused = nullptr;
                check(pool.begin(unused, true).committed && unused == nullptr,
                    "hint failure leaves the accumulated permit consumable");
                pool.clear(count);
            }
            Semaphore sem;
            s_seedObject = &sem;
            s_seedValue = (UINT64_MAX >> 1) - 1;
            sem.reset();
            s_seedObject = nullptr;
            check(sem.trySignal().committed && sem.trySignal().committed, "direct-to-large count transition");
            check(sem.wait(0) && sem.wait(0), "large-to-direct count transition");
            s_seedObject = &sem;
            s_seedValue = UINT64_MAX;
            sem.reset();
            s_seedObject = nullptr;
            check(sem.trySignal().status == SEMAPHORE_OVERFLOW, "large count cannot overflow");
            check(sem.wait(0) && sem.trySignal().committed, "full range remains usable after consume");
            sem.reset();
            size_t released = 0;
            check(sem.maintainCountPool(released).status == SEMAPHORE_OK, "large record maintenance");
            const SemaphorePoolStats empty = sem.countPoolStatistics();
            check(empty.freeCapacity == empty.capacity && empty.retiredCapacity == 0, "large records reclaimed");
            SemaphorePoolConfig blocked;
            blocked.initialCapacity = 0;
            blocked.maxCapacity = 0;
            check(sem.configureCountPool(blocked).status == SEMAPHORE_OK, "bounded count pool configuration");
            s_seedObject = &sem;
            s_seedValue = UINT64_MAX >> 1;
            sem.reset();
            s_seedObject = nullptr;
            const SemaphoreResult denied = sem.trySignal();
            check(denied.status == SEMAPHORE_CAPACITY && !denied.committed && sem.wait(0),
                "large transition failure preserves existing count");
            sem.reset();
            Semaphore allocation;
            s_allocationCountdown.store(1);
            const SemaphoreResult shortWait = allocation.waitResult(1);
            const SemaphoreResult failed = allocation.waitResult(100);
            s_allocationCountdown.store(0);
            check(shortWait.status == SEMAPHORE_TIMEOUT && failed.status == SEMAPHORE_NO_MEMORY &&
                !failed.committed && allocation.countPoolStatistics().capacity == 0,
                "count pool allocation failure observable without partial publication");
            check(allocation.waitResult(100).status == SEMAPHORE_TIMEOUT && allocation.countPoolStatistics().capacity == 16,
                "count pool allocation retry after sustained waiting");
        }
        check(s_liveAllocations.load() == liveBefore, "count records and failed candidates release every allocation");
        return true;
#else
        return false;
#endif
    }
    throw std::runtime_error("Missing native test dispatch");
}

bool SemaphoreTests::countCases(int32_t id)
{
    if (id == 25)
    {
        Semaphore sem;
        check(countEmpty(sem), "empty probe");
        const SemaphoreResult early = sem.tryEvent(true, true, true);
        check(early.status == SEMAPHORE_OK && !early.committed && sem.eventPoolStatistics().capacity == 0,
            "no event debt or pool for an early broadcast");
        size_t released = 99;
        check(sem.maintainEventPool(released).status == SEMAPHORE_OK && released == 0, "empty event maintenance");
        released = 99;
        check(sem.maintainCountPool(released).status == SEMAPHORE_OK && released == 0, "empty count maintenance");
        for (int32_t index = 0; index < 1000; ++index)
        {
            check(sem.signal(), "publish sem.signal()");
        }
        for (int32_t index = 0; index < 1000; ++index)
        {
            check(sem.wait(0), "stored permit");
        }
        check(!sem.wait(0) && countEmpty(sem), "no extra permit");
        check(sem.signal(), "prepare infinite result wait");
        const SemaphoreResult taken = sem.waitResult();
        check(taken.status == SEMAPHORE_OK && taken.committed && SemaphoreTests::countEmpty(sem), "infinite result wait");
        check(sem.signal(), "publish sem.signal()");
        sem.reset();
        check(SemaphoreTests::countEmpty(sem), "reset");
        check(!sem.eventWait(0) && !sem.eventWait(-1) && EventTimeout(sem, 0) && EventTimeout(sem, -1) &&
            sem.eventPoolStatistics().capacity == 0, "event nonpositive is immediate");
    }
    else if (id == 26)
    {
        Semaphore sem;
        const double started = now();
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        s_spuriousWakes.store(0);
        s_spuriousUntil = started + 400;
#endif
        const SemaphoreResult consumed = sem.waitResult(120);
        const double elapsed = now() - started;
        s_spuriousUntil = 0;
        check(consumed.status == SEMAPHORE_TIMEOUT && !consumed.committed, "spurious wake cannot consume count");
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        check(s_spuriousWakes.load() >= 3, "multiple native spurious returns exercised");
        for (int32_t entry = 0; entry < 2; ++entry)
        {
            check(sem.signal(), "seed first consumption race");
            bool timedOut = false;
            SemaphoreTestGate gate(39);
            SemaphoreTestThreads threads;
            s_observedSlice.store(0);
            threads.start(
                /** 在首次消费的读取与提交之间暂停，让另一线程消耗唯一许可
                */
                [&]()
                {
                    if (entry == 0)
                    {
                        timedOut = !sem.wait(40);
                    }
                    else
                    {
                        const SemaphoreResult waited = sem.waitResult(40);
                        timedOut = waited.status == SEMAPHORE_TIMEOUT && !waited.committed;
                    }
                });
            const bool arrived = gate.reached();
            const bool consumedFirst = arrived && sem.wait(0);
            pause(80);
            gate.release();
            threads.join();
            check(consumedFirst && timedOut && s_observedSlice.exchange(UINT32_MAX) == 0 && countEmpty(sem),
                "initial consumption race spends the timeout and cannot start a new sleep");
        }
        // 让首次消费在非空状态下失去 CAS。不能睡眠的宿主也应继续取得现有许可。
        SemaphoreWaitPolicy hostPolicy;
        hostPolicy.m_contentionYieldInterval = 1;
        SemaphoreConfig hostConfig;
        check(hostConfig.setWaitPolicy(hostPolicy).status == SEMAPHORE_OK, "set nonblocking host policy");
        Semaphore host(hostConfig);
        check(host.signal(), "seed nonblocking host race");
        SemaphoreResult received;
        SemaphoreTestGate blocked(39);
        SemaphoreTestThreads consumers;
        /** 只暂停首次消费，第二次读取时计数从一变为二
        */
        consumers.start([&]()
        {
            received = host.waitResult(5000);
        });
        const bool competing = blocked.reached() && host.signal();
        s_observedYields.store(0);
        s_faultCountdown.store(1);
        s_faultPoint.store(39);
        s_observedSlice.store(0);
        blocked.release();
        consumers.join();
        s_faultPoint.store(0);
        check(competing && s_faultCountdown.load() == 0 && received.status == SEMAPHORE_OK &&
                received.committed && host.wait(0) && countEmpty(host) && s_observedSlice.exchange(UINT32_MAX) == 0 &&
                s_observedYields.exchange(0) == 1,
            "nonblocking host retries available permits without sleeping");
        // 连续丢失消费竞争，覆盖重试成功和预算耗尽。钩子仅拒绝 CAS，不改变共享计数。
        for (int32_t expire = 0; expire < 2; ++expire)
        {
            check(host.signal(), "seed repeated nonblocking contention");
            s_faultCountdown.store(1);
            s_faultPoint.store(39);
            s_lostConsumptions.store(expire ? UINT32_MAX : 4);
            s_observedSlice.store(0);
            const double began = now();
            const SemaphoreResult retried = host.waitResult(expire ? 40 : 5000);
            const double duration = now() - began;
            const uint32_t remaining = s_lostConsumptions.exchange(0);
            s_faultPoint.store(0);
            const uint32_t yields = s_observedYields.exchange(0);
            check(s_faultCountdown.load() == 0 && s_observedSlice.exchange(UINT32_MAX) == 0,
                "nonblocking contention cannot enter a system wait");
            if (expire)
            {
                check(retried.status == SEMAPHORE_TIMEOUT && !retried.committed && remaining != 0 && yields > 1 &&
                        duration >= 30 && duration < 500 && host.wait(0) && countEmpty(host),
                    "nonblocking contention spends only the original budget and leaves the permit");
            }
            else
            {
                check(retried.status == SEMAPHORE_OK && retried.committed && remaining == 0 && yields == 4 && countEmpty(host),
                    "nonblocking retries honor the configured yield interval");
            }
        }
#else
        std::printf("SCOPE injected spurious wakeups NOT_RUN: public timeout only\n");
#endif
        std::printf("METRIC budget_ms=%.3f\n", elapsed);
        check(elapsed >= 100 && elapsed < 300 && countEmpty(sem), "fixed timeout budget and no surplus");
    }
    else if (id == 27)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        Semaphore sem;
        s_seedObject = &sem;
        s_seedValue = UINT64_MAX;
        s_faultCountdown.store(1);
        s_faultPoint.store(25);
        sem.reset();
        s_faultPoint.store(0);
        check(s_faultCountdown.load() == 0 && s_largeSeed.load() == 0, "address round trip and large seed reached");
        check(sem.trySignal().status == SEMAPHORE_OVERFLOW, "64-bit overflow result");
        std::atomic<bool> published(false);
        SemaphoreTestGate full(24);
        SemaphoreTestThreads publisher;
        /** 尝试在饱和计数上发布，主线程释放容量后记录是否成功
        */
        publisher.start([&]()
        {
            published.store(sem.signal());
        });
        const bool reached = full.reached();
        const bool early = published.load();
        const bool consumed = sem.wait(0);
        full.release();
        publisher.join();
        check(reached && !early && consumed && published.load() && sem.trySignal().status == SEMAPHORE_OVERFLOW, "full count ordinary publish waits for consumption");
        check(sem.wait(0) && sem.trySignal().committed, "overflow unchanged count");
        s_seedValue = uint64_t(1) << 32;
        sem.reset();
        check(sem.wait(0), "count exceeds 32 bits");
        s_seedValue = 0;
        sem.reset();
        s_seedObject = nullptr;
#else
        return false;
#endif
    }
    else if (id == 28)
    {
        Semaphore sem;
        std::atomic<int32_t> consumed(0);
        SemaphoreTestThreads threads;
        const double started = now();
        for (int32_t i = 0; i < 4; ++i)
        {
            threads.start(
                /** 执行多生产多消费的线程步骤，捕获状态必须活到线程回收
                */
                [&]()
                {
                    for (int32_t n = 0; n < 5000; ++n)
                    {
                        check(sem.wait(5000), "MPMC lost permit");
                        consumed.fetch_add(1);
                    }
                });
            threads.start(
                /** 执行多生产多消费的线程步骤，捕获状态必须活到线程回收
                */
                [&]()
                {
                    for (int32_t n = 0; n < 5000; ++n)
                    {
                        check(sem.signal(), "publish sem.signal()");
                    }
                });
        }
        threads.join();
        check(consumed.load() == 20000 && SemaphoreTests::countEmpty(sem), "MPMC exact accounting");
        std::printf("METRIC permits_per_second=%.0f\n", 20000000.0 / (now() - started));

        // 每人只消费一次，确保连续通知能覆盖全部接收者，退出通知不能只靠同一线程反复消费。
        Semaphore ready;
        Semaphore oneShot;
        std::atomic<int32_t> completed(0);
        SemaphoreTestThreads receivers;
        for (int32_t i = 0; i < 16; ++i)
        {
            receivers.start(
                /** 消费本线程的一次退出通知；有限等待保证测试失败也可回收线程
                */
                [&]()
                {
                    check(ready.signal(), "publish ready.signal()");
                    check(oneShot.wait(2000), "one-shot receiver permit");
                    completed.fetch_add(1);
                });
        }
        for (int32_t i = 0; i < 16; ++i)
        {
            check(ready.wait(2000), "one-shot receiver ready");
        }
        pause(5);
        for (int32_t i = 0; i < 16; ++i)
        {
            check(oneShot.signal(), "publish oneShot.signal()");
        }
        receivers.join();
        check(completed.load() == 16 && SemaphoreTests::countEmpty(oneShot), "one notification for each receiver");
    }
    else if (id == 29)
    {
        Semaphore request;
        Semaphore reply;
        int32_t payload = 0;
        std::vector<double> latencies;
        latencies.reserve(1000);
        SemaphoreTestThreads threads;
        threads.start(
            /** 执行发布获取可见性的线程步骤，捕获状态必须活到线程回收
            */
            [&]()
            {
                for (int32_t n = 1; n <= 1000; ++n)
                {
                    check(request.wait(5000), "publication wait");
                    check(payload == n, "ordinary payload visibility");
                    check(reply.signal(), "publish reply.signal()");
                }
            });
        for (int32_t n = 1; n <= 1000; ++n)
        {
            payload = n;
            const double started = now();
            check(request.signal(), "publish request.signal()");
            check(reply.wait(5000), "reply");
            latencies.push_back((now() - started) * 1000);
        }
        threads.join();
        check(countEmpty(request) && countEmpty(reply), "publication exchange leaves no surplus");
        std::sort(latencies.begin(), latencies.end());
        std::printf("METRIC roundtrip_us p50=%.3f p95=%.3f p99=%.3f\n", latencies[499], latencies[949], latencies[989]);
    }
    else
    {
        throw std::runtime_error("Missing native test dispatch");
    }
    return true;
}

bool SemaphoreTests::eventGroup(int32_t id)
{
    Semaphore sem;
    if (id == 63)
    {
        check(sem.prepareSignalAndWait().status == SEMAPHORE_OK, "prepare preserves event contract");
    }
    check(sem.event() && sem.eventAll(), "successful early event operations");
    check(EventTimeout(sem, 15), "early events never accumulate");
    std::atomic<int32_t> done(0);
    // 独立单发轮不补发广播，让其余线程完整观察到超时，避免慢回报掩盖重复交付。
    {
        std::atomic<int32_t> hits(0), timeouts(0);
        s_eventRegistrations.store(0);
        SemaphoreTestThreads singleOnly;
        for (int32_t i = 0; i < 4; ++i)
        {
            /** 每个等待者只登记一次，独立统计真实交付和未提交超时
            */
            singleOnly.start([&]()
            {
                const double started = now();
                const SemaphoreResult result = sem.eventWaitResult(1000);
                const double elapsed = now() - started;
                if (result.status == SEMAPHORE_OK && result.committed)
                {
                    ++hits;
                }
                else
                {
                    check(result.status == SEMAPHORE_TIMEOUT && !result.committed && elapsed >= 999,
                        "unexpected event failure or premature timeout");
                    ++timeouts;
                }
            });
        }
        const double limit = now() + 750;
        awaitEventGroup(sem, limit);
        bool published = false;
        if (id == 63)
        {
            published = sem.event();
        }
        else
        {
            const SemaphoreResult single = publishOne(sem);
            published = single.status == SEMAPHORE_OK && single.committed;
        }
        singleOnly.join();
#ifndef SEMAPHORE_TEST_INSTRUMENTATION
        if (id == 63 && published && hits.load() == 0 && timeouts.load() == 4)
        {
            check(EventTimeout(sem, 15) && countEmpty(sem), "unconfirmed boolean event leaves no residue");
            std::printf("UNCONFIRMED id=63 single=0 timeout=4\n");
            return false;
        }
#endif
        check(published && hits.load() == 1 && timeouts.load() == 3,
            "exactly one event recipient in the entire observation window");
    }
    s_eventRegistrations.store(0);
    SemaphoreTestThreads threads;
    for (int32_t i = 0; i < 4; ++i)
    {
        threads.start(
            /** 执行预备之后事件兼容的线程步骤，捕获状态必须活到线程回收
            */
            [&]()
            {
                const double started = now();
                const SemaphoreResult result = sem.eventWaitResult(2000);
                const double elapsed = now() - started;
                if (result.status == SEMAPHORE_OK && result.committed)
                {
                    done.fetch_add(1);
                }
                else
                {
                    check(result.status == SEMAPHORE_TIMEOUT && !result.committed && elapsed >= 1999,
                        "unexpected group wait error or premature timeout");
                }
            });
    }
    const double deadline = now() + 1500;
    awaitEventGroup(sem, deadline);
    const SemaphoreResult notified = publishOne(sem);
    check(notified.status == SEMAPHORE_OK && notified.committed, "single event publication reached a waiter");
    while (done.load() == 0 && now() < deadline)
    {
        pause(1);
    }
    const int32_t single = done.load();
    check(single == 1, "one recipient before broadcast");
    bool committed = false;
    if (id == 63)
    {
        check(sem.eventAll(), "one broadcast through the public boolean API");
    }
    else
    {
        const SemaphoreResult broadcast = sem.tryEvent(true, true, true);
        check(broadcast.status == SEMAPHORE_OK, "broadcast result");
        committed = broadcast.committed;
    }
    threads.join();
    check(EventTimeout(sem, 15) && countEmpty(sem), "events leave no late permit");
    const int32_t others = done.load() - single;
    check(id == 63 || committed == (others != 0), "broadcast commits match delivery");
#ifndef SEMAPHORE_TEST_INSTRUMENTATION
    if (others < 3)
    {
        // 不向同一批补发。保留本次结果，换全新对象重做一次，持续无法确认仍算失败。
        std::printf("UNCONFIRMED id=%d broadcast=%d timeout=%d\n", id, others, 3 - others);
        return false;
    }
#endif
    check(others == 3, "eventAll remaining recipients");
    return true;
}

bool SemaphoreTests::eventCases(int32_t id)
{
    if (id == 30 || id == 63)
    {
        if (!eventGroup(id))
        {
            check(eventGroup(id), "could not confirm event registration in two independent groups");
        }
    }
    else if (id == 31)
    {
        Semaphore sem;
        check(sem.signal(), "publish sem.signal()");
        check(EventTimeout(sem, 15), "count not consumed by event waiter");
        check(sem.wait(0), "count retained");
        check(sem.eventAll(), "event without counted receiver");
        const SemaphoreResult empty = sem.waitResult(15);
        check(empty.status == SEMAPHORE_TIMEOUT && !empty.committed, "event not a count permit");
        for (int32_t mode = 0; mode < 4; ++mode)
        {
            mixedWait((mode & 1) != 0, (mode & 2) != 0);
        }
    }
    else if (id == 32)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        s_faultCountdown.store(1);
        s_faultPoint.store(26);
        SemaphoreWake hints;
        check(hints.initializationResult().status == SEMAPHORE_OK, "test wake initialization");
        s_faultPoint.store(0);
        check(hints.snapshot() == UINT32_MAX - 1 && hints.enterWait().status == SEMAPHORE_OK,
            "arm shared hint boundary");
        const bool changed = hints.notify().status == SEMAPHORE_OK && hints.snapshot() == UINT32_MAX &&
            hints.notify().status == SEMAPHORE_OK && hints.snapshot() == 0 &&
            hints.notify().status == SEMAPHORE_OK && hints.snapshot() == 1;
        hints.leaveWait();
        check(changed, "shared sleep hints continue changing after a full cycle");
        for (int32_t point = 1; point <= 7; ++point)
        {
            Semaphore sem;
            // 第一轮暂停在计数入口（40）。事件入链（1）必须独立计数。
            SemaphoreTestGate gate(point == 1 ? 40 : point);
            std::atomic<bool> ok(false);
            SemaphoreTestThreads threads;
            if (point == 4)
            {
                threads.start(
                    /** 执行登记睡眠边界的线程步骤，捕获状态必须活到线程回收
                    */
                    [&]()
                    {
                        check(sem.signal(), "publish sem.signal()");
                    });
                const bool arrived = gate.reached();
                ok.store(sem.wait(100));
                gate.release();
                threads.join();
                check(arrived && ok.load() && SemaphoreTests::countEmpty(sem), "paused publisher after commit");
            }
            else
            {
                threads.start(
                    /** 执行登记睡眠边界的线程步骤，捕获状态必须活到线程回收
                    */
                    [&]()
                    {
                        if (point == 1 || point == 5)
                        {
                            // 1在Result入口设门，5在零预算的首次观察和最后一次探测之间设门。
                            const SemaphoreResult probed = sem.waitResult(point == 1 ? 500 : 0);
                            ok.store(probed.status == SEMAPHORE_OK && probed.committed);
                        }
                        else
                        {
                            ok.store(sem.wait(500));
                        }
                    });
                const bool arrived = gate.reached();
                check(sem.signal(), "publish sem.signal()");
                gate.release();
                threads.join();
                check(arrived && ok.load() && SemaphoreTests::countEmpty(sem), "check/sleep/timeout boundary");
            }
        }
#else
        return false;
#endif
    }
    else if (id == 33)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        SemaphorePoolConfig config;
        SemaphoreTestEventPool pool(config);
        SemaphoreTests::checkPool(pool, config.initialCapacity);
        SemaphoreEventRecord* early = nullptr;
        SemaphoreEventRecord* late = nullptr;
        // 在读取链头后、选中候选后分别暂停。对照两种情况：存在新登记、只有已被抢走的旧登记。
        for (int32_t scenario = 0; scenario < 4; ++scenario)
        {
            const bool newcomer = scenario >= 2;
            const int32_t point = 101 + scenario % 2;
            check(pool.begin(early).status == SEMAPHORE_OK && early != nullptr, "before competing single event");
            SemaphoreResult lost;
            SemaphoreTestGate snapshot(point);
            SemaphoreTestThreads senders;
            /** 固定一次无内部重试的单发，检验需重试的竞争结果
            */
            senders.start([&]()
            {
                lost = pool.notify(false);
            });
            const bool observed = snapshot.reached();
            const bool registered = !newcomer || (pool.begin(late).status == SEMAPHORE_OK && late != nullptr);
            const SemaphoreResult winner = pool.notify(false);
            snapshot.release();
            senders.join();
            check(observed && registered && winner.status == SEMAPHORE_OK && winner.committed &&
                lost.status == (newcomer ? SEMAPHORE_BUSY : SEMAPHORE_OK) && !lost.committed && pool.finish(early),
                "single event reports contention only when another waiter remains");
            if (newcomer)
            {
                const SemaphoreResult retry = pool.notify(false);
                check(retry.status == SEMAPHORE_OK && retry.committed && pool.finish(late),
                    "retry reaches only the new registration");
            }
            const SemaphoreResult empty = pool.notify(false);
            check(empty.status == SEMAPHORE_OK && !empty.committed, "no surplus after competing single events");
        }
        SemaphoreEventRecord* second = nullptr;
        check(pool.begin(early).status == SEMAPHORE_OK && early != nullptr &&
            pool.begin(second).status == SEMAPHORE_OK && second != nullptr, "two early registrations");
        SemaphoreResult broadcast;
        SemaphoreTestGate gate(101);
        SemaphoreTestThreads threads;
        threads.start(
            /** 执行广播快照集合的线程步骤，捕获状态必须活到线程回收
            */
            [&]()
            {
                broadcast = pool.notify(true);
            });
        const bool arrived = gate.reached();
        const bool linked = pool.begin(late).status == SEMAPHORE_OK && late != nullptr;
        gate.release();
        threads.join();
        check(arrived && linked && broadcast.status == SEMAPHORE_OK && broadcast.committed &&
            pool.statistics().retiredCapacity == 2 && late->m_state.load() == 0 &&
            pool.finish(early) && pool.finish(second), "detach both broadcast recipients and exclude late registration");
        const SemaphoreResult followup = pool.notify(false);
        check(followup.status == SEMAPHORE_OK && followup.committed && pool.finish(late),
            "late registration remains reachable after broadcast");
        check(pool.begin(early).status == SEMAPHORE_OK, "first event waiter");
        check(pool.notify(false).committed, "first event");
        check(pool.begin(late).status == SEMAPHORE_OK, "second event waiter");
        check(pool.notify(false).committed, "second event");
        check(pool.finish(late) && pool.finish(early), "late cannot steal old event");
        SemaphoreEventRecord* records[16] = {};
        for (size_t i = 0; i < 16; ++i)
        {
            check(pool.begin(records[i]).status == SEMAPHORE_OK && records[i] != nullptr, "broadcast batch");
        }
        const SemaphoreResult sent = pool.notify(true);
        const SemaphorePoolStats pending = pool.statistics();
        check(sent.status == SEMAPHORE_OK && sent.committed && pending.retiredCapacity == 16 &&
                pending.freeCapacity == 0 && !pool.notify(true).committed, "detached batch awaits its readers");
        for (size_t i = 0; i < 16; ++i)
        {
            check(pool.finish(records[i]), "oldest first exit after broadcast");
        }
        check(pool.statistics().freeCapacity == 16 && pool.statistics().retiredCapacity == 0, "return broadcast batch");
#else
        return false;
#endif
    }
    else
    {
        throw std::runtime_error("Missing native test dispatch");
    }
    return true;
}

bool SemaphoreTests::poolCases(int32_t id)
{
    if (id == 34)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        SemaphorePoolConfig config;
        config.initialCapacity = 1;
        config.maxCapacity = 3;
        std::atomic<int32_t> calls(0);

        /** 计算本用例期望的新增记录数，异常分支用于验证策略错误反馈
        @param [in] context 容量及增长历史快照
        @return 期望新增记录数，实际容量由库截断
        */
        config.grow = [&](const SemaphoreGrowContext& context) -> size_t
        {
            const int32_t call = ++calls;
            check(context.initialCapacity == 1 && context.currentCapacity == (call == 1 ? 1u : 3u) &&
                context.successfulGrowCount == (call == 1 ? 0u : 1u), "growth context");
            return 10;
        };
        SemaphoreTestEventPool pool(config);
        SemaphoreTests::checkPool(pool, config.initialCapacity);
        SemaphoreEventRecord* a = nullptr;
        SemaphoreEventRecord* b = nullptr;
        SemaphoreEventRecord* c = nullptr;
        SemaphoreEventRecord* rejected = nullptr;
        check(pool.begin(a).status == SEMAPHORE_OK && calls.load() == 0, "threshold zero last node");
        check(pool.begin(b).status == SEMAPHORE_OK && calls.load() == 1, "next demand grows");
        check(pool.begin(c).status == SEMAPHORE_OK && pool.statistics().capacity == 3, "growth clamped");
        check(pool.begin(rejected).status == SEMAPHORE_CAPACITY && rejected == nullptr && calls.load() == 2 &&
            pool.statistics().successfulGrowCount == 1, "finite full rejection");
        check(!pool.finish(a) && !pool.finish(b) && !pool.finish(c), "cancel all growth registrations");
        check(pool.begin(a).status == SEMAPHORE_OK, "full capacity still reusable");
        check(!pool.finish(a), "cancel reused slot");
        config.freeThreshold = 1;
        /** 故意抛出增长策略异常，验证提前扩容失败仍保留已取得记录
        @param [in] context 容量及增长历史快照，本策略不使用
        @return 无正常返回，异常由池转换为POLICY
        */
        config.grow = [](const SemaphoreGrowContext& context) -> size_t
        {
            throw std::runtime_error("policy");
        };
        SemaphoreTestEventPool failing(config);
        SemaphoreTests::checkPool(failing, config.initialCapacity);
        check(failing.begin(a).status == SEMAPHORE_OK, "pre-grow error retains acquired node");
        check(failing.statistics().lastGrowStatus == SEMAPHORE_POLICY, "pre-grow error observable");
        check(failing.begin(b).status == SEMAPHORE_POLICY, "empty policy error");
        check(!failing.finish(a), "cancel slot after early growth error");
        Semaphore sem;
        config.maxCapacity = -2;
        check(sem.configureEventPool(config).status == SEMAPHORE_INVALID, "invalid negative maximum");
        config.maxCapacity = 0;
        check(sem.configureEventPool(config).status == SEMAPHORE_INVALID, "maximum below initial");
        config.maxCapacity = -1;
        config.initialCapacity = (std::numeric_limits<size_t>::max)();
        check(sem.configureEventPool(config).status == SEMAPHORE_INVALID, "capacity byte overflow");
#else
        return false;
#endif
    }
    else if (id == 35)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        Semaphore sem;
        SemaphorePoolConfig config;
        config.initialCapacity = 4;
        SemaphorePoolConfig original;
        original.initialCapacity = 3;
        original.maxCapacity = 3;
        check(sem.configureEventPool(original).status == SEMAPHORE_OK, "prepare prior pool for rollback");
        const int32_t initial = s_liveAllocations.load();
        for (int32_t failure = 1; failure <= 4; ++failure)
        {
            s_faultCountdown.store(failure);
            s_faultPoint.store(4);
            const SemaphoreResult result = sem.configureEventPool(config);
            s_faultPoint.store(0);
            check(result.status == SEMAPHORE_NO_MEMORY, "each initial record allocation failure");
            check(s_faultCountdown.load() == 0 && EventTimeout(sem, 10), "old pool remains usable after failure");
            const SemaphorePoolStats prior = sem.eventPoolStatistics();
            check(prior.capacity == 3 && prior.freeCapacity == 3 && prior.retiredCapacity == 0 &&
                prior.reservedCapacity == 0 && s_liveAllocations.load() == initial,
                "failed configure preserves old pool and refunds all allocations");
        }
        config.initialCapacity = 0;
        config.maxCapacity = 4;
        SemaphoreTestEventPool pool(config);
        SemaphoreTests::checkPool(pool, config.initialCapacity);
        const int32_t baseline = s_liveAllocations.load();
        for (int32_t failure = 1; failure <= 4; ++failure)
        {
            SemaphoreEventRecord* record = nullptr;
            s_faultCountdown.store(failure);
            s_faultPoint.store(4);
            const SemaphoreResult result = pool.begin(record);
            s_faultPoint.store(0);
            check(result.status == SEMAPHORE_NO_MEMORY && record == nullptr, "partial batch rollback");
            const SemaphorePoolStats stats = pool.statistics();
            check(stats.capacity == 0 && stats.reservedCapacity == 0 && stats.freeCapacity == 0 &&
                stats.retiredCapacity == 0 && s_liveAllocations.load() == baseline, "reservation and memory refunded");
        }
        SemaphoreEventRecord* retry = nullptr;
        check(pool.begin(retry).status == SEMAPHORE_OK && retry != nullptr, "retry growth on the same pool");
        check(!pool.finish(retry), "cancel unnotified retry");
        size_t released = 0;
        check(pool.maintain(released).status == SEMAPHORE_OK, "maintain retried pool");
        const SemaphorePoolStats restored = pool.statistics();
        check(restored.capacity == 4 && restored.freeCapacity == 4 && restored.reservedCapacity == 0 &&
            restored.retiredCapacity == 0, "successful retry recovers all four records");
#else
        return false;
#endif
    }
    else if (id == 36)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        SemaphorePoolConfig config;
        config.initialCapacity = 2;
        config.maxCapacity = 40;
        std::atomic<uint64_t> idle(0);

        uint64_t batches = 0;
        bool observe = true;
        SemaphoreShrinkContext snapshot = {};
        /** 追加固定大小批次，供并发缩容核对初始容量下限
        @param [in] context 单线程增长前的容量及成功批次快照
        @return 请求新增5条记录，由库裁剪到容量预算
        */
        config.grow = [&](const SemaphoreGrowContext& context) -> size_t
        {
            check(context.initialCapacity == 2 && context.successfulGrowCount == batches &&
                context.currentCapacity == (batches == 6 ? 2 : 2 + 5 * batches), "growth history and lower bound");
            ++batches;
            return 5;
        };
        /** 根据本用例的空闲条件提出缩容要求
        @param [in] context 空闲容量及增长历史快照
        @return 期望缩容量及连续空闲毫秒
        */
        config.shrink = [&](const SemaphoreShrinkContext& context) -> SemaphoreShrinkDecision
        {
            check(context.initialCapacity == 2, "shrink context");
            // 并发维护阶段只读标志，不写共享快照，启动前及全部回收后才改变标志。
            if (observe)
            {
                snapshot = context;
            }
            SemaphoreShrinkDecision result = {100, idle.load()};
            return result;
        };
        SemaphoreTestEventPool pool(config);
        SemaphoreTests::checkPool(pool, config.initialCapacity);
        size_t released = 0;
        check(pool.maintain(released).status == SEMAPHORE_OK && released == 0 &&
                snapshot.currentCapacity == 2 && snapshot.freeCapacity == 2 && !snapshot.hasLastGrow &&
                snapshot.successfulGrowCount == 0 && snapshot.millisecondsSinceLastGrow == 0, "initial shrink context");
        SemaphoreEventRecord* records[32] = {};
        uint64_t earliest = 0, latest = 0;
        for (int32_t i = 0; i < 32; ++i)
        {
            if (i == 27)
            {
                // 2条初始记录加5批各5条，下一次登记开始第6批增长。
                earliest = SemaphoreDeadline::nanoseconds();
            }
            check(pool.begin(records[i]).status == SEMAPHORE_OK, "multiple batches");
            if (i == 27)
            {
                latest = SemaphoreDeadline::nanoseconds();
            }
        }
        pause(10);
        const uint64_t probe = SemaphoreDeadline::nanoseconds();
        check(pool.maintain(released).status == SEMAPHORE_OK && released == 0 && batches == 6 &&
                snapshot.currentCapacity == 32 && snapshot.freeCapacity == 0 && snapshot.hasLastGrow &&
                snapshot.successfulGrowCount == 6 && snapshot.millisecondsSinceLastGrow > 0 &&
                snapshot.millisecondsSinceLastGrow >= (probe - latest) / 1000000 &&
                snapshot.millisecondsSinceLastGrow <= (SemaphoreDeadline::nanoseconds() - earliest) / 1000000,
            "last growth timestamp lies between the start and end of the last batch");
        for (int32_t i = 0; i < 32; ++i)
        {
            check(!pool.finish(records[i]), "cancel shrink candidate");
        }
        check(pool.maintain(released).status == SEMAPHORE_OK && released == 0 && snapshot.freeCapacity == 32,
            "idle zero disables shrink");
        const SemaphorePoolStats before = pool.statistics();
        const uint64_t grows = before.successfulGrowCount;
        // 正期限尚未满足时不得释放空闲记录，选足够远的期限避免依赖宿主调度速度。
        idle.store(UINT64_MAX);
        check(pool.maintain(released).status == SEMAPHORE_OK && released == 0 &&
                pool.statistics().capacity == before.capacity,
            "positive idle deadline has not elapsed");
        std::atomic<size_t> totalReleased(0);
        idle.store(20);
        observe = false;
        pause(50);
        SemaphoreTestThreads threads;
        for (int32_t i = 0; i < 4; ++i)
        {
            threads.start(
                /** 执行动态缩容的线程步骤，捕获状态必须活到线程回收
                */
                [&]()
                {
                    for (int32_t n = 0; n < 50; ++n)
                    {
                        size_t freed;
                        check(pool.maintain(freed).status == SEMAPHORE_OK && freed <= before.capacity,
                            "concurrent maintenance");
                        totalReleased.fetch_add(freed);
                    }
                });
        }
        threads.join();
        check(pool.maintain(released).status == SEMAPHORE_OK && released <= before.capacity,
            "final maintenance after concurrent shrink");
        const SemaphorePoolStats after = pool.statistics();
        check(before.capacity > after.capacity && after.capacity == 2 && after.freeCapacity == 2 &&
                after.retiredCapacity == 0 && after.reservedCapacity == 0 && after.successfulGrowCount == grows &&
                totalReleased.load() + released == before.capacity - after.capacity,
            "concurrent shrink reports each released record exactly once");
        observe = true;
        idle.store(0);
        check(pool.maintain(released).status == SEMAPHORE_OK && released == 0 && snapshot.hasLastGrow &&
                snapshot.successfulGrowCount == 6 && snapshot.currentCapacity == 2 && snapshot.freeCapacity == 2 &&
                snapshot.millisecondsSinceLastGrow >= 20, "shrink retains growth history");
        for (int32_t i = 0; i < 3; ++i)
        {
            check(pool.begin(records[i]).status == SEMAPHORE_OK, "regrow");
        }
        for (int32_t i = 0; i < 3; ++i)
        {
            check(!pool.finish(records[i]), "cancel shrink candidate");
        }
        check(pool.statistics().successfulGrowCount == grows + 1, "growth history survives shrink");
        // 缩容决策只使用容量快照。即使它尚未返回，单槽池也必须允许归还和再次登记。
        SemaphoreTestGate gate(120);
        SemaphorePoolConfig single;
        single.initialCapacity = 1;
        single.maxCapacity = 1;
        /** 暂停维护线程，不借用也不释放记录
        @param [in] context 维护快照
        @return 禁止缩容
        */
        single.shrink = [&](const SemaphoreShrinkContext& context) -> SemaphoreShrinkDecision
        {
            check(context.currentCapacity == 1 && context.freeCapacity == 0, "single slot in use");
            gate.hit(120);
            return SemaphoreShrinkDecision();
        };
        SemaphoreTestEventPool one(single);
        checkPool(one, 1);
        SemaphoreEventRecord* first = nullptr;
        SemaphoreEventRecord* second = nullptr;
        check(one.begin(first).status == SEMAPHORE_OK && first != nullptr, "occupy single slot");
        SemaphoreResult maintenance;
        size_t freed = 1;
        SemaphoreTestThreads callback;
        /** 在策略内部等待放行，结果在线程退出后读取
        */
        callback.start([&]()
        {
            maintenance = one.maintain(freed);
        });
        const bool reached = gate.reached();
        const bool delivered = one.finish(first);
        const SemaphoreResult next = one.begin(second);
        gate.release();
        callback.join();
        const bool cancelled = second != nullptr && !one.finish(second);
        check(reached && !delivered && next.status == SEMAPHORE_OK && !next.committed && cancelled &&
                maintenance.status == SEMAPHORE_OK && !maintenance.committed && freed == 0 &&
                one.statistics().freeCapacity == 1 && one.statistics().retiredCapacity == 0,
            "a paused shrink decision must not quarantine the only slot");
        for (int32_t mode = 0; mode < 2; ++mode)
        {
            const bool count = mode != 0;
            // 第二位登记者耗尽单槽后进入增长回调，第一人此时退出。回调返回后不应再申请或报容量不足。
            SemaphoreTestGate growing(121);
            SemaphorePoolConfig bounded;
            bounded.initialCapacity = 1;
            bounded.maxCapacity = 1;
            /** 让登记前已有的唯一记录在增长决策期间重新空闲
            @param [in] context 策略执行前的池快照
            @return 请求再增长一条，执行前应先复查实际库存
            */
            bounded.grow = [&](const SemaphoreGrowContext& context) -> size_t
            {
                check(context.currentCapacity == 1, "bounded growth capacity");
                growing.hit(121);
                return 1;
            };
            SemaphoreTestEventPool eventPool(bounded);
            std::atomic<uint64_t> countState(0);
            SemaphoreTestCountPool countPool(countState, bounded);
            checkPool(eventPool, 1);
            checkPool(countPool, 1);
            SemaphoreEventRecord* occupied = nullptr;
            SemaphoreEventRecord* replacement = nullptr;
            const SemaphoreResult initial = count ? countPool.begin(occupied, false) : eventPool.begin(occupied);
            check(initial.status == SEMAPHORE_OK && !initial.committed && occupied != nullptr, "fill bounded pool");
            SemaphoreResult admitted;
            SemaphoreTestThreads waiters;
            /** 取得另一个线程在增长策略执行期间归还的记录
            */
            waiters.start([&]()
            {
                admitted = count ? countPool.begin(replacement, false) : eventPool.begin(replacement);
            });
            const bool paused = growing.reached();
            const bool original = count ? countPool.finish(occupied) : eventPool.finish(occupied);
            growing.release();
            waiters.join();
            const bool reused = replacement != nullptr && !(count ? countPool.finish(replacement) : eventPool.finish(replacement));
            const SemaphorePoolStats idleAfter = count ? countPool.statistics() : eventPool.statistics();
            check(paused && countState.load() == 0 && !original && admitted.status == SEMAPHORE_OK && !admitted.committed && reused &&
                    idleAfter.freeCapacity == 1 && idleAfter.capacity == 1 && idleAfter.retiredCapacity == 0 &&
                    idleAfter.successfulGrowCount == 0 && idleAfter.lastGrowStatus == SEMAPHORE_OK,
                "a callback without a borrowed record must allow another waiter to return the only slot");
        }
#else
        return false;
#endif
    }
    else if (id == 37)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        SemaphorePoolConfig config;
        config.initialCapacity = 1;
        config.maxCapacity = 1;
        SemaphoreTestEventPool pool(config);
        SemaphoreTests::checkPool(pool, config.initialCapacity);
        SemaphoreEventRecord* old = nullptr;
        SemaphoreEventRecord* next = nullptr;
        check(pool.begin(old).status == SEMAPHORE_OK, "old register");
        SemaphoreTestGate gate(102);
        SemaphoreTestThreads threads;
        threads.start(
            /** 执行暂停读者回收保护的线程步骤，捕获状态必须活到线程回收
            */
            [&]()
            {
                const SemaphoreResult broadcast = pool.notify(true);
                check(broadcast.status == SEMAPHORE_OK && !broadcast.committed, "snapshot has no remaining recipient");
            });
        const bool arrived = gate.reached();
        check(!pool.finish(old), "timeout wins while scanner paused");
        const SemaphorePoolStats paused = pool.statistics();
        const SemaphoreResult full = pool.begin(next);
        gate.release();
        threads.join();
        check(arrived && paused.retiredCapacity == 1 && full.status == SEMAPHORE_CAPACITY,
            "borrowed retirement counts in limit");
        check(pool.begin(next).status == SEMAPHORE_OK, "reclaim after scanner leaves");
        check(!pool.finish(next), "reused event record not delivered");
#else
        return false;
#endif
    }
    else if (id == 38)
    {
        for (int32_t mixed = 0; mixed < 2; ++mixed)
        {
            Semaphore sem;
            SemaphorePoolConfig config;
            config.initialCapacity = 4;
            config.maxCapacity = 64;
            check(sem.configureEventPool(config).status == SEMAPHORE_OK, "stress config");
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
            if (mixed != 0)
            {
                // 在实际压力轮之前先确认一次广播能交付给同一代中两个已经登记的等待者。
                s_eventRegistrations.store(0);
                SemaphoreTestThreads listeners;
                for (int32_t i = 0; i < 2; ++i)
                {
                    listeners.start(
                        /** 每个等待者只能由这一次广播完成
                        */
                        [&]()
                        {
                            const SemaphoreResult event = sem.eventWaitResult(3000);
                            check(event.status == SEMAPHORE_OK && event.committed, "multi-recipient event");
                        });
                }
                const double limit = now() + 2000;
                while (s_eventRegistrations.load() != 2 && now() < limit)
                {
                    pause(1);
                }
                const bool registered = s_eventRegistrations.load() == 2;
                const SemaphoreResult sent = sem.tryEvent(true, true);
                listeners.join();
                check(registered && sent.status == SEMAPHORE_OK && sent.committed, "registered pair received broadcast");
                // 固定每代六个接收者。广播取快照后穿插单发和下一代登记，再逐人核对两次交付的边界。
                SemaphorePoolConfig fixed;
                fixed.initialCapacity = 8;
                fixed.maxCapacity = 8;
                SemaphoreTestEventPool pool(fixed);
                SemaphoreTests::checkPool(pool, fixed.initialCapacity);
                for (int32_t generation = 0; generation < 4; ++generation)
                {
                    SemaphoreEventRecord* records[8] = {};
                    for (size_t i = 0; i < 6; ++i)
                    {
                        check(pool.begin(records[i]).status == SEMAPHORE_OK && records[i] != nullptr, "admit current generation");
                    }
                    SemaphoreResult all;
                    SemaphoreTestGate gate(101);
                    SemaphoreTestThreads publishers;
                    /** 保持本代广播的快照，主线程单发若干条后才准许广播继续
                    */
                    publishers.start([&]()
                    {
                        all = pool.notify(true);
                    });
                    bool matched = gate.reached();
                    for (int32_t n = 0; n < generation; ++n)
                    {
                        const SemaphoreResult single = pool.notify(false);
                        matched = matched && single.status == SEMAPHORE_OK && single.committed &&
                            records[n]->m_state.load() == 1;
                    }
                    for (size_t i = 6; i < 8; ++i)
                    {
                        const SemaphoreResult added = pool.begin(records[i]);
                        matched = matched && added.status == SEMAPHORE_OK && records[i] != nullptr;
                    }
                    gate.release();
                    publishers.join();
                    check(matched && all.status == SEMAPHORE_OK && all.committed, "interleaved broadcast and admission");
                    for (size_t i = 0; i < 6; ++i)
                    {
                        check(records[i]->m_state.load() == 1 && pool.finish(records[i]), "each original recipient delivered");
                    }
                    check(records[6]->m_state.load() == 0 && records[7]->m_state.load() == 0, "late pair excluded");
                    const SemaphoreResult next = pool.notify(true);
                    check(next.status == SEMAPHORE_OK && next.committed && pool.finish(records[6]) &&
                        pool.finish(records[7]) && pool.statistics().freeCapacity == 8, "next broadcast only delivers late pair");
                }
            }
#endif
            std::atomic<int32_t> completed(0), delivered(0);
            std::atomic<int32_t> timedOut(0), capacity(0), retries(0);
            int32_t singles = 0;
            int32_t broadcasts = 0;
            SemaphoreTestThreads threads;
            for (int32_t i = 0; i < 6; ++i)
            {
                threads.start(
                    /** 执行事件池并发压力的线程步骤，捕获状态必须活到线程回收
                    */
                    [&]()
                    {
                        for (int32_t n = 0; n < 2000; ++n)
                        {
                            const SemaphoreResult result = sem.eventWaitResult(1);
                            check(result.status == SEMAPHORE_OK || result.status == SEMAPHORE_TIMEOUT ||
                                    result.status == SEMAPHORE_CAPACITY || result.status == SEMAPHORE_RETRY,
                                "stress wait result");
                            check(result.committed == (result.status == SEMAPHORE_OK), "consistent event delivery state");
                            if (result.committed)
                            {
                                ++delivered;
                            }
                            else if (result.status == SEMAPHORE_TIMEOUT)
                            {
                                ++timedOut;
                            }
                            else if (result.status == SEMAPHORE_CAPACITY)
                            {
                                ++capacity;
                            }
                            else
                            {
                                ++retries;
                            }
                            ++completed;
                        }
                    });
            }
            threads.start(
                /** 执行事件池并发压力的线程步骤，捕获状态必须活到线程回收
                */
                [&]()
                {
                    const double deadline = now() + 15000;
                    while (completed.load() < 12000 && now() < deadline)
                    {
                        if (mixed == 0 || broadcasts != 0)
                        {
                            const SemaphoreResult one = sem.tryEvent(false, true);
                            check(one.status == SEMAPHORE_OK, "stress single notification status");
                            singles += one.committed ? 1 : 0;
                        }
                        if (mixed != 0)
                        {
                            const SemaphoreResult all = sem.tryEvent(true, true);
                            check(all.status == SEMAPHORE_OK, "stress broadcast status");
                            broadcasts += all.committed ? 1 : 0;
                        }
                        pause(1);
                    }
                });
            threads.join();
            size_t released;
            check(completed.load() == 12000 && sem.maintainEventPool(released).status == SEMAPHORE_OK, "stress completed");
            const SemaphorePoolStats stats = sem.eventPoolStatistics();
            // 单发轮精确对账。混合轮的一次有效广播最多交付给快照内的六个等待者。
            std::printf("EVENT mixed=%d singles=%d broadcasts=%d delivered=%d timeout=%d capacity=%d retry=%d\n",
                mixed, singles, broadcasts, delivered.load(), timedOut.load(), capacity.load(), retries.load());
            check(singles > 0 && (mixed == 0 ? broadcasts == 0 : broadcasts > 0) &&
                delivered.load() + timedOut.load() + capacity.load() + retries.load() == 12000 &&
                delivered.load() >= singles + broadcasts &&
                delivered.load() <= singles + 6 * broadcasts &&
                stats.capacity <= 64 && stats.freeCapacity == stats.capacity &&
                stats.retiredCapacity == 0 && stats.reservedCapacity == 0,
                "stress no lost records");
        }
    }
    else
    {
        throw std::runtime_error("Missing native test dispatch");
    }
    return true;
}

bool SemaphoreTests::faultCase(int32_t id)
{
    if (id == 39)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        // 暂停在已登记记录的睡眠边界，制造交付成功与系统返回错误的真实交错。
        for (int32_t event = 0; event < 2; ++event)
        {
            for (int32_t detailed = 0; detailed < 2; ++detailed)
            {
                Semaphore target;
                SemaphoreTestGate boundary(event ? 3 : 9);
                SemaphoreResult result;
                bool consumed = false;
                SemaphoreTestThreads workers;
                /** 按当前接口模式等待，保存错误与真实消费状态供join后核对
                */
                workers.start([&]()
                {
                    if (detailed)
                    {
                        result = event ? target.eventWaitResult(1000) : target.waitResult(1000);
                    }
                    else
                    {
                        consumed = event ? target.eventWait(1000) : target.wait(1000);
                    }
                });
                const bool arrived = boundary.reached();
                const SemaphoreResult sent = event ? target.tryEvent() : target.trySignal(true, false);
                s_faultCountdown.store(1);
                s_faultPoint.store(3);
                boundary.release();
                workers.join();
                s_faultPoint.store(0);
                check(arrived && sent.committed && s_faultCountdown.load() == 0, "fault hit at registered sleep boundary");
                check(detailed ? result.status == SEMAPHORE_SYSTEM_ERROR && result.committed &&
                    result.nativeError == 123 : consumed,
                    "committed consumption survives native error in both wait interfaces");
                size_t released = 0;
                const SemaphoreResult maintained = event ? target.maintainEventPool(released) : target.maintainCountPool(released);
                const SemaphorePoolStats stats = event ? target.eventPoolStatistics() : target.countPoolStatistics();
                check(maintained.status == SEMAPHORE_OK && stats.capacity > 0 && stats.freeCapacity == stats.capacity &&
                    stats.retiredCapacity == 0 && stats.reservedCapacity == 0, "original pool reusable after wake error");
                check(SemaphoreTests::countEmpty(target) && EventTimeout(target, 15), "consumption cannot be repeated");
            }
        }
        s_faultCountdown.store(1);
        s_faultPoint.store(1);
        Semaphore failed;
        s_faultPoint.store(0);
        check(failed.initializationResult().status == SEMAPHORE_SYSTEM_ERROR &&
            !failed.signal() && failed.waitResult(0).status == SEMAPHORE_SYSTEM_ERROR,
            "construction failure uses result codes and failed object publishes nothing");
        failed.reset();
        check(!failed.signal() && !failed.wait() && !failed.wait(0) && !failed.wait(1) &&
            failed.waitResult().status == SEMAPHORE_SYSTEM_ERROR &&
            failed.trySignal(true, true).status == SEMAPHORE_SYSTEM_ERROR,
            "reset cannot enable failed initialization or make failed count operations block");
        Semaphore healthy;
        check(healthy.signal(), "seed reply before failed local send");
        const SemaphoreSignalWaitResult badSource = failed.signalAndWaitResult(healthy, 0);
        check(badSource.status == SEMAPHORE_SYSTEM_ERROR && badSource.nativeError == 8 &&
            badSource.signalState == SEMAPHORE_COMMIT_NONE && badSource.waitState == SEMAPHORE_COMMIT_NONE &&
            healthy.wait(0) && SemaphoreTests::countEmpty(healthy), "failed local sender preserves a ready reply");
        const SemaphoreSignalWaitResult badTarget = healthy.signalAndWaitResult(failed, 0);
        check(badTarget.status == SEMAPHORE_SYSTEM_ERROR && badTarget.nativeError == 8 &&
            badTarget.signalState == SEMAPHORE_COMMIT_NONE && badTarget.waitState == SEMAPHORE_COMMIT_NONE &&
            SemaphoreTests::countEmpty(healthy), "failed local receiver prevents publication");
        Semaphore sem;
        {
            // 无等待者的计数发布不调用系统提示；在真实登记后验证交付成功但提示失败。
            SemaphoreTestGate countGate(8);
            SemaphoreResult consumed;
            SemaphoreTestThreads countThreads;
            /** 保存计数等待结果，以区分系统提示失败与真实许可交付
            */
            countThreads.start([&]()
            {
                consumed = sem.waitResult(1000);
            });
            const bool registered = countGate.reached();
            s_faultCountdown.store(1);
            s_faultPoint.store(2);
            const SemaphoreResult published = sem.trySignal();
            s_faultPoint.store(0);
            countGate.release();
            countThreads.join();
            check(registered && published.status == SEMAPHORE_SYSTEM_ERROR && published.committed &&
                    published.nativeError == 123, "postcommit wake failure");
            check(consumed.status == SEMAPHORE_OK && consumed.committed && SemaphoreTests::countEmpty(sem), "postcommit must not retry");
        }
        // 普通bool入口以已提交为成功；分别覆盖普通竞争与优先登记两条路径。
        for (int32_t point = 7; point <= 8; ++point)
        {
            SemaphoreTestGate countGate(point);
            SemaphoreResult consumed;
            SemaphoreTestThreads countThreads;
            /** 在选定计数边界等待，主线程放行后检查实际消费结果
            */
            countThreads.start([&]()
            {
                consumed = sem.waitResult(1000);
            });
            const bool registered = countGate.reached();
            s_faultCountdown.store(1);
            s_faultPoint.store(2);
            const bool reported = sem.signal();
            const bool injected = s_faultCountdown.load() == 0;
            s_faultPoint.store(0);
            countGate.release();
            countThreads.join();
            check(registered && injected && reported, "ordinary signal reports committed notification despite hint failure");
            check(consumed.status == SEMAPHORE_OK && consumed.committed && SemaphoreTests::countEmpty(sem),
                "legacy signal wake failure retains exactly one permit");
        }
        s_faultCountdown.store(1);
        s_faultPoint.store(3);
        const SemaphoreResult waited = sem.eventWaitResult(100);
        s_faultPoint.store(0);
        check(waited.status == SEMAPHORE_SYSTEM_ERROR && !waited.committed, "wait error observable");
        check(sem.eventPoolStatistics().freeCapacity == 16, "wait error unregisters record");
        // 地址后端逐条提示，共享后端整批提示。分别核实首次和中间故障不会中断业务交付。
        SemaphoreWake backend;
        check(backend.initializationResult().status == SEMAPHORE_OK, "broadcast backend");
        const int32_t hints = backend.canWaitAddress() ? 3 : 1;
        for (int32_t phase = 0; phase < 2; ++phase)
        {
            for (int32_t failAt = 1; failAt <= (hints == 3 ? 2 : 1); ++failAt)
            {
                s_eventRegistrations.store(0);
                SemaphoreResult receipts[3];
                SemaphoreTestThreads listeners;
                for (size_t i = 0; i < 3; ++i)
                {
                    /** 独立保存每个登记者的接收结果，超时防止缺失交付时永久阻塞
                    */
                    listeners.start([&, i]()
                    {
                        receipts[i] = sem.eventWaitResult(5000);
                    });
                }
                const double deadline = now() + 3000;
                while (s_eventRegistrations.load() < 3 && now() < deadline)
                {
                    pause(1);
                }
                const bool ready = s_eventRegistrations.load() == 3;
                s_faultCountdown.store(failAt);
                s_faultPoint.store(41);
                SemaphoreResult sent;
                const bool accepted = phase == 0 ? (sent = sem.tryEvent(true)).committed : sem.eventAll();
                s_faultPoint.store(0);
                listeners.join();
                check(ready && accepted && s_faultCountdown.load() == failAt - hints &&
                        (phase != 0 || (sent.status == SEMAPHORE_SYSTEM_ERROR && sent.nativeError == 123)),
                    "broadcast continues after failed hints and preserves the first error");
                for (size_t i = 0; i < 3; ++i)
                {
                    check(receipts[i].status == SEMAPHORE_OK && receipts[i].committed, "all broadcast recipients delivered");
                }
                const SemaphoreResult empty = sem.tryEvent(true);
                const SemaphoreResult late = sem.eventWaitResult(0);
                // 最后一个接收者可比广播读者更早退出。静止后先整理正常退役项，再核对无遗留。
                size_t released = 1;
                const SemaphoreResult maintained = sem.maintainEventPool(released);
                const SemaphorePoolStats idle = sem.eventPoolStatistics();
                check(empty.status == SEMAPHORE_OK && !empty.committed && late.status == SEMAPHORE_TIMEOUT &&
                        !late.committed && maintained.status == SEMAPHORE_OK && released == 0 && idle.capacity == 16 &&
                        idle.freeCapacity == 16 && idle.retiredCapacity == 0 && idle.reservedCapacity == 0,
                    "failed broadcast hint leaves no recipients or future event");
            }
        }
        // 在登记后、系统睡眠前注入通知错误；已提交事件必须仍能消费，不能重发。
        SemaphoreResult received;
        SemaphoreTestGate gate(1);
        SemaphoreTestThreads threads;
        /** 登记事件并保存结果，验证提示失败不能撤销已经提交的事件
        */
        threads.start([&]()
        {
            received = sem.eventWaitResult(1000);
        });
        const bool arrived = gate.reached();
        s_faultCountdown.store(1);
        s_faultPoint.store(2);
        const SemaphoreResult event = sem.tryEvent();
        s_faultPoint.store(0);
        gate.release();
        threads.join();
        check(arrived && event.status == SEMAPHORE_SYSTEM_ERROR && event.committed && event.nativeError == 123,
            "event wake failure retains committed result");
        check(received.status == SEMAPHORE_OK && received.committed &&
                sem.eventPoolStatistics().freeCapacity == 16, "committed event survives failed native hint");
#else
        return false;
#endif
    }
    else
    {
        throw std::runtime_error("Missing native test dispatch");
    }
    return true;
}

bool SemaphoreTests::processCases(int32_t id)
{
    if (id == 40)
    {
        Semaphore owner;
        Semaphore joiner;
        Semaphore opener;
        check(owner.createProcessResult("").status == SEMAPHORE_INVALID &&
            owner.createProcessResult(name(id), 0).status == SEMAPHORE_INVALID &&
            owner.createProcessResult(name(id), -1).status == SEMAPHORE_INVALID &&
            owner.openProcessResult("").status == SEMAPHORE_INVALID, "empty names and nonpositive limits");
        check(owner.processWaitResult(-2).status == SEMAPHORE_INVALID, "invalid process timeout");
        check(owner.processSignalResult().status == SEMAPHORE_NOT_OPEN && owner.tryProcessSignal() == -1, "unopened signal");
        check(owner.createProcessResult("bad/name").status == SEMAPHORE_INVALID, "slash name");
        check(owner.createProcessResult(std::string(65536, 'a')).status != SEMAPHORE_OK,
            "system/backend rejects excessive name");
#ifdef SEMAPHORE_SHARED_COUNTER
        check(
            owner.createProcessResult(std::string(31, 'a')).status == SEMAPHORE_INVALID, "mobile protocol name length");
#endif
        check(owner.createProcessResult(std::string("a\0b", 3)).status == SEMAPHORE_INVALID, "embedded NUL");
        check(!opener.tryOpenProcessSemaphore(name(999)) && processMissing(opener, name(999)), "open missing does not create");
        check(owner.createProcessResult(name(id), 2).status == SEMAPHORE_OK, "create IPC");
#if defined(SEMAPHORE_SHARED_COUNTER) && !defined(_WIN32)
        const char* directory = std::getenv("SEMAPHORE_TEST_DIRECTORY");
        check(directory != nullptr && Semaphore::setProcessDirectory(directory) &&
            !Semaphore::setProcessDirectory(std::string(directory) + "/."), "sealed mobile directory");
#else
        check(Semaphore::setProcessDirectory("") && !Semaphore::setProcessDirectory("/"),
            "no directory on desktop");
#endif
        SemaphorePoolConfig localPool;
        localPool.initialCapacity = 3;
        check(owner.configureEventPool(localPool).status == SEMAPHORE_OK &&
                owner.configureCountPool(localPool).status == SEMAPHORE_OK && owner.signal() &&
                owner.processSignalResult().committed, "seed local and named counts");
        owner.reset();
        check(countEmpty(owner) && owner.eventPoolStatistics().capacity == 3 &&
                owner.countPoolStatistics().capacity == 3, "reset preserves pools and named connection");
        check(joiner.createProcessResult(name(id), 1).status == SEMAPHORE_OK, "join existing creator");
        check(joiner.processWait(0), "join does not reset");
        check(opener.openProcessResult(name(id)).status == SEMAPHORE_OK, "open IPC");
        {
            // 两个真实活动名称；重复创建必须拒绝，重复打开不得切换连接或所有权。
            Semaphore other;
            const std::string second = name(id + 200);
            check(other.createProcessResult(second, 2).status == SEMAPHORE_OK &&
                    opener.createProcessResult(second, 2).status == SEMAPHORE_INVALID &&
                    opener.openProcessResult(second).status == SEMAPHORE_OK &&
                    owner.openProcessResult(second).status == SEMAPHORE_OK,
                "connected IPC calls preserve the original connection");
            check(opener.processSignal() && ProcessEmpty(other) && owner.processWait(0) &&
                    other.processSignal() && ProcessEmpty(opener) && other.processWait(0) &&
                    ProcessEmpty(other) && ProcessEmpty(joiner), "two active IPC names stay isolated");
            check(other.closeProcessResult().status == SEMAPHORE_OK, "close second IPC owner");
            Semaphore probe;
            check(processMissing(probe, second), "release second IPC name");
        }
        check(owner.processSignalResult().committed && owner.processSignalResult().committed, "IPC two permits");
#if (defined(_WIN32) && !defined(SEMAPHORE_TEST_POSIX_NAME)) || defined(SEMAPHORE_SHARED_COUNTER)
        check(owner.tryProcessSignalResult().status == SEMAPHORE_OVERFLOW && owner.tryProcessSignal() == 1, "IPC full");
#else
        // 桌面 POSIX 不按创建参数限流。第三个许可仍能发布；实际达到系统上限才拒绝。
        const SemaphoreResult third = owner.tryProcessSignalResult();
        check(third.status == SEMAPHORE_OK && third.committed && opener.processWait(0), "POSIX uses system limit");
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        s_faultCountdown.store(1);
        s_faultPoint.store(40);
        const SemaphoreResult full = owner.tryProcessSignalResult();
        s_faultPoint.store(0);
        check(s_faultCountdown.load() == 0 && full.status == SEMAPHORE_OVERFLOW && !full.committed,
            "POSIX sem_post overflow leaves both permits intact");
#endif
#endif
        check(opener.processWait(0) && joiner.processWait(0) && ProcessEmpty(owner), "shared counter exact");
        const double started = now();
        const SemaphoreResult timeout = owner.processWaitResult(80);
        const double elapsed = now() - started;
        check(timeout.status == SEMAPHORE_TIMEOUT && !timeout.committed, "IPC timed timeout");
        check(elapsed >= 60 && elapsed < 500, "IPC total budget");
        check(joiner.closeProcessResult().status == SEMAPHORE_OK, "joiner close");
        check(owner.closeProcessResult().status == SEMAPHORE_OK, "owner close");
        check(opener.processSignalResult().committed && opener.processWait(0), "opened reference survives owner close");
        check(opener.closeProcessResult().status == SEMAPHORE_OK && opener.closeProcessResult().status == SEMAPHORE_OK,
            "repeat close");
        check(processMissing(owner, name(id)) && processMissing(joiner, name(id)), "last reference/name cleanup");
        owner.createProcessSemaphore(name(id + 100));
        opener.openProcessSemaphore(name(id + 100));
        check(ProcessEmpty(opener) && owner.processSignal(), "connected void IPC wrappers");
        opener.processWait();
        check(ProcessEmpty(owner), "void IPC wait consumes exactly one permit");
        opener.closeProcessSemaphore();
        owner.closeProcessSemaphore();
        check(opener.processWaitResult(0).status == SEMAPHORE_NOT_OPEN &&
            owner.processWaitResult(0).status == SEMAPHORE_NOT_OPEN && processMissing(joiner, name(id + 100)),
            "void IPC close releases both endpoints");
    }
    else if (id == 41 || id == 60)
    {
#if defined(SEMAPHORE_TEST_POSIX_NAME)
        return false; // 进程内名称替身不能验证独立进程共享。
#elif defined(SEMAPHORE_TEST_EXTERNAL_LAUNCH)
        return false;
#else
        Semaphore request;
        Semaphore response;
        const std::string logicalName = name(id);
        check(processMissing(request, logicalName) && processMissing(response, logicalName + "r"),
            "refuse pre-existing IPC fixture names");
#ifndef _WIN32
        // 进程若在创建到撤名的窄窗口被强杀，日志留下候选名称。父级不能凭同名就删除未知代次。
        check(std::printf("IPC_CANDIDATES id=%d request=%s response=%sr\n", id, logicalName.c_str(),
            logicalName.c_str()) > 0 && std::fflush(stdout) == 0, "record IPC cleanup candidates");
#endif
        check(request.createProcessResult(logicalName).status == SEMAPHORE_OK, "parent create request");
        check(response.createProcessResult(logicalName + "r").status == SEMAPHORE_OK, "parent create response");
#ifdef _WIN32
        const std::string executable = SemaphoreTestProcess::executable();
        std::string command =
            std::string("\"") + executable + (id == 60 ? "\" --exchange-peer " : "\" --peer ") + logicalName +
            " " + SemaphoreTestProcess::peerIdentity();
        std::vector<char> mutableCommand(command.begin(), command.end());
        mutableCommand.push_back(0);
        STARTUPINFOA startup = {};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process = {};
        check(::CreateProcessA(nullptr, &mutableCommand[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                  &startup, &process) != FALSE,
            "spawn independent process");
        const bool exchanged = ExchangeRequests(request, response, id == 60, 5000);
        const DWORD waited = ::WaitForSingleObject(process.hProcess, 5000);
        DWORD code = 1;
        if (waited != WAIT_OBJECT_0)
        {
            const bool stopped = ::TerminateProcess(process.hProcess, 90) != FALSE;
            if (::WaitForSingleObject(process.hProcess, 5000) != WAIT_OBJECT_0 || !stopped)
            {
                std::fprintf(stderr, "FAIL IPC peer termination or reap\n");
            }
        }
        const bool statusRead = ::GetExitCodeProcess(process.hProcess, &code) != FALSE;
        const bool threadClosed = ::CloseHandle(process.hThread) != FALSE;
        const bool processClosed = ::CloseHandle(process.hProcess) != FALSE;
        check(exchanged && waited == WAIT_OBJECT_0 && statusRead && code == 0 &&
                threadClosed && processClosed, "true IPC handshake, child exit and resource cleanup");
#else
        // 子程序从全新地址空间打开对象，不能在fork后调用继承的库实例
        const std::string executable = SemaphoreTestProcess::executable();
        char* arguments[] = {const_cast<char*>(executable.c_str()),
            const_cast<char*>(id == 60 ? "--exchange-peer" : "--peer"), const_cast<char*>(logicalName.c_str()),
            nullptr};
        pid_t child = -1;
        check(::posix_spawn(&child, executable.c_str(), nullptr, nullptr, arguments, environ) == 0,
            "spawn independent peer");
        const bool exchanged = ExchangeRequests(request, response, id == 60, 5000);
        int32_t status = 0;
        pid_t joined = 0;
        const double deadline = now() + 5000;
        while (joined == 0 && now() < deadline)
        {
            joined = ::waitpid(child, &status, WNOHANG);
            if (joined < 0)
            {
                // ECHILD 表示已经失去归属，不得再使用可能已复用的进程号。
                const int32_t error = errno;
                check(error != ECHILD, "IPC peer ownership lost");
                if (error != EINTR)
                {
                    break;
                }
                joined = 0;
            }
            if (joined == 0)
            {
                pause(1);
            }
        }
        if (joined != child)
        {
            check(::kill(child, SIGKILL) == 0 || errno == ESRCH, "terminate timed out IPC peer");
            SemaphoreTestProcess::reapChild(child);
        }
        check(exchanged && joined == child && WIFEXITED(status) && WEXITSTATUS(status) == 0,
            "true IPC handshake");
#endif
        check(ProcessEmpty(request) && ProcessEmpty(response), "no surplus permits after peer closed both endpoints");
        const SemaphoreResult closedRequest = request.closeProcessResult();
        const SemaphoreResult closedResponse = response.closeProcessResult();
        check(closedRequest.status == SEMAPHORE_OK && closedResponse.status == SEMAPHORE_OK,
            "IPC owner closes both names and releases references");
#endif
    }
    else if (id == 42)
    {
        Semaphore sem;
        std::atomic<bool> stopping(false);
        std::atomic<int32_t> exited(0);
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        const uint32_t before = SemaphoreTestCountAdmissions();
#endif
        SemaphoreTestThreads threads;
        int32_t started = 0;
        int32_t sentCount = 0;
        bool registered = false;
        try
        {
            for (; started < 8; ++started)
            {
                threads.start(
                    /** 执行无限等待退出唤醒的线程步骤，捕获状态必须活到线程回收
                    */
                    [&]()
                    {
                        check(sem.wait(), "infinite exit wait consumed a permit");
                        check(stopping.load(), "exit predicate");
                        ++exited;
                    });
            }
            // 让持续等待者先取得计数登记记录，再测试退出，避免预存许可蒙混过关。
            const double limit = now() + 5000;
            do
            {
                const SemaphorePoolStats stats = sem.countPoolStatistics();
                registered = stats.capacity == stats.freeCapacity + stats.retiredCapacity + 8;
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
                registered = registered && SemaphoreTestCountAdmissions() - before == 8;
#endif
                if (!registered)
                {
                    pause(1);
                }
            } while (!registered && now() < limit);
            stopping.store(true);
            for (; sentCount < started; ++sentCount)
            {
                check(sem.signal(), "publish sem.signal()");
            }
        }
        catch (...)
        {
            // 创建、观察或退出发布中途失败也要先放行已启动的等待者，保留原始异常。
            stopping.store(true);
            for (; sentCount < started; ++sentCount)
            {
                const SemaphoreResult sent = sem.trySignal(true, true);
                if (!sent.committed)
                {
                    std::fprintf(stderr, "FAIL exit cleanup status=%d native=%d\n", int(sent.status), sent.nativeError);
                }
            }
            throw;
        }
        threads.join();
        check(registered && exited.load() == 8 && SemaphoreTests::countEmpty(sem), "all infinite count waiters consume exactly one exit permit");
        for (int32_t mode = 0; mode < 2; ++mode)
        {
            s_eventRegistrations.store(0);
            std::atomic<bool> cancel(false);
            std::atomic<bool> finished(false);
            SemaphoreTestThreads waiter;
            /** 发布失败或观测抛异常时放行迟到者。空广播不能证明已越过取消检查的线程结束。
            */
            auto cancelEvent = [&]()
            {
                cancel.store(true);
                while (!finished.load() && !sem.tryEvent(true).committed)
                {
                    // 这里避开可能已经失败的测试时钟和标准库休眠。
#ifdef _WIN32
                    ::Sleep(1);
#else
                    ::usleep(1000);
#endif
                }
            };
            /** 迟启动时先检查取消标志，退出或异常都通知收尾方停止补发
            */
            waiter.start([&]()
            {
                try
                {
                    if (!cancel.load())
                    {
                        bool delivered = false;
                        if (mode == 0)
                        {
                            delivered = sem.eventWait();
                        }
                        else
                        {
                            const SemaphoreResult received = sem.eventWaitResult();
                            delivered = received.status == SEMAPHORE_OK && received.committed;
                        }
                        check(delivered, "infinite event delivery");
                    }
                }
                catch (...)
                {
                    finished.store(true);
                    throw;
                }
                finished.store(true);
            });
            SemaphoreResult sent;
            try
            {
                const double deadline = now() + 5000;
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
                while (s_eventRegistrations.load() == 0 && now() < deadline)
                {
                    pause(1);
                }
                const bool ready = s_eventRegistrations.load() == 1;
                sent = ready ? sem.tryEvent(false, true) : SemaphoreResult(SEMAPHORE_TIMEOUT);
#else
                do
                {
                    pause(1);
                    sent = sem.tryEvent(false, true);
                } while (!sent.committed && sent.status == SEMAPHORE_OK && now() < deadline);
#endif
            }
            catch (...)
            {
                cancelEvent();
                throw;
            }
            if (!sent.committed)
            {
                cancelEvent();
            }
            waiter.join();
            check(sent.status == SEMAPHORE_OK && sent.committed && SemaphoreTests::countEmpty(sem), "event exit delivery");
        }
    }
    else if (id == 43)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        const int32_t liveBefore = s_liveAllocations.load();
        for (int32_t cycle = 0; cycle < 100; ++cycle)
        {
            Semaphore sem;
            SemaphorePoolConfig config;
            config.initialCapacity = 8;
            check(sem.configureEventPool(config).status == SEMAPHORE_OK, "repeated pool construction");
            check(sem.configureEventPool(config).status == SEMAPHORE_OK, "repeated pool replacement");
        }
        check(s_liveAllocations.load() == liveBefore, "all event pool allocations return to baseline");

        std::printf("METRIC heap_live_before=%d after=%d pool_cycles=100\n", liveBefore, s_liveAllocations.load());
#else
        std::printf("SCOPE live heap balance NOT_RUN: requires instrumentation\n");
#endif
#ifdef _WIN32
        DWORD before = 0, after = 0;
        check(::GetProcessHandleCount(::GetCurrentProcess(), &before) != FALSE, "read initial handles");
        for (int32_t i = 0; i < 1000; ++i)
        {
            Semaphore sem;
            check(sem.signal(), "publish sem.signal()");
            check(sem.wait(0), "resource cycle");
        }
        check(::GetProcessHandleCount(::GetCurrentProcess(), &after) != FALSE, "read final handles");
        check(after == before, "handle count returns to baseline");
        FILETIME create, exit, kernel0, user0, kernel1, user1;
        check(::GetProcessTimes(::GetCurrentProcess(), &create, &exit, &kernel0, &user0) != FALSE, "read initial CPU");
        Semaphore sem;
        const double started = now();
        const SemaphoreResult idle = sem.waitResult(1200);
        check(idle.status == SEMAPHORE_TIMEOUT && !idle.committed, "idle blocks");
        const double elapsed = now() - started;
        check(::GetProcessTimes(::GetCurrentProcess(), &create, &exit, &kernel1, &user1) != FALSE, "read final CPU");
        check(elapsed >= 1100 && elapsed < 4000, "idle wait keeps its finite budget");
        const uint64_t k0 = (uint64_t(kernel0.dwHighDateTime) << 32) | kernel0.dwLowDateTime;
        const uint64_t k1 = (uint64_t(kernel1.dwHighDateTime) << 32) | kernel1.dwLowDateTime;
        const uint64_t u0 = (uint64_t(user0.dwHighDateTime) << 32) | user0.dwLowDateTime;
        const uint64_t u1 = (uint64_t(user1.dwHighDateTime) << 32) | user1.dwLowDateTime;
        const double cpu = double(k1 - k0 + u1 - u0) / 10000;
        std::printf("METRIC idle_wall_ms=%.3f cpu_ms=%.3f handles_before=%lu after=%lu\n", elapsed, cpu, before, after);
        check(cpu < elapsed * 0.20, "no busy waiting");
#else
        Semaphore sem;
        struct rusage before = {}, after = {};
        check(::getrusage(RUSAGE_SELF, &before) == 0, "initial process CPU");
        const double started = now();
        const SemaphoreResult idle = sem.waitResult(1200);
        const double elapsed = now() - started;
        check(::getrusage(RUSAGE_SELF, &after) == 0, "final process CPU");
        std::printf("SCOPE process handle count NOT_RUN: Windows only\n");
        const double cpu = 1000.0 * (after.ru_utime.tv_sec - before.ru_utime.tv_sec +
            after.ru_stime.tv_sec - before.ru_stime.tv_sec) + 0.001 * (after.ru_utime.tv_usec -
            before.ru_utime.tv_usec + after.ru_stime.tv_usec - before.ru_stime.tv_usec);
        std::printf("METRIC idle_wall_ms=%.3f cpu_ms=%.3f\n", elapsed, cpu);
        check(idle.status == SEMAPHORE_TIMEOUT && !idle.committed && elapsed >= 1100 && elapsed < 4000 &&
            cpu >= 0 && cpu < elapsed * 0.20, "bounded blocking wait without busy spinning");
#endif
        check(Semaphore::cleanupFailures() == 0, "cleanup diagnostics");
    }
    else
    {
        throw std::runtime_error("Missing native test dispatch");
    }
    return true;
}

bool SemaphoreTests::resourceCases(int32_t id)
{
    if (id == 44)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        const int32_t points[] = {103, 1, 3, 5};
        for (int32_t index = 0; index < 4; ++index)
        {
            Semaphore sem;
            SemaphorePoolConfig single;
            single.initialCapacity = 1;
            single.maxCapacity = 1;
            check(sem.configureEventPool(single).status == SEMAPHORE_OK, "single reuse slot");
            SemaphoreTestGate gate(points[index]);
            SemaphoreResult received;
            SemaphoreTestThreads threads;
            threads.start(
                /** 执行事件记录复用的线程步骤，捕获状态必须活到线程回收
                */
                [&]()
                {
                    received = sem.eventWaitResult(100);
                });
            const bool arrived = gate.reached();
            const bool broadcast = sem.eventAll();
            gate.release();
            threads.join();
            const bool delivered = points[index] != 103;
            check(arrived && broadcast && received.committed == delivered &&
                received.status == (delivered ? SEMAPHORE_OK : SEMAPHORE_TIMEOUT), "event registration/sleep/timeout boundary");
            size_t released = 0;
            check(sem.maintainEventPool(released).status == SEMAPHORE_OK &&
                    sem.eventPoolStatistics().freeCapacity == 1, "first slot returned");
            const uint32_t before = s_eventRegistrations.load();
            check(EventTimeout(sem, 100) && s_eventRegistrations.load() == before + 1 &&
                    sem.maintainEventPool(released).status == SEMAPHORE_OK,
                "same slot registered again with no old event");
            const SemaphorePoolStats stats = sem.eventPoolStatistics();
            check(stats.capacity == 1 && stats.freeCapacity == 1 && stats.retiredCapacity == 0 &&
                    stats.reservedCapacity == 0 && stats.successfulGrowCount == 0,
                "second registration returned the only slot");
        }
#else
        return false;
#endif
    }
    else if (id == 45)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        const int32_t before = s_liveAllocations.load();
        {
            const int32_t before = s_allocationCalls.load();
            ExerciseHeapConstruction();
            const int32_t allocationSites = s_allocationCalls.load() - before;
            check(allocationSites >= 1, "real object allocation sites observed");
            for (int32_t failure = 1; failure <= allocationSites; ++failure)
            {
                s_allocationCountdown.store(failure);
                bool failed = false;
                try
                {
                    ExerciseHeapConstruction();
                }
                catch (const std::bad_alloc&)
                {
                    failed = true;
                }
                s_allocationCountdown.store(0);
                check(failed, "real allocation failure propagated");
                Semaphore retry;
                check(retry.signal(), "publish retry.signal()");
                check(retry.wait(0), "construction retry after failure");
            }
            Semaphore prepared;
            const int32_t beforeEvent = s_allocationCalls.load();
            check(prepared.eventWaitResult(1).status == SEMAPHORE_TIMEOUT, "initial event allocation probe");
            const int32_t eventSites = s_allocationCalls.load() - beforeEvent;
            check(eventSites >= 17, "real lazy pool allocations observed");
            for (int32_t failure = 1; failure <= eventSites; ++failure)
            {
                Semaphore fresh;
                s_allocationCountdown.store(failure);
                const SemaphoreResult result = fresh.eventWaitResult(1);
                s_allocationCountdown.store(0);
                check(result.status == SEMAPHORE_NO_MEMORY && fresh.eventPoolStatistics().capacity == 0,
                    "failed lazy pool leaves no partial publication");
                check(fresh.eventWaitResult(1).status == SEMAPHORE_TIMEOUT, "lazy pool retry after allocation failure");
            }
            Semaphore sem;
            const int32_t quiet = s_allocationCalls.load();
            check(sem.signal(), "publish sem.signal()");
            check(sem.event(), "publish sem.event()");
            check(sem.eventAll(), "publish sem.eventAll()");
            check(s_allocationCalls.load() == quiet, "signal/event paths allocate nothing");
            std::printf(
                "METRIC constructor_allocation_sites=%d first_event_allocation_sites=%d\n", allocationSites, eventSites);
        }
        check(s_liveAllocations.load() == before, "failed allocations and retry release all owned storage");
#else
        return false;
#endif
    }
    else if (id == 46)
    {
#if defined(_WIN32) && !defined(PROCESS_WORK_PORTABLE_NOTIFY) && !defined(SEMAPHORE_TEST_POSIX_NAME)
        const std::string logicalName = name(id);
        // 先构造带字符串成员的对象，避免调试运行库分配失败时遗留原生句柄。
        Semaphore sem;
        HANDLE incompatible = ::CreateEventA(nullptr, TRUE, FALSE, logicalName.c_str());
        check(incompatible != nullptr, "create incompatible named object");
        const SemaphoreResult wrong = sem.createProcessResult(logicalName);
        const SemaphoreResult wrongOpen = sem.openProcessResult(logicalName);
        const bool closed = ::CloseHandle(incompatible) != FALSE;
        check(closed && wrong.status == SEMAPHORE_SYSTEM_ERROR && wrongOpen.status == SEMAPHORE_SYSTEM_ERROR,
            "wrong object type is observable");
        check(sem.createProcessResult(logicalName).status == SEMAPHORE_OK, "retry after wrong object removed");
#else
        return false;
#endif
    }
    else if (id == 50 || id == 70)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        SemaphorePoolConfig config;
        config.initialCapacity = 0;
        config.maxCapacity = 2;
        SemaphoreTestEventPool pool(config);
        SemaphoreTests::checkPool(pool, config.initialCapacity);
        SemaphoreEventRecord* first = nullptr;
        SemaphoreEventRecord* other = nullptr;
        SemaphoreTestGate gate(id == 50 ? 104 : 105);
        SemaphoreTestThreads threads;
        threads.start(
            /** 执行并发扩容预算的线程步骤，捕获状态必须活到线程回收
            */
            [&]()
            {
                check(pool.begin(first).status == SEMAPHORE_OK, "reserved batch publishes");
            });
        const bool arrived = gate.reached();
        const SemaphorePoolStats snapshot = pool.statistics();
        const SemaphoreResult competing = pool.begin(other);
        gate.release();
        threads.join();
        // 50 在申请前暂停，70 已增加空闲记账但尚未接链。两者都不能借到未发布记录。
        check(arrived && snapshot.reservedCapacity == 2 && snapshot.capacity == 0 &&
                snapshot.freeCapacity == (id == 50 ? 0u : 2u) && snapshot.retiredCapacity == 0 &&
                competing.status == SEMAPHORE_RETRY && !competing.committed && other == nullptr,
            "pending allocation remains inside shared maximum");
        const SemaphorePoolStats active = pool.statistics();
        check(active.capacity == 2 && active.freeCapacity == 1 && active.retiredCapacity == 0 &&
                active.reservedCapacity == 0 && active.successfulGrowCount == 1, "no concurrent oversubscription");
        check(!pool.finish(first), "cancel sole registration");
        const SemaphorePoolStats idle = pool.statistics();
        check(idle.capacity == 2 && idle.freeCapacity == 2 && idle.retiredCapacity == 0 &&
                idle.reservedCapacity == 0, "return published batch");
#else
        return false;
#endif
    }
    else if (id == 51)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        Semaphore sem;
        SemaphoreTestGate gate(7);
        SemaphoreResult first;
        SemaphoreTestThreads threads;
        threads.start(
            /** 执行暂停等待者不私占许可的线程步骤，捕获状态必须活到线程回收
            */
            [&]()
            {
                first = sem.waitResult(150);
            });
        const bool arrived = gate.reached();
        check(sem.signal(), "publish sem.signal()");
        const bool other = sem.wait(100);
        gate.release();
        threads.join();
        check(arrived && other && first.status == SEMAPHORE_TIMEOUT && !first.committed && SemaphoreTests::countEmpty(sem), "paused waiter cannot reserve a count permit");
#else
        return false;
#endif
    }
    else if (id == 53)
    {
#if defined(SEMAPHORE_TEST_INSTRUMENTATION) && defined(SEMAPHORE_SHARED_COUNTER) && !defined(_WIN32)
        // 进程入口已补设路径。用同一目录的两种合法写法区分路径封存和非法目录。
        const char* directory = std::getenv("SEMAPHORE_TEST_DIRECTORY");
        check(directory != nullptr, "configured directory for allocation failure");
        const std::string alias = std::string(directory) + "/.";
        const std::string logicalName = name(id);
        Semaphore attempt;
        check(attempt.openProcessResult("bad/name").status == SEMAPHORE_INVALID &&
            Semaphore::setProcessDirectory(alias) && Semaphore::setProcessDirectory(directory),
            "invalid name must not seal the directory");
        s_allocationCountdown.store(1);
        const SemaphoreResult denied = attempt.openProcessResult(logicalName);
        const int32_t pending = s_allocationCountdown.exchange(0);
        check(pending == 0 && denied.status == SEMAPHORE_NO_MEMORY && !denied.committed &&
            attempt.processWaitResult(0).status == SEMAPHORE_NOT_OPEN &&
            !Semaphore::setProcessDirectory(alias) && Semaphore::setProcessDirectory(directory),
            "candidate allocation failure seals the configured path without connecting");
        check(attempt.createProcessResult(logicalName).status == SEMAPHORE_OK &&
            attempt.closeProcessResult().status == SEMAPHORE_OK && processMissing(attempt, logicalName),
            "retry on original path after allocation failure");
#endif
        // 原接口接受这些字节名称，验证未擅自改为仅允许ASCII
#ifdef SEMAPHORE_SHARED_COUNTER
        for (size_t length = 29; length <= 30; ++length)
        {
            Semaphore source, destination;
            const std::string prefix = name(id);
            const std::string boundary = prefix + std::string(length - prefix.size(), 'n');
            check(source.createProcessResult(boundary, 1).status == SEMAPHORE_OK &&
                destination.openProcessResult(boundary).status == SEMAPHORE_OK && source.processSignal() &&
                destination.processWait(0) && ProcessEmpty(source), "valid mobile name length boundary");
        }
#endif
        const std::string compatible = name(id) + " space\xc3\xa9";
        Semaphore owner;
        Semaphore peer;
        check(owner.createProcessResult(compatible).status == SEMAPHORE_OK, "preserve space/non-ASCII byte names");
        check(peer.openProcessResult(compatible).status == SEMAPHORE_OK, "open compatible name");
        check(owner.processSignalResult().committed && peer.processWait(0), "compatible name communicates");
#if defined(_WIN32) && !defined(SEMAPHORE_SHARED_COUNTER) && !defined(SEMAPHORE_TEST_POSIX_NAME)
        Semaphore local;
        Semaphore localPeer;
        const std::string nativeName = "Local\\" + name(id) + std::string(40, 'x');
        check(local.createProcessResult(nativeName).status == SEMAPHORE_OK,
            "preserve native namespace and native length");
        check(localPeer.openProcessResult(nativeName).status == SEMAPHORE_OK, "open native namespace");
        check(local.processSignalResult().committed && localPeer.processWait(0), "native namespace communicates");
#endif
    }
    else if (id == 54)
    {
#if defined(SEMAPHORE_TEST_INSTRUMENTATION) && defined(_WIN32) && defined(SEMAPHORE_SHARED_COUNTER)
        Semaphore owner;
        Semaphore probe;
        const std::string original = name(id);
        check(owner.createProcessResult(original).status == SEMAPHORE_OK, "partial close fixture");
        s_faultCountdown.store(1);
        s_faultPoint.store(10);
        const SemaphoreResult closed = owner.closeProcessResult();
        s_faultPoint.store(0);
        check(closed.status == SEMAPHORE_SYSTEM_ERROR && closed.nativeError == 123,
            "mapping handle close failure visible");
        check(owner.createProcessResult(original + "new").status == SEMAPHORE_INVALID &&
                owner.openProcessResult(original).status == SEMAPHORE_INVALID,
            "pending resource ownership cannot be overwritten");
        check(probe.openProcessResult(original).status == SEMAPHORE_OK, "pending handle is still owned");
        check(probe.closeProcessResult().status == SEMAPHORE_OK && owner.closeProcessResult().status == SEMAPHORE_OK,
            "close retry releases all references");
        check(processMissing(probe, original), "no leaked named mapping after retry");
        check(owner.createProcessResult(original + "new").status == SEMAPHORE_OK, "recreate only after cleanup");
#else
        return false;
#endif
    }
    else if (id == 56)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        // 整个测量区间复用同一条工作线程，避开运行库在线程启动、退出时建立或保留的调度器上下文。
        // 前两道门由用例直接操作，最后构造的门接收批次开始分配钩子，所有门都活到线程回收。
        SemaphoreTestGate ready(0);
        SemaphoreTestGate done(0);
        SemaphoreTestGate allocationGate(104);
        std::unique_ptr<Semaphore> instance;
        std::atomic<Semaphore*> publishedInstance(nullptr);
        SemaphoreResult first(SEMAPHORE_INVALID);
        double firstElapsed = 0;
        SemaphoreTestThreads workers;
        /** 启动完成后等待对象发布。结束访问后停在同样的门内，直到主线程检查完分配余额。
        */
        workers.start([&]()
        {
            ready.hit(0);
            Semaphore* sem = publishedInstance.load();
            if (sem != nullptr)
            {
                const double started = now();
                first = sem->eventWaitResult(200);
                firstElapsed = now() - started;
                done.hit(0);
            }
        });
        check(ready.reached(), "first-use worker started");
        const int32_t live = s_liveAllocations.load();
        instance.reset(new (std::nothrow) Semaphore);
        check(instance && instance->initializationResult().status == SEMAPHORE_OK &&
            instance->eventPoolStatistics().capacity == 0, "count-only instance has no event pool");
        const int32_t quiet = s_allocationCalls.load();
        check(instance->signal() && instance->wait(0), "count-only fast permit");
        check(instance->event() && instance->eventAll(), "early events succeed");
        check(s_allocationCalls.load() == quiet && instance->eventPoolStatistics().retainedBytes == 0,
            "count and early event notifications allocate no pool");

        const uint32_t published = s_poolPublications.load();
        const uint32_t beforeBatches = s_poolBatches.load();
        publishedInstance.store(instance.get());
        ready.release();
        const bool paused = allocationGate.reached();
        const double secondStart = now();
        const SemaphoreResult second = instance->eventWaitResult(10);
        const double secondElapsed = now() - secondStart;
        const SemaphorePoolStats whilePaused = instance->eventPoolStatistics();
        const uint32_t early = s_poolPublications.load() - published;
        const uint32_t candidates = s_poolBatches.load() - beforeBatches;
        allocationGate.release();
        // 收到完成信号后工作线程再也不访问实例。若未收到，异常退出时先析构线程所有者再销毁实例。
        check(done.reached(), "first initializer finished accessing the instance");
        const SemaphorePoolStats stats = instance->eventPoolStatistics();
        publishedInstance.store(nullptr);
        instance.reset();
        const int32_t after = s_liveAllocations.load();
        done.release();
        workers.join();
        std::printf("METRIC before_candidates=%d after_candidates=%d\n", live, after);
        std::printf("METRIC first_ms=%.3f second_ms=%.3f\n", firstElapsed, secondElapsed);
        check(firstElapsed >= 199 && secondElapsed >= 9 && firstElapsed < 5000 && secondElapsed < 5000,
            "both competing first-use event waits honor their individual deadlines");
        check(paused && second.status == SEMAPHORE_TIMEOUT && !second.committed &&
                first.status == SEMAPHORE_TIMEOUT && !first.committed,
            "paused first initializer cannot block another event waiter or retain an early event");
        check(early == 1 && candidates == 2 && whilePaused.capacity == 16 && whilePaused.freeCapacity == 16 &&
                whilePaused.reservedCapacity == 0 && s_poolPublications.load() - published == 1 &&
                stats.capacity == 16 && stats.freeCapacity == 16 && stats.reservedCapacity == 0,
            "second initializer publishes once while the first candidate is still paused");
        check(after == live, "both candidate pools and instance released");
        // 已发布的池不应被落败候选的分配失败遮蔽。分别让两个池的首次登记重叠。
        for (int32_t mode = 0; mode < 2; ++mode)
        {
            const bool count = mode != 0;
            SemaphoreConfig config;
            SemaphoreWaitPolicy policy;
            policy.m_promotionMilliseconds = 0;
            check(config.setWaitPolicy(policy).status == SEMAPHORE_OK, "disable promotion delay");
            Semaphore shared(config);
            const uint32_t prior = s_poolPublications.load();
            std::atomic<uint32_t>& admissions = count ? s_countAdmissions : s_eventRegistrations;
            const uint32_t enrolled = admissions.load();
            SemaphoreResult racing;
            SemaphoreTestGate pending(104);
            SemaphoreTestThreads race;
            /** 本线程的候选在分配第一条记录前暂停，恢复后只允许复用胜出者的池
            */
            race.start([&]()
            {
                racing = count ? shared.waitResult(2000) : shared.eventWaitResult(2000);
            });
            const bool waiting = pending.reached();
            const SemaphoreResult winner = count ? shared.waitResult(25) : shared.eventWaitResult(25);
            s_faultCountdown.store(1);
            s_faultPoint.store(4);
            pending.release();
            const double limit = now() + 1000;
            while (admissions.load() - enrolled < 2 && now() < limit)
            {
                pause(1);
            }
            const bool reused = admissions.load() - enrolled == 2 && s_faultCountdown.load() == 0;
            s_faultPoint.store(0);
            const SemaphoreResult sent = count ? shared.trySignal() : shared.tryEvent();
            race.join();
            size_t released = 0;
            const SemaphoreResult maintained = count ? shared.maintainCountPool(released) : shared.maintainEventPool(released);
            const SemaphorePoolStats idle = count ? shared.countPoolStatistics() : shared.eventPoolStatistics();
            check(waiting && winner.status == SEMAPHORE_TIMEOUT && !winner.committed && reused &&
                    sent.status == SEMAPHORE_OK && sent.committed && racing.status == SEMAPHORE_OK && racing.committed &&
                    s_poolPublications.load() - prior == 1 && maintained.status == SEMAPHORE_OK && released == 0 &&
                    idle.capacity == 16 && idle.freeCapacity == 16 &&
                    idle.reservedCapacity == 0 && idle.retiredCapacity == 0 && (count ? countEmpty(shared) : EventTimeout(shared, 10)),
                "allocation failure after a competing publication must reuse the installed pool");
        }
#else
        return false;
#endif
    }
    else
    {
        throw std::runtime_error("Missing native test dispatch");
    }
    return true;
}

bool SemaphoreTests::processExchangeCases(int32_t id)
{
    if (id == 59)
    {
        Semaphore request, reply, unopened;
        const std::string logicalName = name(id);
        check(processMissing(request, logicalName) && processMissing(reply, logicalName + "r"),
            "refuse pre-existing exchange names");
#if !defined(_WIN32) || defined(SEMAPHORE_TEST_POSIX_NAME)
        check(std::printf("IPC_CANDIDATES id=%d request=%s response=%sr\n", id, logicalName.c_str(),
            logicalName.c_str()) > 0 && std::fflush(stdout) == 0, "record exchange cleanup candidates");
#endif
        check(request.createProcessResult(logicalName, 1).status == SEMAPHORE_OK &&
                reply.createProcessResult(logicalName + "r", 1).status == SEMAPHORE_OK,
            "exchange named resources");
#if !defined(_WIN32) || defined(SEMAPHORE_TEST_POSIX_NAME)
        check(request.unlinkProcessName() && reply.unlinkProcessName(), "unlink before any unbounded exchange");
#endif
        SemaphoreSignalWaitResult result = request.processSignalAndWaitResult(unopened, 0);
        check(result.status == SEMAPHORE_NOT_OPEN && result.signalState == SEMAPHORE_COMMIT_NONE &&
                result.waitState == SEMAPHORE_COMMIT_NONE && ProcessEmpty(request),
            "missing wait target rejects before publication");
        check(reply.tryProcessSignal() == 0, "seed reply before missing sender");
        result = unopened.processSignalAndWaitResult(reply, 0);
        check(result.status == SEMAPHORE_NOT_OPEN && result.signalState == SEMAPHORE_COMMIT_NONE &&
            result.waitState == SEMAPHORE_COMMIT_NONE && reply.processWait(0) && ProcessEmpty(reply),
            "missing sender cannot consume ready reply");
        Semaphore missing;
        result = unopened.processSignalAndWaitResult(missing, 0);
        check(result.status == SEMAPHORE_NOT_OPEN && result.signalState == SEMAPHORE_COMMIT_NONE &&
            result.waitState == SEMAPHORE_COMMIT_NONE, "two missing endpoints cannot commit");
        result = request.processSignalAndWaitResult(reply, -2);
        check(result.status == SEMAPHORE_INVALID && result.signalState == SEMAPHORE_COMMIT_NONE &&
                result.waitState == SEMAPHORE_COMMIT_NONE && ProcessEmpty(request) && ProcessEmpty(reply),
            "invalid exchange timeout has no side effect");
        const double start = now();
        result = request.processSignalAndWaitResult(reply, 25);
        const double elapsed = now() - start;
        check(result.status == SEMAPHORE_TIMEOUT && result.signalState == SEMAPHORE_COMMIT_DONE &&
                result.waitState == SEMAPHORE_COMMIT_NONE && elapsed >= 15 && elapsed < 300,
            "exchange timeout retains published request and one total budget");
        check(request.processWait(0) && ProcessEmpty(request), "timeout publishes exactly once");
#if defined(SEMAPHORE_TEST_INSTRUMENTATION) && (!defined(_WIN32) || defined(SEMAPHORE_SHARED_COUNTER) || defined(SEMAPHORE_TEST_POSIX_NAME))
        {
            // 在分步实现的发送阶段消耗完整预算。已提交的请求保留，接收阶段不得重新开始睡眠。
            SemaphoreTestGate gate(10);
            SemaphoreTestThreads workers;
            s_observedSlice.store(0);
            /** 借用请求、应答和结果，主线程在回收后检查提交状态
            */
            workers.start([&]()
            {
                result = request.processSignalAndWaitResult(reply, 25);
            });
            const bool arrived = gate.reached();
            pause(50);
            gate.release();
            workers.join();
            check(arrived && result.status == SEMAPHORE_TIMEOUT && result.signalState == SEMAPHORE_COMMIT_DONE &&
                result.waitState == SEMAPHORE_COMMIT_NONE && s_observedSlice.exchange(UINT32_MAX) == 0 &&
                request.processWait(0) && ProcessEmpty(request) && ProcessEmpty(reply),
                "named send and wait share one deadline");
        }
#endif
        check(reply.tryProcessSignal() == 0, "prepare exchange reply");
        result = request.processSignalAndWaitResult(reply, 0);
        check(result.status == SEMAPHORE_OK && result.signalState == SEMAPHORE_COMMIT_DONE &&
                result.waitState == SEMAPHORE_COMMIT_DONE && request.processWait(0) && ProcessEmpty(reply),
            "exchange zero probe consumes prepared reply exactly once");
#if (defined(_WIN32) && !defined(SEMAPHORE_TEST_POSIX_NAME)) || defined(SEMAPHORE_SHARED_COUNTER)
        check(request.tryProcessSignal() == 0 && reply.tryProcessSignal() == 0, "fill named limits");
        result = request.processSignalAndWaitResult(reply, 0);
        check(result.status == SEMAPHORE_OVERFLOW && result.signalState == SEMAPHORE_COMMIT_NONE &&
                result.waitState == SEMAPHORE_COMMIT_NONE && request.processWait(0) && reply.processWait(0),
            "overflow neither publishes nor consumes reply");
#elif defined(SEMAPHORE_TEST_INSTRUMENTATION)
        check(reply.tryProcessSignal() == 0, "prepare POSIX overflow reply");
        s_faultCountdown.store(1);
        s_faultPoint.store(40);
        result = request.processSignalAndWaitResult(reply, 0);
        s_faultPoint.store(0);
        check(s_faultCountdown.load() == 0 && result.status == SEMAPHORE_OVERFLOW &&
                result.signalState == SEMAPHORE_COMMIT_NONE && result.waitState == SEMAPHORE_COMMIT_NONE &&
                ProcessEmpty(request) && reply.processWait(0) && ProcessEmpty(reply),
            "POSIX overflow rejects exchange without consuming reply");
#endif
        result = request.processSignalAndWaitResult(request, 0);
        check(result.status == SEMAPHORE_OK && result.signalState == SEMAPHORE_COMMIT_DONE &&
                result.waitState == SEMAPHORE_COMMIT_DONE && ProcessEmpty(request),
            "same-object exchange is exact");
        SemaphoreTestThreads threads;
        threads.start(
            /** 执行IPC组合接口边界的线程步骤，捕获状态必须活到线程回收
            */
            [&]()
            {
                const bool received = request.processWait(5000);
                // 即使请求超时也先释放无限等待端。回执不覆盖失败，join 仍须报告原始错误。
                const bool replied = reply.processSignal();
                check(received, "infinite exchange request");
                check(replied, "infinite exchange reply");
            });
        result = request.processSignalAndWaitResult(reply, -1);
        threads.join();
        check(result.status == SEMAPHORE_OK && result.signalState == SEMAPHORE_COMMIT_DONE &&
                result.waitState == SEMAPHORE_COMMIT_DONE && ProcessEmpty(request) && ProcessEmpty(reply),
            "infinite named exchange completes without surplus");
    }
    else if (id == 61)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        Semaphore request, reply;
        check(request.createProcessResult(name(id), 2).status == SEMAPHORE_OK &&
                reply.createProcessResult(name(id) + "r", 2).status == SEMAPHORE_OK,
            "exchange fault resources");
#if !defined(_WIN32) || defined(SEMAPHORE_SHARED_COUNTER) || defined(SEMAPHORE_TEST_POSIX_NAME)
        for (int32_t point = 11; point <= 12; ++point)
        {
            s_faultCountdown.store(1);
            s_faultPoint.store(point);
            const SemaphoreSignalWaitResult result = request.processSignalAndWaitResult(reply, 0);
            s_faultPoint.store(0);
            check(result.status == SEMAPHORE_SYSTEM_ERROR && result.nativeError == 123 &&
                    result.signalState == (point == 11 ? SEMAPHORE_COMMIT_NONE : SEMAPHORE_COMMIT_DONE) &&
                    result.waitState == SEMAPHORE_COMMIT_NONE,
                "known exchange phase failure");
            check((point != 12 || request.processWait(0)) && ProcessEmpty(request) && ProcessEmpty(reply),
                "fault side effects agree with result");
        }
#else
        check(reply.tryProcessSignal() == 0, "ambiguous phase prepared reply");
        s_faultCountdown.store(1);
        s_faultPoint.store(13);
        const SemaphoreSignalWaitResult result = request.processSignalAndWaitResult(reply, 0);
        s_faultPoint.store(0);
        check(result.status == SEMAPHORE_SYSTEM_ERROR && result.nativeError == 123 &&
                result.signalState == SEMAPHORE_COMMIT_UNKNOWN && result.waitState == SEMAPHORE_COMMIT_UNKNOWN,
            "ambiguous native failure cannot authorize a resend or double consume");
        check(request.processWait(0) && ProcessEmpty(request) && ProcessEmpty(reply),
            "ambiguous failure preserves actual native side effects");
#endif
#else
        return false;
#endif
    }
    else
    {
        throw std::runtime_error("Missing native test dispatch");
    }
    return true;
}

bool SemaphoreTests::localExchangeCases(int32_t id)
{
    if (id == 62)
    {
        {
            SemaphoreConfig config;
            config.configureCountPool().initialCapacity = 0;
            config.configureCountPool().maxCapacity = 0;
            SemaphoreWaitPolicy policy;
            policy.m_promotionMilliseconds = 5000;
            check(config.setWaitPolicy(policy).status == SEMAPHORE_OK, "configure exchange without records");
            Semaphore source, target(config);
            check(source.prepareSignalAndWait().status == SEMAPHORE_OK &&
                    target.prepareSignalAndWait().status == SEMAPHORE_OK, "prepare without count capacity");
            const SemaphoreResult ordinary = target.waitResult(20);
            check(ordinary.status == SEMAPHORE_TIMEOUT && !ordinary.committed, "ordinary wait below promotion");
            const SemaphoreSignalWaitResult probe = source.signalAndWaitResult(target, 0);
            check(probe.status == SEMAPHORE_TIMEOUT && probe.signalState == SEMAPHORE_COMMIT_DONE &&
                    probe.waitState == SEMAPHORE_COMMIT_NONE && source.wait(0) && countEmpty(source),
                "zero budget exchange requires no registration");
#ifdef _WIN32
            const SemaphoreStatus expected = SEMAPHORE_CAPACITY;
#else
            const SemaphoreStatus expected = SEMAPHORE_TIMEOUT;
#endif
            const SemaphoreSignalWaitResult empty = source.signalAndWaitResult(target, 100);
            check(empty.status == expected && empty.signalState == SEMAPHORE_COMMIT_DONE &&
                    empty.waitState == SEMAPHORE_COMMIT_NONE && source.wait(0) && countEmpty(source) &&
                    countEmpty(target) && target.countPoolStatistics().capacity == 0,
                "prepared reply registration cost and committed source");
        }
        for (int32_t prepared = 0; prepared <= 3; ++prepared)
        {
            Semaphore request, reply;
            if ((prepared & 1) != 0)
            {
                check(request.prepareSignalAndWait().status == SEMAPHORE_OK &&
                        request.prepareSignalAndWait().status == SEMAPHORE_OK,
                    "idempotent local exchange preparation");
            }
            if ((prepared & 2) != 0)
            {
                check(reply.prepareSignalAndWait().status == SEMAPHORE_OK &&
                        reply.prepareSignalAndWait().status == SEMAPHORE_OK,
                    "idempotent reply preparation");
            }
            check(reply.signal(), "publish reply.signal()");
            SemaphoreSignalWaitResult result = request.signalAndWaitResult(reply, 0);
            check(result.status == SEMAPHORE_OK && result.signalState == SEMAPHORE_COMMIT_DONE &&
                    result.waitState == SEMAPHORE_COMMIT_DONE && request.wait(0) && SemaphoreTests::countEmpty(reply),
                "local exchange zero probe");
            const double start = now();
            result = request.signalAndWaitResult(reply, 25);
            const double elapsed = now() - start;
            check(result.status == SEMAPHORE_TIMEOUT && result.signalState == SEMAPHORE_COMMIT_DONE &&
                    result.waitState == SEMAPHORE_COMMIT_NONE && elapsed >= 15 && elapsed < 300,
                "local exchange deadline and committed request");
            check(request.wait(0) && SemaphoreTests::countEmpty(request), "local exchange timeout publishes once");
            result = request.signalAndWaitResult(request, 0);
            check(result.status == SEMAPHORE_OK && result.signalState == SEMAPHORE_COMMIT_DONE &&
                result.waitState == SEMAPHORE_COMMIT_DONE && SemaphoreTests::countEmpty(request), "local same-object exchange");
            int32_t payload = 0;
            SemaphoreTestThreads threads;
            threads.start(
                /** 执行本地组合准备状态的线程步骤，捕获状态必须活到线程回收
                */
                [&]()
                {
                    for (int32_t i = 1; i <= 200; ++i)
                    {
                        const bool received = request.wait(5000) && payload == i;
                        // 先完成对非原子载荷的读取，再放行对端；即使数据错误也不能把对端留在无限等待中。
                        const bool replied = reply.signal();
                        check(received, "local combined ordinary payload publication");
                        check(replied, "publish reply.signal()");
                    }
                });
            for (int32_t i = 1; i <= 200; ++i)
            {
                payload = i;
                result = i == 1 ? request.signalAndWaitResult(reply) : request.signalAndWaitResult(reply, 5000);
                check(result.status == SEMAPHORE_OK && result.signalState == SEMAPHORE_COMMIT_DONE &&
                        result.waitState == SEMAPHORE_COMMIT_DONE,
                    "local combined reply");
            }
            threads.join();
            check(SemaphoreTests::countEmpty(request) && SemaphoreTests::countEmpty(reply), "local combined exact round count");
        }
    }
    else if (id == 64)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        const int32_t points[] = {4, 6
#ifdef _WIN32
            , 30
#endif
        };
        for (size_t index = 0; index < sizeof(points) / sizeof(points[0]); ++index)
        {
            const int32_t point = points[index];
            Semaphore request, reply;
            check(request.prepareSignalAndWait().status == SEMAPHORE_OK &&
                    reply.prepareSignalAndWait().status == SEMAPHORE_OK,
                "boundary prepare");
            SemaphoreTestGate gate(point);
            s_nativeExchanges.store(0);
            SemaphoreSignalWaitResult combined;
            SemaphoreTestThreads threads;
            threads.start(
                /** 执行本地组合提交资源边界的线程步骤，捕获状态必须活到线程回收
                */
                [&]()
                {
                    combined = request.signalAndWaitResult(reply, 500);
                });
            const bool reached = gate.reached();
            const bool sent = request.wait(0);
            check(reply.signal(), "publish reply.signal()");
            gate.release();
            threads.join();
            check(reached && sent && combined.status == SEMAPHORE_OK &&
                combined.signalState == SEMAPHORE_COMMIT_DONE && combined.waitState == SEMAPHORE_COMMIT_DONE &&
                countEmpty(request) && countEmpty(reply),
                "reply at publication/reset/sleep boundary cannot be lost or repeated");
#ifdef _WIN32
            check(s_nativeExchanges.load() == 0, "reply already visible must bypass the native wait");
#endif
        }
        Semaphore request, reply;
        s_faultCountdown.store(1);
        s_faultPoint.store(14);
        const SemaphoreResult failed = request.prepareSignalAndWait();
        s_faultPoint.store(0);
        check(s_faultCountdown.load() == 0 && !failed.committed && failed.status == SEMAPHORE_SYSTEM_ERROR && failed.nativeError == 123, "prepare failure is observable");
        check(request.signal(), "publish request.signal()");
        check(request.wait(0), "old backend survives failed preparation");
        check(request.prepareSignalAndWait().status == SEMAPHORE_OK &&
                reply.prepareSignalAndWait().status == SEMAPHORE_OK,
            "prepare retry succeeds");
#ifdef _WIN32
        // 普通事件在复位前、组合等待在复位后暂停。恢复时已过原期限，不能再用旧片段阻塞。
        for (int32_t mode = 0; mode < 2; ++mode)
        {
            SemaphoreTestGate gate(mode == 0 ? 6 : 30);
            SemaphoreResult single;
            SemaphoreSignalWaitResult combined;
            s_nativeSleeps.store(0);
            s_nativeExchanges.store(0);
            SemaphoreTestThreads threads;
            /** 目标端没有任何通知，原预算从调用开始计算
            */
            threads.start([&]()
            {
                if (mode == 0)
                {
                    single = reply.eventWaitResult(100);
                }
                else
                {
                    combined = request.signalAndWaitResult(reply, 100);
                }
            });
            const bool reached = gate.reached();
            pause(130);
            gate.release();
            threads.join();
            check(reached && s_nativeExchanges.load() == 0 && s_nativeSleeps.load() == 0,
                "expired reset must not enter a native wait");
            if (mode == 0)
            {
                check(single.status == SEMAPHORE_TIMEOUT && !single.committed, "expired event after reset");
            }
            else
            {
                check(combined.status == SEMAPHORE_TIMEOUT && combined.signalState == SEMAPHORE_COMMIT_DONE &&
                    combined.waitState == SEMAPHORE_COMMIT_NONE && request.wait(0) && countEmpty(request) && countEmpty(reply),
                    "expired combined reset keeps one committed source permit");
            }
        }
        // 源端许可已提交。目标复位或组合系统调用失败均应只补一次系统提示。
        for (int32_t fault = 29; fault <= 30; ++fault)
        {
            s_recoveryHints.store(0);
            s_faultCountdown.store(1);
            s_faultPoint.store(fault);
            const SemaphoreSignalWaitResult failedWait = request.signalAndWaitResult(reply, 1000);
            s_faultPoint.store(0);
            check(s_faultCountdown.load() == 0 && s_recoveryHints.load() == 1 &&
                failedWait.status == SEMAPHORE_SYSTEM_ERROR && failedWait.nativeError == 123 &&
                failedWait.signalState == SEMAPHORE_COMMIT_DONE && failedWait.waitState == SEMAPHORE_COMMIT_NONE &&
                request.wait(0) && countEmpty(request) && countEmpty(reply), "preserve native error and only recover the hint");

            // 让两个系统端点都已登记，避免无等待者的 notify 空返回掩盖提示方向错误。
            SemaphoreWake source, target;
            check(source.prepareSignalAndWait().status == SEMAPHORE_OK &&
                target.prepareSignalAndWait().status == SEMAPHORE_OK, "prepare observable hint endpoints");
            check(source.enterWait().status == SEMAPHORE_OK, "enter source wait");
            const SemaphoreResult entered = target.enterWait();
            if (entered.status != SEMAPHORE_OK)
            {
                source.leaveWait();
                check(false, "enter target wait");
            }
            const uint32_t original = source.snapshot(), expected = target.snapshot();
            s_nativeHints.store(0);
            s_nativeExchanges.store(0);
            s_faultCountdown.store(1);
            s_faultPoint.store(fault);
            const SemaphoreResult failedHint = source.signalAndSleep(target, expected, 100);
            s_faultPoint.store(0);
            const uint32_t recovered = source.snapshot();
            const uint32_t hints = s_nativeHints.load();
            const uint32_t exchanges = s_nativeExchanges.load();
            const SemaphoreDeadline expired(false, 0);
            const SemaphoreResult expiredHint = source.signalAndSleep(target, expected, 100, &expired);
            target.leaveWait();
            source.leaveWait();
            check(s_faultCountdown.load() == 0 && failedHint.status == SEMAPHORE_SYSTEM_ERROR &&
                failedHint.nativeError == 123 && recovered != original && target.snapshot() == expected &&
                hints == 1 && exchanges == (fault == 29 ? 0u : 1u),
                "recovery sets the source system event without waiting on the target");
            check(source.snapshot() != recovered && expiredHint.status == SEMAPHORE_OK &&
                s_nativeHints.load() == hints + 1 && s_nativeExchanges.load() == exchanges,
                "expired exchange sets the source event without waiting on the target");
        }
#endif
        s_seedObject = &request;
        s_seedValue = UINT64_MAX;
        request.reset();
        s_seedObject = nullptr;
        check(reply.signal(), "publish reply.signal()");
        SemaphoreSignalWaitResult result = request.signalAndWaitResult(reply, 0);
        check(result.status == SEMAPHORE_OVERFLOW && result.signalState == SEMAPHORE_COMMIT_NONE &&
                result.waitState == SEMAPHORE_COMMIT_NONE && reply.wait(0) && countEmpty(reply),
            "combined local preserves full 64-bit overflow");
        // 再次探测须保持饱和，实际消费一次后从 MAX-1 进入下一组，不靠重置掩盖余额错误。
        const SemaphoreResult stillFull = request.trySignal();
        check(stillFull.status == SEMAPHORE_OVERFLOW && !stillFull.committed && request.wait(0),
            "failed combined publication leaves the source full");
        result = request.signalAndWaitResult(reply, 0);
        const SemaphoreResult overflow = request.trySignal();
        check(result.status == SEMAPHORE_TIMEOUT && result.signalState == SEMAPHORE_COMMIT_DONE &&
                result.waitState == SEMAPHORE_COMMIT_NONE && countEmpty(reply) &&
                overflow.status == SEMAPHORE_OVERFLOW && !overflow.committed,
            "combined publication retains all 64 counter bits");
        request.reset();
        s_faultCountdown.store(1);
        s_faultPoint.store(2);
        result = request.signalAndWaitResult(reply, 50);
        s_faultPoint.store(0);
        check(s_faultCountdown.load() == 0 && result.status == SEMAPHORE_SYSTEM_ERROR && result.nativeError == 123 &&
                result.signalState == SEMAPHORE_COMMIT_DONE &&
                result.waitState == SEMAPHORE_COMMIT_NONE && request.wait(0) && countEmpty(request) && countEmpty(reply),
            "local native hint failure cannot hide published request");
        check(reply.signal(), "publish reply.signal()");
        s_faultCountdown.store(1);
        s_faultPoint.store(2);
        result = request.signalAndWaitResult(reply, 0);
        s_faultPoint.store(0);
#ifdef _WIN32
        check(s_faultCountdown.load() == 0 && result.status == SEMAPHORE_SYSTEM_ERROR && result.nativeError == 123 &&
                result.signalState == SEMAPHORE_COMMIT_DONE &&
                result.waitState == SEMAPHORE_COMMIT_DONE && request.wait(0) && countEmpty(request) && countEmpty(reply),
            "fast reply consumption remains visible when source hint fails");
#else
        check(s_faultCountdown.load() == 0 && result.status == SEMAPHORE_SYSTEM_ERROR && result.nativeError == 123 &&
                result.signalState == SEMAPHORE_COMMIT_DONE &&
                result.waitState == SEMAPHORE_COMMIT_NONE && request.wait(0) && reply.wait(0) && countEmpty(request) && countEmpty(reply),
            "sequential fallback stops before consuming after failed hint");
#endif
        const int32_t allocationCalls = s_allocationCalls.load();
        result = request.signalAndWaitResult(reply, 5);
        check(result.status == SEMAPHORE_TIMEOUT && result.signalState == SEMAPHORE_COMMIT_DONE &&
            result.waitState == SEMAPHORE_COMMIT_NONE && s_allocationCalls.load() == allocationCalls &&
            request.wait(0) && countEmpty(request) && countEmpty(reply),
            "prepared combination has no C++ allocation in notify/wait path");
#ifdef _WIN32
        DWORD before = 0, after = 0;
        check(::GetProcessHandleCount(::GetCurrentProcess(), &before) != FALSE, "handle baseline");
        for (int32_t i = 0; i < 1000; ++i)
        {
            Semaphore temporary;
            check(temporary.prepareSignalAndWait().status == SEMAPHORE_OK, "repeated preparation");
        }
        check(::GetProcessHandleCount(::GetCurrentProcess(), &after) != FALSE && after == before,
            "prepared native handles return to baseline");
#endif
#else
        return false;
#endif
    }
    else
    {
        throw std::runtime_error("Missing native test dispatch");
    }
    return true;
}

bool SemaphoreTests::recordCases(int32_t id)
{
    if (id == 75)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        SemaphoreWake wake;
        check(wake.initializationResult().status == SEMAPHORE_OK, "test wake initialization");
        if (!wake.canWaitAddress())
        {
            return false;
        }
        SemaphorePoolConfig config;
        config.initialCapacity = 1;
        config.maxCapacity = 1;
        SemaphoreTestEventPool pool(config);
        SemaphoreTests::checkPool(pool, config.initialCapacity);
        SemaphoreEventRecord* old = nullptr;
        SemaphoreEventRecord* next = nullptr;
        check(pool.begin(old).status == SEMAPHORE_OK, "direct event register");
        SemaphoreResult notified;
        SemaphoreTestGate gate(106);
        SemaphoreTestThreads threads;
        /** 提交广播后在原生提示前暂停，保留记录地址的借用期
        */
        threads.start([&]()
        {
            notified = pool.notify(true, &wake);
        });
        const bool arrived = gate.reached();
        // 发布者持有读者保护，等待者可独立完成，但记录不能提前重用给下一代。
        const bool received = pool.finish(old);
        const SemaphorePoolStats paused = pool.statistics();
        const SemaphoreResult full = pool.begin(next);
        gate.release();
        threads.join();
        check(arrived && received && paused.retiredCapacity == 1 && full.status == SEMAPHORE_CAPACITY,
            "pending native hint protects retired record address");
        check(notified.status == SEMAPHORE_OK && notified.committed, "direct event publisher completes");
        check(pool.begin(next).status == SEMAPHORE_OK && next == old && next->m_state.load() == 0,
            "record reusable only after native hint returns");
        check(!pool.finish(next) && pool.statistics().freeCapacity == 1,
            "old address hint cannot notify a new generation");
#else
        return false;
#endif
    }
    else
    {
        throw std::runtime_error("Missing native test dispatch");
    }
    return true;
}

bool SemaphoreTests::recordReuseCase(int32_t id)
{
    if (id == 76)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        // 跨过整毫秒边界仍须连续空闲满一毫秒。用确定读数校验，不依赖线程调度精度。
        check(SemaphoreDeadline::elapsedMilliseconds(10999000, 11001000) == 0 &&
                SemaphoreDeadline::elapsedMilliseconds(10999000, 11998999) == 0 &&
                SemaphoreDeadline::elapsedMilliseconds(10999000, 11999000) == 1 &&
                SemaphoreDeadline::elapsedMilliseconds(11001000, 10999000) == 0 &&
                SemaphoreDeadline::elapsedMilliseconds(0, UINT64_MAX) == UINT64_MAX / 1000000,
            "continuous idle milliseconds across clock boundaries");
        // 默认和自定义策略都验证耗尽、正阈值两条路径。第二位补足记录后，第一位复用同一批。
        for (int32_t scenario = 0; scenario < 8; ++scenario)
        {
            const bool count = (scenario & 1) != 0;
            SemaphorePoolConfig config;
            config.initialCapacity = (scenario & 2) == 0 ? 0 : 2;
            config.freeThreshold = (scenario & 2) == 0 ? 0 : 1;
            if (scenario >= 4)
            {
                /** 与默认批量相同，验证正增长回调返回后也需复查库存
                @param [in] context 当前容量快照，固定批量不依赖其内容
                @return 每批计划申请16条
                */
                config.grow = [](const SemaphoreGrowContext& context) -> size_t
                {
                    (void)context;
                    return 16;
                };
            }
            SemaphoreTestEventPool events(config);
            SemaphoreTests::checkPool(events, config.initialCapacity);
            std::atomic<uint64_t> state(0);
            SemaphoreTestCountPool counts(state, config);
            SemaphoreTests::checkPool(counts, config.initialCapacity);
            SemaphoreEventRecord* first = nullptr;
            SemaphoreEventRecord* second = nullptr;
            SemaphoreResult pending;
            SemaphoreTestGate gate(111);
            SemaphoreTestThreads workers;
            /** 首位在增长入口暂停。正阈值时已持有一条记录，耗尽时尚未取得记录。
            场景 4、5 在耗尽后调用自定义策略，进入策略前已退出读者保护。
            */
            workers.start([&]()
            {
                pending = count ? counts.begin(first, false) : events.begin(first);
            });
            const bool reached = gate.reached();
            const SemaphoreResult other = count ? counts.begin(second, false) : events.begin(second);
            gate.release();
            workers.join();
            const SemaphorePoolStats used = count ? counts.statistics() : events.statistics();
            const bool distinct = first != nullptr && second != nullptr && first != second;
            const bool firstDelivered = first != nullptr && (count ? counts.finish(first) : events.finish(first));
            const bool secondDelivered = second != nullptr && second != first &&
                (count ? counts.finish(second) : events.finish(second));
            size_t released = 0;
            const SemaphoreResult maintained = count ? counts.maintain(released) : events.maintain(released);
            const SemaphorePoolStats idle = count ? counts.statistics() : events.statistics();
            check(reached && distinct && pending.status == SEMAPHORE_OK && other.status == SEMAPHORE_OK &&
                !pending.committed && !other.committed && !firstDelivered && !secondDelivered && state.load() == 0 &&
                used.successfulGrowCount == 1 && used.capacity == config.initialCapacity + 16 &&
                used.freeCapacity + 2 == used.capacity && maintained.status == SEMAPHORE_OK && released == 0 &&
                idle.retiredCapacity == 0 && idle.freeCapacity == used.capacity,
                "reuse concurrent growth for event and count records");
        }
        {
            uint64_t releasedAt = 0;
            SemaphorePoolConfig delayed;
            delayed.initialCapacity = 0;
            delayed.maxCapacity = 2;
            /** 入池前的暂停时间不能算空闲，阈值随测试线程恢复调度后的实际耗时调整
            @param [in] context 本次维护的容量快照
            @return 仅选择一个至少在放行前15毫秒就已空闲的候选
            */
            delayed.shrink = [&](const SemaphoreShrinkContext& context)
            {
                SemaphoreShrinkDecision decision = {};
                decision.shrinkCount = context.freeCapacity == 1 ? 1 : 0;
                decision.idleMilliseconds = (SemaphoreDeadline::nanoseconds() - releasedAt) / 1000000 + 15;
                return decision;
            };
            SemaphoreTestEventPool pending(delayed);
            SemaphoreTests::checkPool(pending, delayed.initialCapacity);
            SemaphoreEventRecord* held = nullptr;
            SemaphoreResult registered;
            SemaphoreTestGate gate(110);
            SemaphoreTestThreads threads;
            /** 在第一条记录实际分配前暂停，放行后本次增长应产生两条记录
            */
            threads.start([&]()
            {
                registered = pending.begin(held);
            });
            const bool arrived = gate.reached();
            pause(40);
            releasedAt = SemaphoreDeadline::nanoseconds();
            gate.release();
            threads.join();
            const SemaphorePoolStats before = pending.statistics();
            size_t released = 0;
            const SemaphoreResult maintained = pending.maintain(released);
            const bool returned = held != nullptr && !pending.finish(held);
            check(arrived && registered.status == SEMAPHORE_OK && before.capacity == 2 && before.freeCapacity == 1 &&
                    maintained.status == SEMAPHORE_OK && released == 0 && returned && pending.statistics().freeCapacity == 2,
                "allocation time cannot qualify a new record for shrink");
        }
        {
            // 先完成较早的登记，故意延后另一人的finish。预算只有1时，已完成记录仍须可复用。
            SemaphorePoolConfig pair;
            pair.initialCapacity = 2;
            pair.maxCapacity = 2;
            pair.m_maintenanceBudget = 1;
            std::atomic<uint64_t> state(0);
            SemaphoreTestCountPool queue(state, pair);
            SemaphoreTests::checkPool(queue, pair.initialCapacity);
            SemaphoreWake wake;
            check(wake.initializationResult().status == SEMAPHORE_OK, "test wake initialization");
            SemaphoreEventRecord* first = nullptr;
            SemaphoreEventRecord* second = nullptr;
            SemaphoreEventRecord* next = nullptr;
            const SemaphoreResult a = queue.begin(first, false);
            const SemaphoreResult b = queue.begin(second, false);
            const SemaphoreResult sentA = queue.signal(state, wake);
            const bool oldest = first != nullptr && second != nullptr &&
                first->m_state.load() == 1 && second->m_state.load() == 0;
            const SemaphoreResult sentB = queue.signal(state, wake);
            const bool receivedA = first != nullptr && queue.finish(first);
            const SemaphoreResult registration = queue.begin(next, false);
            const bool reused = next != nullptr && next == first && next != second;
            const bool receivedB = second != nullptr && queue.finish(second);
            const bool cancelled = next != nullptr && !queue.finish(next);
            size_t released = 0;
            const SemaphoreResult maintained = queue.maintain(released);
            check(a.status == SEMAPHORE_OK && !a.committed && b.status == SEMAPHORE_OK && !b.committed &&
                    sentA.status == SEMAPHORE_OK && sentA.committed && sentB.status == SEMAPHORE_OK && sentB.committed &&
                    oldest && receivedA && registration.status == SEMAPHORE_OK && !registration.committed && reused &&
                    receivedB && cancelled && maintained.status == SEMAPHORE_OK && released == 0 && state.load() == 0 &&
                    queue.statistics().freeCapacity == 2 && queue.statistics().retiredCapacity == 0,
                "a paused delivered waiter cannot block a finished slot with budget one");
        }
        {
            // 第一个登记仍由广播读者借用，已到期的请求不能消耗最后一个安全空位。
            SemaphorePoolConfig pair;
            pair.initialCapacity = 2;
            pair.maxCapacity = 2;
            SemaphoreTestEventPool pool(pair);
            checkPool(pool, 2);
            SemaphoreEventRecord* active = nullptr;
            SemaphoreEventRecord* unused = nullptr;
            SemaphoreEventRecord* next = nullptr;
            const SemaphoreResult admitted = pool.begin(active);
            check(admitted.status == SEMAPHORE_OK && !admitted.committed && active != nullptr, "initial event admission");
            SemaphoreResult sent;
            SemaphoreTestGate gate(101);
            SemaphoreTestThreads readers;
            /** 持有广播快照，直到后续登记已经返回
            */
            readers.start([&]()
            {
                sent = pool.notify(true);
            });
            const bool paused = gate.reached();
            const SemaphoreDeadline expired(false, 0);
            const SemaphoreResult denied = pool.begin(unused, &expired);
            const SemaphorePoolStats free = pool.statistics();
            const SemaphoreResult joined = pool.begin(next);
            gate.release();
            readers.join();
            check(paused && denied.status == SEMAPHORE_TIMEOUT && !denied.committed && unused == nullptr &&
                free.freeCapacity == 1 && free.retiredCapacity == 0 && joined.status == SEMAPHORE_OK &&
                !joined.committed && next != nullptr && next != active && sent.status == SEMAPHORE_OK && sent.committed &&
                pool.finish(active) && !pool.finish(next) && pool.statistics().freeCapacity == 2,
                "expired wait preserves the remaining slot while another reader holds a snapshot");
        }
        // 空池、可直接取位、提前增长、回调期间超时。分别验证取位前和策略返回后的期限。
        for (int32_t mode = 0; mode < 4; ++mode)
        {
            const bool slow = mode == 3;
            uint32_t calls = 0;
            SemaphorePoolConfig single;
            single.initialCapacity = mode == 1 || mode == 2 ? 1 : 0;
            single.freeThreshold = mode == 2 ? 1 : 0;
            single.maxCapacity = 2;
            /** 只有回调期间超时的分支允许进入策略
            @param [in] context 本次增长前的池状态
            @return 申请一条记录，返回时不应再开始分配
            */
            single.grow = [&](const SemaphoreGrowContext& context) -> size_t
            {
                (void)context;
                ++calls;
                pause(125);
                return 1;
            };
            SemaphoreTestEventPool events(single);
            SemaphoreTests::checkPool(events, single.initialCapacity);
            std::atomic<uint64_t> state(0);
            SemaphoreTestCountPool counts(state, single);
            SemaphoreTests::checkPool(counts, single.initialCapacity);
            SemaphoreEventRecord* eventRecord = nullptr;
            SemaphoreEventRecord* countRecord = nullptr;
            const SemaphoreDeadline eventBudget(false, slow ? 100 : 0);
            const SemaphoreResult e = events.begin(eventRecord, &eventBudget);
            check(calls == (slow ? 1u : 0u), "event growth starts only before expiry");
            const SemaphoreDeadline countBudget(false, slow ? 100 : 0);
            const SemaphoreResult c = counts.begin(countRecord, false, &countBudget);
            check(calls == (slow ? 2u : 0u), "count growth starts only before expiry");
            if (eventRecord != nullptr)
            {
                events.finish(eventRecord);
            }
            if (countRecord != nullptr)
            {
                counts.finish(countRecord);
            }
            size_t released = 0;
            check(e.status == SEMAPHORE_TIMEOUT && c.status == SEMAPHORE_TIMEOUT && !e.committed && !c.committed &&
                    eventRecord == nullptr && countRecord == nullptr && state.load() == 0 &&
                    events.maintain(released).status == SEMAPHORE_OK && released == 0 &&
                    counts.maintain(released).status == SEMAPHORE_OK && released == 0 &&
                    events.statistics().capacity == single.initialCapacity && counts.statistics().capacity == single.initialCapacity &&
                    events.statistics().freeCapacity == single.initialCapacity && counts.statistics().freeCapacity == single.initialCapacity &&
                    events.statistics().successfulGrowCount == 0 && counts.statistics().successfulGrowCount == 0,
                "expired registration never links an event or count candidate");
        }
        SemaphorePoolConfig config;
        config.initialCapacity = 256;
        config.maxCapacity = 256;
        SemaphoreTestEventPool pool(config);
        SemaphoreTests::checkPool(pool, config.initialCapacity);
        SemaphoreEventRecord* records[256] = {};
        for (size_t i = 0; i < 256; ++i)
        {
            check(pool.begin(records[i]).status == SEMAPHORE_OK, "prepare retirement backlog");
        }
        {
            SemaphoreTestGate gate(101);
            SemaphoreTestThreads threads;
            /** 保留广播扫描者的读者引用，迫使结束记录留在退役链
            */
            threads.start([&]()
            {
                const SemaphoreResult broadcast = pool.notify(true);
                check(broadcast.status == SEMAPHORE_OK && !broadcast.committed, "snapshot has no remaining recipient");
            });
            const bool arrived = gate.reached();
            for (size_t i = 0; i < 256; ++i)
            {
                check(!pool.finish(records[i]), "cancellation precedes broadcast");
            }
            size_t released = 0;
            const SemaphoreResult maintained = pool.maintain(released);
            const SemaphorePoolStats paused = pool.statistics();
            gate.release();
            threads.join();
            check(arrived && maintained.status == SEMAPHORE_OK && released == 0 &&
                    paused.retiredCapacity == 256 && paused.freeCapacity == 0,
                "paused reader keeps complete retired budget");
        }
        for (size_t round = 1; round <= 4; ++round)
        {
            size_t released = 0;
            check(pool.maintain(released).status == SEMAPHORE_OK && released == 0,
                "recycle is not physical release");
            const SemaphorePoolStats stats = pool.statistics();
            check(stats.capacity == 256 && stats.freeCapacity == round * 64 &&
                    stats.retiredCapacity == 256 - round * 64,
                "one maintenance call processes at most 64 retired records");
        }
        std::printf("BUDGET records=256 rounds=4 max_recycled_per_call=64\n");
        // 同一轮先回收再缩容：两处回收共用预算，不能各自再处理64条。
        bool shrinking = true;
        uint64_t idleLimit = UINT64_MAX;
        config.initialCapacity = 0;
        // 固定新增256条，容量仍受池自身的最大预算约束。
        /** 为维护预算用例追加固定批次，不改变初始缩容下限
        @param [in] context 本次容量快照，本策略不使用
        @return 固定请求新增256条记录，由池裁剪到容量预算
        */
        config.grow = [](const SemaphoreGrowContext& context) -> size_t
        {
            (void)context;
            return 256;
        };
        // 捕获值只由已停止并发操作的主测试线程修改，用于切换空闲期和禁用缩容。
        /** 通过静止期修改的捕获值切换缩容和空闲期限，构造共享回收预算场景
        @param [in] context 当前容量与空闲快照，本策略不使用
        @return 最多释放64条；启用时采用idleLimit毫秒，关闭时期限为0
        */
        config.shrink = [&](const SemaphoreShrinkContext& context) -> SemaphoreShrinkDecision
        {
            (void)context;
            const SemaphoreShrinkDecision decision = {64, shrinking ? idleLimit : 0};
            return decision;
        };
        {
            // 初次维护只检查栈顶，借还同一记录后第二轮必须能检查到较早归还的另一条。
            SemaphorePoolConfig mixed = config;
            mixed.maxCapacity = 2;
            mixed.m_maintenanceBudget = 1;
            SemaphoreTestEventPool rotating(mixed);
            SemaphoreTests::checkPool(rotating, mixed.initialCapacity);
            SemaphoreEventRecord* hot = nullptr;
            size_t freed = 0;
            check(rotating.begin(hot).status == SEMAPHORE_OK && hot != nullptr, "prepare two shrink candidates");
            const uintptr_t address = reinterpret_cast<uintptr_t>(hot);
            check(!rotating.finish(hot), "cancel hot slot");
            check(rotating.maintain(freed).status == SEMAPHORE_OK && freed == 0 &&
                    rotating.statistics().freeCapacity == 2, "defer young candidate");
            check(rotating.begin(hot).status == SEMAPHORE_OK && hot != nullptr, "borrow newest candidate");
            const bool same = reinterpret_cast<uintptr_t>(hot) == address;
            check(!rotating.finish(hot), "cancel hot slot");
            idleLimit = 1;
            pause(5);
            check(same && rotating.maintain(freed).status == SEMAPHORE_OK && freed == 1 &&
                    rotating.statistics().capacity == 1, "shrink one older candidate");
            check(rotating.begin(hot).status == SEMAPHORE_OK && hot != nullptr, "borrow surviving candidate");
            const bool survived = reinterpret_cast<uintptr_t>(hot) == address;
            check(!rotating.finish(hot), "cancel hot slot");
            check(survived, "frequently reused head cannot hide the older slot");
            idleLimit = UINT64_MAX;
        }
        {
            // 首轮耗尽64次，第二轮先回收1条，最多只剩63次供缩容回收使用。
            SemaphorePoolConfig uneven = config;
            uneven.maxCapacity = 65;
            SemaphoreTestEventPool partial(uneven);
            SemaphoreTests::checkPool(partial, uneven.initialCapacity);
            for (size_t index = 0; index < 65; ++index)
            {
                check(partial.begin(records[index]).status == SEMAPHORE_OK, "prepare partial budget");
            }
            SemaphoreTestGate gate(101);
            SemaphoreTestThreads workers;
            /** 保持读者，直到65条记录都已退出并进入退役链
            */
            workers.start([&]()
            {
                const SemaphoreResult broadcast = partial.notify(true);
                check(broadcast.status == SEMAPHORE_OK && !broadcast.committed, "snapshot has no remaining recipient");
            });
            const bool arrived = gate.reached();
            for (size_t index = 0; index < 65; ++index)
            {
                check(!partial.finish(records[index]), "cancellation precedes broadcast");
            }
            gate.release();
            workers.join();
            size_t freed = 0;
            check(arrived && partial.statistics().retiredCapacity == 65 &&
                    partial.maintain(freed).status == SEMAPHORE_OK && freed == 0 &&
                    partial.statistics().freeCapacity == 64 && partial.statistics().retiredCapacity == 1,
                "first maintenance drains exactly one full batch");
            idleLimit = 1;
            pause(5);
            // 第二轮中新归还的第65条可能还没满1毫秒，前64条已具备缩容条件。
            check(partial.maintain(freed).status == SEMAPHORE_OK && freed >= 62 && freed <= 63 &&
                    partial.statistics().capacity == 65 - freed && partial.statistics().retiredCapacity == 0 &&
                    partial.statistics().freeCapacity == 65 - freed, "partial reclaim and shrink share one budget");
            idleLimit = UINT64_MAX;
        }
        SemaphoreTestEventPool sharedBudget(config);
        SemaphoreTests::checkPool(sharedBudget, config.initialCapacity);
        for (size_t i = 0; i < 256; ++i)
        {
            check(sharedBudget.begin(records[i]).status == SEMAPHORE_OK, "prepare shared reclaim budget");
        }
        {
            SemaphoreTestGate gate(101);
            SemaphoreTestThreads threads;
            /** 暂停广播读者，使两段回收共享预算面对同一批退役记录
            */
            threads.start([&]()
            {
                const SemaphoreResult broadcast = sharedBudget.notify(true);
                check(broadcast.status == SEMAPHORE_OK && !broadcast.committed, "snapshot has no remaining recipient");
            });
            const bool arrived = gate.reached();
            for (size_t i = 0; i < 256; ++i)
            {
                check(!sharedBudget.finish(records[i]), "cancellation precedes broadcast");
            }
            gate.release();
            threads.join();
            check(arrived && sharedBudget.statistics().retiredCapacity == 256, "prepare second retired backlog");
        }
        size_t released = 0;
        for (size_t round = 1; round <= 4; ++round)
        {
            check(sharedBudget.maintain(released).status == SEMAPHORE_OK && released == 0 &&
                    sharedBudget.statistics().retiredCapacity == 256 - round * 64 &&
                    sharedBudget.statistics().freeCapacity == round * 64,
                "shared budget preserves each reclaimed batch with shrink enabled");
        }
        shrinking = false;
        check(sharedBudget.maintain(released).status == SEMAPHORE_OK && released == 0 &&
                sharedBudget.statistics().freeCapacity == 256, "disabled shrink keeps the entire batch free");
        shrinking = true;
        idleLimit = 1;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        for (size_t round = 1; round <= 4; ++round)
        {
            check(sharedBudget.maintain(released).status == SEMAPHORE_OK && released == 64 &&
                    sharedBudget.statistics().capacity == 256 - round * 64,
                "physical releases remain bounded and eventually reach initial capacity");
        }
#else
        return false;
#endif
    }
    else
    {
        throw std::runtime_error("Missing native test dispatch");
    }
    return true;
}

bool SemaphoreTests::backEndCases(int32_t id)
{
    if (id == 77)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        for (int32_t point = 107; point <= 108; ++point)
        {
            for (int32_t repeat = 0; repeat < 8; ++repeat)
            {
                SemaphorePoolConfig config;
                config.initialCapacity = 2;
                config.maxCapacity = 2;
                SemaphoreTestEventPool pool(config);
                SemaphoreTests::checkPool(pool, config.initialCapacity);
                SemaphoreEventRecord* a = nullptr;
                SemaphoreEventRecord* b = nullptr;
                check(pool.begin(a).status == SEMAPHORE_OK && pool.begin(b).status == SEMAPHORE_OK,
                    "prepare two retired candidates");
                {
                    SemaphoreTestGate gate(101);
                    SemaphoreTestThreads threads;
                    /** 保持广播读者存活，让两条已结束记录暂不能复用
                    */
                    threads.start([&]()
                    {
                        const SemaphoreResult broadcast = pool.notify(true);
                        check(broadcast.status == SEMAPHORE_OK && !broadcast.committed, "snapshot has no remaining recipient");
                    });
                    const bool arrived = gate.reached();
                    check(!pool.finish(a), "cancellation precedes broadcast");
                    check(!pool.finish(b), "cancellation precedes broadcast");
                    gate.release();
                    threads.join();
                    check(arrived && pool.statistics().retiredCapacity == 2, "two records quarantined");
                }
                {
                    SemaphoreTestGate gate(point);
                    SemaphoreTestThreads threads;
                    /** 在指定回收边界暂停，验证旧借用未退出时不会重用地址
                    */
                    threads.start([&]()
                    {
                        size_t released = 0;
                        check(pool.maintain(released).status == SEMAPHORE_OK, "paused reclaimer finishes");
                    });
                    const bool arrived = gate.reached();
                    size_t released = 0;
                    const SemaphoreResult maintained = pool.maintain(released);
                    const SemaphorePoolStats paused = pool.statistics();
                    gate.release();
                    threads.join();
                    check(arrived && maintained.status == SEMAPHORE_OK && released == 0 &&
                            paused.freeCapacity == 0 && paused.retiredCapacity == 2,
                        "borrowed retired head cannot be reused during concurrent pop and requeue");
                }
                size_t released = 0;
                check(pool.maintain(released).status == SEMAPHORE_OK && released == 0 &&
                        pool.statistics().freeCapacity == 2 && pool.statistics().retiredCapacity == 0,
                    "all borrowed records eventually return");
                check(pool.begin(a).status == SEMAPHORE_OK && pool.begin(b).status == SEMAPHORE_OK && a != b,
                    "no duplicate retired node after ABA boundary");
                check(!pool.finish(a), "reused first record not delivered");
                check(!pool.finish(b), "reused second record not delivered");
            }
        }
#else
        return false;
#endif
    }
    else if (id == 81)
    {
#if defined(SEMAPHORE_SHARED_COUNTER) && !defined(_WIN32) && !defined(__EMSCRIPTEN__)
        const std::string logicalName = name(id);
        const char* directory = std::getenv("SEMAPHORE_TEST_DIRECTORY");
        check(directory != nullptr && directory[0] == '/', "an owned shared directory is required for the FIFO case");
        const std::string path = std::string(directory) + "/m_" + logicalName + ".s";
        // 在独占目录内模拟已存在的错误长度、未完成初始化、无效上限及计数越界。
        const int32_t images[][3] = {{1, 2, 0}, {1, 2, 3}, {0, 0, 0}, {0, -1, 0}, {-1, 2, 0}, {3, 2, 0}};
        for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); ++i)
        {
            const size_t bytes = sizeof(int32_t) * (i == 0 ? 1 : i == 1 ? 3 : 2);
            const int32_t file = ::open(path.c_str(), O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, 0600);
            check(file >= 0, "create malformed IPC image");
            bool preserved = false;
            try
            {
                check(::write(file, images[i], bytes) == static_cast<ssize_t>(bytes), "seed malformed IPC image");
                struct stat original = {};
                check(::fstat(file, &original) == 0, "stat malformed IPC image");
                {
                    Semaphore joiner, reader;
                    const SemaphoreResult joined = joiner.createProcessResult(logicalName, 2);
                    const SemaphoreResult opened = reader.openProcessResult(logicalName);
                    check(joined.status == SEMAPHORE_INVALID && !joined.committed &&
                            opened.status == SEMAPHORE_INVALID && !opened.committed &&
                            joiner.processWaitResult(0).status == SEMAPHORE_NOT_OPEN &&
                            reader.processWaitResult(0).status == SEMAPHORE_NOT_OPEN,
                        "reject malformed IPC images without retaining a connection");
                }
                struct stat current = {};
                int32_t observed[3] = {};
                preserved = ::lstat(path.c_str(), &current) == 0 && current.st_dev == original.st_dev &&
                    current.st_ino == original.st_ino && current.st_size == static_cast<off_t>(bytes) &&
                    ::pread(file, observed, bytes, 0) == static_cast<ssize_t>(bytes) &&
                    std::memcmp(observed, images[i], bytes) == 0;
            }
            catch (...)
            {
                const bool closed = ::close(file) == 0;
                if (::unlink(path.c_str()) != 0 || !closed)
                {
                    std::fprintf(stderr, "malformed IPC image cleanup failed\n");
                }
                throw;
            }
            const bool closed = ::close(file) == 0;
            const bool removed = ::unlink(path.c_str()) == 0;
            check(preserved && closed && removed, "foreign malformed image unchanged and name preserved");
        }
        check(::mkfifo(path.c_str(), 0600) == 0, "create wrong-type shared name");
        bool rejected = false;
        bool preserved = false;
        double elapsed = 0;
        try
        {
            Semaphore owner, opener;
            const double started = now();
            rejected = owner.createProcessResult(logicalName, 2).status != SEMAPHORE_OK &&
                opener.openProcessResult(logicalName).status != SEMAPHORE_OK;
            elapsed = now() - started;
            struct stat info = {};
            preserved = ::lstat(path.c_str(), &info) == 0 && S_ISFIFO(info.st_mode);
        }
        catch (...)
        {
            // 即使异常也尝试移除本用例创建的文件，清理错误单独报告。
            if (::unlink(path.c_str()) != 0)
            {
                std::fprintf(stderr, "FIFO cleanup failed errno=%d\n", errno);
            }
            throw;
        }
        const bool removed = ::unlink(path.c_str()) == 0;
        check(rejected && preserved && removed && elapsed < 1000,
            "wrong-type open does not block or remove another owner's name");
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        // 已有映射存活时故意使创建者关闭失败。再次清理只处理本代尚未释放的资源。
        const int32_t errors[] = {EACCES, EAGAIN, EIO};
        for (int32_t point = 42; point <= 44; ++point)
        {
            Semaphore owner, peer, probe;
            check(processMissing(probe, logicalName) && owner.createProcessResult(logicalName, 2).status == SEMAPHORE_OK &&
                    peer.openProcessResult(logicalName).status == SEMAPHORE_OK, "prepare mobile close failure");
            s_faultCountdown.store(1);
            s_faultPoint.store(point);
            const SemaphoreResult failed = owner.closeProcessResult();
            s_faultPoint.store(0);
            check(s_faultCountdown.load() == 0 && failed.status == SEMAPHORE_SYSTEM_ERROR && failed.nativeError == errors[point - 42] &&
                    owner.processWaitResult(0).status == SEMAPHORE_NOT_OPEN &&
                    owner.createProcessResult(logicalName, 2).status == SEMAPHORE_INVALID, "retain failed mobile cleanup obligation");
            if (point == 42)
            {
                check(probe.openProcessResult(logicalName).status == SEMAPHORE_OK &&
                    probe.closeProcessResult().status == SEMAPHORE_OK, "failed unlink preserves owned name for retry");
            }
            else
            {
                check(processMissing(probe, logicalName), "completed unlink stays committed");
            }
            check(owner.closeProcessResult().status == SEMAPHORE_OK && processMissing(probe, logicalName) &&
                    peer.tryProcessSignal() == 0 && peer.processWait(0) && ProcessEmpty(peer) &&
                    peer.closeProcessResult().status == SEMAPHORE_OK, "mobile retry preserves peer and clears name");
        }
#endif
#if defined(__ANDROID__) && !defined(SEMAPHORE_TEST_HOST_LIBRARY)
        // 独占测试进程中两次打开同一目录，记录系统分配的最低两个可用描述符。
        /** 观察可用描述符位置，关闭探测引用后再判断，不能污染下一次观察
        @param [out] slots 依次取得的两个文件描述符
        @return 两次打开和关闭都成功时返回真
        */
        const auto sample = [&](int32_t* slots) -> bool
        {
            slots[0] = ::open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            if (slots[0] < 0)
            {
                return false;
            }
            slots[1] = ::open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            const bool second = slots[1] >= 0 && ::close(slots[1]) == 0;
            return ::close(slots[0]) == 0 && second;
        };
        Semaphore creator, reader, joined;
        int32_t initial[2] = {}, before[2] = {}, after[2] = {};
        check(sample(initial) && creator.createProcessResult(logicalName, 2).status == SEMAPHORE_OK && sample(before) &&
            before[0] > initial[1],
            "descriptor baseline with owner");
        check(reader.openProcessResult(logicalName).status == SEMAPHORE_OK &&
                joined.createProcessResult(logicalName, 1).status == SEMAPHORE_OK && sample(after) &&
                before[0] == after[0] && before[1] == after[1], "joiners only retain mappings");
        check(creator.unlinkProcessName() && sample(after) && initial[0] == after[0] && initial[1] == after[1],
            "owner releases both descriptors on unlink");
        check(reader.tryProcessSignal() == 0 && joined.processWait(0) && creator.tryProcessSignal() == 0 &&
            reader.processWait(0) && ProcessEmpty(creator), "live mappings survive descriptor close and unlink");
#endif
#else
        return false;
#endif
    }
    else if (id == 80)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        for (int32_t mode = 0; mode < 2; ++mode)
        {
            const bool count = mode != 0;
            SemaphorePoolConfig limited;
            limited.initialCapacity = 8;
            limited.maxCapacity = 8;
            SemaphoreTestEventPool events(limited);
            std::atomic<uint64_t> state(0);
            SemaphoreTestCountPool counts(state, limited);
            checkPool(events, 8);
            checkPool(counts, 8);
            SemaphoreEventRecord* slots[8] = {};
            for (size_t i = 0; i < 8; ++i)
            {
                const SemaphoreResult added = count ? counts.begin(slots[i], false) : events.begin(slots[i]);
                check(added.status == SEMAPHORE_OK && slots[i] != nullptr, "populate cancellation chain");
            }
            s_sweepVisits.store(0);
            if (!count)
            {
                SemaphoreEventRecord* extra = nullptr;
                check(events.begin(extra).status == SEMAPHORE_CAPACITY && extra == nullptr && s_sweepVisits.load() == 0,
                    "full live event chain requires no sweep");
                check(!events.finish(slots[7]) && events.begin(slots[7]).status == SEMAPHORE_OK &&
                        events.begin(extra).status == SEMAPHORE_CAPACITY && extra == nullptr && s_sweepVisits.load() == 0,
                    "head cancellation cannot leave a stale sweep hint");
                const SemaphoreResult broadcast = events.notify(true);
                check(broadcast.status == SEMAPHORE_OK && broadcast.committed, "detach all event recipients");
                for (size_t i = 0; i < 8; ++i)
                {
                    check(events.finish(slots[i]), "finish detached recipient");
                }
                for (size_t i = 0; i < 8; ++i)
                {
                    check(events.begin(slots[i]).status == SEMAPHORE_OK, "reuse detached recipient");
                }
                check(events.begin(extra).status == SEMAPHORE_CAPACITY && extra == nullptr && s_sweepVisits.load() == 0,
                    "publisher detachment cannot leave a stale sweep hint");
            }
            // 保持最新记录不动，每次只取消第二个，扫描必须在目标处结束。
            for (int32_t i = 6; i >= 0; --i)
            {
                const bool notified = count ? counts.finish(slots[i]) : events.finish(slots[i]);
                check(!notified && s_sweepVisits.exchange(0) == 2, "stop after detaching the second waiter");
            }
            check(!(count ? counts.finish(slots[7]) : events.finish(slots[7])), "cancel final head");
            const SemaphorePoolStats idle = count ? counts.statistics() : events.statistics();
            check(state.load() == 0 && idle.freeCapacity == 8 && idle.retiredCapacity == 0, "recover cancellation chain");

            // 两人先后登记，较早者取消时暂停在第二个节点，此时已保存前驱的链接地址。
            for (size_t i = 0; i < 2; ++i)
            {
                const SemaphoreResult added = count ? counts.begin(slots[i], false) : events.begin(slots[i]);
                check(added.status == SEMAPHORE_OK && slots[i] != nullptr, "register restart pair");
            }
            bool delivered = true;
            s_sweepVisits.store(0);
            SemaphoreTestGate gate(112);
            SemaphoreTestThreads workers;
            /** 前驱被并发取消后，旧链接的摘除必须失败，重扫从当前链头继续。
            */
            workers.start([&]()
            {
                delivered = count ? counts.finish(slots[0]) : events.finish(slots[0]);
            });
            const bool reached = gate.reached();
            const bool headDelivered = count ? counts.finish(slots[1]) : events.finish(slots[1]);
            const SemaphorePoolStats paused = count ? counts.statistics() : events.statistics();
            gate.release();
            workers.join();
            const SemaphorePoolStats recovered = count ? counts.statistics() : events.statistics();
            check(reached && !headDelivered && !delivered && paused.retiredCapacity == 1 &&
                    paused.freeCapacity == 6 && s_sweepVisits.load() == 3 && state.load() == 0 &&
                    recovered.freeCapacity == 8 && recovered.retiredCapacity == 0,
                "restart after predecessor cancellation and recover both waiters");
        }
        for (size_t capacity = 1; capacity <= 2; ++capacity)
        {
            SemaphorePoolConfig config;
            config.initialCapacity = capacity;
            config.maxCapacity = static_cast<int64_t>(capacity);
            SemaphoreTestEventPool pool(config);
            SemaphoreTests::checkPool(pool, config.initialCapacity);
            SemaphoreEventRecord* a = nullptr;
            SemaphoreEventRecord* b = nullptr;
            check(pool.begin(a).status == SEMAPHORE_OK, "register first waiter");
            if (capacity == 2)
            {
                check(pool.begin(b).status == SEMAPHORE_OK, "register second waiter before paused finish");
            }
            bool notified = true;
            {
                SemaphoreTestGate gate(capacity == 1 ? 113 : 109);
                SemaphoreTestThreads threads;
                /** 分别在独占摘头后、非头退出提示发布后暂停，保存通知与取消竞争的结果
                */
                threads.start([&]()
                {
                    notified = pool.finish(a);
                });
                const bool arrived = gate.reached();
                SemaphoreEventRecord* candidate = nullptr;
                const SemaphoreResult acquired = pool.begin(candidate);
                size_t prematureReleased = 0;
                const SemaphoreResult maintained = pool.maintain(prematureReleased);
                const SemaphorePoolStats paused = pool.statistics();
                const SemaphoreResult broadcast = pool.notify(true);
                // 先放行和回收线程，再判定，避免失败异常绕过门闩释放而卡住析构。
                gate.release();
                threads.join();
                check(arrived && acquired.status == SEMAPHORE_CAPACITY && candidate == nullptr &&
                        maintained.status == SEMAPHORE_OK && prematureReleased == 0 &&
                        paused.freeCapacity == 0 && paused.retiredCapacity == (capacity == 1 ? 0u : 1u),
                    "detached waiter remains protected before final release");
                check(!notified && broadcast.committed == (capacity == 2),
                    "cancelled waiter cannot consume later broadcast");
            }
            if (b != nullptr)
            {
                check(pool.finish(b), "remaining waiter received broadcast");
            }
            size_t released = 1;
            const SemaphoreResult maintained = pool.maintain(released);
            const SemaphorePoolStats recovered = pool.statistics();
            check(maintained.status == SEMAPHORE_OK && released == 0 && recovered.capacity == capacity &&
                    recovered.freeCapacity == capacity && recovered.retiredCapacity == 0 && recovered.reservedCapacity == 0,
                "all records recovered after paused waiter leaves");
            check(pool.begin(a).status == SEMAPHORE_OK, "first record reusable");
            if (capacity == 2)
            {
                check(pool.begin(b).status == SEMAPHORE_OK && a != b, "second reusable record is distinct");
                check(!pool.finish(b), "cancel reused second slot");
            }
            check(!pool.finish(a), "cancel reused first slot");
        }
#else
        return false;
#endif
    }
    else if (id == 78)
    {
#if (!defined(_WIN32) && !defined(__EMSCRIPTEN__)) || defined(SEMAPHORE_TEST_POSIX_NAME)
        Semaphore owner, opener, joiner, replacement, fresh;
#ifdef SEMAPHORE_TEST_POSIX_NAME
        // 兼容等待后端在构造时创建事件，前后基线必须包含相同的一组实例。
        DWORD handlesBefore = 0;
        check(SemaphoreTestPosixNameHandles() == 0, "name fixture initially empty after runtime warmup");
        check(::GetProcessHandleCount(::GetCurrentProcess(), &handlesBefore) != FALSE, "name fixture initial handles");
#endif
        const std::string logicalName = name(id);
        check(owner.createProcessResult(logicalName, 2).status == SEMAPHORE_OK &&
                opener.openProcessResult(logicalName).status == SEMAPHORE_OK &&
                joiner.createProcessResult(logicalName, 2).status == SEMAPHORE_OK,
            "create owner and non-owning references");
        check(!opener.unlinkProcessName() && !joiner.unlinkProcessName(), "only exclusive creator can unlink");
        check(owner.unlinkProcessName() && !owner.unlinkProcessName(), "unlink consumes owner right exactly once");
        check(replacement.createProcessResult(logicalName, 2).status == SEMAPHORE_OK,
            "new generation reuses detached name");
        check(!opener.unlinkProcessName() && !joiner.unlinkProcessName() && !owner.unlinkProcessName(),
            "old references cannot unlink replacement generation");
        check(fresh.openProcessResult(logicalName).status == SEMAPHORE_OK, "replacement name remains discoverable");
        check(owner.processSignalResult().committed && ProcessEmpty(fresh) && opener.processWait(0) && ProcessEmpty(opener),
            "old references retain old counter");
        check(replacement.processSignalResult().committed && ProcessEmpty(opener) && fresh.processWait(0) && ProcessEmpty(fresh),
            "replacement counter stays separate");
        check(owner.closeProcessResult().status == SEMAPHORE_OK &&
                opener.closeProcessResult().status == SEMAPHORE_OK && joiner.closeProcessResult().status == SEMAPHORE_OK,
            "old generation close cannot remove new name");
        check(owner.openProcessResult(logicalName).status == SEMAPHORE_OK, "new name survives old close");
        check(replacement.closeProcessResult().status == SEMAPHORE_OK &&
                processMissing(opener, logicalName),
            "new owner alone removes new name");
        check(fresh.processSignalResult().committed && owner.processWait(0), "unlinked live references remain usable");
        check(owner.closeProcessResult().status == SEMAPHORE_OK && fresh.closeProcessResult().status == SEMAPHORE_OK,
            "all generations release resources");
#ifdef SEMAPHORE_TEST_POSIX_NAME
        DWORD handlesAfter = 0;
        check(SemaphoreTestPosixNameHandles() == 0, "all fixture owned native handles returned");
        check(::GetProcessHandleCount(::GetCurrentProcess(), &handlesAfter) != FALSE, "name fixture final handles");
        std::printf("NAME_HANDLES before=%lu after=%lu fixture=0\n", handlesBefore, handlesAfter);
        check(handlesAfter == handlesBefore, "all name fixture handles returned");
#endif
#else
        return false;
#endif
    }
    else if (id == 65)
    {
        for (int32_t prepared = 0; prepared < 4; ++prepared)
        {
            Semaphore request, reply;
            check(((prepared & 1) == 0 || request.prepareSignalAndWait().status == SEMAPHORE_OK) &&
                    ((prepared & 2) == 0 || reply.prepareSignalAndWait().status == SEMAPHORE_OK),
                "contended combined preparation");
            std::atomic<int32_t> accepted(0), replied(0);
            SemaphoreTestThreads threads;
            for (int32_t i = 0; i < 4; ++i)
            {
                threads.start(
                    /** 执行并发组合计数的线程步骤，捕获状态必须活到线程回收
                    */
                    [&]()
                    {
                        for (int32_t n = 0; n < 500; ++n)
                        {
                            check(request.wait(5000), "contended request");
                            accepted.fetch_add(1);
                            check(reply.signal(), "contended reply publication");
                        }
                    });
                threads.start(
                    /** 执行并发组合计数的线程步骤，捕获状态必须活到线程回收
                    */
                    [&]()
                    {
                        for (int32_t n = 0; n < 500; ++n)
                        {
                            const SemaphoreSignalWaitResult result = request.signalAndWaitResult(reply, 5000);
                            check(result.status == SEMAPHORE_OK && result.signalState == SEMAPHORE_COMMIT_DONE &&
                                    result.waitState == SEMAPHORE_COMMIT_DONE,
                                "contended combined reply");
                            replied.fetch_add(1);
                        }
                    });
            }
            threads.join();
            check(accepted.load() == 2000 && replied.load() == 2000 && SemaphoreTests::countEmpty(request) && SemaphoreTests::countEmpty(reply),
                "combined concurrency neither loses nor duplicates permits");
        }
    }
    else
    {
        throw std::runtime_error("Missing native test dispatch");
    }
    return true;
}