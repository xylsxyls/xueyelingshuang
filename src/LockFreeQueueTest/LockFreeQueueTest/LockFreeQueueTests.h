#pragma once

#include "LockFreeQueueInterfaceContract.h"
#include "LockFreeQueueThreadGroup.h"
#include <functional>
#include <memory>
#include <thread>
#include <vector>
#include "LockFreeQueueTestEnvironment.h"
#include <string>
#include <cstdint>

// Test-only TLS lane: zero bypasses pause hooks; one permits the selected pause.
#ifdef _MSC_VER
extern __declspec(thread) int32_t g_lockFreeQueueTestLane;
#else
extern thread_local int32_t g_lockFreeQueueTestLane;
#endif

// 用例 50 的寻址上限与复制探针。由测试在堆上分配，避免占用小栈。
struct LockFreeQueueLargePayload
{
    // 固定 64 KiB，用首尾字节分别检查值模式的完整复制。
    unsigned char m_bytes[65536];
};

// Test-only control, never part of the production ABI.
class LockFreeQueueTestControl
{
public:
    // Selected whitebox pause boundary, zero disables pauses
    static std::atomic<int32_t> m_pausePoint;
    // Selected allocation/publication fault boundary
    static std::atomic<int32_t> m_failPoint;
    // Paused worker has reached the selected boundary
    static std::atomic<bool> m_reached;
    // Release the first paused worker
    static std::atomic<bool> m_release;
    // A whitebox gate exceeded its finite deadline
    static std::atomic<bool> m_timedOut;
    // 第二个独立暂停点，供预约空洞与容量归还复查场景使用。
    static std::atomic<bool> m_secondPause;
    // 执行线程已到达第二个暂停点。
    static std::atomic<bool> m_secondReached;
    // 允许执行线程离开第二个暂停点。
    static std::atomic<bool> m_secondRelease;
    // Injected monotonic milliseconds, UINT64_MAX selects the real clock
    static std::atomic<uint64_t> m_clock;
    // 节点领取时读取的位图字数，SIZE_MAX 表示此用例不计数
    static std::atomic<size_t> m_bitmapVisits;
    // Instrumented pool-maintenance visits
    static std::atomic<size_t> m_maintenanceVisits;
    // 空队列轮询时实际触发的退役段回收次数
    static std::atomic<size_t> m_emptyCollections;
    // 仅隔离白盒副本消费的未提交失败次数
    static std::atomic<int32_t> m_transientFailures;
    // Observed calls to the cooperative yield branch
    static std::atomic<size_t> m_scheduleYields;
    // 成功提交后的份额让步，独立于登记、空读和重试预算
    static std::atomic<size_t> m_shareYields;
    // Observed calls to the sleep backoff branch
    static std::atomic<size_t> m_scheduleSleeps;

    /** 读取并清空本线程的发布与屏障轨迹
    @return 每两位记录一次事件，发布为 1，屏障为 2
    */
    static uint32_t takePublicationTrace();

    /** Reset an isolated test's hooks
    */
    static void reset();

    /** Wait for a hook within its test deadline
    @param [in] second true waits for the second pause, false waits for the first
    @return Whether the selected hook was reached before its deadline
    */
    static bool waitReached(bool second = false);

    /** Return monotonic elapsed nanoseconds
    @return Monotonic timestamp in nanoseconds
    */
    static uint64_t ticks();

    /** Read this process's handle count; zero on non-Windows hosts
    @return Process handle count, or zero when unsupported
    */
    static uint32_t handles();

    /** Read process private bytes; zero when the host has no probe
    @return Process private bytes, or zero when unsupported
    */
    static uint64_t privateBytes();

    /** 业务计时外重复创建并回收 8 条空线程，每轮句柄数稳定 500 毫秒，连续 3 轮相同才采用。
    @return Windows 返回稳定的进程句柄数，读取失败或 8 秒仍未稳定返回 UINT32_MAX。其他平台返回 0。
    */
    static uint32_t settledHandles();
};

// Restores fault injection after all participating test threads have joined.
class LockFreeQueueTestFaultScope
{
public:
    /** Save the isolated test's fault controls without modifying them
    */
    LockFreeQueueTestFaultScope();

    /** Restore the saved controls, including failure and exception exits
    */
    ~LockFreeQueueTestFaultScope();

private:
    // Fault selector that preceded this scope
    int32_t m_previousPoint;
    // Remaining injected failures that preceded this scope
    int32_t m_previousFailures;

private:
    /** Do not duplicate restoration responsibility
    @param [in] other Noncopyable source scope
    */
    LockFreeQueueTestFaultScope(const LockFreeQueueTestFaultScope& other) = delete;

    /** Do not transfer restoration responsibility by assignment
    @param [in] other Noncopyable source scope
    @return Unavailable because assignment is deleted
    */
    LockFreeQueueTestFaultScope& operator=(const LockFreeQueueTestFaultScope& other) = delete;
};

// Payload with strict address alignment; test owns all live instances
#ifdef _MSC_VER
class __declspec(align(64)) LockFreeQueueTestAligned
#else
class alignas(64) LockFreeQueueTestAligned
#endif
{
public:
    // Independent payload identity checked after delivery
    int32_t m_value;
    // Quiescent-test accumulation of real payload-address alignment checks
    static bool m_valid;

    /** 禁止独立分配，验证队列原位构造不依赖载荷的类级 operator new
    @param [in] bytes 请求分配的字节数
    @return 禁用此入口，不返回地址
    */
    static void* operator new(size_t bytes) = delete;

    /** 禁用普通取址，验证批量出队按数组元素定位
    @return 禁用此入口，不返回地址
    */
    LockFreeQueueTestAligned* operator&() = delete;

    /** No default construction; check every constructed payload address
    @param [in] value Independent test payload value
    */
    explicit LockFreeQueueTestAligned(int32_t value);

    /** Validate the pool's real placement address
    @param [in] other Source object borrowed for this operation
    */
    LockFreeQueueTestAligned(const LockFreeQueueTestAligned& other);

    /** Copy out a value
    @param [in] other Source object borrowed for this operation
    @return Reference to this object after successful assignment
    */
    LockFreeQueueTestAligned& operator=(const LockFreeQueueTestAligned& other);
};

// 地址前缀专用载荷，不允许赋值，按调用方计数器检查构造后的额外复制
class LockFreeQueueAddressOnly
{
public:
    /** 关联借用的复制计数
    @param [in,out] copies 静止用例中的计数器，须活到所有副本析构后
    */
    explicit LockFreeQueueAddressOnly(size_t& copies);

    /** 记录一次真实复制
    @param [in] other 借用源对象，副本共享原计数器
    */
    LockFreeQueueAddressOnly(const LockFreeQueueAddressOnly& other);

    /** 禁止经赋值转交载荷
    @param [in] other 不允许赋值的源对象
    @return 禁用此入口，不返回引用
    */
    LockFreeQueueAddressOnly& operator=(const LockFreeQueueAddressOnly& other) = delete;

private:
    // 借用至本对象析构，测试在同一线程执行
    size_t* m_copies;
};

// A deliberately non-default-constructible throwing payload.
class LockFreeQueueTestValue
{
public:
    // Independent payload identity checked after delivery
    int32_t m_value;
    // Optional destination-side effect run during output assignment, never copied into the queue
    std::function<void()> m_onAssign;
    // Number of successfully constructed payloads not yet destroyed
    static std::atomic<int32_t> m_live;
    // Quiescent-test switch for copy-construction failure
    static bool m_throwCopy;
    // Quiescent-test switch for partial output assignment failure
    static bool m_throwAssign;

    /** Construct a counted payload
    @param [in] value Independent test payload value
    */
    explicit LockFreeQueueTestValue(int32_t value);

    /** Copy, optionally injecting failure before object lifetime begins
    @param [in] other Source object borrowed for this operation
    */
    LockFreeQueueTestValue(const LockFreeQueueTestValue& other);

    /** Modify output then optionally throw; never modify the source
    @param [in] other Source object borrowed for this operation
    @return Reference to this object after successful assignment
    */
    LockFreeQueueTestValue& operator=(const LockFreeQueueTestValue& other);

    /** Release one counted lifetime
    */
    ~LockFreeQueueTestValue();
};

#if defined(_MSC_VER) && _MSC_VER < 1900
#define LOCK_FREE_QUEUE_TEST_NOTHROW throw()
#else
#define LOCK_FREE_QUEUE_TEST_NOTHROW noexcept
#endif

// Nonthrowing move payload used to detect an unnecessary copy on dequeue
class LockFreeQueueTestMove
{
public:
    // Independent payload identity checked after delivery
    int32_t m_value;

    /** Construct the value used by the independent move oracle
    @param [in] value Independent test payload value
    */
    explicit LockFreeQueueTestMove(int32_t value);

    /** Push must still copy
    @param [in] other Source object borrowed for this operation
    */
    LockFreeQueueTestMove(const LockFreeQueueTestMove& other);

    /** This throws, detecting an unnecessary copy in the nonthrowing-move path
    @param [in] other Source object borrowed for this operation
    @return Does not return normally; always throws the test exception
    */
    LockFreeQueueTestMove& operator=(const LockFreeQueueTestMove& other);

    /** Transfer and poison the source without throwing
    @param [in,out] other Source whose value is changed by the move assignment
    @return Reference to this object after successful assignment
    */
    LockFreeQueueTestMove& operator=(LockFreeQueueTestMove&& other) LOCK_FREE_QUEUE_TEST_NOTHROW;
};

// Throwing move payload used to verify the safe copy fallback
class LockFreeQueueTestThrowMove
{
public:
    // Independent payload identity checked after delivery
    int32_t m_value;

    /** Construct a value whose move must never be chosen
    @param [in] value Independent test payload value
    */
    explicit LockFreeQueueTestThrowMove(int32_t value);

    /** Copy on push
    @param [in] other Source object borrowed for this operation
    */
    LockFreeQueueTestThrowMove(const LockFreeQueueTestThrowMove& other);

    /** Safe fallback preserving the queued source
    @param [in] other Source object borrowed for this operation
    @return Reference to this object after successful assignment
    */
    LockFreeQueueTestThrowMove& operator=(const LockFreeQueueTestThrowMove& other);

    /** Poison the source and throw if the implementation chooses incorrectly
    @param [in,out] other Source whose value is changed by the move assignment
    @return Does not return normally; poisons the source and throws
    */
    LockFreeQueueTestThrowMove& operator=(LockFreeQueueTestThrowMove&& other);
};

// Callable whose copy can fail while configuring std::function.
class LockFreeQueueTestPolicy
{
public:
    // Quiescent-test switch for copy-construction failure
    static bool m_throwCopy;

    /** Construct a test policy
    */
    LockFreeQueueTestPolicy();

    /** Copy with a controlled exception
    @param [in] other Source object borrowed for this operation
    */
    LockFreeQueueTestPolicy(const LockFreeQueueTestPolicy& other);

    /** Request two extra nodes
    @param [in] context Growth snapshot borrowed only for this callback
    @return Two additional nodes
    */
    size_t operator()(const LockFreeQueueGrowContext& context) const;
};

// 以策略自身的计数验证跨配置切换的状态延续。
class LockFreeQueueCountingPolicy
{
public:
    /** 建立仅在静止测试线程使用的计数策略
    @param [out] observed 每次回调写入当前副本的调用次数，须比队列存活更久
    */
    explicit LockFreeQueueCountingPolicy(int32_t& observed);

    /** 记录一次增长请求并拒绝本次扩容
    @param [in] context 队列提供的增长上下文，仅在回调内有效
    @return 固定返回零
    */
    size_t operator()(const LockFreeQueueGrowContext& context);

private:
    // 测试方接收计数的变量。
    int32_t& m_observed;
    // 此策略副本累计收到的增长请求数。
    int32_t m_count;
};

// Stable IDs and independent test implementations, shared by all CLI selections.
class LockFreeQueueTests
{
public:
    /** Run selected cases and emit machine-readable PASS/FAIL lines
    @param [in] argc Argument count including the executable name
    @param [in] argv Non-null argument array borrowed until this call returns
    @return Zero on success; nonzero when arguments or workload validation fail
    */
    static int run(int argc, char** argv);

    /** Single producer, discard and complete FIFO oracle
    @return Whether every stated invariant passed
    */
    static bool fifo();

    /** Check actual generic atomic width, values and failed-CAS expected updates
    @return Whether every stated invariant passed
    */
    static bool atomicValues();

    /** A paused initial-batch owner cannot stop other producers or exceed capacity
    @return Whether every stated invariant passed
    */
    static bool initialBatches();

    /** Initial and grown block publication boundaries and complete physical-node reuse
    @return Whether every stated invariant passed
    */
    static bool growthTransitions();

    /** Large maintenance budgets stop after useful scans; zero/one preserve bounds
    @return Whether every stated invariant passed
    */
    static bool maintenanceBounds();

    /** 普通push及生产者上下文必须跨过任意次数未提交竞争，try入口仍一次尝试
    @return 接纳次数、顺序和剩余注入次数均符合预期
    */
    static bool retryContention();

    /** 登记槽被长期上下文占用时，关闭容量等待的 try 入队明确失败
    @return Whether every stated invariant passed
    */
    static bool registrationProgress();

    /** 私有缓存占用剩余额度时，绑定生产者关闭容量等待后明确失败
    @return Whether every stated invariant passed
    */
    static bool cacheResourceProgress();

    /** 核对竞争退避、成功路径/空轮询调度让步及普通入队的资源错误码
    @return Whether every stated invariant passed
    */
    static bool cooperativeProgress();

    /** Busy 仅表示 try 竞争；真实满额和状态错误必须独立，失败后可恢复
    @return Whether every stated invariant passed
    */
    static bool busyContract();

    /** Multiple producers: independent sequence/ID/accepted-set oracle
    @param [in] producers Number of producer threads; caller supplies a positive count
    @param [in] count Items per producer; total workload is producers multiplied by count
    @param [in] bounded Use a finite small pool to force capacity pressure
    @return Whether every stated invariant passed
    */
    static bool mpsc(size_t producers, size_t count, bool bounded);

    /** Verify the bounded cache and concurrent group sharing
    @return Whether every stated invariant passed
    */
    static bool cacheReuse();

    /** Pause a cache ownership transfer and exercise one-visit maintenance
    @return Whether every stated invariant passed
    */
    static bool cacheInterleavings();

    /** Check modular counts, leased-record handoff and concurrent observers
    @return Whether every stated invariant passed
    */
    static bool counters();

    /** 在队列静止时设置接近回绕的计数起点，再核对生产、消费及并发观察
    @param [in] distributed true 使用各登记槽的发布计数，false 使用统一计数
    @return 数量、提交顺序和排空状态均正确时返回 true
    */
    static bool counterMode(bool distributed);

    /** Repeat lifecycle transitions and independent instances
    @return Whether every stated invariant passed
    */
    static bool lifecycle();

    /** 验证新建及重新初始化的实例执行指定的维护及调度参数
    @return 全部边界与行为符合预期时返回true
    */
    static bool configuration();

    /** Immediate shared lifetime release and caller-owned raw pointers
    @return Whether every stated invariant passed
    */
    static bool ownership();

    /** Legal clear/push concurrency and payload cleanup
    @return Whether every stated invariant passed
    */
    static bool concurrentClear();

    /** Repeated reuse without new system allocations
    @return Whether every stated invariant passed
    */
    static bool reuse();

    /** Non-default construction and copy/assignment failures
    @return Whether every stated invariant passed
    */
    static bool exceptions();

    /** Verify 64-byte aligned, non-default-constructible inline storage
    @return Whether every stated invariant passed
    */
    static bool alignment();

    /** Invalid config, max=1 and uninitialized API results
    @return Whether every stated invariant passed
    */
    static bool boundaries();

    /** Threshold 0/positive, cap and speculative failure
    @return Whether every stated invariant passed
    */
    static bool thresholds();

    /** Policy return values/context/copy failure/saturation
    @return Whether every stated invariant passed
    */
    static bool policies();

    /** Each real pool allocation point, rollback and retry
    @return Whether every stated invariant passed
    */
    static bool allocations();

    /** Pause one producer at a publication boundary
    @param [in] point Whitebox publication boundary selected for the pause
    @return Whether every stated invariant passed
    */
    static bool publication(int32_t point);

    /** Resume the paused producer before consuming; preserve actual publication order
    @return Whether every stated invariant passed
    */
    static bool publicationOrder();

    /** Paused segment publishers, repeated reuse and structural exhaustion
    @return Whether every stated invariant passed
    */
    static bool segmentReuse();

    /** Bounded cached batches, paused ownership and complete reuse at the limit
    @return Whether every stated invariant passed
    */
    static bool cachedBatches();

    /** Payload contracts and canonical policy state across capacity modes
    @return Whether every stated invariant passed
    */
    static bool capacityContracts();

    /** Bound producer lease reuse, explicit release and synchronized handoff
    @return Whether every stated invariant passed
    */
    static bool reservedProducer();

    /** 固定池只归还两项时，两个仍绑定的上下文应能各自补回一项
    @return 值、外部项及两种发布顺序均满足额度复用和 FIFO 时返回 true
    */
    static bool scarceCredits();

    /** Concurrent reservation collisions and post-publication pause
    @return Whether every stated invariant passed
    */
    static bool reservations();

    /** Dynamic idle time, multiple blocks, minimum, regrowth
    @return Whether every stated invariant passed
    */
    static bool shrink();

    /** Pool traversal/closing/reclamation interleavings
    @return Whether every stated invariant passed
    */
    static bool poolInterleavings();

    /** Pause the sole consumer in copy/reclamation/block closure
    @return Whether every stated invariant passed
    */
    static bool pausedConsumer();

    /** One bounded queue throughout a timed window; exact per-lane accepted sets
    @param [in] seconds Active workload duration in seconds
    @param [in] producerSession Bind one producer context per worker
    @param [in] dynamicPool Use threshold one on the finite 256-node pool; no growth is permitted
    @param [in] prefixPool Use an 8192-node initial block with unlimited configured capacity but a policy declining growth
    @param [in] prefixPop Consume through popReadyPrefix with a 64-value budget
    @param [out] cancelled Optional stop flag for explicitly timed runs, set only when a stop was observed
    @return Whether every stated invariant passed
    */
    static bool steady(uint32_t seconds, bool producerSession = false, bool dynamicPool = false, bool prefixPool = false,
        bool prefixPop = false, bool* cancelled = nullptr);

    /** Set a small isolated pool; lifecycle is quiescent
    @param [in,out] queue Externally quiescent queue whose pool configuration is replaced
    @param [in] initial Initial physical node count, including the sentinel
    @param [in] maximum Physical node limit, or -1 for no configured limit
    @param [in] threshold Free-node level that triggers proactive growth
    @param [in] producers Number of producer threads; caller supplies a positive count
    @return Whether every stated invariant passed
    */
    static bool configure(LockFreeQueue<int32_t>& queue, size_t initial, int64_t maximum,
        size_t threshold = 0, size_t producers = 16);

    /** Map registry ID to a real test implementation
    @param [in] id Registered core case identifier
    @return Whether every stated invariant passed
    */
    static bool dispatch(int32_t id);
};