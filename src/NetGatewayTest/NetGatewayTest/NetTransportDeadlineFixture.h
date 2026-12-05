#pragma once
#include "NetGatewayTestPlatform.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "NetInterfaceTlsTestCases.h"
#include "../../NetPeer/NetPeer/src/NetHostSocketState.h"
#include "../../NetPeer/NetPeer/src/NetTransportEntropy.h"
#include <algorithm>
#include <cstring>
#include <new>
#include <stdexcept>

// 真实管理协议推进返回前推进同域时钟，覆盖认证最后一步的计算耗时。
class NetDeadlineAuthLink : public NetInterfaceLink
{
public:
    /** 参数原样交给真实管理协议，不替换认证算法
    @param [in] options 认证参数，其中借用数据的寿命遵循正式管理协议
    @param [in] pools 此测试实例独占的池配置
    */
    NetDeadlineAuthLink(const NetInterfaceLinkOptions& options, const NetInterfaceLinkPools& pools);

    /** 推进真实协议，目标实例在 READY 返回前推进外层测试时间
    @param [in] now 本次推进的单调毫秒
    @return 正式协议的推进结果，不改写结果码
    */
    int32_t progress(uint64_t now);
public:
    // 本场景需要观测的实际协议对象，空表示关闭注入。
    static NetDeadlineAuthLink* m_target;
    // 真实 READY 返回前推进到的时刻。
    static uint64_t m_afterReady;
};

// 正式 TLS 推进后仅记录耗时，未替换任何握手结果。
class NetDeadlineTlsConnection : public NetInterfaceConnection
{
public:
    /** 按正式连接参数创建独立 TLS 实例
    @param [in] options TLS 选项及按正式接口约定借用的身份数据
    @param [in] limit 解码负载上限，单位字节
    @param [in] pools 独占的连接池配置
    @param [in] queues TLS 密文队列容量限制
    */
    explicit NetDeadlineTlsConnection(const NetInterfaceTlsOptions& options,
        uint32_t limit = NET_INTERFACE_DEFAULT_PAYLOAD_LIMIT,
        const NetConnectionPoolConfig& pools = NetConnectionPoolConfig(),
        const CEncodeDecodeTlsQueueLimits& queues = CEncodeDecodeTlsQueueLimits());

    /** 推进真实协议，目标实例在 READY 返回前推进外层测试时间
    @param [in] now 本次推进的单调毫秒
    @return 正式协议的推进结果，不改写结果码
    */
    int32_t progress(uint64_t now);
public:
    // 本场景目标；空表示禁用注入。
    static NetDeadlineTlsConnection* m_target;
    // 末步完成后的单调时刻。
    static uint64_t m_afterReady;
};

#define NetInterfaceConnection NetDeadlineTlsConnection
#define NetInterfaceLink NetDeadlineAuthLink
// 这些名称只在 Test TU 内使用；当前生产头和实现保留原始定义。
#define NetTransport NetDeadlineDirect
#define NetTransportState NetDeadlineDirectState
#define NetTransportPeer NetDeadlineDirectPeer
#define NetRelayTransport NetDeadlineRelay
#define NetRelayTransportState NetDeadlineRelayState
#define NetRelayTransportPeer NetDeadlineRelayPeer
#define NetRelayTransportWrite NetDeadlineRelayWrite
#define NetRelayTransportListener NetDeadlineRelayListener
#define NetLinkTransport NetDeadlineLink
#define NetLinkTransportState NetDeadlineLinkState
#define NetLinkTransportPeer NetDeadlineLinkPeer
#include "../../NetPeer/NetPeer/src/NetTransportState.h"
#include "../../NetPeer/NetPeer/src/NetRelayTransportState.h"
#include "../../NetPeer/NetPeer/src/NetLinkTransportState.h"
#undef NetLinkTransportPeer
#undef NetLinkTransportState
#undef NetLinkTransport
#undef NetRelayTransportListener
#undef NetRelayTransportWrite
#undef NetRelayTransportPeer
#undef NetRelayTransportState
#undef NetRelayTransport
#undef NetTransportPeer
#undef NetTransportState
#undef NetTransport
#undef NetInterfaceLink
#undef NetInterfaceConnection

#include "../../NetSender/NetSender/src/NetSenderLocal.h"
// 本管理协议单测直接搬运真实密文；底层拒收保持输出供测试搬运。
class NetDeadlineSenderRaw : public NetSenderLocal
{
public:
    /** 借用真实收件箱，不启动 IPC
    @param [in,out] inbox 寿命覆盖本运输对象的收件箱
    */
    explicit NetDeadlineSenderRaw(NetSenderLocalInbox& inbox);

    /** 对未连接的测试运输返回背压，保留真实协议输出
    @param [in] peer 原管理运输连接号，本夹具不发送
    @param [in] record 借用至返回的真实透明记录
    @return 固定 NI_LIMIT_EXCEEDED
    */
    int32_t sendRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);
};
#define NetSenderLocal NetDeadlineSenderRaw
#define NetSenderLink NetDeadlineSenderLink
#define NetSenderLinkState NetDeadlineSenderState
#define NetSenderLinkPeer NetDeadlineSenderPeer
#define NetInterfaceLink NetDeadlineAuthLink
#include "../../NetSender/NetSender/src/NetSenderLinkState.h"
#undef NetInterfaceLink
#undef NetSenderLinkPeer
#undef NetSenderLinkState
#undef NetSenderLink
#undef NetSenderLocal

// 仅私有运输源码 TU 调用本时钟，真实 TLS/宿主和全局 SDK 时间不变。
class NetTransportDeadlineClock : public NetInterface
{
public:
    /** 返回测试拥有的单调时刻
    @return 单调毫秒，包含合法起点0
    */
    static uint64_t monotonicMilliseconds();
public:
    // 当前场景的单调时刻，只由测试外层推进
    static uint64_t m_now;
};

// 显式实例化仅取得未启动测试实例的成员指针，不改生产可见性或对象布局。
// 测试标签各自拥有成员定位槽，不改变生产类的可见性或布局
template<class Tag>
class NetTransportDeadlineSlot
{
public:
    /** 获取本标签的定位槽，函数局部初始化避免跨翻译单元初始化顺序依赖
    @return 测试拥有的成员指针引用，显式登记前为空
    */
    static typename Tag::Type& value();
};

// 显式实例化只登记编译期指定的成员地址，不创建或修改生产对象
template<class Tag, typename Tag::Type Member>
class NetTransportDeadlineBind
{
public:
    // 显式实例化时登记的成员地址，使用者仍须自行保证被测对象寿命
    static const typename Tag::Type m_member;
};

/** 返回已经登记的白盒成员定位符，未登记时抛出可报告的测试失败
@param [in] tag 区分目标成员的无状态标签
@return 成员指针，不转移被测对象或其状态的所有权
*/
template<class Tag>
typename Tag::Type netTransportDeadlineMember(Tag tag);

struct NetTransportDeadlineHostTag
{
    typedef NetHostSocketState* NetHostSocket::*Type;
};
struct NetTransportDeadlineDirectTag
{
    typedef NetDeadlineDirectState* NetDeadlineDirect::*Type;
};
struct NetTransportDeadlineRelayTag
{
    typedef NetDeadlineRelayState* NetDeadlineRelay::*Type;
};
struct NetTransportDeadlineLinkTag
{
    typedef NetDeadlineLinkState* NetDeadlineLink::*Type;
};

// 原始宿主只报告连接/字节/关闭；不解释或制造TLS、Link业务成功。
class NetTransportDeadlineWire
{
public:
    /** 初始化未连接的本场景宿主，生命周期覆盖运输析构
    */
    NetTransportDeadlineWire();

    /** 复制本宿主函数表，context借用本对象
    @return 完整v1表
    */
    NetHostFunctions functions();

    /** 创建宿主并记录真实适配器回调，尚不触发成功事件
    @param [in] context 本场景宿主
    @param [in] observer,connected,data,writable,closed 适配器拥有的回调及上下文
    @param [out] instance 本场景宿主实例
    @return NI_OK或参数错误
    */
    static int32_t create(void* context, void* observer, NetHostConnected connected, NetHostData data,
        NetHostWritable writable, NetHostClosed closed, void** instance);

    /** 启动本地内存监听，不绑定端口
    @param [in] instance 本场景宿主
    @param [in] address,port,maxPeers 真实运输提交的监听参数
    @return NI_OK
    */
    static int32_t listen(void* instance, const char* address, uint32_t port, uint32_t maxPeers);

    /** 接纳拨号但延迟原始connected事件
    @param [in] instance 本场景宿主
    @param [in] address,port 真实运输提交的拨号参数
    @param [out] peer 唯一代次1
    @return NI_OK
    */
    static int32_t connect(void* instance, const char* address, uint32_t port, uint64_t* peer);

    /** 返回原始资源状态，不自动推进测试时钟
    @param [in] instance 本场景宿主
    @return 1仍活跃，0已关闭
    */
    static int32_t poll(void* instance);

    /** 完整复制真实输出字节，不制造对端应答
    @param [in] instance 本场景宿主
    @param [in] peer 当前代次
    @param [in] bytes,size 借用到返回的输出
    @return 正常为NI_OK，失效为NI_INVALID_STATE；受控故障1返回-1，故障2/3抛测试异常
    */
    static int32_t write(void* instance, uint64_t peer, const uint8_t* bytes, uint32_t size);

    /** 记录运输施加的原始读取背压
    @param [in] instance 本场景宿主
    @param [in] peer 当前代次
    @param [in] paused 非零表示暂停
    @return 正常为NI_OK；受控故障1返回-1，故障2/3抛测试异常
    */
    static int32_t pause(void* instance, uint64_t peer, int32_t paused);

    /** 关闭本宿主唯一连接，原始终态最多发出一次
    @param [in] instance 本场景宿主
    @param [in] peer 当前代次
    @param [in] reason 运输请求的关闭原因
    @return NI_OK
    */
    static int32_t close(void* instance, uint64_t peer, int32_t reason);

    /** 回收仍存活的原始连接
    @param [in] instance 本场景宿主
    @return NI_OK
    */
    static int32_t shutdown(void* instance);

    /** 记录宿主资源销毁，异常清理也必须恰好一次
    @param [in] instance 本场景宿主
    @return NI_OK
    */
    static int32_t destroy(void* instance);

    /** 返回内存监听的诊断端口
    @param [in] instance 本场景宿主
    @return 固定9500，不代表真实绑定
    */
    static uint32_t port(void* instance);

    /** 查询本场景原始连接数
    @param [in] instance 本场景宿主
    @return 0或1
    */
    static uint32_t peers(void* instance);

    /** 向本宿主提交一块真实输出字节，服从适配器暂停
    @param [in,out] from 对端宿主，成功提交后移除相应前缀
    @return 已提交字节数
    */
    uint32_t transfer(NetTransportDeadlineWire& from);

public:
    // 原始回调上下文，活到当前运输销毁
    void* m_observer;
    // 只由测试在指定单调时刻发出的原始连接事件
    NetHostConnected m_connected;
    // 真实字节进入宿主适配器的入口
    NetHostData m_data;
    // 原始终态入口，适配器决定何时交付上层
    NetHostClosed m_closed;
    // 尚未送到对端的真实输出副本
    std::vector<uint8_t> m_output;
    // 宿主操作内一次性交付的真实尾部字节，仅故障场景使用。
    std::vector<uint8_t> m_writeTail;
    // 0正常，1尾部EOF后负返回，2尾部EOF后抛异常，3无EOF抛异常。
    uint32_t m_writeFault;
    // pauseRead 对应的同一故障矩阵，0关闭注入。
    uint32_t m_pauseFault;
    // 是否拥有原始连接资源
    bool m_live;
    // 是否被真实适配器暂停读取
    bool m_paused;
    // 宿主入参异常的粘性证据
    bool m_bad;
    // 真实原始write调用数，用于检查过期启动不触发TLS输出
    uint32_t m_writes;
    // 运输请求关闭的次数
    uint32_t m_closes;
    // 实际销毁次数
    uint32_t m_destroys;
    // 非零时在宿主connect返回前推进到此时间，模拟同步准备或调度耗时。
    uint64_t m_connectReturnAt;
    // 原始poll返回前推进到的测试时刻，0表示不推进
    uint64_t m_pollReturnAt;
};

// 所有事件只更新粘性证据，外层在清理前判断，不靠隔离边界内异常。
class NetTransportDeadlineEvents : public NetTransportListener, public NetDeadlineRelayListener, public NetLinkTransportListener
{
public:
    /** 初始化观察计数及逐项接纳阈值
    */
    NetTransportDeadlineEvents();

    /** 记录TLS真实就绪，启动反例不应到达该状态
    @param [in] peer 当前代次
    */
    virtual void onReady(uint64_t peer);

    /** 记录意外TLS业务输入
    @param [in] peer 当前代次
    @param [in] frame 仅借用至返回
    @return true消费，另存粘性失败
    */
    virtual bool onFrame(uint64_t peer, const NetInterfaceFrame& frame);

    /** 记录TLS运输唯一终态
    @param [in] peer 当前代次
    @param [in] reason,detail 真实运输原因和诊断
    */
    virtual void onClosed(uint64_t peer, int32_t reason, int32_t detail);

    /** 记录中继真实连接通知
    @param [in] peer 当前代次
    */
    virtual void onRelayConnected(uint64_t peer);

    /** 按记录号阈值拒收或消费真实解码的记录
    @param [in] peer 当前代次
    @param [in] record 仅借用至返回
    @return 阈值内记录为true，其余保持队首
    */
    virtual bool onRelayRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 记录中继唯一终态
    @param [in] peer 当前代次
    @param [in] reason 真实运输终态
    */
    virtual void onRelayClosed(uint64_t peer, int32_t reason);

    /** 记录真实Link认证完成，不注入认证状态
    @param [in] peer 当前代次
    @param [in] identity 真实认证身份，借用至返回
    */
    virtual void onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity);

    /** 按请求号阈值接纳真实TLS控制帧
    @param [in] peer 当前代次
    @param [in] frame 解码后的控制帧，借用至返回
    @return 阈值内请求为true，其余保持队首
    */
    virtual bool onLinkControl(uint64_t peer, const NetInterfaceFrame& frame);

    /** 按记录号阈值接纳真实Link透明记录
    @param [in] peer 当前代次
    @param [in] record 解码后的透明记录，借用至返回
    @return 阈值内记录为true，其余保持队首
    */
    virtual bool onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 记录Link唯一终态
    @param [in] peer 当前代次
    @param [in] reason 真实运输终态
    */
    virtual void onLinkClosed(uint64_t peer, int32_t reason);

public:
    // 任一回调身份、正文、重复终态错误后保持为true
    bool m_bad;
    // 已观察到的真实就绪次数
    uint32_t m_ready;
    // 已观察到的关闭次数
    uint32_t m_closes;
    // 第一次关闭的真实原因
    int32_t m_reason;
    // 控制帧被交给监听者的次数，包括首次拒收
    uint32_t m_controlOffers;
    // 透明记录被交给监听者的次数，包括首次拒收
    uint32_t m_recordOffers;
    // 允许接纳的最大控制请求号，默认0全部拒收
    uint64_t m_acceptControl;
    // 允许接纳的最大透明记录号，默认0全部拒收
    uint32_t m_acceptRecord;
    // 真正接纳的控制请求号，不把仅回调视作成功
    std::vector<uint64_t> m_controls;
    // 真正接纳的透明记录号，不把仅回调视作成功
    std::vector<uint32_t> m_records;
};

// 关闭排空回调中的时间跨界；观察真实TLS/Link解码结果，不注入认证成功。
class NetTransportDrainEvents : public NetTransportDeadlineEvents
{
public:
    /** 初始化两个代次的独立计数与回调时钟控制
    */
    NetTransportDrainEvents();

    /** 记录真实TLS就绪并按场景推进时钟
    @param [in] peer 当前代次1或2
    */
    virtual void onReady(uint64_t peer);

    /** 接纳真实解码的两条请求，并在首条返回前推进时钟
    @param [in] peer 当前代次1或2
    @param [in] frame 借用到返回的解码帧
    @return true消费，错误另存粘性证据
    */
    virtual bool onFrame(uint64_t peer, const NetInterfaceFrame& frame);

    /** 记录每个代次的唯一终态
    @param [in] peer 当前代次1或2
    @param [in] reason,detail 关闭原因及诊断
    */
    virtual void onClosed(uint64_t peer, int32_t reason, int32_t detail);

    /** 接纳控制帧并在首条返回前推进时钟
    @param [in] peer 当前代次
    @param [in] frame 真实TLS解码的控制帧
    @return true消费，错误另存粘性证据
    */
    virtual bool onLinkControl(uint64_t peer, const NetInterfaceFrame& frame);

    /** 接纳实际Link透明记录
    @param [in] peer 当前代次
    @param [in] record 借用到返回的透明记录
    @return true消费，错误另存粘性证据
    */
    virtual bool onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);
public:
    // true在首代次就绪回调中推进，否则在首条业务回调中推进
    bool m_atReady;
    // 回调中写入的受控单调时刻
    uint64_t m_after;
    // 两个真实TLS代次分别观察到的就绪次数
    uint32_t m_readyByPeer[2];
    // 两个真实TLS代次分别观察到的业务次数
    uint32_t m_framesByPeer[2];
    // 两个真实TLS代次分别观察到的终态次数
    uint32_t m_closedByPeer[2];
    // 两个代次的首次终态原因
    int32_t m_reasons[2];
    // 两个代次随首次终态交付的宿主诊断，不得被TLS后续诊断覆盖
    int32_t m_details[2];
};

// 本测试独占的离线节点身份，私钥寿命覆盖全部真实TLS连接。
class NetTransportDeadlineIdentity
{
public:
    /** 生成测试节点CSR并用现有本机签发入口产生证书，不改变生产根
    */
    NetTransportDeadlineIdentity();

    /** 擦除本测试拥有的私钥
    */
    ~NetTransportDeadlineIdentity();

    /** 返回借用本对象字符串的节点配置
    @return 只允许CLIENT接入的节点身份
    */
    NetInterfaceLinkOptions options() const;
private:
    // 本场景节点名称
    std::string m_name;
    // 本场景独占私钥PEM
    std::string m_key;
    // 本场景证书签名请求
    std::string m_request;
    // 使用当前根签发的测试叶证书
    std::string m_certificate;
};

#include "NetTransportDeadlineFixture.inl"
#endif