#pragma once
#include "NetGatewayTestPlatform.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "../../NetSender/NetSender/src/NetSenderLink.h"
#include "../../NetSender/NetSender/src/NetSenderServiceGatewayHelper.h"
#include <stdexcept>

// 仅私有翻译单元替换时钟；生产 SDK 无测试钩子。
class NetCloseClockHelper : public NetSenderServiceGatewayHelper
{
public:
    /** 返回当前场景的受控单调时刻
    @return 单调毫秒，零是合法起点
    */
    static uint64_t serviceGatewayNow();
public:
    // 由单执行者场景推进的时刻。
    static uint64_t m_now;
};

// 观察真实服务状态向管理链路提交的控制帧；不声称此单测建立了 TLS。
class NetCloseClockLink : public NetSenderLink
{
public:
    /** 借用场景拥有的本机收件箱，不启动网络
    @param [in,out] inbox 寿命覆盖本对象的收件箱
    */
    explicit NetCloseClockLink(NetSenderLocalInbox& inbox);

    /** 保持测试管理链路活跃，不交付输入事件
    @return 固定 true
    */
    bool poll();

    /** 记录 CLOSE 提交并按场景返回背压，其他控制帧直接接纳
    @param [in] peer 场景连接号，本夹具不据此分流
    @param [in] frame 借用至返回的真实控制帧
    @return CLOSE 被拒收为 NI_LIMIT_EXCEEDED，其余为 NI_OK
    */
    int32_t sendControl(uint64_t peer, const NetInterfaceFrame& frame);
public:
    // 当前下层是否背压。
    bool m_blocked;
    // CLOSE 实际提交次数，包含被拒收的尝试。
    uint32_t m_attempts;
    // CLOSE 实际接纳次数。
    uint32_t m_accepted;
};
#define NetSenderLink NetCloseClockLink
#define NetSenderServiceGateway NetCloseClockServiceGateway
#define NetSenderServiceGatewayState NetCloseClockServiceGatewayState
#define NetSenderServiceGatewayClient NetCloseClockServiceGatewayClient
#define NetSenderServiceGatewayListener NetCloseClockServiceGatewayListener
#define NetSenderServiceGatewayConfig NetCloseClockServiceGatewayConfig
#define NetSenderServiceOutgoingTransport NetCloseClockServiceOutgoingTransport
#include "../../NetSender/NetSender/src/NetSenderServiceGatewayState.h"
#include "../../NetSender/NetSender/src/NetSenderServiceOutgoingTransport.h"
#undef NetSenderServiceOutgoingTransport
#undef NetSenderServiceGatewayConfig
#undef NetSenderServiceGatewayListener
#undef NetSenderServiceGatewayClient
#undef NetSenderServiceGatewayState
#undef NetSenderServiceGateway
#undef NetSenderLink

// 精确成员地址的白盒标签；不改生产访问级别。
struct NetCloseClockStateTag
{
    typedef NetCloseClockServiceGatewayState* NetCloseClockServiceGateway::*Type;
};
// 测试标签各自拥有成员定位槽，不改变生产类的可见性或布局
template<class Tag>
class NetCloseClockSlot
{
public:
    /** 获取本标签的定位槽，函数局部初始化避免跨翻译单元初始化顺序依赖
    @return 测试拥有的成员指针引用，显式登记前为空
    */
    static typename Tag::Type& value();
};

// 显式实例化只登记编译期指定的成员地址，不创建或修改生产对象
template<class Tag, typename Tag::Type Member>
struct NetCloseClockMember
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
typename Tag::Type netCloseClockState(Tag tag);

// 所有观察者都只记录输出，不改变被测状态。
class NetCloseClockEvents : public NetLinkTransportListener, public NetCloseClockServiceGatewayListener
{
public:
    /** 清零观察计数
    */
    NetCloseClockEvents();

    /** 记录出站就绪次数
    @param [in] peer 出站连接号，本观察器不校验编号
    @param [in] identity 借用至返回的认证身份，本观察器不保存
    */
    void onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity);

    /** 记录非预期入站控制并消费输入
    @param [in] peer 控制帧所属连接
    @param [in] frame 仅借用至返回的控制帧
    @return true 表示消费，同时将 m_bad 置为 true
    */
    bool onLinkControl(uint64_t peer, const NetInterfaceFrame& frame);

    /** 记录非预期透明记录并消费输入
    @param [in] peer 记录所属连接
    @param [in] record 仅借用至返回的透明记录
    @return true 表示消费，同时将 m_bad 置为 true
    */
    bool onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 记录出站终态次数
    @param [in] peer,reason 关闭连接及原因，本观察器仅计数
    */
    void onLinkClosed(uint64_t peer, int32_t reason);

    /** 不预期管理服务重新就绪
    */
    void onGatewayServiceReady();

    /** 记录非预期入站客户端就绪
    @param [in] channel,role 客户端通道及角色
    @param [in] origin 借用至返回的真实来源
    */
    void onGatewayClientReady(uint64_t channel, uint32_t role, const NetInterfaceOrigin& origin);

    /** 记录非预期入站业务帧并消费输入
    @param [in] channel,role 客户端通道及角色
    @param [in] frame,origin 借用至返回的业务帧及真实来源
    @return true 表示消费，同时将 m_bad 置为 true
    */
    bool onGatewayClientFrame(uint64_t channel, uint32_t role, const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin);

    /** 记录非预期入站客户端结束
    @param [in] channel,reason 结束的通道及原因
    */
    void onGatewayClientClosed(uint64_t channel, int32_t reason);

    /** 记录管理服务终态次数和本次原因
    @param [in] reason 真实状态机交付的关闭原因
    */
    void onGatewayServiceClosed(int32_t reason);
public:
    // 出站就绪次数。
    uint32_t m_ready;
    // 出站结束次数。
    uint32_t m_outgoingClosed;
    // 管理结束次数。
    uint32_t m_closed;
    // 管理结束原因。
    int32_t m_reason;
    // 非预期回调。
    bool m_bad;
};
#include "NetCloseDeadlineFixture.inl"
#endif