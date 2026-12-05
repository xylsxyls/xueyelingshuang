#pragma once
#include "../../NetClientManager/NetClientManager/NetClientGatewayTask.h"

// 不可变资源快照在真实管理器中的成员指针类型。
typedef std::shared_ptr<const NetClientResourceConfig> NetClientManager::*ClientSnapshotMember;

// 本测试文件拥有的登记槽，在任何场景运行前由显式实例化填入。
extern ClientSnapshotMember g_clientSnapshot;

// 显式实例化时登记配置快照成员，不改变生产访问属性。
template<ClientSnapshotMember Member> struct ClientRegisterSnapshot
{
    // 本模板实例登记的真实快照成员。
    static const ClientSnapshotMember m_value;
};

// 一项独立的非法配置变更，供失败回滚表逐项验证。
struct ClientInvalidSetting
{
    // 失败时打印的准确字段名。
    const char* m_name;
    // 只修改传入的本次默认配置，不借用该对象。
    void (*m_apply)(NetClientResourceConfig& config);
};

#include "NetClientConfigureTest.inl"