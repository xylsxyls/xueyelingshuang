#pragma once
#include "NetWork/NetWorkAPI.h"

class NetClientOpaqueGateway;
struct NetClientRelayConfig;

// 输入终止后只保留另一端已接纳的输出，两个执行者均收敛后才回收对象。
enum NetClientOpaquePhase
{
    // 两端正常转发，可以接纳新的完整记录
    NET_CLIENT_OPAQUE_ACTIVE,
    // 本机输入已结束，等待已接纳的 TCP 输出排空
    NET_CLIENT_OPAQUE_DRAIN_TCP,
    // 远端输入已结束，等待已接纳的本机 IPC 输出排空
    NET_CLIENT_OPAQUE_DRAIN_IPC,
    // 已经终止转发，等待执行者安全回收对象
    NET_CLIENT_OPAQUE_CLOSED
};

// 每本机端点独占一个透明TCP，避免把不同业务进程的旧TLS流混接到新节点。
class NetClientOpaqueGatewayPeer : public NetRelayTransportListener
{
public:
    /** 绑定本机代次，不启用网络
    @param [in] owner 父网关
    @param [in] local 本机代次
    @param [in] config 父网关的中继配置，仅借用到运输构造完成
    */
    NetClientOpaqueGatewayPeer(NetClientOpaqueGateway& owner, uint64_t local, const NetClientRelayConfig& config);

    /** 监听字段析构前关闭原始运输层
    */
    ~NetClientOpaqueGatewayPeer();

    /** 记录远端连接就绪，不改变业务端点TLS状态
    @param [in] peer 远端运输代次
    */
    virtual void onRelayConnected(uint64_t peer);

    /** 将远端完整记录提交给本机端点，保持逐端点FIFO
    @param [in] peer 远端运输代次
    @param [in] record 回调期间借用的透明记录
    @return false为本机有界背压；true已接纳或已关闭
    */
    virtual bool onRelayRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 通知父网关远端失效，不把旧TLS流重放给新入口
    @param [in] peer 远端运输代次
    @param [in] reason 运输关闭原因
    */
    virtual void onRelayClosed(uint64_t peer, int32_t reason);

public:
    // 借用父网关，父对象在全部peer停止并销毁后释放
    NetClientOpaqueGateway* m_owner;
    // 对应本机端点的不可复用代次
    uint64_t m_local;
    // 对应远端TCP运输代次，连接尚未接纳时为0
    uint64_t m_remote;
    // 本端点独占的透明TCP适配，析构前停止全部回调
    NetRelayTransport m_transport;
    // 本模块保存的固定值候选，不借用发现器的字符串或堆内存
    NetClientDiscoveryPoint m_address;
    // 已收到远端连接就绪，可提交本机排队记录
    bool m_connected;
    // 唯一执行者维护转发、单向排空与回收阶段
    NetClientOpaquePhase m_phase;
    // 首次终止原因，排空成功后用于关闭另一端
    int32_t m_reason;
    // 开始排空的单调毫秒时刻，等候下游不会重置起点
    uint64_t m_drainSince;
};