#pragma once

#if defined(_WIN32) && defined(_DEBUG)
#include <crtdbg.h>

// 仅供隔离测试进程保存入口堆钩子；异常离开也撤销故障注入。
class NetGatewayCrtHookScope
{
public:
    /** 保存并暂时清空入口钩子，后续场景可按需安装自己的故障预算
    */
    NetGatewayCrtHookScope();

    /** 恢复入口钩子，不进行堆分配
    */
    ~NetGatewayCrtHookScope();

private:
    // 进入独立审计时的CRT钩子，不拥有任何外部对象。
    _CRT_ALLOC_HOOK m_previous;

private:
    /** 禁止复制恢复责任
    @param [in] other 不被复制的钩子作用域
    */
    NetGatewayCrtHookScope(const NetGatewayCrtHookScope& other) = delete;

    /** 禁止转让恢复责任
    @param [in] other 不被赋值的钩子作用域
    @return 禁用，不产生返回值
    */
    NetGatewayCrtHookScope& operator=(const NetGatewayCrtHookScope& other) = delete;
};
#endif