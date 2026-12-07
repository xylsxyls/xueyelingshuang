#include "CookGatewayExecution.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>
#include <new>

namespace {
struct WakeState
{
    WakeState() : generation(0), notified(false), failed(false) {}
    Semaphore event;
    std::atomic<uint64_t> generation;
    std::atomic<bool> notified;
    std::atomic<bool> failed;
};
#ifdef _MSC_VER
__declspec(thread) void* currentExecution = nullptr;
#else
thread_local void* currentExecution = nullptr;
#endif
int32_t createExecution(void** output)
{
    *output = nullptr;
    WakeState* state = new (std::nothrow) WakeState;
    if (!state) return NI_NO_MEMORY;
    if (state->event.initializationResult().status != SEMAPHORE_OK) { delete state; return NI_INVALID_STATE; }
    *output = state;
    return NI_OK;
}
void* exchangeExecution(void* instance)
{
    void* previous = currentExecution;
    currentExecution = instance;
    return previous;
}
uint64_t beginExecution(void* instance)
{
    WakeState& state = *static_cast<WakeState*>(instance);
    const auto result = state.event.waitResult(0);
    if (result.committed) state.notified.store(false);
    else if (result.status != SEMAPHORE_TIMEOUT) state.failed.store(true);
    return state.generation.load();
}
int32_t waitExecution(void* instance, uint64_t observed, uint32_t maximum)
{
    WakeState& state = *static_cast<WakeState*>(instance);
    if (state.failed.load()) return NI_INVALID_STATE;
    if (!maximum || observed != state.generation.load()) return NI_OK;
    const auto result = state.event.waitResult(maximum);
    if (result.committed) state.notified.store(false);
    return result.status == SEMAPHORE_OK || result.status == SEMAPHORE_TIMEOUT ? NI_OK : NI_INVALID_STATE;
}
void wakeExecution(void* instance)
{
    WakeState& state = *static_cast<WakeState*>(instance);
    ++state.generation;
    if (!state.notified.exchange(true) && !state.event.trySignal(true, false).committed) state.failed.store(true);
}
int32_t destroyExecution(void* instance)
{
    delete static_cast<WakeState*>(instance);
    return NI_OK;
}
}

bool configureCookGatewayExecution()
{
    NetHostExecutionFunctions functions = {};
    functions.create = createExecution;
    functions.exchange = exchangeExecution;
    functions.begin = beginExecution;
    functions.wait = waitExecution;
    functions.wake = wakeExecution;
    functions.destroy = destroyExecution;
    return NetExecution::configure(functions) == NI_OK;
}
