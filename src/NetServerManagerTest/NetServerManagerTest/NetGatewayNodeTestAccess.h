#pragma once
#include "../../NetServerManager/NetServerManager/NetGatewayNode.h"

// 仅供白盒用例定位主动拨号连接表。
struct GatewayWireOutboundAccess
{
    typedef std::map<uint64_t, NetObjectReference<NetGatewayNodeConnection>> NetGatewayNode::*Type;
};

// 仅供白盒用例定位主动拨号连接对象池。
struct GatewayWireOutboundPoolAccess
{
    typedef std::unique_ptr<NetObjectPool<NetGatewayNodeConnection>> NetGatewayNode::*Type;
};

// 仅供白盒用例定位待写入发现缓存的状态。
struct GatewayWireCacheDirtyAccess
{
    typedef bool NetGatewayNode::*Type;
};

// 仅供白盒用例定位请求关闭指定物理连接的操作。
struct GatewayWireCloseAccess
{
    typedef void (NetGatewayNode::*Type)(uint64_t, int32_t);
};

// m_boot的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestBoot
{
public:
    // 保留实际成员类型及调用约定。
    typedef uint64_t NetGatewayNode::*Type;
};

// m_candidates的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestCandidates
{
public:
    // 保留实际成员类型及调用约定。
    typedef std::map<std::pair<std::string, uint32_t>, NetObjectReference<NetGatewayNodeCandidate>> NetGatewayNode::*Type;
};

// m_channels的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestChannels
{
public:
    // 保留实际成员类型及调用约定。
    typedef std::map<std::pair<uint64_t, uint64_t>, uint64_t> NetGatewayNode::*Type;
};

// m_lastOutbound的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestLastOutbound
{
public:
    // 保留实际成员类型及调用约定。
    typedef uint64_t NetGatewayNode::*Type;
};

// m_lastRoute的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestLastRoute
{
public:
    // 保留实际成员类型及调用约定。
    typedef uint64_t NetGatewayNode::*Type;
};

// m_members的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestMembers
{
public:
    // 保留实际成员类型及调用约定。
    typedef std::map<std::string, NetObjectReference<NetGatewayNodeMember>> NetGatewayNode::*Type;
};

// m_meshDirty的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestMeshDirty
{
public:
    // 保留实际成员类型及调用约定。
    typedef bool NetGatewayNode::*Type;
};

// m_peers的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestPeers
{
public:
    // 保留实际成员类型及调用约定。
    typedef std::map<uint64_t, NetGatewayNodePeer> NetGatewayNode::*Type;
};

// m_pendingOpens的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestPendingOpens
{
public:
    // 保留实际成员类型及调用约定。
    typedef std::map<std::pair<uint64_t, uint64_t>, uint64_t> NetGatewayNode::*Type;
};

// m_recordBytes的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestRecordBytes
{
public:
    // 保留实际成员类型及调用约定。
    typedef uint64_t NetGatewayNode::*Type;
};

// m_routes的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestRoutes
{
public:
    // 保留实际成员类型及调用约定。
    typedef std::map<uint64_t, NetObjectReference<NetGatewayNodeRoute>> NetGatewayNode::*Type;
};

// m_snapshot的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestSnapshot
{
public:
    // 保留实际成员类型及调用约定。
    typedef std::string NetGatewayNode::*Type;
};

// m_snapshotAt的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestSnapshotAt
{
public:
    // 保留实际成员类型及调用约定。
    typedef uint64_t NetGatewayNode::*Type;
};

// m_snapshotRevision的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestSnapshotRevision
{
public:
    // 保留实际成员类型及调用约定。
    typedef uint64_t NetGatewayNode::*Type;
};

// select的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestSelect
{
public:
    // 保留实际成员类型及调用约定。
    typedef bool (NetGatewayNode::*Type)(uint64_t peer, uint32_t product, uint64_t instance, uint64_t now, NetGatewayNodeSelection& output) const;
};

// open的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestOpen
{
public:
    // 保留实际成员类型及调用约定。
    typedef int32_t (NetGatewayNode::*Type)(uint64_t peer, const NetInterfaceFrame& frame, bool mesh);
};

// flushRecords的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestFlushRecords
{
public:
    // 保留实际成员类型及调用约定。
    typedef void (NetGatewayNode::*Type)();
};

// pollMesh的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestPollMesh
{
public:
    // 保留实际成员类型及调用约定。
    typedef void (NetGatewayNode::*Type)();
};

// expireMembers的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestExpireMembers
{
public:
    // 保留实际成员类型及调用约定。
    typedef void (NetGatewayNode::*Type)(uint64_t now);
};

// remember的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestRemember
{
public:
    // 保留实际成员类型及调用约定。
    typedef int32_t (NetGatewayNode::*Type)(const NetInterfaceDirectoryPoint& point, bool verified);
};

// retire的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestRetire
{
public:
    // 保留实际成员类型及调用约定。
    typedef void (NetGatewayNode::*Type)(uint64_t route, uint64_t sender, int32_t reason);
};

// queueControl的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestQueueControl
{
public:
    // 保留实际成员类型及调用约定。
    typedef int32_t (NetGatewayNode::*Type)(uint64_t peer, const NetInterfaceFrame& frame, const std::string& bytes);
};

// onLinkClosed的测试侧类型选择，不向生产类增加测试入口。
struct NetNodeTestOnLinkClosed
{
public:
    // 保留实际成员类型及调用约定。
    typedef void (NetGatewayNode::*Type)(uint64_t peer, int32_t reason);
};

// 只在测试中取得原接收入口，不修改生产类。
struct NetNodeTestOnLinkRecord
{
public:
    // 原接收入口签名。
    typedef bool (NetGatewayNode::*Type)(uint64_t peer, const NetInterfaceTunnelRecord& record);
};

// 仅测试取得真实记录池，用于构造背压及关闭时已有的存储租约。
struct NetNodeTestRecordPool
{
public:
    // 不替换生产池，也不复制其实现
    typedef std::unique_ptr<NetGatewayNodeRecordPool> NetGatewayNode::*Type;
};

// 测试仅从真实池构造前置路由，不给生产代码增加白盒钩子。
struct NetNodeTestRoutePool
{
public:
    // 保留实际成员类型。
    typedef std::unique_ptr<NetObjectPool<NetGatewayNodeRoute>> NetGatewayNode::*Type;
};

// 观察节点自身的本机适配器；回调实际经此实例映射运输代次。
struct NetNodeTestLocalListener
{
public:
    typedef NetGatewayNodeListener NetGatewayNode::*Type;
};

// 每个标签的槽只保存类型匹配的成员指针，在进入测试 main 前由显式实例化登记。
template<class Tag>
struct NetNodeTestSlot
{
public:
    /** 首次登记时初始化成员指针，避免不同模板静态初始化的先后顺序覆盖登记值
    @return 只在测试进程启动阶段写入的成员指针槽，不持有生产对象
    */
    static typename Tag::Type& value();
};

// 显式实例化仅在测试工程中登记指定成员，不改变生产类访问属性。
template<class Tag, typename Tag::Type Member>
struct NetNodeTestMember
{
public:
    // 静态初始化将真实成员地址登记到对应类型槽。
    static const typename Tag::Type s_member;
};

#include "NetGatewayNodeTestAccess.inl"