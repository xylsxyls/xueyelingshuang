#pragma once
#include "NetSenderDesktopBackend.h"
#include "NetSenderLocal.h"
#include <memory>

class NetSenderGatewayPermit;
#include "NetInterface/NetInterfaceAPI.h"

// 桌面业务进程的IPC适配器；会话协议继续由NetSession承担，不另写请求/超时算法。
class NetSenderAPI NetSenderClientChannel : public NetClientChannel, private NetSenderLocalListener
{
  public:
    /** 借用已经注册的收件箱；宿主负责ProcessWork启动/停止
    @param [in] inbox 生命周期覆盖本对象
    @param [in] gatewayPid 正数为受控直达目标；0在连接接纳时自动取得本机网关许可
    */
    NetSenderClientChannel(NetSenderLocalInbox& inbox, int32_t gatewayPid);

    /** 绑定本代专用配置，默认构造重载保留原有行为
    @param [in] inbox 注册的收件箱
    @param [in] gatewayPid 本机目标进程号
    @param [in] config 复制回调及其宿主上下文，宿主存活到停止
    */
    NetSenderClientChannel(NetSenderLocalInbox& inbox, int32_t gatewayPid, const NetSenderDesktopConfig& config);

    /** 为独立监听者或上层会话创建直连运输；所有重连代次沿用同一保活执行者。
    @param [in] inbox 已注册的收件箱，生命周期覆盖本对象
    @param [in] gatewayPid 固定本机目标，0为自动启动并等待本地STARTED
    @param [in] config 复制的桌面运输配置
    @param [in] sessionHeartbeat true 时转发全部 PING/PONG，上层会话负责应用握手、保活和编号匹配；
    false 与既有构造入口相同，本地运输自动保活
    */
    NetSenderClientChannel(NetSenderLocalInbox& inbox, int32_t gatewayPid, const NetSenderDesktopConfig& config, bool sessionHeartbeat);

    /** 收敛本通道，不销毁或停止宿主ProcessWork
    */
    ~NetSenderClientChannel();

    /** 首次连接前复制TLS帧池配置；不得与本对象其他调用并发
    立即校验编解码预算和压缩设置；失败保留原配置。池资源在创建物理连接时申请并验证。
    @param [in] config 独立数据/控制记录及正文的基础池配置
    @return NI_OK 表示已复制；参数无效、状态不允许或内存不足时返回对应负值
    */
    virtual int32_t configureConnectionPools(const NetConnectionPoolConfig& config);

    /** 连接固定的本机PID，仍验证TLS域名/证书；address/port为统一入口保留参数
    @param [in] address 非空，可传local
    @param [in] port 统一入口要求1至65535，可传1；实际目标由构造时的PID指定
    @param [in] options 本机网关客户端TLS配置
    @param [in] listener 借用至本代关闭回调结束；回调内停止时须存活至外层 poll 返回
    @param [out] peer 成功时为本对象内不复用的非零代次，失败为 0
    @return OK启动或负数
    */
    virtual int32_t connect(const char* address, uint32_t port, const NetInterfaceTlsOptions& options, NetTransportListener* listener,
                            uint64_t& peer);

    /** 非阻塞推进IPC/TLS
    @return 本代仍运行
    */
    virtual bool poll();

    /** 复制完整帧至有界队列
    @param [in] peer 本代通道
    @param [in] frame 借用帧
    @return OK或负数
    */
    virtual int32_t send(uint64_t peer, const NetInterfaceFrame& frame);

    /** 将握手协商的公开RPC压缩类型应用到本代TLS连接
    @param [in] peer 当前已就绪的本机TLS代次
    @param [in] types 调用期间借用，count为零时可为空
    @param [in] count 白名单项数，零清空
    @param [in] negotiated 是否已确认双方支持压缩
    @return NI_OK或参数、内存、状态错误
    */
    virtual int32_t configureCompression(uint64_t peer, const uint32_t* types, uint32_t count, bool negotiated);

    /** 设置本代TLS的紧凑帧编码及解码能力
    @param [in] peer 当前已就绪的本机TLS代次
    @param [in] enabled 双方握手是否已同意紧凑格式
    @return NI_OK或状态错误
    */
    virtual int32_t configureCompact(uint64_t peer, bool enabled);

    /** 异步关闭
    @param [in] peer 本代通道
    @param [in] reason 原因
    */
    virtual void close(uint64_t peer, int32_t reason = 0);

    /** 收敛本通道，收件箱仍由宿主拥有。在就绪或数据回调内停止时，本代关闭通知在该回调返回后交付。
    */
    virtual void shutdown();

public:
    /** 查询本层待发数据是否全部交给下层；只由协议执行者调用
    @param [in] peer 当前连接代次
    @return OK全部交付，READY仍有本层待发数据，负数失败；不表示远端收到
    */
    virtual int32_t outputState(uint64_t peer) const;

  private:
    /** 将TLS就绪转交同源会话
    @param [in] peer 通道
    @param [in] pid 对端声明
    */
    virtual void onLocalReady(uint64_t peer, int32_t pid);

    /** 转交完整帧及背压
    @param [in] peer 通道
    @param [in] frame 借用帧
    @return 接纳状态
    */
    virtual bool onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame);

    /** 唯一关闭回报
    @param [in] peer 通道
    @param [in] reason 原因
    */
    virtual void onLocalClosed(uint64_t peer, int32_t reason);

    /** 无物理peer或物理终态已收敛时，交付本代唯一关闭
    @param [in] reason 首次关闭原因
    */
    void finishClosed(int32_t reason);

    /** 强随机源
    @param [in] context 忽略
    @param [out] output 字节
    @param [in] size 长度
    @return 0成功
    */
    static int32_t Entropy(void* context, uint8_t* output, uint32_t size);

  private:
    /** 禁止复制独占本地传输。
    @param [in] other 原对象
    */
    NetSenderClientChannel(const NetSenderClientChannel& other);

    /** 禁止赋值。
    @param [in] other 原对象
    @return 不可调用
    */
    NetSenderClientChannel& operator=(const NetSenderClientChannel& other);

    // 本运输独立的配置回调及借用上下文
    NetSenderDesktopConfig m_config;
    // 首次连接前复制的帧池配置，由本机TLS运输申请物理存储
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    std::unique_ptr<NetConnectionPoolConfig> m_connectionPools;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 借用到shutdown完成，实际注册/注销归宿主。
    NetSenderLocalInbox* m_inbox;
    // 本模块独占，替换和析构都在本模块释放。
    NetSenderLocal* m_local;
    // 借用至本代关闭通知；回调内停止时须存活至外层 poll 返回。
    NetTransportListener* m_listener;
    // 固定的本机网关PID，仅用于寻址，不能替代TLS身份校验
    int32_t m_pid;
    // 最近一次成功连接的代次，初始为 0；关闭或启动失败后仍保留，重连时继续递增
    uint64_t m_peer;
    // 当前 NetSenderLocal 实例内的编号，收发与回调在此处转换为客户端代次。
    uint64_t m_localPeer;
    // 本代已关闭，阻止重复向会话发出终态
    bool m_closed;
    // 会话端点自 TLS 就绪起接收全部控制帧，工作期限采用上层会话的心跳配置。
    bool m_sessionHeartbeat;
    // 构造时选定自动接入；重连不会把上一次发现的PID误当固定目标。
    bool m_automatic;
    // 单执行者的外层poll保护，等待阶段也不能从关闭回调重入连接。
    bool m_polling;
    // 已请求关闭，尚无peer时由外层poll交付一次终态。
    bool m_closing;
    // 首次关闭原因，后来的超时或重复close不能覆盖。
    int32_t m_closeReason;
    // 自公开connect进入起的固定运输截止，TLS就绪后清零。
    uint64_t m_connectDeadline;
    // 本代固定业务许可；等待和重连发现不能改变epoch或ticket。
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    std::shared_ptr<NetSenderGatewayPermit> m_permit;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
};