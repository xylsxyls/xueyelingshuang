#pragma once
#include <stdexcept>
#include "NetSenderTestAccess.h"

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestProxyState
{
public:
    typedef NetSenderServiceProxyState* NetSenderServiceProxy::*Type;
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestServiceState
{
public:
    typedef NetSenderServiceState* NetSenderService::*Type;
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestGatewayState
{
public:
    typedef NetSenderServiceGatewayState* NetSenderServiceGateway::*Type;
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestOutgoingPhase
{
public:
    typedef NetSenderServiceOutgoingPhase NetSenderServiceOutgoingTransport::*Type;
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestOutgoingProduct
{
public:
    typedef uint32_t NetSenderServiceOutgoingTransport::*Type;
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestOutgoingOwner
{
public:
    typedef NetSenderServiceGatewayState* NetSenderServiceOutgoingTransport::*Type;
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestOutgoingControl
{
public:
    typedef bool (NetSenderServiceOutgoingTransport::*Type)(const NetInterfaceFrame&);
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestOutgoingRecord
{
public:
    typedef bool (NetSenderServiceOutgoingTransport::*Type)(const NetInterfaceTunnelRecord&);
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestOutgoingClosed
{
public:
    typedef void (NetSenderServiceOutgoingTransport::*Type)(int32_t, bool);
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestManagedHandler
{
public:
    typedef uint64_t NetSenderServiceManaged::*Type;
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestManagedListener
{
public:
    typedef NetSenderServiceListener* NetSenderServiceManaged::*Type;
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestManagedPeers
{
public:
    typedef std::map<uint64_t, NetSenderServiceManagedPeer> NetSenderServiceManaged::*Type;
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestManagedProduct
{
public:
    typedef uint32_t NetSenderServiceManaged::*Type;
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestManagedQueue
{
public:
    typedef NetSenderServiceQueue NetSenderServiceManaged::*Type;
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestManagedRoots
{
public:
    typedef std::map<uint64_t, uint64_t> NetSenderServiceManaged::*Type;
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestManagedRouter
{
public:
    typedef NetEndpointRouter NetSenderServiceManaged::*Type;
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestManagedPush
{
public:
    typedef int32_t (NetSenderServiceManaged::*Type)(uint32_t, uint64_t, const NetInterfaceFrame&, const NetInterfaceOrigin&);
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestManagedPump
{
public:
    typedef void (NetSenderServiceManaged::*Type)(uint32_t);
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestManagedAttach
{
public:
    typedef int32_t (NetSenderServiceManaged::*Type)(uint64_t, uint32_t, const NetInterfaceOrigin&, uint64_t&);
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestManagedAdd
{
public:
    typedef int32_t (NetSenderServiceManaged::*Type)(uint64_t, uint32_t, const NetInterfaceOrigin&, const uint32_t*, uint64_t&);
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestManagedClientClosed
{
public:
    typedef void (NetSenderServiceManaged::*Type)(uint64_t, int32_t);
};

// 仅测试持有真实私有成员的精确类型，不改变库的ABI。
struct NetServiceTestManagedServiceClosed
{
public:
    typedef void (NetSenderServiceManaged::*Type)(int32_t);
};

// 各测试成员的原始地址，仅由下方显式实例化登记。
template<class Tag>
struct NetServiceTestRegistry
{
public:
    /** 返回本标签唯一登记槽；首次登记前为空
    @return 原始成员指针的测试存储引用
    */
    static typename Tag::Type& member();
};

// 通过标准显式实例化取得成员地址，生产声明和符号保持原样。
template<class Tag, typename Tag::Type Member>
struct NetServiceTestMember
{
public:
    // 非惰性登记入口；只用于测试启动期间的固定成员地址写入。
    static const typename Tag::Type m_member;
};

/** 取得已登记的正式库成员地址
@param [in] tag 选择原始成员指针类型
@return 对应成员地址；登记缺失时抛出测试失败
*/
template<class Tag> typename Tag::Type netServiceTestMember(Tag tag);

#include "NetServiceTestAccess.inl"