#pragma once
#include "NetSenderLink.h"
#include <map>
#include <memory>
#include <string>
#include <vector>

// 一个运输代次的管理协议状态，禁止跨执行者直接访问
class NetSenderLinkPeer
{
public:
    /** 创建独占管理状态
    @param [in] options 已复制配置
    @param [in] pools 本链路的管理TLS及输出记录配置
    */
    NetSenderLinkPeer(const NetInterfaceLinkOptions& options, const NetInterfaceLinkPools& pools);

public:
    // 本代管理认证、控制帧与透明数据状态；只由所属poll执行者访问
    NetInterfaceLink m_link;
    // 首次管理协议推进确定的总认证截止；零表示尚未推进，ready 后不再检查。
    uint64_t m_handshakeDeadline;
    // 下层已报告连接就绪，允许推进管理握手
    bool m_connected;
    // 已向监听者报告本代认证就绪，防止重复通知
    bool m_announced;
    // 已确定终态并请求下层关闭，不再接纳输出
    bool m_closing;
    // 原始运输已经收敛；保留协议状态到已接纳输入排空
    bool m_closed;
    // 已由本代接纳、尚未转交原始运输的 NTW3 业务记录数。
    size_t m_pendingRecords;
    // 已有输出先于待重试的管理 CLOSE，暂缓新增业务记录直至前缀交付。
    bool m_waitingClose;
    // 当前有序输入首次拒收后的单调截止毫秒；零表示尚未拒收。
    uint64_t m_inputDeadline;
    // 本代保存的关闭原因，原始运输失败优先保留
    int32_t m_reason;
};

// 管理连接集合的唯一执行者；拥有下层适配和每代协议状态
class NetSenderLinkState : public NetSenderLocalRawListener
{
public:
    /** 借用原IPC收件箱
    @param [in] inbox 已注册回调的收件箱
    */
    explicit NetSenderLinkState(NetSenderLocalInbox& inbox);

    /** 擦除拥有的私钥副本
    */
    ~NetSenderLinkState();

    /** 校验并复制身份配置；空随机回调使用系统强随机
    @param [in] options 原配置
    @param [in] listener 借用到停止
    @return NI_OK或错误
    */
    int32_t configure(const NetInterfaceLinkOptions& options, NetLinkTransportListener* listener);

    /** 创建唯一的出站代次，返回前该代次已复制所需身份
    @param [in] pid 目标本机进程
    @param [out] peer 成功的代次，失败为0
    @return NI_OK或启动错误
    */
    int32_t connectPeer(int32_t pid, uint64_t& peer);

    /** 擦除配置拥有的私钥，并撤销配置中的借用指针
    */
    void wipePrivateKey();

    /** 有界推进一代管理状态，不处理业务明文
    @param [in] id 代次
    @param [in,out] peer 独占状态
    */
    void pump(uint64_t id, NetSenderLinkPeer& peer);

    /** 保存首次原因并请求IPC停止
    @param [in] id 代次
    @param [in] reason 原因
    */
    void close(uint64_t id, int32_t reason);

    /** 删除排空结束且原始运输已关闭的代次，再回报唯一终态
    */
    void collectClosed();

    /** 创建或启用本地管理状态，身份仍须通过管理握手验证
    @param [in] peer 本地运输代次
    @param [in] pid 下层PID，仅寻址，不作为授权
    */
    virtual void onRawLocalReady(uint64_t peer, int32_t pid);

    /** 将下层完整记录交给本代管理协议；不在此回调执行宿主业务
    @param [in] peer 下层代次
    @param [in] record 回调期间借用，接纳时复制
    @return false表示有界背压且未消费；true已接纳或已拒绝此代
    */
    virtual bool onRawLocalRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 记录原始运输终态；已连接代次继续排空已接纳输入，未连接代次直接回收
    @param [in] peer 原运输代次，未知或已关闭代次忽略
    @param [in] reason 下层关闭原因
    */
    virtual void onRawLocalClosed(uint64_t peer, int32_t reason);

public:
    // 拥有的底层透明运输适配，生命周期覆盖全部管理通道
    NetSenderLocal m_raw;
    // 每个管理代次构造时独立应用的配置
    std::unique_ptr<NetInterfaceLinkPools> m_linkPools;
    // 每轮各方向的工作步数
    uint32_t m_steps;
    // 持续业务背压的毫秒期限
    uint32_t m_backpressureMs;
    // 借用宿主监听者，必须存活到shutdown返回
    NetLinkTransportListener* m_listener;
    // 校验后的身份配置；字符串和凭据指向本状态拥有的副本
    NetInterfaceLinkOptions m_options;
    // 本端声明名称的独占副本
    std::string m_name;
    // 本端节点证书副本；非NODE角色不保留该证书
    std::vector<uint8_t> m_certificate;
    // 配置拥有的私钥，出站构造结束或监听停止后主动擦除
    std::vector<uint8_t> m_privateKey;
    // 服务角色声明的独占副本
    std::vector<uint8_t> m_claims;
    // 实际连接记录池，必须晚于所有代次状态销毁
    std::unique_ptr<NetObjectPool<NetSenderLinkPeer>> m_peerPool;
    // 运输代次到独占管理状态；删除前等待原始运输关闭及输入收敛
    std::map<uint64_t, NetObjectReference<NetSenderLinkPeer>> m_peers;
    // 正在校验或已通过身份检查；校验失败恢复为空闲，运输启动后只供本次使用
    bool m_started;
    // 停止接纳标志；回调中只标记，外层poll退出后收敛
    bool m_stopping;
    // 单执行者重入保护，不是跨线程同步原语
    bool m_polling;
};