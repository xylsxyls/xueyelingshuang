#pragma once
#include "NetClientResourceConfig.h"
#include "NetSender/NetSenderAPI.h"
#include "NetWork/NetWorkAPI.h"
#include <map>
#include <set>
#include <string>
#include <vector>
#include <deque>

// 兼容TLS中继路径中一个本机端点的握手、限额及请求水位
struct NetClientGatewayPeer
{
public:
    // 本机端点的独占业务握手，TLS完成后创建
    std::unique_ptr<NetInterfaceHandshake> m_handshake;
    // 提前到达取消的请求号及产品/消息类型，用于拦截迟到请求
    std::map<uint64_t, NetObjectReference<std::pair<uint32_t, uint32_t>>> m_cancelled;
    // 本机端点握手截止；排空期间改为不可延长的排空截止，均为单调毫秒
    uint64_t m_deadline;
    // 本代已接纳的最大请求号，禁止复用和倒退
    uint64_t m_highest;
    // 此本机端点握手确认的能力位，文件控制与数据需要位 1。
    uint32_t m_capabilities;
    // 协商的数据块上限，字节
    uint32_t m_chunk;
    // 当前端点已使用的产品集合，限制跨产品事件分派
    std::map<uint32_t, NetObjectReference<uint32_t>> m_products;
    // 本机端点完成应用握手，可以发送业务
    bool m_ready;
    // 上游已断开，停止本代业务接纳，仅推进已排队输出
    bool m_closing;
    // 上游断开原因；成功排空后用该原因关闭本机代次
    int32_t m_closeReason;

public:
    /** 保存本机握手的绝对截止时刻
    @param [in] deadline 由当前单调时间和配置的握手期限计算出的毫秒值
    */
    explicit NetClientGatewayPeer(uint64_t deadline);
};

// 兼容中继路径的一项请求映射，正文和原关联均由网关拥有
struct NetClientGatewayRequest
{
public:
    // 原本机请求头，回报结果时恢复其关联字段
    NetInterfaceFrame m_local;
    // 所属本机运输代次，不根据请求正文改变归属
    uint64_t m_peer;
    // 待发请求自有正文，异步转发不借用输入缓冲
    NetBufferLease m_body;
    // 正文有效长度，发送成功或释放时归零
    uint32_t m_size;
    // 请求已提交远端；断开后不能当作未发送请求重放
    bool m_sent;

public:
    /** 初始化空请求，正文尚未分配
    */
    NetClientGatewayRequest();

    /** 擦除正文后归还实际存储
    */
    ~NetClientGatewayRequest();
};

// 兼容中继路径的文件归属记录，按本机代次和产品隔离
struct NetClientGatewayFile
{
public:
    // 所属本机运输代次，不根据请求正文改变归属
    uint64_t m_peer;
    // 此文件流所属产品号
    uint32_t m_product;
    // 复制的远端文件元数据，析构擦除其中传输秘密
    NetInterfaceFileInfo m_info;

public:
    /** 初始化已验证本机拥有者
    @param [in] peer 本机代次
    @param [in] product 产品
    @param [in] info 远端已映射元数据
    */
    NetClientGatewayFile(uint64_t peer, uint32_t product, const NetInterfaceFileInfo& info);

    /** 擦除秘密
    */
    ~NetClientGatewayFile();
};

// 一个执行者拥有两侧连接、编号映射和有界队列；本机PID不作为权限凭据。
class NetClientGateway : private NetSenderLocalListener, private NetSessionListener
{
public:
    /** 创建未启动网关
    @param [in] records 各类实际记录池配置，不另设请求数门槛
    @param [in] bodies 正文实际大小级存储配置
    */
    explicit NetClientGateway(const LockFreeHashMapPoolConfig& records = LockFreeHashMapPoolConfig(),
        const NetBufferPoolConfig& bodies = NetBufferPoolConfig());

    /** 按独立记录池、远端运输及本机 IPC 配置创建未启动网关
    @param [in] config 构造时复制，各记录池独立初始化
    @param [in] common 未指定位置模板时借用的公共桥模板，须存活至网关析构；空指针沿用进程登记值
    */
    explicit NetClientGateway(const NetClientSessionConfig& config, const NetWorkHostPools* common = nullptr);

    /** 停止所有拥有的通道，ProcessWork回调收敛后释放inbox
    停止暂因登记额度受阻时等待重试，确保收件箱不早于借用回调销毁；永久阻塞可延长析构。
    */
    ~NetClientGateway();

    /** 配置本机TLS监听并连接远端网关；均不降级明文
    @param [in] localTls 本机服务证书及私钥
    @param [in] remote 远端原生客户端v1配置，platform必须为桌面1
    @return OK启动，其余负数失败并回收
    */
    int32_t init(const NetInterfaceTlsOptions& localTls, const NetWorkClientOptions& remote);

    /** 同一执行者有界驱动并重试远端连接
    @return 未停止
    */
    bool poll();

    /** 停止接纳，结算请求，收敛ProcessWork，释放网络
    */
    void shutdown();

    /** 远端已就绪时才允许本机应用握手
    @return 联网就绪
    */
    bool ready() const;

private:
    /** 将面向全部记录的构造参数分别复制给其实际的六个池
    @param [in] records 各个记录池采用的共同初始模板
    @param [in] bodies 请求正文池
    @return 复制后各池可独立配置
    */
    static NetClientSessionConfig sessionPools(const LockFreeHashMapPoolConfig& records, const NetBufferPoolConfig& bodies);

    /** 使用系统强随机
    @param [in] context 忽略
    @param [out] output 字节
    @param [in] size 长度
    @return 0成功
    */
    static int32_t Entropy(void* context, uint8_t* output, uint32_t size);

    /** 单调时间
    @return 毫秒
    */
    static uint64_t Now();

    /** 重新连接已复制的远端配置
    @return OK启动或负数
    */
    int32_t connectRemote();

    /** 回报本机RPC错误/结果，发送队列无法接纳则关闭对应通道
    @param [in] peer 本机代次
    @param [in] original 原RPC字段
    @param [in] status RPC结果
    @param [in] body 成功业务体
    @param [in] size 长度
    */
    void respond(uint64_t peer, const NetInterfaceFrame& original, uint32_t status, const uint8_t* body = nullptr, uint32_t size = 0);

    /** 将已经打开的上游流排入本代撤销队列
    @param [in] product,stream 上游确认的产品号和文件流号
    @return 接纳返回 NI_OK，池耗尽或分配失败返回负值，调用方须收敛上游会话
    */
    int32_t queueFileCancel(uint32_t product, uint64_t stream);

    /** 为已确认且尚未登记的上游流建立到本机连接的索引
    @param [in] peer,product 本机连接与上游产品号
    @param [in] info 已校验的文件流描述，仅调用期间借用
    @return NI_OK 已登记；负值时索引和池均保持原状
    */
    int32_t rememberFile(uint64_t peer, uint32_t product, const NetInterfaceFileInfo& info);

    /** 在本机TLS完成后准备握手期限
    @param [in] peer 真实通道
    @param [in] pid 对端声明，不用于授权
    */
    virtual void onLocalReady(uint64_t peer, int32_t pid);

    /** 本机已解密帧，预留远端号后才入有界映射
    @param [in] peer 来源通道
    @param [in] frame 完整帧
    @return 接纳状态
    */
    virtual bool onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame);

    /** 取消该通道的所有关联请求
    @param [in] peer 代次
    @param [in] reason 原因
    */
    virtual void onLocalClosed(uint64_t peer, int32_t reason);

    /** 记录真实远端就绪
    @param [in] generation 代次
    @param [in] maxRequests 限额
    @param [in] maxChunk 块大小
    */
    virtual void onSessionReady(uint64_t generation, uint32_t maxRequests, uint32_t maxChunk);

    /** 从远端号找回原本机请求及来源
    @param [in] generation 代次
    @param [in] requestId 远端原号
    @param [in] product 产品
    @param [in] type 命令
    @param [in] status RPC状态
    @param [in] data 借用体
    @param [in] size 长度
    */
    virtual void onSessionResult(uint64_t generation, uint64_t requestId, uint32_t product, uint32_t type, uint32_t status,
                                 const uint8_t* data, uint32_t size);

    /** 已有流适配的入口，当前未登记的推送不得任意广播给本机程序
    @param [in] generation 代次
    @param [in] frame 推送或数据帧
    @return 是否接纳
    */
    virtual bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame);

    /** 封闭旧本机代次的新业务，在固定期限内排空已接纳输出并安排远端重连
    @param [in] generation 代次
    @param [in] reason 原因
    @param [in] detail TLS错误
    */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);

private:
    // 本实例的协议、重试和资源设置，初始化期间复制。
    NetClientSessionConfig m_config;
    // 指向拥有本实例的任务配置，空指针使用进程已登记模板。
    const NetWorkHostPools* m_commonHostPools;
    // 拥有本机有界收件箱，ProcessWork停止回调后才析构
    NetSenderLocalInbox m_inbox;
    // 本机TLS适配，借用m_inbox，停止后才能释放收件箱
    NetSenderLocal m_local;
    // 先停止协议会话，再销毁它借用的物理适配
    std::unique_ptr<NetTransport> m_remoteTransport;
    // 远端协议会话，借用先声明的物理运输适配
    NetSession m_remote;
    // 正文实际存储，晚于所有请求引用销毁
    NetBufferPool m_bodies;
    // 连接实际记录池
    NetObjectPool<NetClientGatewayPeer> m_peerPool;
    // 请求实际记录池
    NetObjectPool<NetClientGatewayRequest> m_requestPool;
    // 文件实际记录池
    NetObjectPool<NetClientGatewayFile> m_filePool;
    // 提前取消记录的实际池
    NetObjectPool<std::pair<uint32_t, uint32_t>> m_cancelPool;
    // 已观察产品记录的实际池
    NetObjectPool<uint32_t> m_productPool;
    // 文件取消通知持有的实际槽
    NetObjectPool<std::pair<uint32_t, uint64_t>> m_fileCancelPool;
    // 本机代次到独占握手和额度状态
    std::map<uint64_t, NetObjectReference<NetClientGatewayPeer>> m_peers;
    // 远端请求号到原本机请求及自有待发正文
    std::map<uint64_t, NetObjectReference<NetClientGatewayRequest>> m_requests;
    // 该请求号及之前的现存请求均已提交，避免每轮重复扫描在途请求。
    uint64_t m_submittedThrough;
    // 远端文件流号到本机拥有者及产品映射
    std::map<uint64_t, NetObjectReference<NetClientGatewayFile>> m_files;
    // 待发的产品号与文件流号取消队列
    std::deque<NetObjectReference<std::pair<uint32_t, uint64_t>>> m_fileCancels;
    // 保存的远端配置，地址/根/域名指向本对象副本
    NetWorkClientOptions m_options;
    // 远端网关连接地址副本
    std::string m_address;
    // 远端TLS验证域名副本
    std::string m_hostname;
    // 远端TLS信任根副本
    std::vector<uint8_t> m_authority;
    // 下次允许远端重连的单调毫秒
    uint64_t m_retry;
    // 本次同步拨号失败是否具有可证明的临时网络错误来源。
    bool m_retryableDial;
    // 非零表示同步拨号永久失败，不再重拨；旧连接仍完成已有尾输出排空。
    int32_t m_remoteFailure;
    // 远端会话协商的最大在途请求数
    uint32_t m_remoteLimit;
    // 远端会话协商的数据块字节上限
    uint32_t m_remoteChunk;
    // 本对象已启动并拥有ProcessWork接收器
    bool m_receiving;
    // 网关本次启动已经成功进入工作阶段
    bool m_started;
    // 已停止接纳，正在结算并收敛本地和远端连接
    bool m_stopping;
};