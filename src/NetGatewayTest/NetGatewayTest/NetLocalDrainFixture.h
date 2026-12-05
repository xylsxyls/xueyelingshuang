#pragma once
#include "NetGatewayTestPlatform.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "NetInterfaceTlsTestCases.h"
#include "../../NetSender/NetSender/src/NetSenderIpcChannel.h"

// 只替换最底层 IPC 发布观察，保留真实 Local 编码、TLS 和排队推进
class NetLocalDrainIpc : public NetSenderIpcChannel
{
public:
    /** 模拟底层完整提交，在第一条数据返回前推进时钟
    @param [in] data 本次完整 NIP2 包，仅借用到返回
    @param [in] size 包字节数
    @param [in] type 原消息类型
    @return 启用时合法包返回 ACCEPTED，否则保留真实 IPC 结果
    */
    int32_t trySend(const uint8_t* data, uint32_t size, int32_t type);

    /** 启用时维持可用，不替代 Local 自身的截止检查
    @return ACCEPTED 或真实 IPC 查询结果
    */
    int32_t flushNotifications();
public:
    // 默认关闭，已有输入排空测试仍调用真实 IPC 入口
    static bool m_enabled;
    // 第一次数据提交返回前增加的单调毫秒，随后清零
    static uint32_t m_advance;
    // 按本地代次首字节分别记录 1、2 两个通道的发布次数
    static uint32_t m_writes[3];
};
#define NetSenderIpcChannel NetLocalDrainIpc
#define NetSenderLocal NetDrainLocal
#define NetSenderLocalInbox NetDrainLocalInbox
#define NetSenderLocalListener NetDrainLocalListener
#define NetSenderLocalPolicy NetDrainLocalPolicy
#define NetSenderLocalChunk NetDrainLocalChunk
#define NetSenderLocalInboxCall NetDrainLocalInboxCall
#define NetSenderLocalInboxLane NetDrainLocalInboxLane
#define NetSenderLocalInboxState NetDrainLocalInboxState
#define NetSenderLocalInput NetDrainLocalInput
#define NetSenderLocalPeer NetDrainLocalPeer
#define NetSenderLocalRouteHash NetDrainLocalRouteHash
#define NetSenderLocalRouteKey NetDrainLocalRouteKey
#define NetSenderLocalState NetDrainLocalState
#include "../../NetSender/NetSender/src/NetSenderLocalState.h"
#undef NetSenderLocalState
#undef NetSenderLocalRouteKey
#undef NetSenderLocalRouteHash
#undef NetSenderLocalPeer
#undef NetSenderLocalInput
#undef NetSenderLocalInboxState
#undef NetSenderLocalInboxLane
#undef NetSenderLocalInboxCall
#undef NetSenderLocalChunk
#undef NetSenderLocalPolicy
#undef NetSenderLocalListener
#undef NetSenderLocalInbox
#undef NetSenderLocal
#undef NetSenderIpcChannel

// 本测试改名的生产运输独占时钟，不改SDK或其他用例的采样。
class NetLocalDrainClock : public NetInterface
{
public:
    /** 返回本场景拥有的受控时钟
    @return 当前单调毫秒，零是合法起点
    */
    static uint64_t monotonicMilliseconds();
public:
    // 场景外层推进的时刻。
    static uint64_t m_now;
};

// 真实透明解码/TLS解密之后的业务边界，仅控制监听者背压。
class NetLocalDrainEvents : public NetDrainLocalListener, public NetSenderLocalRawListener
{
public:
    /** 初始化回调次数及首次拒收状态
    */
    NetLocalDrainEvents();

    /** 核对就绪的唯一通道号并按场景推进时钟
    @param [in] peer 预期为 1 的通道号
    @param [in] pid 来源进程号，不用于本测试的认证判据
    */
    virtual void onLocalReady(uint64_t peer, int32_t pid);

    /** 核对真实解密的 EVENT 并记录每次接纳尝试
    @param [in] peer 预期为 1 的通道号
    @param [in] frame 仅借用至返回的真实解密帧
    @return m_refuse 为 true 时返回 false，否则消费并计数；内容错误另存粘性失败
    */
    virtual bool onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame);

    /** 记录终态次数及第一次关闭原因
    @param [in] peer 预期为 1 的通道号
    @param [in] reason 实际运输关闭原因
    */
    virtual void onLocalClosed(uint64_t peer, int32_t reason);

    /** 按相同判据记录透明运输就绪
    @param [in] peer 预期为 1 的通道号
    @param [in] pid 来源进程号，本测试不据此认证
    */
    virtual void onRawLocalReady(uint64_t peer, int32_t pid);

    /** 核对真实解码记录并记录每次接纳尝试
    @param [in] peer 预期为 1 的通道号
    @param [in] record 仅借用至返回的透明记录
    @return m_refuse 为 true 时返回 false，否则消费并计数；内容错误另存粘性失败
    */
    virtual bool onRawLocalRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 按相同判据记录透明运输终态
    @param [in] peer 预期为 1 的通道号
    @param [in] reason 实际运输关闭原因
    */
    virtual void onRawLocalClosed(uint64_t peer, int32_t reason);
public:
    // 场景控制的拒收状态。
    bool m_refuse;
    // 就绪回调内推进测试时钟的毫秒数，默认0。
    uint32_t m_readyCostMs;
    // 身份、内容或顺序错误后保持为true。
    bool m_bad;
    // 就绪通知次数。
    uint32_t m_ready;
    // 实际交付尝试数，包含拒收。
    uint32_t m_attempts;
    // 真正消费的完整记录或帧数。
    uint32_t m_accepted;
    // 唯一终态次数。
    uint32_t m_closed;
    // 本场景允许的代次数，旧输入排空场景为 1，输出多连接场景为 2
    uint32_t m_peerLimit;
    // 终态通知过的代次位图，用于识别重复回调
    uint32_t m_closedMask;
    // 首个终态原因。
    int32_t m_reason;
};
// 本夹具专用的精确成员地址登记，定义只在显式实例化的测试翻译单元使用
typedef NetDrainLocalState* NetDrainLocal::*LocalDrainStateMember;

// 此翻译单元场景读取的成员地址槽，在测试进程启动阶段登记一次
struct LocalDrainStateSlot
{
public:
    // 未登记时为空；不持有被测状态对象
    static LocalDrainStateMember m_value;
};
template<LocalDrainStateMember Member>
struct LocalDrainRegisterMember
{
public:
    // 固定登记项，不参与测试对象的生命周期
    static const LocalDrainStateMember m_value;
};

// 场景异常退出也撤销最底层观察，其他测试继续使用真实IPC
struct LocalDrainIpcScope
{
public:
    /** 开启本线程内的底层发布观察并清空计数
    */
    LocalDrainIpcScope();

    /** 撤销观察，不触碰生产资源
    */
    ~LocalDrainIpcScope();
};
#include "NetLocalDrainFixture.inl"
#endif