#pragma once
#include <atomic>
#include <cstdint>
#include <exception>
#include <functional>
#include <thread>

// 仅对象池测试使用的固定槽线程所有者；先回收线程，再允许其借用的池和统计析构
class NetObjectPoolTestThreads
{
public:
    /** 建立空线程登记，不创建系统线程
    @param [in,out] completed 全部线程退出前有效的独立完成计数，构造时应为0
    */
    explicit NetObjectPoolTestThreads(std::atomic<uint32_t>& completed);

    /** 失败展开时先取消未执行任务、释放闸门，再join已创建线程
    */
    ~NetObjectPoolTestThreads();

    /** 将回调复制进尚未使用的固定线程槽；复制或创建失败保留已有线程所有权
    @param [in] action 有界测试工作，借用状态有效至finish或析构返回
    @param [in] producer 传给回调的生产者身份
    */
    void start(const std::function<void(uint32_t)>& action, uint32_t producer);

    /** 最多等待十秒，确认已创建线程均真实进入尚未打开的闸门
    */
    void waitReady();

    /** 等待已创建线程就绪后统一放行；全部join后重抛首个worker异常
    */
    void finish();

private:
    /** 只由创建线程调用，回收所有已启动且尚未join的线程
    */
    void join();

    /** 禁止复制线程回收责任
    @param [in] other 不可复制的线程所有者
    */
    NetObjectPoolTestThreads(const NetObjectPoolTestThreads& other);

    /** 禁止复制线程回收责任
    @param [in] other 不可赋值的线程所有者
    @return 不提供实现
    */
    NetObjectPoolTestThreads& operator=(const NetObjectPoolTestThreads& other);

private:
    // 本测试最大16个生产者，启动后不再进行容器扩容
    std::thread m_threads[16];
    // 各线程独占自己的异常槽，主线程只在join之后读取
    std::exception_ptr m_failures[16];
    // 已成功交给固定槽的线程数，只由创建线程修改
    uint32_t m_count;
    // 已进入闸门的真实线程数量
    std::atomic<uint32_t> m_ready;
    // 正常开始或异常清理时发布，不能留下永远等待的线程
    std::atomic<bool> m_start;
    // 析构清理时禁止尚未进入的测试回调执行
    std::atomic<bool> m_stop;
    // 借用至所有线程join之后，不负责释放
    std::atomic<uint32_t>* m_completed;
};

// 只在故障回归使用的回调复制探针，不修改分配器或生产对象池
class NetObjectPoolTestCopyFault
{
public:
    /** 借用覆盖回调复制和执行的故障状态
    @param [in,out] enabled 为true时后续复制抛出受控bad_alloc
    @param [in,out] throws 记录确实由探针触发的异常次数
    @param [in,out] calls 记录不应发生的回调执行
    */
    NetObjectPoolTestCopyFault(std::atomic<bool>& enabled, std::atomic<uint32_t>& throws,
        std::atomic<uint32_t>& calls);

    /** 在真实std::function复制边界触发受控失败
    @param [in] other 保持同一份借用状态的探针
    */
    NetObjectPoolTestCopyFault(const NetObjectPoolTestCopyFault& other);

    /** 记录错误执行，故障回归预期本函数不会被调用
    @param [in] producer 未使用的生产者身份
    */
    void operator()(uint32_t producer) const;

private:
    // 三份原子状态均由当前回归拥有，覆盖本探针所有副本
    std::atomic<bool>* m_enabled;
    // 受控复制异常计数
    std::atomic<uint32_t>* m_throws;
    // 不应执行的回调计数
    std::atomic<uint32_t>* m_calls;
};

// 测试用生命周期探针；仅测试工程持有，生产库不包含测试分支
struct NetObjectPoolTestValue
{
public:
    // 全局存活计数的借用，覆盖全部池对象
    std::atomic<uint32_t>* m_live;
    // 构造时保存的校验值
    uint64_t m_value;

public:
    /** 建立一份生命周期探针
    @param [in,out] live 存活统计，生命周期覆盖本对象
    @param [in] value 校验值
    */
    NetObjectPoolTestValue(std::atomic<uint32_t>& live, uint64_t value);

    /** 精确归还一次存活计数
    */
    ~NetObjectPoolTestValue();
};

// 对象池容量、跨线程引用与所有权转移测试
class NetObjectPoolTest
{
public:
    /** 验证增长、耗尽、复用、复制移动及并发最后释放；失败交给测试runner
    */
    static void run();

    /** 冷池并发扩容时不把其它增长者的预算预留误判为消息容量耗尽
    */
    static void concurrentGrowth();

    /** 受控验证部分启动回滚、worker异常回传和真实池对象释放
    */
    static void threadFailures();
};