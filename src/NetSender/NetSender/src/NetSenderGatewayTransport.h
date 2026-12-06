#pragma once
#include "NetSenderDesktopBackend.h"
#include "NetSenderLink.h"
#include <memory>

class NetSenderGatewayPermit;
#include "NetInterface/NetInterfaceAPI.h"

// 桌面IPC运输工厂，每次恢复重新发现网关代次，不持有网络对象
class NetSenderAPI NetSenderGatewayTransportFactory : public NetGatewayTransportFactory
{
public:
    /** 创建借用桌面收件箱的重连工厂，不拥有收件箱
    @param [in] inbox 借用至会话停止
    @param [in] pid 固定本机PID，0按标准名称发现
    */
    NetSenderGatewayTransportFactory(NetSenderLocalInbox& inbox, int32_t pid);

    /** 绑定本代专用配置，默认构造重载保留原有行为
    @param [in] inbox 注册的收件箱
    @param [in] pid 本机目标进程号
    @param [in] config 复制回调及其宿主上下文，宿主存活到停止
    */
    NetSenderGatewayTransportFactory(NetSenderLocalInbox& inbox, int32_t pid, const NetSenderDesktopConfig& config);

    /** 在公开会话接纳时固定本业务许可；同一工厂后续恢复不重新登记
    @return NI_OK已固定或固定PID模式；失败保持原结果，不借新代次重试
    */
    int32_t prepareGateway();

    /** 创建本轮独占IPC运输，不创建网络连接
    @return 调用者拥有的新实例，分配失败抛异常由会话处理
    */
    virtual NetGatewayTransport* create();

private:
    /** 禁止复制借用关系及接入身份
    @param [in] other 原工厂
    */
    NetSenderGatewayTransportFactory(const NetSenderGatewayTransportFactory& other);

    /** 禁止复制借用关系及接入身份
    @param [in] other 原工厂
    @return 不可调用
    */
    NetSenderGatewayTransportFactory& operator=(const NetSenderGatewayTransportFactory& other);

private:
    // 本运输独立的配置回调及借用上下文
    NetSenderDesktopConfig m_config;
    // 借用至使用本工厂的会话停止
    NetSenderLocalInbox* m_inbox;
    // 固定PID或0发现模式
    int32_t m_pid;
    // 固定本次公开连接的许可，运输重建只能共享该许可。
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    std::shared_ptr<NetSenderGatewayPermit> m_permit;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 尚未捕获为NI_READY；之后保留原始接纳结果。
    int32_t m_prepared;
};

// 本机IPC管理运输适配，通过共享内存将透明业务记录交给网关
class NetSenderAPI NetSenderGatewayTransport : public NetGatewayTransport, private NetLinkTransportListener
{
public:
    /** 绑定本机IPC目标；地址不是身份，仍由管理TLS验证
    @param [in] inbox 借用已注册收件箱
    @param [in] pid 本机网关 PID，0 表示每次连接时查找就绪网关
    */
    NetSenderGatewayTransport(NetSenderLocalInbox& inbox, int32_t pid);

    /** 绑定本代专用配置，默认构造重载保留原有行为
    @param [in] inbox 注册的收件箱
    @param [in] pid 本机目标进程号
    @param [in] config 复制回调及其宿主上下文，宿主存活到停止
    */
    NetSenderGatewayTransport(NetSenderLocalInbox& inbox, int32_t pid, const NetSenderDesktopConfig& config);

    /** 工厂把同一公开连接的固定许可交给每次恢复尝试
    @param [in] inbox 已注册收件箱
    @param [in] pid 正数受控直达目标，0自动网关
    @param [in] config 本次运输配置副本
    @param [in] permit 固定许可，共享只在本模块唯一执行者使用
    @param [in] prepared 已捕获的结果，NI_READY表示独立运输尚未捕获
    */
    NetSenderGatewayTransport(NetSenderLocalInbox& inbox, int32_t pid, const NetSenderDesktopConfig& config,
        const std::shared_ptr<NetSenderGatewayPermit>& permit, int32_t prepared);

    /** 监听者有效期间停止
    */
    virtual ~NetSenderGatewayTransport();

    /** 在唯一协议执行者创建本轮本机IPC管理运输，管理握手完成前不报告就绪
    @param [in] address 数值目标地址；桌面IPC提供方忽略此字段
    @param [in] port TCP端口；桌面IPC提供方忽略此字段
    @param [in] options 本端角色和凭据，接纳时复制必要内容
    @param [in] listener 借用管理监听者，保持到shutdown完成
    @param [out] peer 已接纳的非零运输代次，失败为0
    @return NI_OK为开始连接，负数表示未接纳
    */
    virtual int32_t connect(const char* address, uint32_t port, const NetInterfaceLinkOptions& options,
        NetLinkTransportListener* listener, uint64_t& peer);

    /** 由唯一执行者推进管理握手及有界收发，不创建后台线程
    @return 是否仍有运行中的运输或待收敛状态
    */
    virtual bool poll();

    /** 将管理控制帧交给对应代次的有界输出
    @param [in] peer 当前运输代次
    @param [in] frame 调用期间借用，接纳后内部持有必要副本
    @return NI_OK为本层接纳，NI_LIMIT_EXCEEDED为背压，其他负数为失败
    */
    virtual int32_t sendControl(uint64_t peer, const NetInterfaceFrame& frame);

    /** 将透明业务记录交给对应代次，不解释业务密文
    @param [in] peer 当前运输代次
    @param [in] record 调用期间借用的完整记录
    @return NI_OK为本层接纳，NI_LIMIT_EXCEEDED为背压，其他负数为失败
    */
    virtual int32_t sendRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 由唯一执行者停止本轮运输，监听者必须保持有效至收敛
    */
    virtual void shutdown();

public:
    /** 查询本层待发数据是否全部交给下层；只由协议执行者调用
    @param [in] peer 当前连接代次
    @return OK全部交付，READY仍有本层待发数据，负数失败；不表示远端收到
    */
    virtual int32_t outputState(uint64_t peer) const;

private:
    /** 转交实际管理就绪，截止到达时不交付ready
    @param [in] peer 实际管理代次
    @param [in] identity 已认证身份，借用至返回
    */
    virtual void onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity);
    /** 转交完整管理帧
    @param [in] peer 实际代次
    @param [in] frame 借用帧
    @return 上层接纳结果
    */
    virtual bool onLinkControl(uint64_t peer, const NetInterfaceFrame& frame);
    /** 转交完整透明记录
    @param [in] peer 实际代次
    @param [in] record 借用记录
    @return 上层接纳结果
    */
    virtual bool onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);
    /** 收敛实际代次后唯一通知
    @param [in] peer 实际代次
    @param [in] reason 原因
    */
    virtual void onLinkClosed(uint64_t peer, int32_t reason);
    /** 封闭本代、回收底层并交付一次终态
    @param [in] reason 原因
    */
    void finishClosed(int32_t reason);

private:
    // 本运输独立的配置回调及借用上下文
    NetSenderDesktopConfig m_config;
    // 本实例独占的本机IPC管理运输，不与其他代次共用协议状态
    NetSenderLink m_link;
    // 正数为受控诊断直达PID，0通过固定业务许可等待本地STARTED
    int32_t m_pid;
    // 固定业务许可；destroy、stop和detach后的旧许可不能重新登记。
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    std::shared_ptr<NetSenderGatewayPermit> m_permit;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 固定捕获结果，NI_READY仅允许独立构造入口首次取得许可。
    int32_t m_prepared;
    // 上层监听者借用到唯一关闭结束。
    NetLinkTransportListener* m_listener;
    // 底层创建后才非零，对外本实例只有逻辑peer 1。
    uint64_t m_peer;
    // 从connect进入起固定，管理认证就绪后清零。
    uint64_t m_connectDeadline;
    // 成功接纳且尚未交付关闭。
    bool m_running;
    // 本实例只能接纳一次；恢复由工厂创建新对象。
    bool m_used;
    // 回调内shutdown仅请求底层收敛，不在当前回调里嵌套关闭通知。
    bool m_stopping;
    // 唯一执行者重入保护，不是锁。
    bool m_polling;

};