#include "Semaphore.h"
#include "SemaphoreProcessMemory.h"
#include "SemaphoreDeadline.h"
#include "SemaphoreCount.h"
#include "SemaphoreRetry.h"
#include <system_error>
#include <new>
#include <stdexcept>
#ifdef _WIN32
#include <Windows.h>
#else
#include <semaphore.h>
#include <fcntl.h>
#include <cerrno>
#include <time.h>
#ifdef SEMAPHORE_SHARED_COUNTER
#include <unistd.h>
#endif
#endif

// 编译期核实当前工具链的位保持整数转换；不生成运行期断言或终止路径。
static_assert(static_cast<int64_t>(UINT64_MAX) == -1 &&
    static_cast<int64_t>(uint64_t(1) << 63) == (-INT64_MAX - 1), "Semaphore requires bit-preserving integer conversion");

Semaphore::Semaphore() :
m_count(0),
m_eventPool(nullptr),
m_countPool(nullptr),
m_processSemaphore(nullptr),
m_processCreated(false)
{
    if (!m_count.is_lock_free() || !m_eventPool.is_lock_free() || !m_countPool.is_lock_free())
    {
        m_wake.failInitialization(SEMAPHORE_UNSUPPORTED);
    }
}

Semaphore::Semaphore(const SemaphoreConfig& config) : Semaphore()
{
    m_policy = config.waitPolicy();
    SemaphoreResult result = initializationResult();
    const SemaphorePoolConfig* events = config.eventPool();
    const SemaphorePoolConfig* counts = config.countPool();
    // 两池都启用时优先检查第二池，不能因第一池的申请或回调复制掩盖第二池的非法参数。
    if (result.status == SEMAPHORE_OK && events != nullptr && counts != nullptr && !counts->valid())
    {
        result = SemaphoreResult(SEMAPHORE_INVALID);
    }
    if (result.status == SEMAPHORE_OK && events != nullptr)
    {
        result = configureEventPool(*events);
    }
    if (result.status == SEMAPHORE_OK && counts != nullptr)
    {
        result = configureCountPool(*counts);
    }
    if (result.status != SEMAPHORE_OK)
    {
        delete m_eventPool.exchange(nullptr);
        m_wake.failInitialization(result.status, result.nativeError);
    }
}

SemaphoreWaitPolicy Semaphore::waitPolicy() const
{
    return m_policy;
}

SemaphoreResult Semaphore::initializationResult() const
{
    return m_wake.initializationResult();
}

Semaphore::~Semaphore()
{
    delete m_eventPool.load();
    SemaphoreCount* countPool = m_countPool.load();
    if (countPool != nullptr)
    {
        countPool->clear(m_count);
        delete countPool;
    }
    if ((m_processSemaphore != nullptr || m_processMemory || m_processCreated) &&
        closeProcessResult().status != SEMAPHORE_OK)
    {
        SemaphoreWake::recordCleanupFailure();
    }
}

bool Semaphore::signal()
{
    if (m_wake.initializationStatus() != SEMAPHORE_OK)
    {
        return false;
    }
    uint64_t count = m_count.load();
    const uint64_t next = count + 1;
    // 只尝试普通积存；竞争、大计数和等待链交给通用重试路径。
    if (static_cast<int64_t>(next) < 0 || !m_count.compare_exchange_strong(count, next))
    {
        return signalSlow(false);
    }
    // 发布后再读登记数，与等待方先登记再检查许可组成顺序一致的握手。
    if (m_wake.hasWaiters())
    {
        return signalSlow(true);
    }
    return true;
}

SemaphoreResult Semaphore::trySignal(bool retryContention, bool retryCapacity)
{
    return publishWithRetry(false, retryContention, retryCapacity);
}

/** 只在未提交时决定是否按调用方允许的原因重试，容量错误会打断连续竞争
@param [in,out] result 当前发布结果，退避失败时改为退避错误
@param [in] retryContention 是否允许重试竞争
@param [in] capacityFailure 本入口是否允许为当前容量错误重试
@param [in,out] contention 本阶段连续竞争轮次
@param [in,out] capacity 本次发布累计容量轮次
@param [in] policy 实例的只读退避参数
@return 需要重新尝试发布时为真
*/
static bool RetryPublication(SemaphoreResult& result, bool retryContention, bool capacityFailure,
    uint32_t& contention, uint32_t& capacity, const SemaphoreWaitPolicy& policy)
{
    if (result.status == SEMAPHORE_BUSY && retryContention)
    {
        SemaphoreRetry::contention(contention, policy);
        return true;
    }
    if (!capacityFailure)
    {
        return false;
    }
    contention = 0;
    const SemaphoreResult waited = SemaphoreRetry::capacity(capacity, policy.m_capacityAttempts, policy.m_capacitySleep);
    if (waited.status != SEMAPHORE_OK)
    {
        result = waited;
        return false;
    }
    return true;
}

SemaphoreResult Semaphore::publishWithRetry(bool process, bool retryContention, bool retryCapacity)
{
    uint32_t contention = 0;
    uint32_t capacity = 0;
    for (;;)
    {
        // 每轮先离开计数池读者保护，再重试或休眠，允许退役记录回收。
        SemaphoreResult result = process ? publishProcess() : publishCount(true);
        const bool capacityFailure = retryCapacity && (result.status == SEMAPHORE_OVERFLOW ||
            (!process && (result.status == SEMAPHORE_CAPACITY || result.status == SEMAPHORE_RETRY)));
        if (result.committed || !RetryPublication(result, retryContention, capacityFailure, contention, capacity, m_policy))
        {
            return result;
        }
    }
}

SemaphoreResult Semaphore::publishCount(bool notify)
{
    if (m_wake.initializationStatus() != SEMAPHORE_OK)
    {
        return m_wake.initializationResult();
    }
    uint64_t count = m_count.load();
    const uint64_t next = count + 1;
    // 地址编码和超出普通范围的计数都由计数池处理。
    if (static_cast<int64_t>(next) >= 0)
    {
        if (m_count.compare_exchange_strong(count, next))
        {
            SemaphoreResult result = notify ? m_wake.notify() : SemaphoreResult();
            result.committed = true;
            return result;
        }
        // 即使竞争者刚好把计数推到大计数或登记链，也必须先让外层核对重试开关和期限。
        return SemaphoreResult(SEMAPHORE_BUSY);
    }
    SemaphoreCount* pool = nullptr;
    const SemaphoreResult prepared = prepareCountPool(pool);
    return prepared.status == SEMAPHORE_OK ? pool->signal(m_count, m_wake, notify) : prepared;
}

SemaphoreResult Semaphore::publishForWait(const SemaphoreDeadline& deadline, bool process, bool notify)
{
    uint32_t contention = 0;
    do
    {
        const SemaphoreResult result = process ? publishProcess() : publishCount(notify);
        if (result.status != SEMAPHORE_BUSY || result.committed)
        {
            return result;
        }
        if (deadline.remaining() == 0)
        {
            break;
        }
        SemaphoreRetry::contention(contention, m_policy);
    } while (deadline.remaining() != 0);
    return SemaphoreResult(SEMAPHORE_TIMEOUT);
}

// 将结果构造和重试循环留在慢路径，避免普通发布为了冷分支建立较大的栈帧。
#ifdef _MSC_VER
__declspec(noinline)
#elif defined(__GNUC__)
__attribute__((noinline))
#endif
bool Semaphore::signalSlow(bool committed)
{
    if (committed)
    {
        // 快路径只判是否需要进入此处。提示前复查人数，过滤期间已离开的等待者；
        // 尤其在 Apple 共享提示后端，沿用较早的峰值会多发可积存的系统提示。
        m_wake.notify();
        return true; // 提示失败不能撤销已发布许可，也不能使调用方误判为可重发。
    }
    return trySignal(true, true).committed;
}

// 普通bool等待只需要提交位，完整Result及慢等待调用所需空间不占用热路径栈帧。
#ifdef _MSC_VER
__declspec(noinline)
#elif defined(__GNUC__)
__attribute__((noinline))
#endif
bool Semaphore::waitCountCommitted(bool infinite, uint32_t timeout, bool observedEmpty)
{
    const SemaphoreDeadline deadline(infinite, timeout);
    return waitCountRegistered(deadline, observedEmpty).committed;
}

bool Semaphore::wait()
{
    return waitCountQuick(true, 0);
}

bool Semaphore::wait(uint32_t timeout)
{
    return waitCountQuick(false, timeout);
}

SemaphoreResult Semaphore::waitResult()
{
    return waitCount(true, 0);
}

SemaphoreResult Semaphore::waitResult(uint32_t timeout)
{
    return waitCount(false, timeout);
}

void Semaphore::reset()
{
    // 外部静止；系统中即使有旧提示，也不再代表许可或事件。
    SemaphoreCount* pool = m_countPool.load();
    if (pool != nullptr)
    {
        pool->clear(m_count);
    }
    else
    {
        m_count.store(0);
    }
}

bool Semaphore::event()
{
    const SemaphoreResult result = tryEvent(false, true, true);
    return result.committed || result.status == SEMAPHORE_OK;
}

bool Semaphore::eventAll()
{
    const SemaphoreResult result = tryEvent(true, true, true);
    return result.committed || result.status == SEMAPHORE_OK;
}

SemaphoreResult Semaphore::tryEvent(bool all, bool retryContention, bool retryCapacity)
{
    if (m_wake.initializationStatus() != SEMAPHORE_OK)
    {
        return m_wake.initializationResult();
    }
    // 池的替换和等待后端的切换都要求外部静止，取得非空池后可在本次重试中复用。
    SemaphoreEventPool* pool = m_eventPool.load();
    if (pool == nullptr)
    {
        return SemaphoreResult();
    }
    const bool direct = m_wake.canWaitAddress();
    uint32_t contention = 0;
    uint32_t capacity = 0;
    for (;;)
    {
        SemaphoreResult result = pool->notify(all, direct ? &m_wake : nullptr);
        if (result.committed)
        {
            if (!direct && result.status == SEMAPHORE_OK)
            {
                // 共享提示无法选择具体接收者，单发也要让已交付的目标有机会立即重查。
                const SemaphoreResult woke = m_wake.notify();
                result.status = woke.status;
                result.nativeError = woke.nativeError;
            }
            return result;
        }
        const bool capacityFailure = retryCapacity && result.status == SEMAPHORE_CAPACITY;
        if (!RetryPublication(result, retryContention, capacityFailure, contention, capacity, m_policy))
        {
            return result;
        }
    }
}

bool Semaphore::eventWait()
{
    return eventWaitResult().committed;
}

bool Semaphore::eventWait(int32_t timeout)
{
    return eventWaitResult(timeout).committed;
}

SemaphoreResult Semaphore::eventWaitResult()
{
    return waitEvent(true, 0);
}

SemaphoreResult Semaphore::eventWaitResult(int32_t timeout)
{
    if (timeout <= 0)
    {
        return SemaphoreResult(SEMAPHORE_TIMEOUT);
    }
    return waitEvent(false, static_cast<uint32_t>(timeout));
}

/** 在私有候选上完成配置复制和初始分配。成功前不改变活动池。
@param [out] candidate 由调用方持有，失败时自动清理
@param [in] config 两种等待记录池共用的容量和策略
@return 初始化状态，配置复制异常按参数、分配、系统和其他策略错误区分
*/
template <typename Pool>
static SemaphoreResult CreatePool(std::unique_ptr<Pool>& candidate, const SemaphorePoolConfig& config)
{
    try
    {
        candidate.reset(new (std::nothrow) Pool(config));
        return candidate ? candidate->initializationResult() : SemaphoreResult(SEMAPHORE_NO_MEMORY);
    }
    catch (const std::bad_alloc&)
    {
        return SemaphoreResult(SEMAPHORE_NO_MEMORY);
    }
    catch (const std::invalid_argument&)
    {
        return SemaphoreResult(SEMAPHORE_INVALID);
    }
    catch (const std::system_error& error)
    {
        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, error.code().value());
    }
    catch (...)
    {
        return SemaphoreResult(SEMAPHORE_POLICY);
    }
}

/** 外部静止时替换一个池。候选失败保留原池。
@param [in,out] slot 实例持有的池指针
@param [in] config 待应用的参数
@return 本次配置结果
*/
template <typename Pool>
static SemaphoreResult ReplacePool(std::atomic<Pool*>& slot, const SemaphorePoolConfig& config)
{
    // 在申请对象和复制策略之前校验，拒绝非法配置时不接触上层回调。
    if (!config.valid())
    {
        return SemaphoreResult(SEMAPHORE_INVALID);
    }
    std::unique_ptr<Pool> candidate;
    const SemaphoreResult result = CreatePool(candidate, config);
    if (result.status == SEMAPHORE_OK)
    {
        delete slot.exchange(candidate.release());
    }
    return result;
}

/** 首次并发登记时按需创建默认池，竞争失败者回收自己的候选并借用胜出者。
@param [in,out] slot 实例持有的池指针
@param [out] pool 成功后取得的池，外部静止前保持有效
@return 建池或复用已有池的结果
*/
template <typename Pool>
static SemaphoreResult PreparePool(std::atomic<Pool*>& slot, Pool*& pool)
{
    pool = slot.load();
    if (pool != nullptr)
    {
        return SemaphoreResult();
    }
    std::unique_ptr<Pool> candidate;
    const SemaphoreResult result = CreatePool(candidate, SemaphorePoolConfig());
    if (result.status == SEMAPHORE_OK && slot.compare_exchange_strong(pool, candidate.get()))
    {
        pool = candidate.release();
    }
    else if (result.status == SEMAPHORE_NO_MEMORY)
    {
        // 惰性建池的私有候选分配失败时，另一线程可能已经发布了可用池。
        pool = slot.load();
        if (pool != nullptr)
        {
            return SemaphoreResult();
        }
    }
    return result;
}

SemaphoreResult Semaphore::configureEventPool(const SemaphorePoolConfig& config)
{
    return ReplacePool(m_eventPool, config);
}

SemaphoreResult Semaphore::maintainEventPool(size_t& released)
{
    SemaphoreEventPool* pool = m_eventPool.load();
    released = 0;
    return pool != nullptr ? pool->maintain(released) : SemaphoreResult();
}

SemaphorePoolStats Semaphore::eventPoolStatistics() const
{
    SemaphoreEventPool* pool = m_eventPool.load();
    if (pool != nullptr)
    {
        return pool->statistics();
    }
    const SemaphorePoolStats empty = {};
    return empty;
}

SemaphoreResult Semaphore::configureCountPool(const SemaphorePoolConfig& config)
{
    if (m_count.load() != 0)
    {
        return SemaphoreResult(SEMAPHORE_INVALID);
    }
    return ReplacePool(m_countPool, config);
}

SemaphoreResult Semaphore::maintainCountPool(size_t& released)
{
    SemaphoreCount* pool = m_countPool.load();
    released = 0;
    return pool != nullptr ? pool->maintain(released) : SemaphoreResult();
}

SemaphorePoolStats Semaphore::countPoolStatistics() const
{
    SemaphoreCount* pool = m_countPool.load();
    if (pool != nullptr)
    {
        return pool->statistics();
    }
    const SemaphorePoolStats empty = {};
    return empty;
}

bool Semaphore::setProcessDirectory(const std::string& directory)
{
#if defined(SEMAPHORE_SHARED_COUNTER) && !defined(_WIN32)
    if (SemaphoreProcessMemory::directorySealed().load())
    {
        return !directory.empty() && directory == SemaphoreProcessMemory::directory();
    }
    const int32_t descriptor = SemaphoreProcessMemory::openDirectory(directory);
    if (descriptor < 0)
    {
        return false;
    }
    if (::close(descriptor) != 0)
    {
        SemaphoreWake::recordCleanupFailure();
        return false;
    }
    try
    {
        SemaphoreProcessMemory::directory() = directory;
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
    return true;
#else
    return directory.empty();
#endif
}

void Semaphore::createProcessSemaphore(const std::string& name, int32_t signalCount)
{
    // 保留旧void接口的探测式用途；新接入用逐调用结果，不据void返回判断成功。
    createProcessResult(name, signalCount);
}

SemaphoreResult Semaphore::createProcessResult(const std::string& name, int32_t signalCount)
{
    return signalCount > 0 ? connectProcess(name, signalCount) : SemaphoreResult(SEMAPHORE_INVALID);
}

void Semaphore::openProcessSemaphore(const std::string& name)
{
    openProcessResult(name);
}

bool Semaphore::tryOpenProcessSemaphore(const std::string& name)
{
    return openProcessResult(name).status == SEMAPHORE_OK;
}

SemaphoreResult Semaphore::openProcessResult(const std::string& name)
{
    // 保持旧流程：已打开的对象不因再次open改变其连接和所有权。
    return m_processSemaphore != nullptr ? SemaphoreResult() : connectProcess(name, 0);
}

void Semaphore::closeProcessSemaphore()
{
    if (closeProcessResult().status != SEMAPHORE_OK)
    {
        SemaphoreWake::recordCleanupFailure();
    }
}

SemaphoreResult Semaphore::closeProcessResult()
{
#ifdef SEMAPHORE_SHARED_COUNTER
    if (m_processMemory)
    {
        const SemaphoreResult result = m_processMemory->close();
        if (result.status != SEMAPHORE_OK)
        {
            m_processSemaphore = nullptr;
            return result;
        }
        m_processMemory.reset();
    }
#elif defined(_WIN32)
    if (m_processSemaphore != nullptr && !::CloseHandle(m_processSemaphore))
    {
        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, static_cast<int32_t>(::GetLastError()));
    }
#elif !defined(__EMSCRIPTEN__)
    SemaphoreResult closed;
    if (m_processCreated && !m_processName.empty() && !unlinkProcessName())
    {
        closed = SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
    }
    if (m_processSemaphore != nullptr && ::sem_close(static_cast<sem_t*>(m_processSemaphore)) != 0)
    {
        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
    }
    if (closed.status != SEMAPHORE_OK)
    {
        // 本地引用已释放，保留撤名责任供显式重试。
        m_processSemaphore = nullptr;
        return closed;
    }
    m_processName.clear();
#endif
    m_processSemaphore = nullptr;
    return SemaphoreResult();
}

bool Semaphore::unlinkProcessName()
{
#ifdef SEMAPHORE_SHARED_COUNTER
    if (!m_processMemory)
    {
        return false;
    }
    const SemaphoreResult result = m_processMemory->unlinkName();
    if (result.committed && result.status != SEMAPHORE_OK)
    {
        SemaphoreWake::recordCleanupFailure();
    }
    return result.status == SEMAPHORE_OK || result.committed;
#elif defined(_WIN32) || defined(__EMSCRIPTEN__)
    return false;
#else
    if (!m_processCreated || m_processName.empty())
    {
        return false;
    }
    // 只有独占创建者可撤名；打开者和同名加入者不能删除本代或后来重建的名称。
    if (::sem_unlink(m_processName.c_str()) != 0 && errno != ENOENT)
    {
        return false;
    }
    // 一次撤名权已消耗；旧引用不能随后再删除同名新代。
    m_processCreated = false;
    m_processName.clear();
    return true;
#endif
}

bool Semaphore::processSignal()
{
    return tryProcessSignalResult(true, true).committed;
}

int32_t Semaphore::tryProcessSignal(bool retryContention, bool retryCapacity)
{
    const SemaphoreResult result = tryProcessSignalResult(retryContention, retryCapacity);
    return result.committed ? 0 : (result.status == SEMAPHORE_OVERFLOW ? 1 :
        (result.status == SEMAPHORE_BUSY ? 2 : -1));
}

SemaphoreResult Semaphore::processSignalResult()
{
    return tryProcessSignalResult(true, true);
}

SemaphoreResult Semaphore::tryProcessSignalResult(bool retryContention, bool retryCapacity)
{
    return publishWithRetry(true, retryContention, retryCapacity);
}

SemaphoreResult Semaphore::publishProcess()
{
#ifdef __EMSCRIPTEN__
    return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
#else
    if (m_processSemaphore == nullptr)
    {
        return SemaphoreResult(SEMAPHORE_NOT_OPEN);
    }
#ifdef SEMAPHORE_SHARED_COUNTER
    int32_t* words = static_cast<int32_t*>(m_processSemaphore);
    const int32_t limit = SemaphoreProcessMemory::load(words + 1);
    int32_t count = SemaphoreProcessMemory::load(words);
    if (limit > 0 && count >= 0 && count < limit)
    {
        if (SemaphoreProcessMemory::compareExchange(words, count, count + 1))
        {
            return SemaphoreResult(SEMAPHORE_OK, true);
        }
        if (count >= 0 && count < limit)
        {
            return SemaphoreResult(SEMAPHORE_BUSY);
        }
    }
    return SemaphoreResult(limit > 0 && count == limit ? SEMAPHORE_OVERFLOW : SEMAPHORE_INVALID);
#elif defined(_WIN32)
    if (::ReleaseSemaphore(m_processSemaphore, 1, nullptr))
    {
        return SemaphoreResult(SEMAPHORE_OK, true);
    }
    const DWORD error = ::GetLastError();
    return SemaphoreResult(error == ERROR_TOO_MANY_POSTS ? SEMAPHORE_OVERFLOW : SEMAPHORE_SYSTEM_ERROR, false,
        error == ERROR_TOO_MANY_POSTS ? 0 : static_cast<int32_t>(error));
#else
    if (::sem_post(static_cast<sem_t*>(m_processSemaphore)) == 0)
    {
        return SemaphoreResult(SEMAPHORE_OK, true);
    }
    const int32_t error = errno;
    return SemaphoreResult(
        error == EOVERFLOW ? SEMAPHORE_OVERFLOW : SEMAPHORE_SYSTEM_ERROR, false, error == EOVERFLOW ? 0 : error);
#endif
#endif
}

void Semaphore::processWait()
{
    processWaitResult(-1);
}

bool Semaphore::processWait(int32_t timeout)
{
    return processWaitResult(timeout).status == SEMAPHORE_OK;
}

SemaphoreResult Semaphore::processWaitResult(int32_t timeout)
{
    if (timeout < -1)
    {
        return SemaphoreResult(SEMAPHORE_INVALID);
    }
#ifdef __EMSCRIPTEN__
    return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
#else
    if (m_processSemaphore == nullptr)
    {
        return SemaphoreResult(SEMAPHORE_NOT_OPEN);
    }
#if defined(_WIN32) && !defined(SEMAPHORE_SHARED_COUNTER)
    const DWORD waited =
        ::WaitForSingleObject(m_processSemaphore, timeout == -1 ? INFINITE : static_cast<DWORD>(timeout));
    if (waited == WAIT_OBJECT_0)
    {
        return SemaphoreResult(SEMAPHORE_OK, true);
    }
    return SemaphoreResult(waited == WAIT_TIMEOUT ? SEMAPHORE_TIMEOUT : SEMAPHORE_SYSTEM_ERROR, false,
        waited == WAIT_TIMEOUT ? 0 : static_cast<int32_t>(::GetLastError()));
#else
    const SemaphoreDeadline deadline(timeout < 0, timeout < 0 ? 0 : static_cast<uint32_t>(timeout));
    return waitProcess(deadline, timeout < 0);
#endif
#endif
}

uint32_t Semaphore::cleanupFailures()
{
    return SemaphoreWake::cleanupFailures();
}

SemaphoreResult Semaphore::prepareSignalAndWait()
{
    return m_wake.prepareSignalAndWait();
}

SemaphoreSignalWaitResult Semaphore::signalAndWaitResult(Semaphore& waitOn)
{
    return signalAndWaitLocal(waitOn, true, 0);
}

SemaphoreSignalWaitResult Semaphore::signalAndWaitResult(Semaphore& waitOn, uint32_t timeout)
{
    return signalAndWaitLocal(waitOn, false, timeout);
}

SemaphoreSignalWaitResult Semaphore::processSignalAndWaitResult(Semaphore& waitOn, int32_t timeout)
{
    if (timeout < -1)
    {
        return SemaphoreSignalWaitResult(SEMAPHORE_INVALID);
    }
#ifdef __EMSCRIPTEN__
    return SemaphoreSignalWaitResult(SEMAPHORE_UNSUPPORTED);
#else
    // 两端同时预检，目标未打开时不能先把请求发出去。
    if (m_processSemaphore == nullptr || waitOn.m_processSemaphore == nullptr)
    {
        return SemaphoreSignalWaitResult(SEMAPHORE_NOT_OPEN);
    }
#if defined(_WIN32) && !defined(SEMAPHORE_SHARED_COUNTER)
    DWORD waited = ::SignalObjectAndWait(
        m_processSemaphore, waitOn.m_processSemaphore, timeout < 0 ? INFINITE : static_cast<DWORD>(timeout), FALSE);
    DWORD error = waited == WAIT_FAILED ? ::GetLastError() : 0;
    if (waited == WAIT_OBJECT_0)
    {
        return SemaphoreSignalWaitResult(SEMAPHORE_OK, SEMAPHORE_COMMIT_DONE, SEMAPHORE_COMMIT_DONE);
    }
    if (waited == WAIT_TIMEOUT)
    {
        return SemaphoreSignalWaitResult(SEMAPHORE_TIMEOUT, SEMAPHORE_COMMIT_DONE, SEMAPHORE_COMMIT_NONE);
    }
    if (waited == WAIT_FAILED && error == ERROR_TOO_MANY_POSTS)
    {
        return SemaphoreSignalWaitResult(SEMAPHORE_OVERFLOW);
    }
    // 文档没有给其他失败的阶段承诺；不得伪造“未发出，可重试”，也不自动重复调用。
    return SemaphoreSignalWaitResult(SEMAPHORE_SYSTEM_ERROR, SEMAPHORE_COMMIT_UNKNOWN, SEMAPHORE_COMMIT_UNKNOWN,
        static_cast<int32_t>(error != 0 ? error : ERROR_GEN_FAILURE));
#else
    const SemaphoreDeadline deadline(timeout < 0, timeout < 0 ? 0 : static_cast<uint32_t>(timeout));
    const SemaphoreResult sent = publishForWait(deadline, true, true);
    if (sent.status != SEMAPHORE_OK)
    {
        return SemaphoreSignalWaitResult(sent.status, sent.committed ? SEMAPHORE_COMMIT_DONE : SEMAPHORE_COMMIT_NONE,
            SEMAPHORE_COMMIT_NONE, sent.nativeError);
    }
    const SemaphoreResult received = waitOn.waitProcess(deadline, timeout < 0);
    return SemaphoreSignalWaitResult(received.status, SEMAPHORE_COMMIT_DONE,
        received.committed ? SEMAPHORE_COMMIT_DONE : SEMAPHORE_COMMIT_NONE, received.nativeError);
#endif
#endif
}

SemaphoreResult Semaphore::connectProcess(const std::string& name, int32_t signalCount)
{
    if (m_processSemaphore != nullptr || m_processMemory || m_processCreated || !validProcessName(name))
    {
        return SemaphoreResult(SEMAPHORE_INVALID);
    }
    try
    {
#ifdef SEMAPHORE_SHARED_COUNTER
#ifndef _WIN32
        // 仅首次合法建连封存有效目录。缺少目录允许补设，分配或打开失败均不得改换已有路径。
        if (SemaphoreProcessMemory::directory().empty())
        {
            return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, EINVAL);
        }
        std::atomic<bool>& sealed = SemaphoreProcessMemory::directorySealed();
        if (!sealed.load())
        {
            sealed.store(true);
        }
#endif
        std::unique_ptr<SemaphoreProcessMemory> candidate(new (std::nothrow) SemaphoreProcessMemory);
        if (!candidate)
        {
            return SemaphoreResult(SEMAPHORE_NO_MEMORY);
        }
        const SemaphoreResult result = candidate->open(name, signalCount);
        if (result.status != SEMAPHORE_OK)
        {
            return result;
        }
        m_processSemaphore = candidate->m_words;
        m_processMemory.swap(candidate);
#elif defined(_WIN32)
        m_processSemaphore = signalCount > 0
            ? ::CreateSemaphoreA(nullptr, 0, signalCount, name.c_str())
            : ::OpenSemaphoreA(SEMAPHORE_MODIFY_STATE | SYNCHRONIZE, FALSE, name.c_str());
        if (m_processSemaphore == nullptr)
        {
            return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, static_cast<int32_t>(::GetLastError()));
        }
#elif defined(__EMSCRIPTEN__)
        return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
#else
        // 所有可能抛异常的字符串工作先于取得原生引用。
        m_processName = "/" + name;
        sem_t* value = signalCount > 0 ? ::sem_open(m_processName.c_str(), O_CREAT | O_EXCL, 0600, 0)
                                      : ::sem_open(m_processName.c_str(), 0);
        m_processCreated = signalCount > 0 && value != SEM_FAILED;
        if (signalCount > 0 && value == SEM_FAILED && errno == EEXIST)
        {
            value = ::sem_open(m_processName.c_str(), 0);
        }
        if (value == SEM_FAILED)
        {
            const int32_t error = errno;
            m_processName.clear();
            return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, error);
        }
        m_processSemaphore = value;
#endif
    }
    catch (const std::bad_alloc&)
    {
        return SemaphoreResult(SEMAPHORE_NO_MEMORY);
    }
    catch (const std::length_error&)
    {
        return SemaphoreResult(SEMAPHORE_INVALID);
    }
    return SemaphoreResult();
}

SemaphoreResult Semaphore::waitProcess(const SemaphoreDeadline& deadline, bool infinite)
{
#if defined(__EMSCRIPTEN__) || (defined(_WIN32) && !defined(SEMAPHORE_SHARED_COUNTER))
    (void)deadline;
    (void)infinite;
    return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
#else
    for (;;)
    {
#ifdef SEMAPHORE_SHARED_COUNTER
        int32_t* words = static_cast<int32_t*>(m_processSemaphore);
        const int32_t maximum = SemaphoreProcessMemory::load(words + 1);
        int32_t count = SemaphoreProcessMemory::load(words);
        if (maximum <= 0 || count < 0 || count > maximum)
        {
            return SemaphoreResult(SEMAPHORE_INVALID);
        }
        uint32_t contention = 0;
        while (count > 0)
        {
            if (SemaphoreProcessMemory::compareExchange(words, count, count - 1))
            {
                return SemaphoreResult(SEMAPHORE_OK, true);
            }
            if (!infinite && deadline.remaining() == 0)
            {
                return SemaphoreResult(SEMAPHORE_TIMEOUT);
            }
            // 失败的比较已取得当前值。无许可时直接转入有界睡眠，仍有竞争才退让。
            if (count < 0 || count > maximum)
            {
                return SemaphoreResult(SEMAPHORE_INVALID);
            }
            if (count == 0)
            {
                break;
            }
            SemaphoreRetry::contention(contention, m_policy);
            if (!infinite && deadline.remaining() == 0)
            {
                return SemaphoreResult(SEMAPHORE_TIMEOUT);
            }
        }
#else
        const int32_t result = infinite ? ::sem_wait(static_cast<sem_t*>(m_processSemaphore))
                                       : ::sem_trywait(static_cast<sem_t*>(m_processSemaphore));
        if (result == 0)
        {
            return SemaphoreResult(SEMAPHORE_OK, true);
        }
        const int32_t error = errno;
        if (error != EINTR && error != EAGAIN)
        {
            return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, error);
        }
        if (infinite)
        {
            continue;
        }
#endif
        // 按实例配置的移动端或桌面POSIX间隔补查，EINTR也不重置总预算。
#ifdef SEMAPHORE_SHARED_COUNTER
        const uint32_t maximumSlice = m_policy.m_mobileSlice;
#else
        const uint32_t maximumSlice = m_policy.m_posixSlice;
#endif
        const uint32_t slice = deadline.remaining(maximumSlice);
        if (slice == 0)
        {
            return SemaphoreResult(SEMAPHORE_TIMEOUT);
        }
        struct timespec pause = {};
        pause.tv_nsec = static_cast<long>(slice) * 1000000;
        if (::nanosleep(&pause, nullptr) != 0 && errno != EINTR)
        {
            return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, errno);
        }
    }
#endif
}

SemaphoreResult Semaphore::prepareCountPool(SemaphoreCount*& pool)
{
    return PreparePool(m_countPool, pool);
}

SemaphoreResult Semaphore::prepareEventPool(SemaphoreEventPool*& pool)
{
    return PreparePool(m_eventPool, pool);
}

SemaphoreResult Semaphore::waitCount(bool infinite, uint32_t timeout)
{
    if (m_wake.initializationStatus() != SEMAPHORE_OK)
    {
        return m_wake.initializationResult();
    }
    // 正超时从登记路径的首次消费前开始计时，避免首次竞争失败后重新取得完整预算。
    uint64_t observed = 0;
    if (timeout == 0 && consumeCount(&observed))
    {
        return SemaphoreResult(SEMAPHORE_OK, true);
    }
    if (!infinite && timeout == 0)
    {
        // Result 入口保留首次未取得许可后的最后一次探测，可消费两次观察之间到达的许可。
        return probeCount();
    }
    const SemaphoreDeadline deadline(infinite, timeout);
    return waitCountRegistered(deadline, infinite && observed == 0);
}

SemaphoreResult Semaphore::probeCount()
{
    uint64_t state = 0;
    if (consumeCount(&state))
    {
        return SemaphoreResult(SEMAPHORE_OK, true);
    }
    if (state <= (UINT64_MAX >> 1) || (state & 1) == 0)
    {
        return SemaphoreResult(SEMAPHORE_TIMEOUT);
    }
    SemaphoreEventRecord* unused = nullptr;
    const SemaphoreDeadline probeDeadline(false, 0);
    return m_countPool.load()->begin(m_count, unused, true, &probeDeadline);
}

SemaphoreResult Semaphore::waitCountRegistered(const SemaphoreDeadline& deadline, bool observedEmpty)
{
    // 无限等待刚观察到零时，直接进入登记路径。登记后仍复查许可，避免漏掉这段间隙内的发布。
    // 若首次消费因竞争失败或看到记录编码，须在登记前重新核实计数和大计数状态。
    uint64_t observed = 0;
    if (!observedEmpty && consumeCount(&observed))
    {
        return SemaphoreResult(SEMAPHORE_OK, true);
    }
    // 不可睡眠的宿主也能立即消费许可。强 CAS 因另一次发布失败时，不能把仍为正的计数当成空。
    // 只重试实际发生竞争的许可，不轮询零值或等待链，沿用调用者的总期限。
    const bool canBlock = SemaphoreWake::canBlock();
    uint32_t contention = 0;
    while (!canBlock && observed != 0 && observed <= (UINT64_MAX >> 1) && deadline.remaining() != 0)
    {
        // 与大计数替换共用实例退让参数。让出执行机会后仍可作一次立即探测。
        SemaphoreRetry::contention(contention, m_policy);
        if (consumeCount(&observed))
        {
            return SemaphoreResult(SEMAPHORE_OK, true);
        }
    }
    if (observed > (UINT64_MAX >> 1) && (observed & 1) != 0)
    {
        SemaphoreEventRecord* unused = nullptr;
        const SemaphoreResult result = m_countPool.load()->begin(m_count, unused, true, &deadline, &m_policy);
        if (result.status != SEMAPHORE_TIMEOUT)
        {
            return result;
        }
    }
    if (deadline.remaining() == 0)
    {
        return consumeCount() ? SemaphoreResult(SEMAPHORE_OK, true) : SemaphoreResult(SEMAPHORE_TIMEOUT);
    }
    if (!canBlock)
    {
        return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
    }
    if (m_policy.m_promotionMilliseconds != 0)
    {
        bool priority = false;
        const SemaphoreResult competitive = waitCountCompetitive(deadline, priority);
        if (!priority)
        {
            return competitive;
        }
        if (deadline.remaining() == 0)
        {
            return consumeCount() ? SemaphoreResult(SEMAPHORE_OK, true) : SemaphoreResult(SEMAPHORE_TIMEOUT);
        }
    }
    SemaphoreCount* pool = nullptr;
    SemaphoreResult result = prepareCountPool(pool);
    if (result.status != SEMAPHORE_OK)
    {
        return result;
    }
    SemaphoreEventRecord* record = nullptr;
    result = pool->begin(m_count, record, false, &deadline, &m_policy);
    if (result.status != SEMAPHORE_OK || record == nullptr)
    {
        return result;
    }
    return waitRecord(record, deadline, nullptr, pool);
}

SemaphoreResult Semaphore::waitCountCompetitive(const SemaphoreDeadline& deadline, bool& priority)
{
    priority = false;
    SemaphoreResult result = m_wake.enterWait();
    if (result.status != SEMAPHORE_OK)
    {
        return result;
    }
    // 普通等待先复用共享系统提示；单次等待达到配置的升级时间仍未取得许可后再进入优先交付链。
    // 这是防止长期抢不到许可的升级时间，不是每个线程必须等待的时间或调度上限。
    const SemaphoreDeadline promotion(false, m_policy.m_promotionMilliseconds);
    uint32_t contention = 0;
    for (;;)
    {
        const uint32_t expected = m_wake.snapshot();
        uint64_t state = 0;
        if (consumeCount(&state))
        {
            result = SemaphoreResult(SEMAPHORE_OK, true);
            break;
        }
        const uint32_t slice = deadline.competitiveSlice(promotion, m_policy.m_localSlice, priority);
        if (priority || (state > (UINT64_MAX >> 1) && (state & 1) != 0))
        {
            // 大计数也交给受读者保护的路径处理，不能在这里解引用记录地址。
            priority = true;
            result = SemaphoreResult();
            break;
        }
        if (slice == 0)
        {
            result = SemaphoreResult(SEMAPHORE_TIMEOUT);
            break;
        }
        // 竞争失败但仍有普通许可时，重查升级期限后再竞争，不能直接睡到下次提示。
        if (state != 0 && state <= (UINT64_MAX >> 1))
        {
            SemaphoreRetry::contention(contention, m_policy);
            continue;
        }
        contention = 0;
        result = m_wake.sleep(expected, slice, nullptr, &deadline);
        if (result.status != SEMAPHORE_OK && result.status != SEMAPHORE_TIMEOUT)
        {
            break;
        }
    }
    m_wake.leaveWait();
    return result;
}

SemaphoreResult Semaphore::waitForDelivery(SemaphoreEventRecord& record, const SemaphoreDeadline& deadline, bool direct)
{
    for (;;)
    {
        // 公共后端先读提示代次，再查真实交付状态；地址后端直接等待该记录离开状态0。
        const uint32_t expected = direct ? 0 : m_wake.snapshot();
        if (record.m_state.load() == 1)
        {
            return SemaphoreResult();
        }
        const uint32_t slice = deadline.remaining(m_policy.m_localSlice);
        if (slice == 0)
        {
            return SemaphoreResult(SEMAPHORE_TIMEOUT);
        }
        const SemaphoreResult slept = m_wake.sleep(expected, slice, direct ? &record.m_state : nullptr, &deadline);
        if (slept.status != SEMAPHORE_OK && slept.status != SEMAPHORE_TIMEOUT)
        {
            return slept;
        }
    }
}

SemaphoreResult Semaphore::waitRecord(
    SemaphoreEventRecord* record, const SemaphoreDeadline& deadline, SemaphoreEventPool* eventPool, SemaphoreCount* countPool, bool entered)
{
    const bool direct = m_wake.canWaitAddress();
    SemaphoreResult result;
    if (!direct && !entered)
    {
        result = m_wake.enterWait();
        entered = result.status == SEMAPHORE_OK;
    }
    if (result.status == SEMAPHORE_OK)
    {
        result = waitForDelivery(*record, deadline, direct);
    }
    // 即使系统登记或等待失败，也必须结束记录并保留已经交付的事实。
    result.committed = eventPool != nullptr ? eventPool->finish(record) : countPool->finish(m_count, record);
    if (result.committed && result.status == SEMAPHORE_TIMEOUT)
    {
        result.status = SEMAPHORE_OK;
    }
    if (entered)
    {
        m_wake.leaveWait();
    }
    return result;
}

SemaphoreResult Semaphore::waitEvent(bool infinite, uint32_t timeout)
{
    if (m_wake.initializationStatus() != SEMAPHORE_OK)
    {
        return m_wake.initializationResult();
    }
    const SemaphoreDeadline deadline(infinite, timeout);
    if (!SemaphoreWake::canBlock())
    {
        return SemaphoreResult(SEMAPHORE_UNSUPPORTED);
    }
    SemaphoreEventPool* pool = nullptr;
    SemaphoreResult result = prepareEventPool(pool);
    if (result.status != SEMAPHORE_OK)
    {
        return result;
    }
    SemaphoreEventRecord* record = nullptr;
    result = pool->begin(record, &deadline);
    if (result.status != SEMAPHORE_OK)
    {
        return result;
    }
    // 地址等待直接使用已登记记录；其他后端还需登记公共系统提示。
    return waitRecord(record, deadline, pool);
}

SemaphoreSignalWaitResult Semaphore::signalAndWaitLocal(Semaphore& waitOn, bool infinite, uint32_t timeout)
{
    if (m_wake.initializationStatus() != SEMAPHORE_OK || waitOn.m_wake.initializationStatus() != SEMAPHORE_OK)
    {
        const SemaphoreResult failed = m_wake.initializationStatus() != SEMAPHORE_OK
            ? m_wake.initializationResult() : waitOn.m_wake.initializationResult();
        return SemaphoreSignalWaitResult(failed.status, SEMAPHORE_COMMIT_NONE, SEMAPHORE_COMMIT_NONE, failed.nativeError);
    }
    const SemaphoreDeadline deadline(infinite, timeout);
    if (!m_wake.canSignalAndWait(waitOn.m_wake))
    {
        // 普通组合操作重试竞争；容量错误立即报告，不能因发布端满载无限延长有限等待。
        const SemaphoreResult sent = publishForWait(deadline, false, true);
        if (sent.status != SEMAPHORE_OK)
        {
            return SemaphoreSignalWaitResult(sent.status,
                sent.committed ? SEMAPHORE_COMMIT_DONE : SEMAPHORE_COMMIT_NONE, SEMAPHORE_COMMIT_NONE,
                sent.nativeError);
        }
        const SemaphoreResult received = waitOn.waitCountRegistered(deadline);
        return SemaphoreSignalWaitResult(received.status, SEMAPHORE_COMMIT_DONE,
            received.committed ? SEMAPHORE_COMMIT_DONE : SEMAPHORE_COMMIT_NONE, received.nativeError);
    }
    // 先提交源许可，直取回执、零预算探测及发送失败都不需要系统等待登记。
    const SemaphoreResult sent = publishForWait(deadline, false, false);
    if (sent.status != SEMAPHORE_OK)
    {
        return SemaphoreSignalWaitResult(sent.status,
            sent.committed ? SEMAPHORE_COMMIT_DONE : SEMAPHORE_COMMIT_NONE, SEMAPHORE_COMMIT_NONE, sent.nativeError);
    }
    SemaphoreCount* pool = nullptr;
    SemaphoreEventRecord* record = nullptr;
    SemaphoreResult received;
    if (waitOn.consumeCount())
    {
        received.committed = true;
    }
    else if (deadline.remaining() == 0)
    {
        // 探测已有大计数或普通许可，不为零预算的空目标创建登记池。
        received = waitOn.probeCount();
    }
    else
    {
        received = waitOn.prepareCountPool(pool);
        if (received.status == SEMAPHORE_OK)
        {
            received = pool->begin(waitOn.m_count, record, false, &deadline, &waitOn.m_policy);
        }
    }
    if (record != nullptr)
    {
        // 入链后的交付保存在记录上。先登记系统提示，再读取代次并检查记录，覆盖登记前后两侧的发布。
        received = waitOn.m_wake.enterWait();
        if (received.status != SEMAPHORE_OK)
        {
            received.committed = pool->finish(waitOn.m_count, record);
            record = nullptr;
        }
    }
    if (record == nullptr)
    {
        // 目标登记或分配失败时仍须给源端其他等待者补提示。
        const SemaphoreResult woke = m_wake.notify();
        return SemaphoreSignalWaitResult(woke.status != SEMAPHORE_OK ? woke.status : received.status,
            SEMAPHORE_COMMIT_DONE, received.committed ? SEMAPHORE_COMMIT_DONE : SEMAPHORE_COMMIT_NONE,
            woke.status != SEMAPHORE_OK ? woke.nativeError : received.nativeError);
    }
    const uint32_t expected = waitOn.m_wake.snapshot();
    const uint32_t slice = deadline.remaining(waitOn.m_policy.m_localSlice);
    const SemaphoreResult slept = record->m_state.load() == 1 || slice == 0
        ? m_wake.notify() : m_wake.signalAndSleep(waitOn.m_wake, expected, slice, &deadline);
    if (slept.status != SEMAPHORE_OK && slept.status != SEMAPHORE_TIMEOUT)
    {
        const bool committed = pool->finish(waitOn.m_count, record);
        waitOn.m_wake.leaveWait();
        return SemaphoreSignalWaitResult(slept.status, SEMAPHORE_COMMIT_DONE,
            committed ? SEMAPHORE_COMMIT_DONE : SEMAPHORE_COMMIT_NONE, slept.nativeError);
    }
    received = waitOn.waitRecord(record, deadline, nullptr, pool, true);
    return SemaphoreSignalWaitResult(received.status, SEMAPHORE_COMMIT_DONE,
        received.committed ? SEMAPHORE_COMMIT_DONE : SEMAPHORE_COMMIT_NONE, received.nativeError);
}

bool Semaphore::waitCountQuick(bool infinite, uint32_t timeout)
{
    if (m_wake.initializationStatus() != SEMAPHORE_OK)
    {
        return false;
    }
    uint64_t observed = 0;
    // 无限等待和零预算探测不读时钟，正超时沿用登记路径的同一份期限。
    if (timeout == 0 && consumeCount(&observed))
    {
        return true;
    }
    if (!infinite && timeout == 0 &&
        (observed == 0 || (observed > (UINT64_MAX >> 1) && (observed & 1) == 0)))
    {
        return false;
    }
    return waitCountCommitted(infinite, timeout, infinite && observed == 0);
}

bool Semaphore::consumeCount(uint64_t* observed)
{
    // 调用前已核实初始化状态，生命周期内不能并发重配。
    uint64_t count = m_count.load();
    const uint64_t next = count - 1;
    // 0减一和记录地址仍是负数；这两种状态必须进入原有系统等待/记录路径。
    if (static_cast<int64_t>(next) >= 0 &&
        m_count.compare_exchange_strong(count, next))
    {
        return true;
    }
    if (observed != nullptr)
    {
        // 失败的强CAS已带回当前值。空探测后新到达的许可由登记前后两次谓词检查和系统提示覆盖。
        *observed = count;
    }
    return false;
}

bool Semaphore::validProcessName(const std::string& name)
{
    if (name.empty() || name.find('\0') != std::string::npos || name.find('/') != std::string::npos)
    {
        return false;
    }
#ifdef SEMAPHORE_SHARED_COUNTER
    // 保留原移动协议的30字节约束；桌面原生名称交由系统核对真实长度/命名空间。
    if (name.size() > 30)
    {
        return false;
    }
#endif
    return true;
}

// 使用示例：将 SDK 对应的 Semaphore 头目录加入包含路径，复制以下代码并去掉一层行首注释。
// 静态库消费者在工程中定义 STATIC_LIB，Windows DLL 消费者通过公开入口导入匹配的库。
// #include "SemaphoreAPI.h"
// #include <atomic>
// #include <cstdio>
// #include <cstdlib>
// #include <stdexcept>
// #include <thread>
// #ifdef __APPLE__
// #include <TargetConditionals.h>
// #endif
// #ifdef _WIN32
// #include <Windows.h>
// #else
// #include <unistd.h>
// #include <time.h>
// #include <cerrno>
// #endif
//
// /** Semaphore公开接口的调用演示，不采样、不计时、不测吞吐
//     同线程按步骤展示生产/消费两端；真实业务可把相应步骤放到不同线程或进程
//     事件部分由独立线程周期发布状态，结束前先停止并join，再销毁Semaphore
//     Android/iOS须先由宿主设置SEMAPHORE_DEMO_DIRECTORY为已存在的私有共享目录
//     Wasm主线程不能运行以下阻塞/命名IPC流程；其能力示例见SemaphoreTest工程
// @return 0演示完成，1操作失败，77当前宿主不适用
// */
// int32_t main()
// {
// #ifdef __EMSCRIPTEN__
//     std::printf("This native blocking demo is not applicable to a Wasm main thread.\n");
//     return 77;
// #else
//     const uint32_t cleanupBefore = Semaphore::cleanupFailures();
//     try
//     {
//         /** 记录预期未满足的步骤，由main统一报告并正常退出
//         @param [in] condition 当前步骤是否成立
//         @param [in] step 步骤名称
//         */
//         const auto expect = [](bool condition, const char* step)
//         {
//             if (!condition)
//             {
//                 throw std::runtime_error(step);
//             }
//         };
//         /** 展示普通Result；失败只退出示例，不重发可能已提交的通知
//         @param [in] step 步骤名称
//         @param [in] result 当前操作的状态和提交信息
//         */
//         const auto showResult = [](const char* step, const SemaphoreResult& result)
//         {
//             std::printf("%s: status=%d committed=%d native=%d\n", step,
//                 static_cast<int32_t>(result.status), result.committed ? 1 : 0, result.nativeError);
//             if (result.status != SEMAPHORE_OK)
//             {
//                 throw std::runtime_error(step);
//             }
//         };
//         /** 分别展示组合操作的发送和消费阶段，不能因等待失败重发整个操作
//         @param [in] step 步骤名称
//         @param [in] result 本次组合结果；UNKNOWN须由业务代次恢复
//         */
//         const auto showCombined = [](const char* step, const SemaphoreSignalWaitResult& result)
//         {
//             std::printf("%s: status=%d signal=%d wait=%d native=%d\n", step,
//                 static_cast<int32_t>(result.status), static_cast<int32_t>(result.signalState),
//                 static_cast<int32_t>(result.waitState), result.nativeError);
//             if (result.status != SEMAPHORE_OK || result.signalState != SEMAPHORE_COMMIT_DONE ||
//                 result.waitState != SEMAPHORE_COMMIT_DONE)
//             {
//                 throw std::runtime_error(step);
//             }
//         };
//
//         // 一、本地任务计数：通知可提前到达，每次成功等待恰好消费一个许可
//         {
//             SemaphoreConfig startup;
//             // 可选配置只影响这个实例，峰值未知时也可直接使用默认构造。
//             startup.configureCountPool().initialCapacity = 4;
//             startup.configureCountPool().maxCapacity = -1;
//             SemaphoreWaitPolicy policy;
//             policy.m_promotionMilliseconds = 16;
//             showResult("configure wait policy", startup.setWaitPolicy(policy));
//             Semaphore tasks(startup);
//             showResult("initialize count", tasks.initializationResult());
//             expect(tasks.waitPolicy().m_promotionMilliseconds == 16, "instance wait policy");
//             expect(tasks.countPoolStatistics().capacity == 4, "startup count capacity");
//             // 也可以在所有线程静止且计数为零时，用新的容量限制替换计数池。
//             SemaphorePoolConfig countConfig;
//             countConfig.initialCapacity = 16;
//             countConfig.maxCapacity = 64;
//             showResult("configure optional count pool", tasks.configureCountPool(countConfig));
//             const SemaphorePoolStats countStats = tasks.countPoolStatistics();
//             expect(countStats.capacity == 16, "count pool prepared");
//             expect(tasks.signal(), "tasks signal");
//             expect(tasks.wait(), "tasks wait");
//             expect(tasks.signal(), "tasks signal");
//             expect(tasks.wait(1000), "count timed wait");
//             showResult("count publish", tasks.trySignal(true, false));
//             showResult("count infinite wait", tasks.waitResult());
//             showResult("count publish again", tasks.trySignal());
//             showResult("count timed result", tasks.waitResult(1000));
//             // 持续阻塞会按需进入优先交付链，避免后来者夺走已交付许可；无需改变调用方式
//             // wait(0)只探测，不适合循环抢占；停止时先提交退出状态，再发退出许可并join
//
//             // reset只用于生产者、消费者均已停止的静止阶段，不作为并发取消接口
//             expect(tasks.signal(), "tasks signal");
//             tasks.reset();
//             expect(tasks.waitResult(0).status == SEMAPHORE_TIMEOUT, "reset clears pending count");
//             // 维护不是每次等待的前置步骤；没有缩容策略时只尝试安全回收退役记录
//             size_t countReleased = 0;
//             showResult("maintain optional count pool", tasks.maintainCountPool(countReleased));
//         }
//
//         // 二、周期状态事件：事件不积存，唤醒后读取业务版本，不能把提示当成任务数量
//         {
//             Semaphore changed;
//             showResult("initialize event", changed.initializationResult());
//             SemaphorePoolConfig config;
//             config.initialCapacity = 2;
//             config.maxCapacity = 8;
//             /** 提供可选缩容策略；维护仍遵守初始容量下限与安全回收条件
//             @param [in] context 本次维护的容量快照
//             @return 最多回收4条、连续空闲至少1000毫秒的记录
//             */
//             config.shrink = [](const SemaphoreShrinkContext& context)
//             {
//                 SemaphoreShrinkDecision decision = {};
//                 decision.shrinkCount = context.currentCapacity > context.initialCapacity ? 4 : 0;
//                 decision.idleMilliseconds = 1000;
//                 return decision;
//             };
//             showResult("configure optional event pool", changed.configureEventPool(config));
//             std::atomic<bool> stop(false);
//             std::atomic<bool> publishFailed(false);
//             std::atomic<uint32_t> version(0);
//             /** 周期发布新的业务版本；轮流展示单个提示、广播及Result版本
//                 周期更新允许错过中间版本；休眠让出CPU，不用持续轮询等待登记
//             */
//             std::thread publisher([&]()
//             {
//                 while (!stop.load())
//                 {
//                     const uint32_t current = version.fetch_add(1) + 1;
//                     try
//                     {
//                         if (current % 3 == 1)
//                         {
//                             if (!changed.event())
//                             {
//                                 publishFailed.store(true);
//                             }
//                         }
//                         else if (current % 3 == 2)
//                         {
//                             // 有多个订阅者时，eventAll提示本次已登记的全部等待者
//                             if (!changed.eventAll())
//                             {
//                                 publishFailed.store(true);
//                             }
//                         }
//                         else
//                         {
//                             const SemaphoreResult result = changed.tryEvent(false, true, false);
//                             if (result.status != SEMAPHORE_OK)
//                             {
//                                 publishFailed.store(true);
//                             }
//                             // committed=false表示此刻没有合格等待者，不是积存了一次事件
//                             // committed=true但status失败时也不能盲目重发，本例只记录失败
//                         }
//                     }
//                     catch (...)
//                     {
//                         publishFailed.store(true);
//                     }
// #ifdef _WIN32
//                     ::Sleep(20);
// #else
//                     struct timespec delay = {0, 20000000};
//                     if (::nanosleep(&delay, nullptr) != 0 && errno != EINTR)
//                     {
//                         publishFailed.store(true);
//                     }
// #endif
//                 }
//             });
//             try
//             {
//                 // 无参数版本无限等待，要求发布者仍存活；有限版本便于检查退出/业务条件
//                 expect(changed.eventWait(), "event infinite wait");
//                 std::printf("event observed version=%u\n", static_cast<unsigned>(version.load()));
//                 showResult("event infinite result", changed.eventWaitResult());
//                 expect(changed.eventWait(1000), "event timed wait");
//                 showResult("event timed result", changed.eventWaitResult(1000));
//             }
//             catch (...)
//             {
//                 stop.store(true);
//                 publisher.join();
//                 throw;
//             }
//             stop.store(true);
//             publisher.join();
//             expect(!publishFailed.load(), "event publisher");
//             const SemaphorePoolStats stats = changed.eventPoolStatistics();
//             std::printf("event pool: capacity=%u free=%u\n",
//                 static_cast<unsigned>(stats.capacity), static_cast<unsigned>(stats.freeCapacity));
//             size_t released = 0;
//             showResult("optional event pool maintenance", changed.maintainEventPool(released));
//             // 本例没有超过初始容量，released为0也正常；普通事件使用不必配置或维护池
//             std::printf("event pool released=%u\n", static_cast<unsigned>(released));
//         }
//
//         // 三、本地生产/消费组合：发布已完成工作，然后取得下一空槽
//         // 假设当前生产者已持有一个槽位，另有一个空槽；这里只演示通知，不承载真实队列数据
//         {
//             Semaphore jobs;
//             Semaphore freeSlots;
//             showResult("initialize jobs", jobs.initializationResult());
//             showResult("initialize free slots", freeSlots.initializationResult());
//             showResult("prepare jobs", jobs.prepareSignalAndWait());
//             showResult("prepare free slots", freeSlots.prepareSignalAndWait());
//             expect(freeSlots.signal(), "freeSlots signal");
//             showCombined("publish job and acquire next slot", jobs.signalAndWaitResult(freeSlots));
//             expect(jobs.wait(), "jobs wait");
//             expect(freeSlots.signal(), "freeSlots signal"); // 消费者处理上一工作后归还槽位
//             showCombined("publish job and acquire slot with budget", jobs.signalAndWaitResult(freeSlots, 1000));
//             expect(jobs.wait(), "jobs wait");
//             // 真实冷通知后立即等待可优先使用组合接口；持续热往返不宜机械切换准备模式
//         }
//
//         // 四、命名通知：同一程序按顺序模拟两个进程端，真实两端必须约定相同目录和名称
// #if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
//         const char* directory = std::getenv("SEMAPHORE_DEMO_DIRECTORY");
//         expect(directory != nullptr, "set an existing owned SEMAPHORE_DEMO_DIRECTORY");
//         expect(Semaphore::setProcessDirectory(directory), "configure mobile shared directory");
// #else
//         expect(Semaphore::setProcessDirectory(""), "desktop native notification directory");
// #endif
//         {
//             char name[32];
// #ifdef _WIN32
//             std::sprintf(name, "SemDemo%lu", static_cast<unsigned long>(::GetCurrentProcessId()));
// #else
//             std::sprintf(name, "SemDemo%lu", static_cast<unsigned long>(::getpid()));
// #endif
//             const std::string jobsName = std::string(name) + "j";
//             const std::string slotsName = std::string(name) + "s";
//             Semaphore jobsOwner, slotsOwner, jobsReader, slotsReader, probe;
//             showResult("initialize jobs owner", jobsOwner.initializationResult());
//             showResult("initialize slots owner", slotsOwner.initializationResult());
//             showResult("initialize jobs reader", jobsReader.initializationResult());
//             showResult("initialize slots reader", slotsReader.initializationResult());
//             showResult("initialize probe", probe.initializationResult());
//
//             // 调用方须保证本代名称独占。探测与创建并非原子操作，不能阻止其他创建者同时加入。
//             // 只有系统明确报告名称不存在才继续，权限不足等失败不能当成名称可用。
// #ifdef _WIN32
//             const int32_t absent = ERROR_FILE_NOT_FOUND;
// #else
//             const int32_t absent = ENOENT;
// #endif
//             const SemaphoreResult jobsProbe = probe.openProcessResult(jobsName);
//             expect(jobsProbe.status == SEMAPHORE_SYSTEM_ERROR && jobsProbe.nativeError == absent,
//                 "choose unused jobs name for this example");
//             const SemaphoreResult slotsProbe = probe.openProcessResult(slotsName);
//             expect(slotsProbe.status == SEMAPHORE_SYSTEM_ERROR && slotsProbe.nativeError == absent,
//                 "choose unused slots name for this example");
//             // void包装忽略返回值；业务代码优先使用Result接口，以便观察失败原因
//             jobsOwner.createProcessSemaphore(jobsName, 4);
//             showResult("create named slots", slotsOwner.createProcessResult(slotsName, 4));
//             expect(probe.tryOpenProcessSemaphore(jobsName), "probe existing named jobs");
//             jobsReader.openProcessSemaphore(jobsName);
//             showResult("open named slots", slotsReader.openProcessResult(slotsName));
//
//             // 普通发送以bool报告是否提交；竞争及满载会内部重试，需要期限时优先try接口。
//             expect(jobsOwner.processSignal(), "publish named job bool");
//             expect(jobsReader.processWait(1000), "consume legacy named job with budget");
//             // 此处没有其他消费者，确认发布成功后才演示旧的无限等待
//             expect(jobsOwner.tryProcessSignal() == 0, "publish named job");
//             expect(jobsReader.processWait(1000), "consume named try job");
//             // 允许重试竞争，但满载立即交还调用方，避免无限等自己应释放的容量。
//             showResult("named try result", jobsOwner.tryProcessSignalResult(true, false));
//             jobsReader.processWait();
//             const SemaphoreResult balance = jobsReader.processWaitResult(0);
//             expect(balance.status == SEMAPHORE_TIMEOUT && !balance.committed, "no remaining named job");
//             showResult("publish named job result", jobsOwner.processSignalResult());
//             showResult("consume named job result", jobsReader.processWaitResult(1000));
//
//             // 空槽通知可以先到达；此组合只合并发布工作和等待空槽，不是两阶段原子事务
//             showResult("return named free slot", slotsOwner.processSignalResult());
//             showCombined("named publish and acquire slot", jobsOwner.processSignalAndWaitResult(slotsReader, 1000));
//             showResult("consume combined named job", jobsReader.processWaitResult(1000));
//
//             const bool unlinked = jobsOwner.unlinkProcessName();
// #ifdef _WIN32
//             expect(!unlinked, "Windows names are released with kernel references");
// #else
//             expect(unlinked, "owner unlinks its POSIX name");
// #endif
//             probe.closeProcessSemaphore();
//             jobsReader.closeProcessSemaphore();
//             showResult("close named reader", slotsReader.closeProcessResult());
//             showResult("close named owner", jobsOwner.closeProcessResult());
//             slotsOwner.closeProcessSemaphore();
//             // 所有调用结束后离开作用域，由析构兜底释放；不手动调用析构函数
//         }
//
//         // 可选诊断适用于两组接口；读取计数不执行资源清理，也不是其他接口的调用前提
//         const uint32_t cleanupAfter = Semaphore::cleanupFailures();
//         std::printf("cleanup failures: before=%u after=%u\n",
//             static_cast<unsigned>(cleanupBefore), static_cast<unsigned>(cleanupAfter));
//         expect(cleanupAfter == cleanupBefore, "resource cleanup");
//         std::printf("Semaphore public API demo completed.\n");
//         return 0;
//     }
//     catch (const std::exception& error)
//     {
//         std::fprintf(stderr, "Semaphore demo failed: %s; cleanup failures=%u\n", error.what(),
//             static_cast<unsigned>(Semaphore::cleanupFailures()));
//     }
//     catch (...)
//     {
//         std::fprintf(stderr, "Semaphore demo failed with an unknown exception; cleanup failures=%u\n",
//             static_cast<unsigned>(Semaphore::cleanupFailures()));
//     }
//     return 1;
// #endif
// }