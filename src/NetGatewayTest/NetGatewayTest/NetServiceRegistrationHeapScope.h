#pragma once
#if defined(_WIN32) && defined(_DEBUG)
#include <crtdbg.h>
#include <cstdint>

// 仅由独立service-registration审计进程的当前线程使用，不修改生产分配器。
class NetServiceRegistrationHeapScope
{
public:
    /** 为当前线程安装预算，并保存入口钩子；预算耗尽后持续拒绝普通堆分配
    @param [in] budget 拒绝前允许的分配次数，0拒绝第一次，负数只计数
    @param [in] single true 仅拒绝一次，此后恢复分配；false 在预算耗尽后持续拒绝
    @param [in] pauseMs 首个普通分配被放行前在本线程等待的毫秒数，默认为零
    */
    explicit NetServiceRegistrationHeapScope(int32_t budget, bool single = false, uint32_t pauseMs = 0);

    /** 在异常展开时也恢复入口钩子和禁用预算，不执行分配
    */
    ~NetServiceRegistrationHeapScope();

    /** 读取当前拥有线程实际遇到的普通分配次数
    @return 本作用域的ALLOC和REALLOC调用总数，含被拒绝的调用
    */
    uint32_t attempts() const;
    /** 读取当前拥有线程实际拒绝的分配次数
    @return 本作用域因预算耗尽拒绝的调用数
    */
    uint32_t rejected() const;
private:
    /** 禁止复制钩子恢复责任
    @param [in] other 不可复制的作用域
    */
    NetServiceRegistrationHeapScope(const NetServiceRegistrationHeapScope& other) = delete;
    /** 禁止赋值钩子恢复责任
    @param [in] other 不可赋值的作用域
    @return 禁用，无返回值
    */
    NetServiceRegistrationHeapScope& operator=(const NetServiceRegistrationHeapScope& other) = delete;
private:
    // 当前隔离进程在本轮注入前的CRT钩子，析构时恢复。
    _CRT_ALLOC_HOOK m_previous;
};
#endif