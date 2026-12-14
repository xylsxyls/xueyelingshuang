#include "SemaphoreWasmTests.h"
#include "SemaphoreAPI.h"
#include "SemaphoreCount.h"
#include "PlatformTest/PlatformTestAPI.h"
#include <cstring>
#include <stdexcept>
#include <cstdio>
#include <pthread.h>
#include <atomic>
#include <emscripten.h>

// 从实际编译宏报告线程能力，供宿主逐项核验
#ifdef __EMSCRIPTEN_PTHREADS__
static const int32_t kWasmThreads = 1;
#else
static const int32_t kWasmThreads = 0;
#endif

/** 只有明确超时且没有消费才证明许可为空
@param [in] semaphore 本次零预算探测的对象
@return 确认无许可时返回真
*/
static bool WasmEmpty(Semaphore& semaphore)
{
    const SemaphoreResult result = semaphore.waitResult(0);
    return result.status == SEMAPHORE_TIMEOUT && !result.committed;
}

#ifdef __EMSCRIPTEN_PTHREADS__
// 主线程在创建工作线程前设置，仅当前独占进程使用，工作线程启动后不再改动。
static uint32_t s_selected = 0;
static Semaphore* s_workerSemaphore = nullptr;
static std::atomic<int32_t> s_workerStage(0);
static std::atomic<int32_t> s_workerResult(-1);
// 先后复用长片段等待端。主循环只在消费67号请求后发送回执。
static Semaphore s_exchangeRequest;
static std::atomic<bool> s_exchangePending(false);
// 工作线程在发布s_workerResult前写入；主循环取得完成状态后读取。
static int32_t s_exchangeResult = -1;
static bool s_eventPublishFailed = false;
static bool s_countDelivered = false;
static bool s_eventDelivered = false;
static bool s_ackDelivered = false;
static bool s_replyDelivered = false;
static bool s_threadCleanupFailed = false;

/** JavaScript事件循环回调，不在主线程阻塞或回收尚未结束的工作线程
*/
void SemaphoreWasmTests::poll(void* context)
{
    (void)context;
    // 先观察记录占用，再让出一次事件循环，降低等待者还没睡眠就收到许可的可能。
    const int32_t stage = s_workerStage.load();
    if (stage == 1 || stage == 7)
    {
        const SemaphorePoolStats stats = s_workerSemaphore->countPoolStatistics();
        if (stats.capacity > stats.freeCapacity + stats.retiredCapacity)
        {
            int32_t expected = stage;
            s_workerStage.compare_exchange_strong(expected, stage + 1);
        }
    }
    // 借到记录并不保证已经入链。三处发送仅重试未提交的竞争，不重复已提交的许可。
    if (stage == 2)
    {
        s_workerStage.store(3);
        const SemaphoreResult sent = s_workerSemaphore->trySignal(true, false);
        s_countDelivered = sent.status == SEMAPHORE_OK && sent.committed;
    }
    if (stage == 8 && s_exchangePending.load())
    {
        const SemaphoreResult request = s_exchangeRequest.waitResult(0);
        if (request.status != SEMAPHORE_TIMEOUT || request.committed)
        {
            s_exchangePending.store(false);
            if (request.status == SEMAPHORE_OK && request.committed)
            {
                const SemaphoreResult reply = s_workerSemaphore->trySignal(true, false);
                s_replyDelivered = reply.status == SEMAPHORE_OK && reply.committed;
            }
        }
    }
    if (stage == 4 || stage == 5)
    {
        // 池统计只表示记录已占用，发布登记仍可能尚未完成；只有committed才能确认通知命中。
        const SemaphorePoolStats stats = s_workerSemaphore->eventPoolStatistics();
        if (stats.capacity > stats.freeCapacity + stats.retiredCapacity)
        {
            if (stage == 4)
            {
                int32_t expected = 4;
                s_workerStage.compare_exchange_strong(expected, 5);
                emscripten_async_call(SemaphoreWasmTests::poll, nullptr, 1);
                return;
            }
            const SemaphoreResult event = s_workerSemaphore->tryEvent();
            if (event.status != SEMAPHORE_OK)
            {
                s_eventPublishFailed = true;
            }
            if (event.committed)
            {
                s_eventDelivered = event.status == SEMAPHORE_OK;
                s_workerStage.store(6);
                // 单独许可确认tryEvent已经返回，工作线程据此在通知读者退出后检查回收。
                const SemaphoreResult ack = s_workerSemaphore->trySignal(true, false);
                s_ackDelivered = ack.status == SEMAPHORE_OK && ack.committed;
            }
        }
    }
    const int32_t observed = s_workerResult.load();
    if (observed < 0)
    {
        emscripten_async_call(SemaphoreWasmTests::poll, nullptr, 1);
        return;
    }
    // 最后一次发送可能晚于工作线程的判空，销毁前由主循环独立对账。
    const bool empty = WasmEmpty(*s_workerSemaphore);
    const int32_t result = observed != 0 ? observed :
        (s_eventPublishFailed || !s_countDelivered || !s_eventDelivered || !s_ackDelivered || !empty ? 7 : 0);
    const int32_t combined = s_exchangeResult == 0 && (!s_replyDelivered || !empty) ? 7 : s_exchangeResult;
    delete s_workerSemaphore;
    s_workerSemaphore = nullptr;
    if (s_selected != 67)
    {
        std::printf(
            "%s id=49 Wasm pthread count/event timeout and main-loop notification result=%d\n", result == 0 ? "PASS" : "FAIL", result);
    }
    if (s_selected != 49)
    {
        std::printf(
            "%s id=67 Wasm combined timeout and main-loop reply result=%d\n", combined == 0 ? "PASS" : "FAIL", combined);
    }
    const bool failed = (s_selected != 67 && result != 0) || (s_selected != 49 && combined != 0);
    emscripten_force_exit(failed || s_threadCleanupFailed || Semaphore::cleanupFailures() != 0 ? 1 : 0);
}
#endif

int32_t SemaphoreWasmTests::admission()
{
    SemaphorePoolConfig config;
    config.initialCapacity = 2;
    config.maxCapacity = 2;
    SemaphoreEventPool events(config);
    SemaphoreCount counts(config);
    SemaphoreWake wake;
    if (events.initializationResult().status != SEMAPHORE_OK || counts.initializationResult().status != SEMAPHORE_OK ||
        wake.initializationResult().status != SEMAPHORE_OK || events.statistics().freeCapacity != 2 ||
        counts.statistics().freeCapacity != 2 || events.statistics().capacity != 2 || counts.statistics().capacity != 2 ||
        events.statistics().successfulGrowCount != 0 || counts.statistics().successfulGrowCount != 0)
    {
        std::printf("FAIL id=87 Wasm fixed pool initialization\n");
        return 1;
    }
    std::atomic<uint64_t> state(0);
    SemaphoreEventRecord* eventRecords[2] = {};
    SemaphoreEventRecord* countRecords[2] = {};
    bool passed = true;
    for (size_t index = 0; index < 2; ++index)
    {
        const SemaphoreResult registered = counts.begin(state, countRecords[index], false);
        passed = events.begin(eventRecords[index]).status == SEMAPHORE_OK && eventRecords[index] != nullptr &&
            registered.status == SEMAPHORE_OK && !registered.committed && countRecords[index] != nullptr && passed;
    }
    for (size_t turn = 0; turn < 32 && passed; ++turn)
    {
        const size_t chosen = turn % 2;
        const SemaphoreResult event = events.notify(false);
        const SemaphoreResult count = counts.signal(state, wake, false);
        passed = event.status == SEMAPHORE_OK && event.committed && count.status == SEMAPHORE_OK && count.committed;
        passed = passed && eventRecords[chosen]->m_state.load() == 1 && countRecords[chosen]->m_state.load() == 1;
        passed = passed && eventRecords[1 - chosen]->m_state.load() == 0 && countRecords[1 - chosen]->m_state.load() == 0;
        passed = events.finish(eventRecords[chosen]) && passed;
        passed = counts.finish(state, countRecords[chosen]) && passed;
        eventRecords[chosen] = nullptr;
        countRecords[chosen] = nullptr;
        const SemaphoreResult registered = counts.begin(state, countRecords[chosen], false);
        passed = events.begin(eventRecords[chosen]).status == SEMAPHORE_OK && eventRecords[chosen] != nullptr &&
            registered.status == SEMAPHORE_OK && !registered.committed && countRecords[chosen] != nullptr && passed;
    }
    for (size_t index = 0; index < 2; ++index)
    {
        if (eventRecords[index] != nullptr)
        {
            passed = !events.finish(eventRecords[index]) && passed;
        }
        if (countRecords[index] != nullptr)
        {
            passed = !counts.finish(state, countRecords[index]) && passed;
        }
    }
    if (!passed || state.load() != 0)
    {
        std::printf("FAIL id=87 Wasm record rotation or cancellation\n");
        return 1;
    }
    state.store(UINT64_MAX >> 1);
    const SemaphoreResult published = counts.signal(state, wake, false);
    // 固定池刚才同时持有两条计数记录。只读取仍归该池所有、编码吻合的已知记录。
    const uint64_t encoded = state.load();
    const uint64_t boundary = uint64_t(1) << 63;
    bool known = false;
    bool large = false;
    for (size_t index = 0; index < 2; ++index)
    {
        const uint64_t address = reinterpret_cast<uintptr_t>(countRecords[index]);
        if (countRecords[index] != nullptr && encoded == (boundary | (address >> 1) | 1))
        {
            known = true;
            large = countRecords[index]->m_idleSince == boundary;
        }
    }
    if (published.status != SEMAPHORE_OK || !published.committed || !large)
    {
        if (known || encoded < boundary)
        {
            counts.clear(state);
        }
        std::printf("FAIL id=87 Wasm count did not cross the boundary\n");
        return 1;
    }
    SemaphoreEventRecord* unused = nullptr;
    const SemaphoreResult consumed = counts.begin(state, unused, true);
    passed = consumed.status == SEMAPHORE_OK && consumed.committed && unused == nullptr &&
        state.load() == (UINT64_MAX >> 1);
    counts.clear(state);
    size_t released = 0;
    passed = counts.maintain(released).status == SEMAPHORE_OK && passed;
    passed = state.load() == 0 && counts.statistics().freeCapacity == 2 &&
        counts.statistics().successfulGrowCount == 0 && events.statistics().successfulGrowCount == 0 &&
        events.maintain(released).status == SEMAPHORE_OK && events.statistics().freeCapacity == 2 && passed;
    std::printf("%s id=87 Wasm internal admission and large-count representation\n", passed ? "PASS" : "FAIL");
    return passed ? 0 : 1;
}

/** Wasm能力验证，主线程不执行阻塞等待
*/
int32_t SemaphoreWasmTests::run(uint32_t selected)
{
    try
    {
        std::printf("WASM_BITS %u pthread=%d\n", static_cast<unsigned>(sizeof(void*) * 8), kWasmThreads);
        if (selected == 87 || selected == 0)
        {
            const int32_t code = admission();
            if (selected == 87 || code != 0)
            {
                return code;
            }
        }
        if (selected == 48 || selected == 0)
        {
            SemaphoreConfig config;
            config.configureEventPool().initialCapacity = 3;
            Semaphore sem(config);
            config.configureCountPool().initialCapacity = 1;
            config.configureCountPool().maxCapacity = 1;
            Semaphore both(config);
            config.configureCountPool().maxCapacity = 0;
            Semaphore invalid(config);
            if (!config.configureEventPool().valid() || config.configureCountPool().valid() ||
                invalid.initializationResult().status != SEMAPHORE_INVALID || invalid.signal() ||
                both.initializationResult().status != SEMAPHORE_OK || both.countPoolStatistics().capacity != 1 ||
                sem.countPoolStatistics().capacity != 0 ||
                sem.initializationResult().status != SEMAPHORE_OK || sem.eventPoolStatistics().capacity != 3 ||
                sem.waitPolicy().m_localSlice != 32)
            {
                std::printf("FAIL id=48 Wasm instance configuration\n");
                return 1;
            }
            if (!sem.signal() || !sem.wait(0) || !WasmEmpty(sem))
            {
                return 1;
            }
            if (!sem.signal())
            {
                return 1;
            }
            const SemaphoreResult available = sem.waitResult(5000);
            if (available.status != SEMAPHORE_OK || !available.committed || !sem.signal() || !sem.wait() || !WasmEmpty(sem))
            {
                std::printf("FAIL id=48 Wasm existing permit with positive or infinite budget\n");
                return 1;
            }
            const double rejectStart = emscripten_get_now();
            const SemaphoreResult rejected[] = {sem.waitResult(5000), sem.eventWaitResult(5000),
                sem.createProcessResult("SPWasm"), sem.openProcessResult("SPWasm"), sem.processWaitResult(0)};
            if (emscripten_get_now() - rejectStart >= 500)
            {
                std::printf("FAIL id=48 Wasm main thread waited instead of rejecting\n");
                return 1;
            }
            for (size_t i = 0; i < sizeof(rejected) / sizeof(rejected[0]); ++i)
            {
                if (rejected[i].status != SEMAPHORE_UNSUPPORTED || rejected[i].committed)
                {
                    std::printf("FAIL id=48 Wasm main-thread capability\n");
                    return 1;
                }
            }
            if (sem.closeProcessResult().status != SEMAPHORE_OK)
            {
                std::printf("FAIL id=48 Wasm main-thread capability\n");
                return 1;
            }
            const SemaphoreResult posted = sem.processSignalResult();
            const SemaphoreResult tried = sem.tryProcessSignalResult(true, true);
            if (posted.status != SEMAPHORE_UNSUPPORTED || posted.committed ||
                tried.status != SEMAPHORE_UNSUPPORTED || tried.committed ||
                sem.processSignal() || sem.tryProcessSignal() != -1)
            {
                std::printf("FAIL id=48 Wasm named publication capability\n");
                return 1;
            }
            Semaphore reply;
            const SemaphoreSignalWaitResult ipc = sem.processSignalAndWaitResult(reply, 0);
            if (ipc.status != SEMAPHORE_UNSUPPORTED || ipc.signalState != SEMAPHORE_COMMIT_NONE ||
                ipc.waitState != SEMAPHORE_COMMIT_NONE || sem.prepareSignalAndWait().status != SEMAPHORE_UNSUPPORTED)
            {
                std::printf("FAIL id=48 Wasm combined capability\n");
                return 1;
            }
            if (!reply.signal())
            {
                return 1;
            }
            const SemaphoreSignalWaitResult immediate = sem.signalAndWaitResult(reply, 0);
            if (immediate.status != SEMAPHORE_OK || immediate.signalState != SEMAPHORE_COMMIT_DONE ||
                immediate.waitState != SEMAPHORE_COMMIT_DONE || !sem.wait(0) || !WasmEmpty(reply) || !WasmEmpty(sem))
            {
                std::printf("FAIL id=48 Wasm nonblocking combined permit accounting\n");
                return 1;
            }
            const SemaphoreSignalWaitResult empty = sem.signalAndWaitResult(reply, 0);
            const SemaphoreResult untouched = reply.waitResult(0);
            if (untouched.status != SEMAPHORE_TIMEOUT || untouched.committed ||
                empty.status != SEMAPHORE_TIMEOUT || empty.signalState != SEMAPHORE_COMMIT_DONE ||
                empty.waitState != SEMAPHORE_COMMIT_NONE || !sem.wait(0) || !WasmEmpty(sem) ||
                reply.countPoolStatistics().capacity != 0)
            {
                std::printf("FAIL id=48 Wasm empty zero-budget reply\n");
                return 1;
            }
            if (!reply.signal())
            {
                return 1;
            }
            const SemaphoreSignalWaitResult ready = sem.signalAndWaitResult(reply, 5000);
            if (ready.status != SEMAPHORE_OK || ready.signalState != SEMAPHORE_COMMIT_DONE ||
                ready.waitState != SEMAPHORE_COMMIT_DONE || !sem.wait(0) || !WasmEmpty(reply) || !WasmEmpty(sem))
            {
                std::printf("FAIL id=48 Wasm combined prepared reply with positive budget\n");
                return 1;
            }
            const double combinedStart = emscripten_get_now();
            const SemaphoreSignalWaitResult blocked = sem.signalAndWaitResult(reply, 5000);
            if (emscripten_get_now() - combinedStart >= 500 ||
                blocked.status != SEMAPHORE_UNSUPPORTED || blocked.signalState != SEMAPHORE_COMMIT_DONE ||
                blocked.waitState != SEMAPHORE_COMMIT_NONE || !sem.wait(0) || !WasmEmpty(sem) || !WasmEmpty(reply))
            {
                std::printf("FAIL id=48 Wasm committed send with rejected blocking wait\n");
                return 1;
            }
            std::printf("PASS id=48 Wasm main-thread rejection; count probe; IPC unsupported\n");
        }
        if (selected == 48)
        {
            return 0;
        }
#ifdef __EMSCRIPTEN_PTHREADS__
        s_selected = selected;
        SemaphoreConfig workerConfig;
        SemaphoreWaitPolicy policy;
        policy.m_localSlice = UINT32_MAX - 1;
        policy.m_promotionMilliseconds = 0;
        if (workerConfig.setWaitPolicy(policy).status != SEMAPHORE_OK)
        {
            std::fprintf(stderr, "FAIL invalid worker wait configuration for selection=%u\n", selected);
            return 1;
        }
        s_workerSemaphore = new Semaphore(workerConfig);
        pthread_attr_t attributes;
        if (pthread_attr_init(&attributes) != 0)
        {
            delete s_workerSemaphore;
            s_workerSemaphore = nullptr;
            return 1;
        }
        const int32_t configured = pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
        pthread_t thread;
        const int32_t created =
            configured == 0 ? pthread_create(&thread, &attributes, SemaphoreWasmTests::worker, nullptr) : configured;
        const int32_t released = pthread_attr_destroy(&attributes);
        if (created != 0)
        {
            delete s_workerSemaphore;
            s_workerSemaphore = nullptr;
            return 1;
        }
        if (released != 0)
        {
            std::fprintf(stderr, "FAIL worker attribute cleanup: %d\n", released);
            s_threadCleanupFailed = true;
        }
        emscripten_async_call(SemaphoreWasmTests::poll, nullptr, 1);
        emscripten_exit_with_live_runtime();
#else
        if (selected != 0)
        {
            std::printf("NOT_RUN id=%u nonpthread build\n", selected);
            return 77;
        }
        std::printf("NOT_RUN id=49 nonpthread build\nNOT_RUN id=67 nonpthread build\n");
#endif
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "FAIL selection=%u exception %s\n", selected, error.what());
        return 1;
    }
}
#ifdef __EMSCRIPTEN_PTHREADS__
void* SemaphoreWasmTests::worker(void* context)
{
    (void)context;
    int32_t result = 0;
    // 连跑49和67时，收到49的确认许可不表示发布方已退出。两个端点都在首次交互前准备。
    if (s_selected != 49 && (s_exchangeRequest.prepareSignalAndWait().status != SEMAPHORE_OK ||
        s_workerSemaphore->prepareSignalAndWait().status != SEMAPHORE_OK))
    {
        s_exchangeResult = 6;
        s_workerResult.store(6);
        return nullptr;
    }
    if (s_selected != 67)
    {
        try
        {
            // 长片段仍受单次调用的总预算约束；主循环只有收到登记阶段后才允许发布。
            SemaphoreConfig config;
            SemaphoreWaitPolicy policy;
            policy.m_localSlice = UINT32_MAX - 1;
            policy.m_promotionMilliseconds = UINT32_MAX - 1;
            if (config.setWaitPolicy(policy).status != SEMAPHORE_OK)
            {
                result = 1;
            }
            Semaphore competitive(config);
            const double countStarted = emscripten_get_now();
            const SemaphoreResult count = competitive.waitResult(1250);
            const double countElapsed = emscripten_get_now() - countStarted;
            if (count.status != SEMAPHORE_TIMEOUT || count.committed || !(countElapsed >= 1240 && countElapsed < 2500))
            {
                result = 1;
            }
            if (!WasmEmpty(competitive) || !competitive.signal() || !competitive.wait(0) || !WasmEmpty(competitive))
            {
                result = 1;
            }
            s_workerStage.store(1);
            const double wakeStart = emscripten_get_now();
            const SemaphoreResult wake = s_workerSemaphore->waitResult(1000);
            if (wake.status != SEMAPHORE_OK || !wake.committed || emscripten_get_now() - wakeStart >= 900 ||
                !WasmEmpty(*s_workerSemaphore))
            {
                result = 2;
            }
            // 先验证提前事件不积存，再验证工作线程在独立记录地址等待并由主循环唤醒。
            const SemaphoreResult early = s_workerSemaphore->tryEvent();
            const double eventStarted = emscripten_get_now();
            const SemaphoreResult emptyEvent = s_workerSemaphore->eventWaitResult(1250);
            const double eventElapsed = emscripten_get_now() - eventStarted;
            if (early.status != SEMAPHORE_OK || early.committed || emptyEvent.status != SEMAPHORE_TIMEOUT ||
                emptyEvent.committed || !(eventElapsed >= 1240 && eventElapsed < 2500))
            {
                result = 8;
            }
            s_workerStage.store(4);
            const double eventWakeStart = emscripten_get_now();
            const SemaphoreResult event = s_workerSemaphore->eventWaitResult(1000);
            const bool timely = emscripten_get_now() - eventWakeStart < 900;
            const SemaphoreResult acknowledged = s_workerSemaphore->waitResult(1000);
            size_t released = 0;
            const SemaphoreResult maintained = s_workerSemaphore->maintainEventPool(released);
            const SemaphorePoolStats stats = s_workerSemaphore->eventPoolStatistics();
            if (event.status != SEMAPHORE_OK || !event.committed || !timely ||
                acknowledged.status != SEMAPHORE_OK || !acknowledged.committed ||
                maintained.status != SEMAPHORE_OK || stats.capacity != stats.freeCapacity ||
                stats.retiredCapacity != 0 || !WasmEmpty(*s_workerSemaphore))
            {
                result = 9;
            }
        }
        catch (...)
        {
            result = 3;
        }
    }
    if (s_selected != 49)
    {
        try
        {
            Semaphore sender, empty;
            const bool timedPrepared = sender.prepareSignalAndWait().status == SEMAPHORE_OK &&
                empty.prepareSignalAndWait().status == SEMAPHORE_OK;
            const double timedStart = emscripten_get_now();
            const SemaphoreSignalWaitResult timed = sender.signalAndWaitResult(empty, 30);
            const double elapsed = emscripten_get_now() - timedStart;
            const bool timeoutValid = elapsed >= 29 && elapsed < 300 &&
                timed.status == SEMAPHORE_TIMEOUT && timed.signalState == SEMAPHORE_COMMIT_DONE &&
                timed.waitState == SEMAPHORE_COMMIT_NONE && sender.wait(0) && WasmEmpty(sender) && WasmEmpty(empty);
            s_exchangePending.store(true);
            s_workerStage.store(7);
            const double replyStart = emscripten_get_now();
            const SemaphoreSignalWaitResult replied = s_exchangeRequest.signalAndWaitResult(*s_workerSemaphore, 1000);
            const bool replyValid = emscripten_get_now() - replyStart < 900 &&
                replied.status == SEMAPHORE_OK && replied.signalState == SEMAPHORE_COMMIT_DONE &&
                replied.waitState == SEMAPHORE_COMMIT_DONE && WasmEmpty(s_exchangeRequest) && WasmEmpty(*s_workerSemaphore);
            s_exchangeResult = timedPrepared && timeoutValid && replyValid ? 0 : 6;
        }
        catch (...)
        {
            s_exchangeResult = 3;
        }
    }
    // 此后不再访问Semaphore，主线程取得结果后才回收对象
    s_workerResult.store(result);
    return nullptr;
}
#endif

#ifdef SEMAPHORE_TEST_WASM_RELEASE
/** 每批末核对两端。公共计时器按整批计时，两次固定探测均计入批耗时。
@param [in] request 请求端
@param [in] reply 应答端
@param [in] completed 通过逐次校验的循环数
@return 本批成功次数，许可不平衡时抛出异常交由外层判定失败
*/
static uint64_t VerifyBatch(Semaphore& request, Semaphore& reply, uint32_t completed)
{
    if (!WasmEmpty(request) || !WasmEmpty(reply))
    {
        throw std::runtime_error("Wasm batch permit balance");
    }
    return completed;
}

/** 单独进程运行公开接口非阻塞负载，每批计量单位是一次完整循环
@return 0 表示所有校验通过，其他值表示测试失败
*/
static int WasmPerformance()
{
    try
    {
        std::printf("WASM_BENCH bits=%u pthread=%d\n", static_cast<unsigned>(sizeof(void*) * 8), kWasmThreads);
        {
            Semaphore request, reply;
            if (request.initializationResult().status != SEMAPHORE_OK ||
                reply.initializationResult().status != SEMAPHORE_OK)
            {
                return 1;
            }
            LibraryBenchmark::run("local_signal_wait_pair",
                /** 交替发布和消费，不跨批保留许可
                @param [in] count 本批的许可对数量
                @return 成功的许可对数量
                */
                [&](uint32_t count) -> uint64_t
                {
                    uint32_t completed = 0;
                    for (; completed < count; ++completed)
                    {
                        if (!request.signal() || !request.wait(0))
                        {
                            throw std::runtime_error("Wasm local pair");
                        }
                    }
                    return VerifyBatch(request, reply, completed);
                });
            LibraryBenchmark::run("empty_wait_result",
                /** 无许可时只探测一次
                @param [in] count 本批的探测次数
                @return 确认为空的次数
                */
                [&](uint32_t count) -> uint64_t
                {
                    uint32_t completed = 0;
                    for (; completed < count; ++completed)
                    {
                        const SemaphoreResult result = request.waitResult(0);
                        if (result.status != SEMAPHORE_TIMEOUT || result.committed)
                        {
                            throw std::runtime_error("Wasm empty probe");
                        }
                    }
                    return VerifyBatch(request, reply, completed);
                });
            LibraryBenchmark::run("event_without_waiters",
                /** 无登记的单发不提交，也不积存
                @param [in] count 本批的发布尝试次数
                @return 未提交的次数
                */
                [&](uint32_t count) -> uint64_t
                {
                    uint32_t completed = 0;
                    for (; completed < count; ++completed)
                    {
                        const SemaphoreResult result = request.tryEvent();
                        if (result.status != SEMAPHORE_OK || result.committed)
                        {
                            throw std::runtime_error("Wasm early event");
                        }
                    }
                    return VerifyBatch(request, reply, completed);
                });
            LibraryBenchmark::run("combined_ready_cycle",
                /** 预置应答、组合收发、排空请求，三步都计时
                @param [in] count 本批的循环次数
                @return 两端恰好各收发一次的循环数
                */
                [&](uint32_t count) -> uint64_t
                {
                    uint32_t completed = 0;
                    for (; completed < count; ++completed)
                    {
                        if (!reply.signal())
                        {
                            throw std::runtime_error("Wasm seed reply");
                        }
                        const SemaphoreSignalWaitResult result = request.signalAndWaitResult(reply, 0);
                        if (result.status != SEMAPHORE_OK || result.signalState != SEMAPHORE_COMMIT_DONE ||
                            result.waitState != SEMAPHORE_COMMIT_DONE || !request.wait(0))
                        {
                            throw std::runtime_error("Wasm ready exchange");
                        }
                    }
                    return VerifyBatch(request, reply, completed);
                });
        }
        return Semaphore::cleanupFailures() == 0 ? 0 : 1;
    }
    catch (...)
    {
        std::fprintf(stderr, "FAIL id=55 Wasm benchmark exception\n");
        return 1;
    }
}

#endif

/** Wasm 测试入口，功能矩阵与性能负载运行于独立进程
@param [in] argc 参数个数
@param [in] argv 无参数运行能力组，--cases 后接单个有效编号，55 为独立性能负载
@return 普通模块退出码，线程能力用例由事件循环完成
*/
int main(int argc, char** argv)
{
    unsigned selected = 0;
    if (argc != 1)
    {
        if (argc != 3 || std::strcmp(argv[1], "--cases") != 0)
        {
            return 2;
        }
        const char* cursor = argv[2];
        if (!PlatformTest::caseNumber(cursor, 87, selected) || *cursor ||
            (selected != 48 && selected != 49 && selected != 55 && selected != 67 && selected != 87))
        {
            return 2;
        }
    }
    // 直接查询链接归档的等待能力，避免宿主宏或手填的 SDK 选项掩盖线程模型不一致。
    SemaphoreWake backend;
    if (backend.initializationResult().status != SEMAPHORE_OK || backend.canWaitAddress() != (kWasmThreads != 0))
    {
        std::fprintf(stderr, "Wasm Semaphore thread model mismatch or initialization failure\n");
        return 1;
    }
    if (selected != 55)
    {
        const int32_t result = SemaphoreWasmTests::run(selected);
        return Semaphore::cleanupFailures() == 0 ? result : 1;
    }
#ifndef SEMAPHORE_TEST_WASM_RELEASE
    std::printf("NOT_RUN id=55 Release required\n");
    return 77;
#else
    try
    {
        const LibraryTestCase cases[] = {{55, true, WasmPerformance}};
        return LibraryCaseSelection::run(argc, argv, cases);
    }
    catch (...)
    {
        return 1;
    }
#endif
}