#pragma once
#include <stdexcept>
#include "../../NetClientManager/NetClientManager/NetClientOpaqueGateway.h"
#include "../../NetClientManager/NetClientManager/NetClientManager.h"

// 测试侧读取目录生命周期，不给生产网关增加测试字段或入口。
struct NetOpaqueTestDiscovery
{
public:
    // 原始成员指针类型，保持生产类访问属性及ABI。
    typedef NetGatewayDiscovery NetClientOpaqueGateway::*Type;
};

// 只读等待实际任务预热；不改变Manager的状态或授权
struct NetManagerTestTask
{
public:
    // 与正式成员完全相同的共享引用成员地址
    typedef std::shared_ptr<NetClientGatewayTask> NetClientManager::*Type;
};

// 各测试成员的原始地址，仅由下方显式实例化登记。
template<class Tag>
struct NetOpaqueTestRegistry
{
public:
    /** 返回本标签唯一登记槽；首次登记前为空。
    @return 原始成员指针的测试存储引用
    */
    static typename Tag::Type& member();
};

// 通过标准显式实例化取得成员地址，生产声明和符号保持原样。
template<class Tag, typename Tag::Type Member>
struct NetOpaqueTestMember
{
public:
    // 非惰性登记入口；只用于测试启动期间的固定成员地址写入。
    static const typename Tag::Type m_member;
};

/** 取得已登记的正式库成员地址
@param [in] tag 选择原始成员指针类型
@return 对应成员地址；登记缺失时抛出测试失败
*/
template<class Tag> typename Tag::Type netOpaqueTestMember(Tag tag);

#include "NetClientOpaqueGatewayTestAccess.inl"