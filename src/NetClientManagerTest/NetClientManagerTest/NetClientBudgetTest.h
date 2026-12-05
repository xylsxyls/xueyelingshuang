#pragma once
#include "../../NetClientManager/NetClientManager/NetClientManager.h"
#include <vector>
#include <set>

// 复制文件回调的借用正文，供接收方断言使用。
struct ClientBudgetFileOutput
{
public:
    // 实际接收到的产品号
    uint32_t m_product;
    // 实际接收到的完整 64 位流号
    uint64_t m_stream;
    // 解析后的 DATA 元数据；正文由 m_contents 持有
    NetInterfaceFileData m_data;
    // 实际接收到的累计或终态 ACK 元数据
    NetInterfaceFileAck m_ack;
    // 接收回调内复制的完整文件正文
    std::vector<uint8_t> m_contents;

public:
    /** 初始化空的文件接收观察，不借用正文
    */
    ClientBudgetFileOutput();

    /** 解析 DATA 或 DATA_ACK 并复制正文；返回解析结果，绝不保存借用字节指针
    @param [in] frame 完整借用帧，仅在本次同步调用期间有效
    @return NI_OK 或真实文件解析错误
    */
    int32_t receive(const NetInterfaceFrame& frame);
};

// 本用例独占的协议观察类型。
struct ClientBudgetObservation
{
public:
    // 协议 2 本机监听实际接收的预留连接数
    uint32_t m_localReserve;
    // 协议 3 本机监听实际接收的预留连接数
    uint32_t m_rawReserve;
    // 本机 TLS 握手期限，毫秒
    uint32_t m_localTls;
    // 远端 TLS 握手期限，毫秒
    uint32_t m_remoteTls;
    // 远端应用握手期限，毫秒
    uint32_t m_remoteHandshake;
    // 发现连接 TLS 握手期限，毫秒
    uint32_t m_discoveryTls;
    // 远端实际应用握手能力位
    uint32_t m_capabilities;
    // 远端实际应用握手请求数上限
    uint32_t m_requests;
    // 远端实际应用握手文件块字节上限
    uint32_t m_chunk;
    // 不可用时由模拟 Libuv 入口返回的原始错误。
    int32_t m_dialError;
    // 观察真实网关是否保留其本机监听。
    bool m_localListening;
    // 本机监听实际停止次数。
    uint32_t m_localShutdowns;
    // 远端实际拨号尝试次数
    uint32_t m_connects;
    // 实际发送的撤销帧数
    uint32_t m_cancels;
    // 已接纳的请求帧数，不含背压尝试
    uint32_t m_sends;
    // 场景控制的单调毫秒时钟
    uint64_t m_clock;
    // 最近登记的剩余等待毫秒数
    uint64_t m_deadline;
    // 上游beginRequest实际收到的剩余毫秒预算。
    uint32_t m_requestBudget;
    // 非零时在实际握手随机数准备后推进时钟。
    uint64_t m_randomAdvance;
    // 非零时在HELLO_REPLY接纳后推进时钟。
    uint64_t m_sendAdvance;
    // 最近分配的远端请求原号
    uint64_t m_remoteRequest;
    // 最近本机发送的目标连接代次
    uint64_t m_localPeer;
    // 最近被关闭的本机连接代次
    uint64_t m_closedPeer;
    // 最近撤销帧中的完整文件流号
    uint64_t m_cancelledStream;
    // 本场景指定返回背压的请求原号
    uint64_t m_blockedRequest;
    // 当前虚拟远端的连接代次
    uint64_t m_generation;
    // 本机方向实际接收到的帧数
    uint32_t m_localFrames;
    // 远端接纳文件帧时返回的模拟传输结果
    int32_t m_fileSendResult;
    // 远端方向实际接收到的帧数
    uint32_t m_remoteFrames;
    // 本机方向最近一帧的种类
    uint32_t m_localKind;
    // 远端方向最近一帧的种类
    uint32_t m_remoteKind;
    // 本机最近 RPC 响应的业务结果码
    uint32_t m_replyStatus;
    // 最近文件撤销帧的产品号
    uint32_t m_cancelledProduct;
    // 最近文件撤销帧的消息类型
    uint32_t m_cancelledType;
    // 已观察到的本机关闭次数
    uint32_t m_localCloses;
    // 本机最近一次关闭原因
    int32_t m_localClose;
    // 远端最近一次关闭原因
    int32_t m_remoteClose;
    // 本机当前输出查询结果，默认 NI_READY 表示仍有待发数据
    int32_t m_outputState;
    // 虚拟远端当前是否允许业务
    bool m_available;
    // 排空推进观察方向，-1 禁用，0 为 TCP，1 为本机 IPC
    int32_t m_pollDirection;
    // 本轮推进观察对应的本机代次
    uint64_t m_pollPeer;
    // 排队写在 poll 内完成时推进的单调毫秒数，随后归零
    uint32_t m_pollAdvance;
    // 下层 poll 实际接纳的排队写次数，关闭后不得增加
    uint32_t m_pollWrites;
    // 同一次下层 poll 拟提交的连续记录数，覆盖首条耗时后的再次提交
    uint32_t m_pollRepeats;
    // 本机接收端实际得到的文件元数据和正文
    ClientBudgetFileOutput m_localFile;
    // 远端接收端实际得到的文件元数据和正文
    ClientBudgetFileOutput m_remoteFile;
    // 每次请求尝试的原号，包含背压重试
    std::vector<uint64_t> m_sendAttempts;

public:
    /** 清零计数、时间和身份，构造两方向独立的接收观察
    */
    ClientBudgetObservation();
};

// 仅替代单轮截止时间登记，其余执行器行为继承正式实现。
struct ClientBudgetExecution : public ::NetExecution
{
public:

    /** 保存绝对截止与当前时间之差，供精确期限断言使用
    @param [in] end 绝对单调截止毫秒
    @param [in] current 与 end 同时钟基准的当前毫秒
    */
    static void deadline(uint64_t end, uint64_t current);
};

// 仅替代协议时间来源，编码与文件解析仍用正式实现。
struct ClientBudgetInterface : public ::NetInterface
{
public:

    /** 返回当前内存场景的可控单调毫秒
    @return 当前内存场景的可控单调毫秒
    */
    static uint64_t monotonicMilliseconds();
};

// 替代远端会话的输入输出，保留真实请求映射和网关状态机。
struct ClientBudgetSession : public ::NetSession
{
public:

    /** 返回场景设置的远端可用状态
    @return 场景设置的远端可用状态
    */
    bool poll();

    /** 返回场景设置的业务可用状态
    @return 场景设置的业务可用状态
    */
    bool ready() const;

    /** 返回当前测试的连接代次
    @return 当前测试的连接代次
    */
    uint64_t generation() const;

    /** 返回本场景已协商能力，用于本机握手交集
    @return 本场景已协商能力，用于本机握手交集
    */
    uint32_t negotiatedCapabilities() const;

    /** 按入站时刻核对期限，仍可预留时分配递增测试号
    @param [in] product 仅用于接口兼容，本回调不处理产品
    @param [in] type 仅用于接口兼容，本回调不处理消息类型
    @param [in] startedMs 入站单调时刻
    @param [in] timeoutMs 原始总期限，单位毫秒
    @param [out] id 成功时写入本场景递增的非零原号
    @return NI_OK 已预留，NI_TIMEOUT 已到期且输出为 0
    */
    int32_t beginForwardedRequest(uint32_t product, uint32_t type, uint64_t startedMs, uint32_t timeoutMs, uint64_t& id);

    /** 记录远端 TLS 与应用握手参数；可用时返回 NI_OK，否则 NI_TIMEOUT
    @param [in] address 仅用于接口兼容，本替身不解析地址
    @param [in] port 仅用于接口兼容，不建立端口连接
    @param [in] tls 仅在调用期间借用的 TLS 参数，期限单位为毫秒
    @param [in] limits 仅在调用期间借用的应用握手参数
    @param [in] listener 仅用于接口兼容，不保存或调用监听者
    @return 可用时 NI_OK，否则 NI_TIMEOUT
    */
    int32_t connect(const char* address, uint32_t port, const NetInterfaceTlsOptions& tls, const NetInterfaceHandshakeOptions& limits, NetSessionListener* listener);

    /** 记录帧种类和文件取消身份，解析并复制数据供接收端断言
    @param [in] frame 完整借用帧，仅在本次同步调用期间有效
    @return NI_OK 或真实文件解析错误
    */
    int32_t sendData(const NetInterfaceFrame& frame);

    /** 保存关闭原因并立即撤销虚拟远端可用位
    @param [in] reason 本轮接收到的原关闭原因
    */
    void close(int32_t reason);

    /** 按顺序记录每次尝试；指定请求返回无副作用背压，其余计为接纳
    @param [in] id 原业务请求号
    @param [in] body 仅用于接口兼容，不借用或复制请求正文
    @param [in] size 正文或输出的字节数
    @return 指定阻塞原号返回 NI_LIMIT_EXCEEDED，其余 NI_OK
    */
    int32_t sendRequest(uint64_t id, const uint8_t* body, uint32_t size);
};

// 替代本机输入输出，使用正式握手和文件编码。
struct ClientBudgetLocal : public ::NetSenderLocal
{
private:
    // 已提交关闭的本机代次，复现正式运输的幂等关闭及停止发送
    std::set<uint64_t> m_closedPeers;
    // 本机代次各自的绝对输出截止，未登记的代次不受此附加限制
    std::map<uint64_t, uint64_t> m_outputDeadlines;

public:

    /** 借用收件箱构造正式本机运输，但本用例不启动系统 IPC
    @param [in] inbox 借用至本机运输析构的收件箱
    */
    explicit ClientBudgetLocal(NetSenderLocalInbox& inbox);

    /** 记录本机 TLS 时限和连接预留数，返回 NI_OK
    @param [in] tls 仅在调用期间借用的 TLS 参数，期限单位为毫秒
    @param [in] listener 仅用于接口兼容，不保存或调用监听者
    @param [in] reserve 本机连接预留数，本替身只记录
    @return  NI_OK
    */
    int32_t listen(const NetInterfaceTlsOptions& tls, NetSenderLocalListener* listener, uint32_t reserve);

    /** 记录本机监听停止并执行基类幂等资源回收
    */
    void shutdown();

    /** 记录透明模式连接预留数，返回 NI_OK
    @param [in] entropy 仅用于接口兼容，不调用随机回调
    @param [in] context 仅用于接口兼容，不保存随机回调上下文
    @param [in] listener 仅用于接口兼容，不保存或调用监听者
    @param [in] reserve 本机连接预留数，本替身只记录
    @return  NI_OK
    */
    int32_t listenRaw(NetInterfaceEntropyFunction entropy, void* context, NetSenderLocalRawListener* listener, uint32_t reserve);

    /** 始终保持虚拟监听可用
    @return true
    */
    bool poll();

    /** 返回当前场景设置的输出状态，以验证排空完成、错误和期限
    @param [in] peer 原连接代次，传入值不取得资源所有权
    @return 场景指定的 NI_READY、NI_OK 或负错误码
    */
    int32_t outputState(uint64_t peer) const;

    /** 保存生产网关实际传递的每代截止，只保持或缩短
    @param [in] peer 被限制的本机代次
    @param [in] deadline 非零绝对单调毫秒
    @return NI_OK，零期限为 NI_INVALID_ARGUMENT
    */
    int32_t limitOutput(uint64_t peer, uint64_t deadline);

    /** 记录接收端及帧种类，解析 RPC 结果与文件正文后返回真实解析结果
    @param [in] peer 原连接代次，传入值不取得资源所有权
    @param [in] frame 完整借用帧，仅在本次同步调用期间有效
    @return NI_OK 或真实 RPC/文件解析错误
    */
    int32_t send(uint64_t peer, const NetInterfaceFrame& frame);

    /** 保存本机关闭次数、代次和原因，不触发额外回调
    @param [in] peer 原连接代次，传入值不取得资源所有权
    @param [in] reason 本轮接收到的原关闭原因
    */
    void close(uint64_t peer, int32_t reason);
};

// 沿用正式直连运输构造，只替代内存握手的随机数。
struct ClientBudgetTransport : public ::NetTransport
{
public:

    /** 按给定生产直连配置构造未连接运输
    @param [in] config 调用期间借用的配置，由生产基类构造函数复制
    */
    explicit ClientBudgetTransport(const NetDirectTransportConfig& config);

    /** 把输出完整填为非零字节并返回 NI_OK，仅供内存握手
    @param [out] output 须可写 size 字节，调用期间借用
    @param [in] size 正文或输出的字节数
    @return  NI_OK，仅供内存握手
    */
    static int32_t randomBytes(uint8_t* output, uint32_t size);
};

// 沿用正式透明运输构造，只替代排空观察。
struct ClientBudgetRelayTransport : public ::NetRelayTransport
{
private:
    // 本运输已经收到关闭，后续 poll 不再提交排队写
    bool m_closed;
    // 本测试运输唯一 TCP 代次的附加输出截止，零表示未配置
    uint64_t m_outputDeadline;

public:

    /** 按给定宿主及中继池配置构造未连接运输
    @param [in] host 调用期间借用的生产宿主池配置
    @param [in] pools 调用期间借用的生产中继池配置
    */
    ClientBudgetRelayTransport(const NetHostPoolConfig& host, const NetRelayPoolConfig& pools);

    /** 推进受控排队写，关闭后不提交，不发起系统网络操作
    @return true 表示测试运输仍由当前场景驱动
    */
    bool poll();

    /** 返回场景设置的 TCP 排空结果
    @param [in] peer 原连接代次，传入值不取得资源所有权
    @return NI_READY 待发、NI_OK 完成或场景设置的负错误
    */
    int32_t dialOutputState(uint64_t peer) const;

    /** 保存生产透明网关实际传递的 TCP 截止，只保持或缩短
    @param [in] peer 本运输唯一代次，仅作接口兼容
    @param [in] deadline 非零绝对单调毫秒
    @return NI_OK，零期限为 NI_INVALID_ARGUMENT
    */
    int32_t limitOutput(uint64_t peer, uint64_t deadline);

    /** 记录远端关闭原因，不发起系统网络操作
    @param [in] peer 原连接代次，传入值不取得资源所有权
    @param [in] reason 本轮接收到的原关闭原因
    */
    void close(uint64_t peer, int32_t reason);
};

// 只替代发现启动，生产发现器其余行为保持可用。
struct ClientBudgetDiscovery : public ::NetGatewayDiscovery
{
public:

    /** 按生产配置构造未启动发现器
    @param [in] config 调用期间借用的配置，由生产基类构造函数复制
    */
    explicit ClientBudgetDiscovery(const NetGatewayDiscoveryConfig& config);

    /** 保存发现 TLS 握手期限并返回 NI_OK，不启动系统网络
    @param [in] addresses 仅用于接口兼容，不启动这些入口
    @param [in] cachePath 仅用于接口兼容，不访问该缓存路径
    @param [in] tls 仅在调用期间借用的 TLS 参数，期限单位为毫秒
    @return  NI_OK，不启动系统网络
    */
    int32_t start(const std::vector<NetGatewayAddress>& addresses, const std::string& cachePath, const NetInterfaceTlsOptions& tls);
};

// 内存中的独占接收回调登记，不创建系统 IPC。
struct ClientBudgetProcessWork
{
public:
    // 仅借用到撤销的独占接收回调。
    ProcessReceiveCallback* m_callback;

public:
    /** 创建没有登记回调的测试宿主
    */
    ClientBudgetProcessWork();

    /** 无已登记借用回调时返回 true
    @return 无登记回调时 true
    */
    bool canStartExclusiveReceive() const;

    /** 仅接纳首个非空回调并借用到撤销，失败保持旧登记
    @param [in] callback 登记时非空，借用到匹配的撤销调用
    @return 成功登记时 true，空指针或已有登记时 false
    */
    bool addProcessReceiveCallback(ProcessReceiveCallback* callback);

    /** 拒绝空指针，撤销匹配回调并返回 true
    @param [in] callback 登记时非空，借用到匹配的撤销调用
    @return 非空指针时 true，空指针时 false
    */
    bool uninitReceiveCallback(ProcessReceiveCallback* callback);
};

// 为本测试副本提供独立的接收登记宿主。
struct ClientBudgetDesktopBackend
{
public:

    /** 返回本用例静态登记对象，不访问生产宿主
    @return 本用例静态登记对象，不访问生产宿主
    */
    static ClientBudgetProcessWork& processWork();
};

// 复制生产本机参数，只替代启动接收器。
struct ClientBudgetLocalConfig : public ::NetClientLocalConfig
{
public:

    /** 按值复制传入的正式本机配置
    @param [in] source 调用期间借用的正式配置，构造时独立复制
    */
    explicit ClientBudgetLocalConfig(const ::NetClientLocalConfig& source);

    /** 返回 true，不建立系统接收器
    @return  true，不建立系统接收器
    */
    bool startReceiver() const;
};

// 复制协议 2 资源并替换本机启动参数。
struct ClientBudgetSessionConfig : public ::NetClientSessionConfig
{
public:
    // 本测试副本独立的本机启动参数。
    ClientBudgetLocalConfig m_local;

public:
    /** 复制正式会话资源及独立本机替身配置
    @param [in] source 调用期间借用的正式配置，构造时独立复制
    */
    explicit ClientBudgetSessionConfig(const ::NetClientSessionConfig& source = ::NetClientSessionConfig());

    /** 直接委托生产配置生成握手交集，沿用生产默认值和校验语义
    @param [in] capabilities 上游已协商的能力位
    @param [in] requests 上游已协商的非零请求能力值
    @param [in] chunk 上游已协商的文件块字节数
    @return 生产实现生成的能力交集和较小的请求/块上限
    */
    NetInterfaceHandshakeOptions localHandshake(uint32_t capabilities, uint32_t requests, uint32_t chunk) const;
};

// 复制协议 3 资源并替换本机启动参数。
struct ClientBudgetRelayConfig : public ::NetClientRelayConfig
{
public:
    // 本测试副本独立的本机启动参数。
    ClientBudgetLocalConfig m_local;

public:
    /** 构造正式默认资源，或复制传入资源及独立本机替身配置
    */
    ClientBudgetRelayConfig();

    /** 构造正式默认资源，或复制传入资源及独立本机替身配置
    @param [in] source 调用期间借用的正式配置，构造时独立复制
    */
    explicit ClientBudgetRelayConfig(const ::NetClientRelayConfig& source);
};

// 在同一独立启动配置下分别核对协议 2 请求预算与协议 3 双向排空。
class NetClientBudgetTest
{
public:
    /** 核对实际请求队列预算、已提交跳过和重连后的原号顺序
    @param [in] run 已保存的独立启动配置，调用期间借用
    @return 所有配置传播、发送次数及顺序断言通过时 0，否则 1
    */
    static int session(const NetClientGatewayConfiguration& run);

    /** 从两个方向推进真实排空逻辑，核对期限前一毫秒与期限整点
    @param [in] run 已保存的独立启动配置，调用期间借用
    @return 两方向等待和超时断言均通过时 0，否则 1
    */
    static int relay(const NetClientGatewayConfiguration& run);
};