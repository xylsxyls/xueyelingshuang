#pragma once
#include "NetGatewayServer.h"
#include "NetSender/NetSenderAPI.h"
#include <functional>
#include <set>

// 本代明确指定的发现端点，以统一数值 IP 和端口去重，供容量预检及实际登记共用。
class NetGatewaySeeds
{
public:
    /** 校验数值 IP 并统一 IPv6 与映射 IPv4 的文本表示
    @param [in] address 原地址
    @return 用作节点端点键的地址，无效时为空
    */
    static std::string canonicalAddress(const std::string& address);

    /** 在启动配置中登记端点，不发起网络操作
    @param [in] address,port 原始数值 IP 和端口
    @return 新端点或重复端点均返回 true，非法参数返回 false
    */
    bool insert(const std::string& address, uint32_t port);

    /** 取得本配置拥有的规范化端点，供启动时读取
    @return 只读集合，借用期至本配置销毁
    */
    const std::set<std::pair<std::string, uint32_t>>& endpoints() const;

private:
    // 与候选表相同的键序及等价规则。
    std::set<std::pair<std::string, uint32_t>> m_endpoints;
};

// 当前进程的共享接收区。收件箱及发送端的预算分别由对应依赖配置。
struct NetGatewayReceiveConfig
{
public:
    // 每块至少 16452 字节，包含 12 字节 IPC 头和一个完整的 16440 字节本机包。
    int32_t m_blockBytes;
    // 初始块数，正数。
    int32_t m_blocks;
    // 触发扩容的剩余块数，零表示只有申请失败才扩容。
    int32_t m_expandThreshold;
    // 每轮扩容块数，零与最大扩容次数零配对。
    int32_t m_expandCount;
    // 扩容块空闲回收秒数，零关闭回收。
    int32_t m_idleSeconds;
    // 同时保留的扩容次数，-1不限，零关闭扩容。
    int32_t m_maxExpansions;

public:
    /** 初始化本实例的默认资源限额及调度参数
    */
    NetGatewayReceiveConfig();

    /** 按共享通道可表示的块数和扩容规则核对参数
    @return 参数有效返回true
    */
    bool valid() const;

    /** 在登记本进程回调后启动接收器，使用ProcessWork静止期配置的内存策略
    @return ProcessWork接收器已就绪返回true
    */
    bool start() const;
};

// 单个协议 3 节点的调度策略。数量按次或条，时间按单调毫秒，启动时复制。
struct NetGatewayNodePolicy
{
public:
    // 每个物理连接每轮最多提交的管理帧数。
    uint32_t m_controlFramesPerPeer;
    // 一条逻辑路由的单方向每次最多尝试转发的积压记录数。
    uint32_t m_recordsPerDirection;
    // 一个节点每轮最多尝试转发的积压记录总数。
    uint32_t m_recordsPerPoll;
    // 每轮最多尝试发起的候选节点连接数。
    uint32_t m_dialsPerPoll;
    // 管理帧队头持续无法提交的期限，到期关闭物理连接。
    uint32_t m_controlStallMs;
    // 已开通的业务方向的队头持续背压期限，到期释放该路由。
    uint32_t m_recordStallMs;
    // 跨节点 OPEN 从排队到收到关联回执的期限。
    uint32_t m_openTimeoutMs;
    // 通道收到关闭后继续交付原方向已接纳记录的总期限。
    uint32_t m_closeDrainMs;
    // 两次主动节点发现请求的间隔。
    uint32_t m_discoveryIntervalMs;
    // 已提交的发现请求等待关联回应的期限。
    uint32_t m_discoveryTimeoutMs;
    // 本机服务快照的定期刷新间隔，服务未变化时也刷新。
    uint32_t m_snapshotRefreshMs;
    // 本机服务变化后两次快照的最短间隔，零允许下轮刷新。
    uint32_t m_snapshotCoalesceMs;
    // 远端快照可用于选择服务实例的最长时间。
    uint32_t m_snapshotLifetimeMs;
    // 成员最后更新时间到过期移除的间隔；显式种子继续保留。
    uint32_t m_memberLifetimeMs;
    // 向缓存存储提交含本机的单帧目录摘要的周期，大目录逐次轮换。
    uint32_t m_cacheRefreshMs;
    // 目录变更时合并更新的间隔，零允许下轮提交。
    uint32_t m_cacheCoalesceMs;
    // 缓存目录生成、提交或异步文件工作失败后，下一次提交前的等待。
    uint32_t m_cacheRetryMs;
    // 连接失败后的初始退避基数；实际等待加入抖动，至少 1 毫秒。
    uint32_t m_retryInitialMs;
    // 连续失败时的退避基数及加入抖动后的实际等待上限，不能小于初始基数。
    uint32_t m_retryMaxMs;

public:
    /** 初始化本实例的默认资源限额及调度参数
    */
    NetGatewayNodePolicy();

    /** 校验能使节点持续推进的数量、非零期限及退避区间
    @return 参数有效返回 true
    */
    bool valid() const;
};

// 协议3节点各独立实例的启动参数；每个主动连接复制自己的运输配置。
struct NetGatewayNodeConfig
{
public:
    // 节点自身的调度和发现期限，与单个运输的调度策略独立。
    NetGatewayNodePolicy m_policy;
    // 公网被动管理运输，含宿主、链路、TLS、控制和数据池。
    NetLinkTransportConfig m_listener;
    // 主动节点连接使用的独立运输模板。
    NetLinkTransportConfig m_outbound;
    // 路由记录、控制正文及控制槽归属不同实际池。
    LockFreeHashMapPoolConfig m_routes;
    // 控制消息正文使用的独立字节池。
    NetBufferPoolConfig m_controlBytes;
    // 控制消息描述符的独立记录池。
    LockFreeHashMapPoolConfig m_controls;
    // 转发密文正文及包记录的实际池。
    NetBufferPoolConfig m_recordBytes;
    // 转发包记录槽，与正文字节存储分开设置。
    LockFreeHashMapPoolConfig m_records;
    // 候选地址、已知成员和主动连接记录的独立池。
    LockFreeHashMapPoolConfig m_candidates;
    // 已知网关成员的记录槽。
    LockFreeHashMapPoolConfig m_members;
    // 已退役的认证启动代次，独立于活跃成员的槽位；保留时间由成员有效期设置。
    LockFreeHashMapPoolConfig m_retiredBoots;
    // 主动连接的生命周期记录槽。
    LockFreeHashMapPoolConfig m_outboundRecords;
    // 公网监听 TLS 握手期限，毫秒；本机监听默认继承此值。
    uint32_t m_listenHandshakeMs;
    // 本机 IPC 监听 TLS 握手期限。-1 继承公网监听，0 使用 TLS 默认值，或设为 100 至 60000 毫秒。
    int32_t m_localHandshakeMs;
    // 主动管理连接 TLS 握手期限，毫秒。
    uint32_t m_dialHandshakeMs;
    // 节点目录两次缓存写入尝试的最短毫秒数，零允许立即写。
    uint32_t m_cacheWriteMs;
    // 本地管理连接预热提示，实际容量按连接池配置。
    uint32_t m_localPeers;
    // 在本地收件箱登记、Link监听前调用，可独立配置各自全部池和IPC选项。
    std::function<int32_t(NetSenderLocalInbox&, NetSenderLink&)> m_configureLocal;

public:
    /** 按节点记录的实际槽大小设置默认值，不分配运行中的连接或池
    */
    NetGatewayNodeConfig();

    /** 在协议 3 启动前以实际槽类型核对节点和两个运输方向的池参数；不分配或调用策略
    @param [in] seeds 本次启动需同时保存的不同种子端点数，默认不要求预留
    @return 所有物理池模板均有效时返回 true
    */
    bool validPools(size_t seeds = 0) const;
};

// 协议2公网路由器、本机服务适配分别使用独立的启动配置。
struct NetGatewayLegacyConfig
{
public:
    // 公网兼容 TLS 握手期限，100 至 60000 毫秒；0 采用依赖默认的 10000 毫秒。
    uint32_t m_handshakeTimeoutMs;
    // 本机 IPC 监听 TLS 握手期限。-1 继承传入的公网 TLS 选项，0 使用 TLS 默认值，或设为 100 至 60000 毫秒。
    int32_t m_localHandshakeMs;
    // 本机服务完成 TLS 后提交产品身份证明的毫秒期限，必须大于零。
    uint32_t m_serviceAuthMs;
    // TCP与TLS直连运输，由路由器创建。
    NetDirectTransportConfig m_direct;
    // 本机服务连接的启动预热提示。
    uint32_t m_localPeers;
    // 同步配置刚创建的路由器实际池、文件租约及应用握手。
    std::function<int32_t(NetGatewayServer&)> m_configureRouter;
    // 仅在启用本机服务接入时配置收件箱和本地运输各自的池。
    std::function<int32_t(NetSenderLocalInbox&, NetSenderLocal&)> m_configureLocal;

public:
    /** 初始化本实例的默认资源限额及调度参数
    */
    NetGatewayLegacyConfig();
};

// 某一方向独有的宿主桥模板，未启用时复用管理器的 m_hostPools。
struct NetGatewayHostPoolOverride
{
public:
    // true 对此方向使用 m_pools，false 使用管理器的 m_hostPools。
    bool m_enabled;
    // 启用时每次创建该方向的宿主桥都依据此模板建立独立存储。
    NetWorkHostPools m_pools;

public:
    /** 默认继承管理器的共同模板，独立模板自身使用 NetWork 默认值
    */
    NetGatewayHostPoolOverride();
};

// 管理器在静止期复制配置；uninit 保留配置供下代使用，成功重配或管理器析构时释放原副本。
// 每个回调仅借用传入的实例至返回，在该实例上只调用配置方法。返回 NI_OK 或负错误。
// 推荐按值捕获；引用或指针的目标由调用方持有，须覆盖每次使用该配置的完整运行。
struct NetServerResourceConfig
{
public:
    // 替换已运行实例时等待其释放租约的毫秒上限；0 采用底层的立即检查。
    uint32_t m_leaseWaitMs;
    // 监督线程检查端口、信号和停止文件的间隔，毫秒，必须大于零。
    uint32_t m_lifecyclePollMs;
    // 网络执行者等待通知的最大毫秒数，必须大于零；实际协议期限可先行唤醒。
    uint32_t m_executionWaitMs;
    // 执行者没有可等待通知源时的轮询间隔，毫秒，必须大于零。
    uint32_t m_idlePollMs;
    // 关闭运输后推进最后一批回调的间隔，毫秒，必须大于零。
    uint32_t m_shutdownPollMs;
    // NetWork原生宿主桥的连接记录、输入正文和通知队列模板。
    NetWorkHostPools m_hostPools;
    // 两个协议的公网监听桥；配置按值复制，进程中独立启动的其他桥沿用 NetWork 自身模板。
    NetGatewayHostPoolOverride m_listenHostPools;
    // 协议 3 主动拨号桥，独立于监听桥。每个拨号实例分别创建自己的池。
    NetGatewayHostPoolOverride m_dialHostPools;
    // 协议3目录缓存使用的原生文件后端进程模板。模板内的回调保留到后端成功重配或析构。
    NetWorkFilePools m_filePools;
    // 空时沿用共享管理器的线程模板；显式设置时复制网络执行者的优先级、任务记录及队列。
    std::shared_ptr<const CTaskThreadConfig> m_executor;
    // 协议3及带本地服务的协议2使用的进程共享 ProcessWork 模板。回调由依赖保留到成功重配或析构。
    ProcessWorkConfig m_process;
    // 两种协议分别启动时使用此接收区形状。
    NetGatewayReceiveConfig m_receive;
    // 协议3和协议2的实际资源分别设置。
    NetGatewayNodeConfig m_node;
    // 协议 2 的直连路由器和本地服务配置。
    NetGatewayLegacyConfig m_legacy;
    // 对每个新的本机Libuv监听宿主同步配置写池、连接槽和读缓冲。
    std::function<int32_t(void*)> m_configureListenHost;
    // 对每个新的主动Libuv宿主同步配置，允许与监听资源不同。
    std::function<int32_t(void*)> m_configureDialHost;

public:
    /** 初始化本实例的默认资源限额及调度参数
    */
    NetServerResourceConfig();

    /** 核对通道形状和底层运输数值范围；物理池在相应实例构造时验证
    @return 合法返回true
    */
    bool valid() const;
};