#pragma once
#include "LockFreeHashMapPool.h"
#include "LockFreeHashMapTestThread.h"

/** 检查独立池的扩展对齐，无需在不支持该对齐的工具链上构造对象
*/
#if defined(_MSC_VER)
struct __declspec(align(16)) LockFreeHashMapPoolAlignedValue
#else
struct alignas(16) LockFreeHashMapPoolAlignedValue
#endif
{
    // 载荷首地址要求 16 字节对齐
    uint64_t m_value;
};

/** 为固定容量且不缩容的竞争用例记录每个实际槽的独立所有权
*/
struct LockFreeHashMapPoolTestOwner
{
public:
    // 第一次遇到的槽地址，测试结束前不再改动
    std::atomic<uintptr_t> m_address;
    // 在构造之前抢占，载荷完成析构计账后才归还
    std::atomic<bool> m_active;
public:
    /** 初始化一个尚未关联槽地址的标记
    */
    LockFreeHashMapPoolTestOwner();
};

/** 池模块的独立测试载荷，记录构造、析构和复制异常
*/
struct LockFreeHashMapPoolTestValue
{
public:
    // 每个有效载荷的独立标记
    uint64_t m_value;
    // 只在并发申请夹具中关联外部所有权标志，寿命覆盖池析构
    std::atomic<bool>* m_owner;
    // 当前仍存活的载荷数
    LOCKFREEHASHMAP_TEST_ALIGN_64 static std::atomic<int64_t> s_live;
    // 构造为 true 时主动抛出可捕获异常，不触发进程崩溃
    static std::atomic<bool> s_throw;
    // 指定标记的析构暂停，负一关闭，只由当前夹具设置
    LOCKFREEHASHMAP_TEST_ALIGN_64 static std::atomic<int64_t> s_pause;
    // 析构进入暂停点的通知
    static std::atomic<bool> s_entered;
    // 允许已暂停析构继续完成
    static std::atomic<bool> s_resume;
public:
    /** 构造一个可独立核对的载荷
    @param [in] value 数据标记
    */
    explicit LockFreeHashMapPoolTestValue(uint64_t value);

    /** 归还存活计数
    */
    ~LockFreeHashMapPoolTestValue();
};

/** 模块测试进程独占的分配计账和故障注入，不进入性能程序
*/
struct LockFreeHashMapPoolTestAllocation
{
    // main 完成运行库初始化后才开启，避免全局构造顺序影响故障注入
    static bool s_tracking;
    // 全过程成功申请次数，用于区分从未申请和申请后立即释放
    LOCKFREEHASHMAP_TEST_ALIGN_64 static std::atomic<int64_t> s_total;
    // 实际成功申请且尚未释放的数量
    LOCKFREEHASHMAP_TEST_ALIGN_64 static std::atomic<int64_t> s_live;
    // -1 不注入，零使下次申请失败
    LOCKFREEHASHMAP_TEST_ALIGN_64 static std::atomic<int64_t> s_fail;
    // 非零时只让指定字节数的申请参与s_fail倒计数，隔离返回向量的调试代理分配
    static std::atomic<size_t> s_failSize;
    // 单线程故障夹具持续拒绝申请，覆盖标准库自身的再次申请，退出注入范围后必须清除
    static std::atomic<bool> s_failAll;
};

/** 按独立预期验证位图分配、代际回收和有界预算
*/
class LockFreeHashMapPoolTests
{
public:
    /** 执行所有模块用例并正常返回结果
    @return 零为全部通过，非零为失败
    */
    static int run();
private:
    /** 只运行标准库线程及异常，不调用池，建立稳定的运行库分配基线
    */
    static void warmRuntime();

    /** 记录预期，不使用断言或主动终止
    @param [in] condition 核验结果
    @param [in] name 独立预期名称
    */
    static void check(bool condition, const char* name);

    /** 验证不同位图尾部、满池、重用、退休和外部静止释放
    */
    static void boundaries();

    /** 对初始化与增长的每个申请点注入失败并核对额度及泄漏
    */
    static void exceptions();

    /** 需求增长期间由另一线程归还候选，检查策略拒绝可重查而策略抛异常必须保留失败
    */
    static void growthDuringRelease();

    /** 验证正阈值、零阈值、策略拒绝和策略抛异常
    */
    static void policies();

    /** 主线程限时等待指定暂停点，超时由调用者恢复工作线程并收拢
    @param [in] entered 由工作线程在达到暂停点后置真
    */
    static void waitForPause(const std::atomic<bool>& entered);

    /** 暂停保护者，验证退休槽不能提前析构且容量失败可返回
    */
    static void paused();

    /** 暂停批量回收中的析构，其他线程仍能增长及完成申请，旧槽不会提前复用
    */
    static void pausedDestructor();

    /** 同一位图字中并发发布新退役位，验证暂停回收者不覆盖新责任，未过宽限期的位完整归还
    @param [in] capacity 固定单块容量，分别覆盖小块和启用退役计数的大块
    */
    static void overlappingReclaim(size_t capacity);

    /** 多线程竞争有限额度，独立核对载荷、占用与回收总量
    */
    static void contention();

    /** 验证增长临界值、缩容上下文及不足整块或空闲要求为零的决策
    */
    static void policyBoundaries();

    /** 核对多块缩容下限和持续空闲，多线程环境增加维护与申请、统计并发
    */
    static void shrinking();

    /** 从系统单调时钟独立采样归还之前的时间，不访问池的私有函数
    @return 与池空闲起点同一时基的毫秒下界，获取失败为零
    */
    static uint64_t releaseTime();

    /** 以与池相同的单调时基确认空闲满四毫秒，避免系统休眠提前结束造成误判
    */
    static void waitForIdle();

    /** 已关闭块在策略关闭或抛出异常时仍须完成安全释放
    */
    static void finishClosing();

    /** 策略执行期间重新借还整块，空闲起点不能早于最后一次归还
    */
    static void idleAfterPolicy();
private:
    // 主线程检查数
    static size_t s_checks;
    // 主线程失败数
    static size_t s_failed;
};