#include "AccountServerExecution.h"
#include <new>
#include <cstdio>

// 宿主只在协议执行者线程切换；不拥有指向的对象。
#ifdef _MSC_VER
static __declspec(thread) void* s_accountExecution = nullptr;
#else
static thread_local void* s_accountExecution = nullptr;
#endif

AccountServerExecution::AccountServerExecution() :
m_generation(0), m_notified(false), m_failed(false)
{

}

int32_t AccountServerExecution::configure()
{
    NetHostExecutionFunctions functions = {};
    functions.create = &AccountServerExecution::create;
    functions.exchange = &AccountServerExecution::exchange;
    functions.begin = &AccountServerExecution::begin;
    functions.wait = &AccountServerExecution::wait;
    functions.wake = &AccountServerExecution::wake;
    functions.destroy = &AccountServerExecution::destroy;
    return NetExecution::configure(functions);
}

int32_t AccountServerExecution::create(void** instance)
{
    *instance = nullptr;
    AccountServerExecution* execution = new (std::nothrow) AccountServerExecution;
    if (execution == nullptr)
    {
        return NI_NO_MEMORY;
    }
    if (execution->m_wake.initializationResult().status != SEMAPHORE_OK)
    {
        delete execution;
        return NI_INVALID_STATE;
    }
    *instance = execution;
    return NI_OK;
}

void* AccountServerExecution::exchange(void* instance)
{
    void* previous = s_accountExecution;
    s_accountExecution = instance;
    return previous;
}

void AccountServerExecution::reportFailure(const char* phase, const SemaphoreResult& result)
{
    if (!m_failed.exchange(true))
    {
        std::fprintf(stderr, "ACCOUNT_NOTIFY phase=%s status=%d native=%d committed=%d\n",
            phase, static_cast<int32_t>(result.status), result.nativeError, result.committed ? 1 : 0);
    }
}

uint64_t AccountServerExecution::begin(void* instance)
{
    AccountServerExecution& execution = *static_cast<AccountServerExecution*>(instance);
    const SemaphoreResult drained = execution.m_wake.waitResult(0);
    if (drained.committed)
    {
        execution.m_notified.store(false);
    }
    else if (drained.status != SEMAPHORE_TIMEOUT)
    {
        execution.reportFailure("drain", drained);
    }
    return execution.m_generation.load();
}

int32_t AccountServerExecution::wait(void* instance, uint64_t observed, uint32_t timeoutMs)
{
    AccountServerExecution& execution = *static_cast<AccountServerExecution*>(instance);
    if (execution.m_failed.load())
    {
        return NI_INVALID_STATE;
    }
    if (timeoutMs == 0 || execution.m_generation.load() != observed)
    {
        return NI_OK;
    }
    const SemaphoreResult result = execution.m_wake.waitResult(timeoutMs);
    if (result.committed)
    {
        // 下一轮仍先begin再查队列；与清标记重叠的通知已由代次和队列状态保留。
        execution.m_notified.store(false);
    }
    if (result.status == SEMAPHORE_OK || result.status == SEMAPHORE_TIMEOUT)
    {
        return NI_OK;
    }
    execution.reportFailure("wait", result);
    return NI_INVALID_STATE;
}

void AccountServerExecution::wake(void* instance)
{
    AccountServerExecution& execution = *static_cast<AccountServerExecution*>(instance);
    execution.m_generation.fetch_add(1);
    if (!execution.m_notified.exchange(true))
    {
        const SemaphoreResult result = execution.m_wake.trySignal(true, false);
        if (!result.committed || result.status != SEMAPHORE_OK)
        {
            execution.reportFailure("signal", result);
        }
    }
}

int32_t AccountServerExecution::destroy(void* instance)
{
    delete static_cast<AccountServerExecution*>(instance);
    return NI_OK;
}