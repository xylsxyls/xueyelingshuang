#pragma once
#include <atomic>

/** 直接构造优化的独立复制次数观察器
*/
struct LockFreeMapTestCopyKey
{
public:
    // 键复制构造的实际次数
    static std::atomic<int> m_copies;
    // 从一开始的失败复制序号，零表示关闭；只在没有并发复制时设置
    static int m_failOnCopy;
    // 独立键值
    int m_value;

public:
    /** 构造源键，不计入复制次数
    @param [in] value 键值
    */
    explicit LockFreeMapTestCopyKey(int value);

    /** 计数并执行可能失败的复制
    @param [in] other 原键
    */
    LockFreeMapTestCopyKey(const LockFreeMapTestCopyKey& other);

    /** 为边界查询提供普通赋值，不计入构造次数
    @param [in] other 原键
    @return 当前对象
    */
    LockFreeMapTestCopyKey& operator=(const LockFreeMapTestCopyKey& other);

    /** 以独立键值建立严格弱序
    @param [in] other 右操作数
    @return 当前键严格小于右键时返回 true
    */
    bool operator<(const LockFreeMapTestCopyKey& other) const;
};

/** 默认构造可注入异常，显式构造可正常存入的代理赋值载荷
*/
struct LockFreeMapProxyValue
{
public:
    // 单线程控制下一段代理操作是否允许构造临时值
    static bool m_failDefault;

    // 赋值写入局部副本后再抛异常，不能将此副本提交给目标
    static bool m_failAssignment;

    // 由显式构造提供的测试值
    int m_value;

public:
    /** 按开关抛出受控异常，检测代理内部临时值构造的异常转换
    */
    LockFreeMapProxyValue();

    /** 建立可正常复制的初始载荷
    @param [in] value 实际写入值
    */
    explicit LockFreeMapProxyValue(int value);

    /** 复制业务值，不触发赋值注入
    @param [in] other 原值
    */
    LockFreeMapProxyValue(const LockFreeMapProxyValue& other) = default;

    /** 赋值后按开关抛出受控异常
    @param [in] other 借用的源数据
    @return 成功时返回当前对象
    */
    LockFreeMapProxyValue& operator=(const LockFreeMapProxyValue& other);
};

/** 可复制构造、不可赋值的键值对象
*/
struct LockFreeMapImmutableItem
{
public:
    // 初始化后不可改写的业务标识
    const int m_id;

public:
    /** 按业务标识排序
    @param [in] other 待比较条目
    @return 当前条目应排在前面时为真
    */
    bool operator<(const LockFreeMapImmutableItem& other) const;
};