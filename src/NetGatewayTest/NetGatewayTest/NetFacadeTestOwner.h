#pragma once
#include <cstdint>
#include <cstdio>

// 测试资源守卫；cleanup须同步收敛回调并释放资源，所有借用对象必须比守卫更早构造。
template<class Handle>
class NetFacadeTestOwner
{
public:
    /** 在资源创建之前接管输出变量，创建中途抛异常也能回收已发布的句柄
    @param [in,out] handle 用例的唯一拥有指针，生命周期长于本守卫
    @param [in] cleanup 成功时清空handle的同步销毁函数，不调用测试checkpoint
    */
    NetFacadeTestOwner(Handle& handle, int32_t (*cleanup)(Handle&));

    /** 正常离开或异常展开时同步收尾资源，不覆盖原始异常
    */
    ~NetFacadeTestOwner();
private:
    /** 禁止复制资源释放责任
    @param [in] other 不可复制的守卫
    */
    NetFacadeTestOwner(const NetFacadeTestOwner& other) = delete;
    /** 禁止赋值资源释放责任
    @param [in] other 不可赋值的守卫
    @return 禁用，无返回值
    */
    NetFacadeTestOwner& operator=(const NetFacadeTestOwner& other) = delete;
private:
    // 唯一拥有指针的引用；正常销毁清空后析构不再次调用生产入口。
    Handle& m_handle;
    // 同步销毁当前提供方资源的函数，不拥有额外状态。
    int32_t (*m_cleanup)(Handle&);
};

#include "NetFacadeTestOwner.inl"