#pragma once
#include "NetSenderLinkOrderCase.h"

// 真实管理链路的身份及消息观察；仅借用本场景身份、运输和服务器
class SenderPreparedLinkProbe : public NetLinkTransportListener
{
public:
    /** 创建独立单连接观察
    @param [in] identity 原始测试身份，借用至本对象析构
    @param [in] server true表示回显端；false表示受测客户端
    @param [in] mode 0为准备副本；1/2/3分别就绪/控制/记录回调停止；4外层停止；5关闭回调抛异常
    */
    SenderPreparedLinkProbe(const NetInterfaceLinkTestIdentity& identity, bool server, uint32_t mode);

    /** 比较已认证NODE身份、完整证书和含零声明
    @param [in] peer 真实非零代次
    @param [in] identity 只在本次回调有效的身份
    */
    void onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity);

    /** 检查控制正文和次数，并执行回显或回调内停止
    @param [in] peer 所属代次
    @param [in] frame 本回调借用的控制帧
    @return true；断言结果记录在本观察器
    */
    bool onLinkControl(uint64_t peer, const NetInterfaceFrame& frame);

    /** 检查二进制记录和次数，并执行回显或回调内停止
    @param [in] peer 所属代次
    @param [in] record 本回调借用的记录
    @return true；断言结果记录在本观察器
    */
    bool onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 确认关闭不嵌套到业务回调；关闭回调自身允许再次shutdown
    @param [in] peer 已结束代次
    @param [in] reason 关闭原因
    */
    void onLinkClosed(uint64_t peer, int32_t reason);

    /** 发起停止并验证同步禁止提交、延后关闭及唯一终态
    */
    void stop();

public:
    // 原始身份用于独立比较，借用到测试结束
    const NetInterfaceLinkTestIdentity* m_identity;
    // 服务器在收到正文后用于实际回显，客户端为空
    NetSenderLink* m_link;
    // 客户端待验证的包装运输，纯Link模式为空
    NetSenderGatewayTransport* m_transport;
    // 端点职责及停止位置
    bool m_server;
    uint32_t m_mode;
    // 首个已认证代次
    uint64_t m_peer;
    // 就绪、控制帧、记录、关闭次数
    uint32_t m_ready;
    uint32_t m_controls;
    uint32_t m_records;
    uint32_t m_closed;
    // 池拒绝产生的未认证远端连接关闭次数
    uint32_t m_rejectedClosed;
    // 标记仍在触发shutdown的回调栈内
    bool m_inCallback;
    // 所有字段、次数和顺序的错误累计
    bool m_failed;
};

// 使用独立实际进程，验证管理准备快照与GatewayTransport回调重入
class SenderPreparedLinkCase
{
public:
    /** 每种情形独立启动真实子进程并验证进程树和收件箱收尾
    @param [in] identity 原始隔离测试NODE身份
    @param [in] path 同一身份文件，借用路径
    */
    static void run(NetInterfaceLinkTestIdentity& identity, const std::string& path);

    /** 执行单种真实管理客户端情形
    @param [in] parent 已监听的父进程PID
    @param [in] path 子进程独立读取的测试身份文件
    @param [in] mode 0为准备副本，1..5为包装器停止情形
    @return 全部客户端断言满足时0
    */
    static int child(int32_t parent, const std::string& path, uint32_t mode);

private:
    /** 在本子进程接收器中验证准备副本、零池拒绝及单槽真实成功
    @param [in,out] inbox 当前进程独占的收件箱
    @param [in] identity 原始身份，供创建动态源副本
    @param [in] parent 真实对端PID
    */
    static void prepared(NetSenderLocalInbox& inbox, NetInterfaceLinkTestIdentity& identity, int32_t parent);

    /** 在新包装器上验证指定位置停止和关闭回调抛异常
    @param [in,out] inbox 当前进程独占的收件箱
    @param [in] identity 配置与独立身份比较
    @param [in] parent 真实对端PID
    @param [in] mode 1..5停止位置
    */
    static void reentrant(NetSenderLocalInbox& inbox, NetInterfaceLinkTestIdentity& identity,
        int32_t parent, uint32_t mode);
};