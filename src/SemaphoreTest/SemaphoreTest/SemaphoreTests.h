#pragma once
#ifdef _WIN32
// Windows 白盒直接编译生产副本，不自动链接 SDK，正式入口由示例独立验证。
#include "Semaphore.h"
#else
#include "SemaphoreAPI.h"
#endif
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#ifdef SEMAPHORE_TEST_INSTRUMENTATION
#include "SemaphoreCount.h"

/** 白盒用例直接借用内部记录，判定中途抛出异常时仍须逐一归还。仅用于非计时用例。
*/
class SemaphoreTestRecords
{
public:
    /** 绑定一个事件池或计数池，借用期覆盖本对象和所有测试线程
    @param [in,out] events 事件池，计数用例为空
    @param [in,out] counts 计数池，事件用例为空
    @param [in,out] state 计数池对应的原子状态，事件用例为空
    */
    SemaphoreTestRecords(SemaphoreEventPool* events, SemaphoreCount* counts, std::atomic<uint64_t>* state);

    /** 工作线程退出后，归还失败路径仍持有的记录，并清理大计数
    */
    ~SemaphoreTestRecords();

    /** 跟踪本次实际取得的记录。空指针表示未登记，不占槽位
    @param [in] record 由所绑定池返回的记录
    */
    void remember(SemaphoreEventRecord* record);

    /** 从跟踪表撤下，再归还给原池，避免地址复用时误删下一次登记
    @param [in] record 当前登记
    @return 被测池的真实交付结果
    */
    bool finish(SemaphoreEventRecord* record);

private:
    /** 归还已独占的非空记录
    @param [in] record 待归还记录
    @return 是否已被通知
    */
    bool release(SemaphoreEventRecord* record);

private:
    // 二选一的原池，不转移所有权
    SemaphoreEventPool* m_events;
    // 计数夹具直接持有的池
    SemaphoreCount* m_counts;
    // 与计数池一起使用的外部状态
    std::atomic<uint64_t>* m_state;
    // 覆盖最大退役积压用例的 256 个槽，避免动态申请干扰故障注入
    std::atomic<SemaphoreEventRecord*> m_slots[256];
};

/** 事件白盒夹具。基类先构造、最后析构，工作线程必须在夹具析构前回收
*/
class SemaphoreTestEventPool : public SemaphoreEventPool
{
public:
    /** 构造测试池
    @param [in] config 被测容量及策略
    */
    explicit SemaphoreTestEventPool(const SemaphorePoolConfig& config);

    /** 登记后记住借用
    @param [out] record 等待记录或空指针
    @param [in] deadline 原始预算，空表示无限
    @return 事件池原始结果
    */
    SemaphoreResult begin(SemaphoreEventRecord*& record, const SemaphoreDeadline* deadline = nullptr);

    /** 结束一次事件登记
    @param [in] record 本池的等待记录
    @return 是否已交付
    */
    bool finish(SemaphoreEventRecord* record);

private:
    // 直接调用内部接口产生的待归还记录
    SemaphoreTestRecords m_records;
};

/** 计数白盒夹具。绑定的原子状态须先于夹具构造
*/
class SemaphoreTestCountPool : public SemaphoreCount
{
public:
    /** 构造测试池
    @param [in,out] state 整个用例借用的计数状态
    @param [in] config 被测容量及策略
    */
    explicit SemaphoreTestCountPool(std::atomic<uint64_t>& state, const SemaphorePoolConfig& config = SemaphorePoolConfig());

    /** 尝试消费或登记，跟踪实际登记的记录
    @param [out] record 等待记录或空指针
    @param [in] probe 是否只探测
    @param [in] deadline 原始预算，空表示无限
    @param [in] policy 本次等待策略，空表示不退避
    @return 计数池原始结果
    */
    SemaphoreResult begin(SemaphoreEventRecord*& record, bool probe, const SemaphoreDeadline* deadline = nullptr,
        const SemaphoreWaitPolicy* policy = nullptr);

    /** 结束一次计数登记
    @param [in] record 本池的等待记录
    @return 是否已交付
    */
    bool finish(SemaphoreEventRecord* record);

private:
    // 调用基类时始终使用同一份外部计数
    std::atomic<uint64_t>* m_state;
    // 直接调用内部接口产生的待归还记录
    SemaphoreTestRecords m_records;
};
#endif

/** 测试线程所有者，捕获全部工作线程异常并在被借用状态销毁前回收线程
*/
class SemaphoreTestThreads
{
public:
    /** 预留测试线程容器，申请失败由测试入口捕获
    */
    SemaphoreTestThreads();

    /** 判定抛异常时仍回收所有已启动线程
    */
    ~SemaphoreTestThreads();

    /** 启动一个捕获异常的测试线程
    @param [in] task 测试步骤，捕获对象必须活到线程回收
    */
    void start(const std::function<void()>& task);

    /** 回收独占的工作线程，系统错误后保持引用有效并延迟重试，永久失败由宿主进程限时保护
    @param [in,out] threads 当前测试夹具持有的线程，不含调用线程
    @return 未遇到回收异常时为真
    */
    static bool collect(std::vector<std::thread>& threads);

    /** 回收全部线程并将工作线程异常报告为测试失败
    */
    void join();

private:
    // 测试线程独立于被测Semaphore，不经线程管理器反向使用被测对象
    std::vector<std::thread> m_threads;
    // 工作线程异常累计，不允许异常逃出线程入口
    std::atomic<int32_t> m_errors;
};

/** 独立于被测对象的定向暂停门，只用于测试交错
*/
class SemaphoreTestGate
{
public:
    /** 准备暂停点
    @param [in] point 本地钩子编号或池钩子编号加100
    */
    explicit SemaphoreTestGate(int32_t point);

    /** 析构前释放暂停线程
    */
    ~SemaphoreTestGate();

    /** 仅暂停第一个命中指定位置的线程，五秒内未放行则记录失败，在线程回收后报告
    @param [in] point 实际到达的钩子编号
    */
    void hit(int32_t point);

    /** 至多等待五秒确认测试线程到达
    @return 是否在期限内到达
    */
    bool reached();

    /** 解除暂停并禁止本轮再次进入
    */
    void release();

private:
    // 测试暂停协议使用独立系统同步，不属于Semaphore实现或性能计时
    std::mutex m_mutex;
    // 暂停门状态变化通知
    std::condition_variable m_changed;
    // 本轮选定的钩子编号
    int32_t m_point;
    // 第一个目标线程是否已到达
    bool m_arrived;
    // 本轮是否已解除暂停
    bool m_released;
};

/** 当前原生测试共用的断言、线程控制与独立进程入口
*/
class SemaphoreTests
{
public:
    /** 验证等待者进展、直接交付和持续竞争；私有交错仅在测试生成副本启用
    @param [in] id 稳定用例82至86，大计数85由progressCases执行
    @return 已执行返回true，不适用配置返回false
    */
    static bool fairness(int32_t id);

    /** 供两个独立移动宿主或桌面进程执行同一会话，各自把退出码交给启动方。
    @param [in] id 41为分步、60为组合往返
    @param [in] role owner创建并等待就绪，peer收到READY后连接
    @param [in] logicalName 每次运行独占的基础名称，最多29字节
    @return 0表示本角色通过，2表示参数错误；资源或断言失败由入口记录
    */
    static int32_t session(int32_t id, const std::string& role, const std::string& logicalName);

    /** 命名通知子进程入口
    @param [in] name 父进程生成的本轮唯一名称
    @param [in] exchange 是否进行200次组合往返
    @param [in] firstTimeout 首个请求等待预算；自动子进程用-1，独立宿主使用有限预算
    @return 退出码
    */
    static int32_t peer(const std::string& name, bool exchange = false, int32_t firstTimeout = -1);

    /** 通过异常将失败交给测试入口记录，不主动崩溃
    @param [in] ok 独立预期是否满足
    @param [in] text 失败说明
    */
    static void check(bool ok, const char* text);

    /** 直接构造的白盒池须在首次操作前完成预分配，不能靠后续增长掩盖初始化失败
    @param [in] pool 独占且尚未使用的事件池或计数池
    @param [in] initial 本次配置的初始容量
    */
    template <typename Pool>
    static void checkPool(const Pool& pool, size_t initial);

    /** 取得测试用单调时钟
    @return 毫秒
    */
    static double now();

    /** 测试调度延迟
    @param [in] ms 毫秒
    */
    static void pause(int32_t ms);

public:
    /** 执行稳定用例
    @param [in] id 稳定编号
    @return 本配置不适用返回false，判定失败抛异常
    */
    static bool runCase(int32_t id);

    /** 核对进程 CPU 总时长与同一轮墙钟及可用处理器数是否相容
    @param [in] cpuMs 进程累计 CPU 毫秒数
    @param [in] elapsedMs 实际工作量起止时刻之差，单位毫秒
    @param [in] affinity 非零的进程处理器掩码
    @return 计时非负且没有超过计时误差放宽后的上界时返回真
    */
    static bool cpuTimeValid(double cpuMs, double elapsedMs, uint64_t affinity);

    /** 检查本地计数为空，不能将系统失败或能力拒绝当成超时
    @param [in,out] sem 当前测试对象，有余量时探测会消费一个许可
    @return 零预算等待明确超时且未提交时返回真
    */
    static bool countEmpty(Semaphore& sem);

    /** 通过真实打开结果检查命名对象不存在，禁止将权限或资源错误当作撤名成功
    @param [in,out] endpoint 未连接的对象，意外打开成功时由调用方负责释放
    @param [in] logicalName 符合平台要求的逻辑名
    @return 系统明确报告对象不存在时返回真
    */
    static bool processMissing(Semaphore& endpoint, const std::string& logicalName);

    /** 生成本进程本用例独占名称
    @param [in] suffix 用例编号
    @return 逻辑名称
    */
    static std::string name(int32_t suffix);

    // 用例分组的原生入口，返回值区分实际执行和当前配置不适用。
    typedef bool (*CaseFunction)(int32_t id);

    /** 查找原生功能用例实现，供启动检查和实际分派共同使用
    @param [in] id 稳定编号
    @return 功能用例入口，专用程序及未知编号返回空
    */
    static CaseFunction handler(int32_t id);

private:

    /** 等待四个事件记录占用，白盒额外确认四次入链
    @param [in,out] sem 当前轮对象
    @param [in] limit 单调时钟截止毫秒数
    */
    static void awaitEventGroup(Semaphore& sem, double limit);

    /** 向已占位的事件等待者提交一次通知，公开构建只重试没有接收者的未提交结果
    @param [in,out] sem 目标实例
    @return 最后一次尝试的状态和提交标志
    */
    static SemaphoreResult publishOne(Semaphore& sem);

    /** 检查同一对象两类等待同时在场时的接收隔离
    @param [in] prepared 是否预备系统组合后端
    @param [in] eventFirst 是否先通知事件
    */
    static void mixedWait(bool prepared, bool eventFirst);

    /** 长片段单等待者主动收发，防止短片段到期掩盖提示错误
    @param [in] mode 0竞争计数，1优先计数，2事件
    */
    static void longSliceWake(int32_t mode);

    /** 零预算组合探测及发送竞争期限
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool exchangeDeadlineCases(int32_t id);

    /** 本地长片段与主动唤醒
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool longSliceCase(int32_t id);

    /** 等待策略各字段的生效范围
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool policyCase(int32_t id);

    /** 容量重试和退避
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool retryCase(int32_t id);

    /** 公平交付和大计数
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool progressCases(int32_t id);

    /** 本地计数、预算与往返
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool countCases(int32_t id);

    /** 在独立实例上验证事件不积存、单发与一次广播
    @param [in] id 30为默认后端，63为预备后端
    @return 仅公开构建遇到无法排除迟登记的超时返回假，确定的错误抛出异常
    */
    static bool eventGroup(int32_t id);

    /** 非积存事件、混合等待和登记边界
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool eventCases(int32_t id);

    /** 池的增长、收缩、回收及压力
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool poolCases(int32_t id);

    /** 系统错误与提交状态
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool faultCase(int32_t id);

    /** 命名通知流程、独立进程和所有权
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool processCases(int32_t id);

    /** 故障清理、资源边界及系统限制
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool resourceCases(int32_t id);

    /** 跨进程组合等待与故障
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool processExchangeCases(int32_t id);

    /** 本地组合准备和竞争
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool localExchangeCases(int32_t id);

    /** 登记地址寿命和回收时序
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool recordCases(int32_t id);

    /** 退役回收总预算和摘链
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool recordReuseCase(int32_t id);

    /** 平台等待、名称、对齐和并发组合交付
    @param [in] id 本组稳定用例编号
    @return 已执行为真，本构建不适用为假，缺少分派时向入口报告异常
    */
    static bool backEndCases(int32_t id);
};

#include "SemaphoreTests.inl"