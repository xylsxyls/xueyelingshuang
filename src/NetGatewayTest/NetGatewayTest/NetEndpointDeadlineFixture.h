#pragma once
#include "NetGatewayTestPlatform.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "../../NetInterface/NetInterface/src/NetInterface.h"
#define NetEndpointRouter NetDeadlineRouter
#define NetEndpointRouterState NetDeadlineRouterState
#define NetEndpointPeer NetDeadlineRouterPeer
#define NetEndpointServiceSink NetDeadlineRouterSink
#define NetEndpointFileRevocation NetDeadlineRouterRevocation
#include "../../NetInterface/NetInterface/src/NetEndpointRouterState.h"
#undef NetEndpointFileRevocation
#undef NetEndpointServiceSink
#undef NetEndpointPeer
#undef NetEndpointRouterState
#undef NetEndpointRouter

#include "../../NetInterface/NetInterface/src/NetClientDiscovery.h"
#include "../../NetInterface/NetInterface/src/NetExecution.h"
#define NetSession NetBudgetSession
#define NetSessionState NetBudgetSessionState
#define NetSessionListener NetBudgetSessionListener
#define NetSessionCallbackScope NetBudgetSessionCallbackScope
#define NetSessionPending NetBudgetSessionPending
#include "../../NetInterface/NetInterface/src/NetSessionState.h"
#undef NetSessionPending
#undef NetSessionCallbackScope
#undef NetSessionListener
#undef NetSessionState
#undef NetSession

// 仅本测试TU采用的时钟；真实握手状态机及SDK全局时钟不被替换。
class NetEndpointDeadlineClock : public NetInterface
{
public:
    /** 返回测试当前单调毫秒
    @return 受控时间
    */
    static uint64_t monotonicMilliseconds();
public:
    // 本场景单执行者推进的时间。
    static uint64_t m_now;
    // 非零时在下一次返回当前采样值后推进到此时间并清零，模拟路由本轮工作耗时。
    static uint64_t m_afterSample;
};

// 仅在会话测试TU记录实际登记的等待预算，并原样转交真实执行者
class NetSessionDeadlineExecution : public NetExecution
{
public:
    /** 观察当前会话交给执行者的最早等待预算
    @param [in] expiresMs 协议截止或相对预算
    @param [in] nowMs 与截止同一时基的当前值或已耗时
    */
    static void deadline(uint64_t expiresMs, uint64_t nowMs);
public:
    // 每轮由测试重置为UINT64_MAX，记录实际登记的最小剩余值
    static uint64_t m_remaining;
};

// 真实协议握手配合受控运输，独立观察会话准备后的剩余期限。
class NetSessionBudgetWire : public NetClientChannel
{
public:
    /** 创建服务端握手
    @param [in] options 合法服务端参数
    */
    explicit NetSessionBudgetWire(const NetInterfaceHandshakeOptions& options);

    /** 保存测试观察者并建立内存连接
    @param [in] address 地址占位值，不进行实际拨号
    @param [in] port 端口占位值，不绑定套接字
    @param [in] options TLS 配置占位值，本夹具只执行应用握手
    @param [in] listener 场景提供的观察者，借用至 shutdown
    @param [out] peer 固定置 1
    @return NI_OK
    */
    virtual int32_t connect(const char* address, uint32_t port, const NetInterfaceTlsOptions& options,
        NetTransportListener* listener, uint64_t& peer);

    /** 交付真实HELLO_REPLY或已安排的匹配PONG
    @return 仍连接
    */
    virtual bool poll();

    /** 处理真实握手、PING或校验请求正文并记录实际信封
    @param [in] peer 唯一连接号 1
    @param [in] frame 仅借用至返回的握手、PING、请求或取消帧
    @return 成功接纳为 NI_OK，失效连接为 NI_INVALID_STATE，协议错误原样返回
    */
    virtual int32_t send(uint64_t peer, const NetInterfaceFrame& frame);

    /** 关闭当前代次
    @param [in] peer,reason 当前连接及关闭原因
    */
    virtual void close(uint64_t peer, int32_t reason);

    /** 同步终止监听者借用
    */
    virtual void shutdown();

    /** 在协商配置边界推进受控时钟
    @param [in] peer 唯一连接号 1
    @param [in] types,count 借用的压缩类型与数量，本夹具不保存
    @param [in] negotiated 是否启用协商压缩
    @return NI_OK；只计入设置耗时，不模拟压缩算法
    */
    virtual int32_t configureCompression(uint64_t peer, const uint32_t* types, uint32_t count, bool negotiated);

    /** 在紧凑格式配置边界推进受控时钟
    @param [in] peer 唯一连接号 1
    @param [in] enabled 是否启用紧凑格式
    @return NI_OK
    */
    virtual int32_t configureCompact(uint64_t peer, bool enabled);

    /** 交付最新线路号的成功响应
    @return 输入被真实会话接纳
    */
    bool reply();
public:
    // 服务端的真实握手状态机。
    NetInterfaceHandshake m_handshake;
    // 借用至shutdown的会话监听者。
    NetTransportListener* m_listener;
    // 本轮是否已经报告底层连接就绪。
    bool m_announced;
    // 实际进入运输的请求数。
    uint32_t m_requests;
    // 最近一次请求的剩余毫秒预算。
    uint32_t m_value;
    // 最近一次被运输接纳的线路号。
    uint64_t m_wire;
    // 配置阶段：0不延迟、1压缩、2紧凑格式、3接纳PING。
    uint32_t m_delayStage;
    // 指定阶段消耗的测试毫秒数。
    uint32_t m_delayMs;
    // 实际接纳的PING数量
    uint32_t m_pings;
    // 最近接纳的PING标识，用于交付匹配PONG
    uint64_t m_pingId;
    // 下次真实poll是否交付匹配PONG
    bool m_replyPong;
};

// 生命周期覆盖运输借用的观察者，逐业务号记录唯一终态。
class NetSessionBudgetEvents : public NetBudgetSessionListener
{
public:
    /** 初始化独立计数
    */
    NetSessionBudgetEvents();

    /** 记录真实握手就绪并核对协商值非零
    @param [in] generation 会话代次
    @param [in] requests 协商的请求容量
    @param [in] chunk 协商的分块字节上限
    */
    virtual void onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk);

    /** 按业务号记录唯一终态，字段或重复次数错误记为粘性失败
    @param [in] generation 非零会话代次
    @param [in] id 预期为 1 至 4 的业务请求号
    @param [in] product 预期产品号 7
    @param [in] type 预期消息类型 0x7352
    @param [in] status 保存的真实 RPC 结果状态
    @param [in] bytes 仅借用至返回，本场景不保存结果正文
    @param [in] size 本场景预期正文长度为 0
    */
    virtual void onSessionResult(uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* bytes, uint32_t size);

    /** 记录本场景不应收到的额外业务输入
    @param [in] generation 输入所属会话代次
    @param [in] frame 仅借用至返回的真实帧
    @return true 消费输入，并记录粘性失败
    */
    virtual bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame);

    /** 记录关闭次数并检查代次非零
    @param [in] generation 关闭的会话代次
    @param [in] reason 记录的实际关闭原因
    @param [in] detail 诊断码，本观察器不保存
    */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);
public:
    // 实际收到的会话就绪次数。
    uint32_t m_ready;
    // 实际收到的会话关闭次数。
    uint32_t m_closed;
    // 业务号1至4的结果次数，0号未用。
    uint32_t m_results[5];
    // 各业务号最近一次终态。
    uint32_t m_status[5];
    // 最近一次实际关闭原因。
    int32_t m_reason;
    // 回调身份、正文或重复终态错误。
    bool m_bad;
};

// 挂接端点的独立观察者；只记录真实路由器交付的RPC，不伪造成功状态。
class NetEndpointBudgetSink : public NetDeadlineRouterSink
{
public:
    /** 创建没有请求、回复或关闭记录的观察者
    */
    NetEndpointBudgetSink();

    /** 解析并记录一次借用RPC；endpoint及origin为路由器认证后的上下文
    @param [in] endpoint 真实登记端点
    @param [in] frame 借用至返回，正文必须保持测试固定字节
    @param [in] origin 真实根来源，必须非零
    @return NI_OK或NI_PROTOCOL_ERROR
    */
    virtual int32_t send(uint64_t endpoint, const NetInterfaceFrame& frame, const NetEndpointOrigin& origin);

    /** 记录路由器要求关闭的端点
    @param [in] endpoint 本轮已认证端点
    */
    virtual void close(uint64_t endpoint);
public:
    // 实际交付的请求数。
    uint32_t m_requests;
    // 实际交付的响应数。
    uint32_t m_responses;
    // 实际交付的端点关闭数。
    uint32_t m_closed;
    // 最近一次RPC的超时预算或响应状态。
    uint32_t m_value;
    // 最近一次真实交付的单调时间。
    uint64_t m_deliveredAt;
};

// 只模拟应用帧运输回调，握手解析、超时和就绪由真实生产实现决定。
class NetEndpointDeadlineWire : public NetServerChannel
{
public:
    /** 创建没有监听者和发送记录的宿主
    */
    NetEndpointDeadlineWire();

    /** 拒绝本监听场景不需要的主动连接
    @param [in] address 地址占位值，不使用
    @param [in] port 端口占位值，不使用
    @param [in] options TLS 配置占位值，不保存
    @param [in] listener 观察者占位值，不保存
    @param [out] peer 固定置零
    @return NI_NOT_SUPPORTED
    */
    virtual int32_t connect(const char* address, uint32_t port, const NetInterfaceTlsOptions& options,
        NetTransportListener* listener, uint64_t& peer);

    /** 借用监听者用于本场景的内存回调
    @param [in] address 地址占位值，不绑定套接字
    @param [in] port 端口占位值，不绑定套接字
    @param [in] options TLS 配置占位值，不保存
    @param [in] listener 由路由器提供且活到 shutdown 的观察者
    @param [in] peers 容量占位值，本夹具不创建连接
    @return NI_OK
    */
    virtual int32_t listen(const char* address, uint32_t port, const NetInterfaceTlsOptions& options,
        NetTransportListener* listener, uint32_t peers);

    /** 本夹具没有异步I/O
    @return true
    */
    virtual bool poll();

    /** 记录真实应答，并在首个握手回应返回前推进受控时间
    @param [in] peer 本场景连接号
    @param [in] frame 仅借用至返回的实际输出帧
    @return m_result，覆盖接纳、背压和错误场景
    */
    virtual int32_t send(uint64_t peer, const NetInterfaceFrame& frame);

    /** 记录指定端点的关闭次数和原因
    @param [in] peer 预期为 1 或 2 的连接号
    @param [in] reason 实际关闭原因
    */
    virtual void close(uint64_t peer, int32_t reason);

    /** 解除监听者借用
    */
    virtual void shutdown();

    /** 返回非零模拟端口
    @return 1025
    */
    virtual uint32_t localPort() const;

    /** 不维护真实连接
    @return 0
    */
    virtual uint32_t peerCount() const;
public:
    // 由路由器提供的回调接口，借用至shutdown。
    NetTransportListener* m_listener;
    // 首次应答返回前推进到的单调时间。
    uint64_t m_after;
    // 宿主应答结果，覆盖接纳、背压、错误。
    int32_t m_result;
    // 实际进入宿主的应答数。
    uint32_t m_sends;
    // 真实握手就绪后才可能生成的PONG数。
    uint32_t m_pongs;
    // 第一次 PING 接纳返回时推进到的单调时间，0表示不推进
    uint64_t m_pingAfter;
    // 两个连接被真实路由器提交的 PING 次数
    uint32_t m_pings[3];
    // 两个真实握手端点的关闭计数与原因，0号槽不使用。
    uint32_t m_closed[3];
    // 各端点最近收到的实际关闭原因
    int32_t m_reasons[3];
};
#endif