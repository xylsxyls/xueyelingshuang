#pragma once
#include "../../NetGatewayTest/NetGatewayTest/NetServiceTestAccess.h"
#include "../../NetGatewayTest/NetGatewayTest/NetInterfaceLinkAuditTest.h"
#include "ProtoMessageManager/ProtoMessageManagerAPI.h"
#include <cstdio>
#include <stdexcept>

// 测试通过此标签访问服务网关接收管理帧的回调
struct SenderInboundControl
{
    typedef bool (NetSenderServiceGateway::*Type)(uint64_t peer, const NetInterfaceFrame& frame);

};

// 测试通过此标签访问服务网关接收隧道记录的回调
struct SenderInboundRecord
{
    typedef bool (NetSenderServiceGateway::*Type)(uint64_t peer, const NetInterfaceTunnelRecord& record);

};

// 测试通过此标签访问管理链路关闭回调
struct SenderInboundEnd
{
    typedef void (NetSenderServiceGateway::*Type)(uint64_t peer, int32_t reason);

};

// 测试通过此标签访问业务连接持有的 TLS 对象
struct SenderInboundTls
{
    typedef NetInterfaceTls NetInterfaceConnection::*Type;

};

// 入站端点在窗口协商、交付与关闭阶段使用的独立场景
enum class SenderInboundScenario
{
    // OPEN 公布的窗口超过网关配置上限
    Oversized,
    // 两个完整业务帧之后收到外层 CLOSE，缺少 TLS 关闭通知
    Truncated,
    // 业务监听器持续拒收，排空等待到达背压截止
    Blocked,
    // 密文进入网关时已到无输入截止
    LateRecord,
    // 交付完整业务前缀后保留外层 NI_CANCELLED
    PeerFailure,
    // 业务持续拒收时仍保留外层 NI_CANCELLED
    PeerFailureBlocked,
    // 完整业务帧和 TLS close_notify 均先于外层正常关闭
    Authenticated,
    // 完整前缀之后还剩两个应用帧头字节，TLS 随即正常关闭
    HalfFrame,
    // 整个管理链路结束，端点须先交付完整前缀
    ManagementEnd,
    // 宿主显式停止网关时立即收束端点
    ExplicitShutdown,
    // 密文已经进入网关，但业务处理时已到无输入截止
    LateDelivery,
    // 两轮间隔超过背压期限，每轮仍按一帧的预算交付
    BudgetGap,
    // 每轮字节预算恰好容纳一帧，仍须及时交付下一帧。
    ByteBudgetGap,
    // 业务监听器在首次拒收的截止前一毫秒恢复接纳
    RefusalRecovery,
    // 首拒回调跨越时钟刻度，下一轮开始于期限内而实际重试时已经到期
    RefusalClock,
    // 完成握手后直接结束输入，尚无业务帧或 TLS 关闭通知
    EmptyInput,
    // 就绪发布的资源准备耗时越过原始空闲截止，不能发布就绪
    LateReadyIdle,
    // 就绪发布的资源准备耗时越过原始应用握手截止，不能发布就绪
    LateReadyHandshake,
    // 首端点交付后，后继端点在原期限内提交 HELLO_REPLY 并就绪
    TimelyReply,
    // 首端点业务回调耗尽后继端点的应用握手期限，不能再提交 HELLO_REPLY
    LateReply,
    // 首端点业务回调耗尽后继端点的 TLS 握手期限，后继端点须关闭
    LateTls,
    // HELLO_REPLY 入队时的真实控制池增长耗尽握手期限，不能发布就绪
    LateReplySubmission,
    // 同批首个业务回调跨过空闲截止，第二帧不能交付
    LateBatchEvent,
    // 已结束输入的排空通道不再应用空闲截止，仍须交付第二帧
    DrainingBatchEvent,
    // 两帧完整业务密文后追加第三帧的真实TLS record，缺最后一个密文字节即结束输入。
    TlsRecordTail = 24
};

/** 每个场景独占一个监听器，记录服务登记、入站业务交付和两级关闭通知
TlsRecordTail：通过真实TLS握手及send/progress生成三帧；前两帧完整交给入站网关，
第三帧核对TLS五字节头声明的密文长度后只交付总长减一，再按现有CLOSE入口结束输入。
预期：在一帧/轮预算下依序交付请求1、2，第三帧不交付，唯一终态为NI_TRUNCATED；
重复CLOSE及收集不重复通知，通道表为空且对象池occupied回到0。保留原HalfFrame等场景。
通过--sender-link-audit现有身份夹具执行；无随机时序，沿用现有有界推进和隔离超时。
*/
class NetSenderInboundGatewayCase : public NetSenderServiceGatewayListener
{
public:
    /** 将本场景的回调计数清零，默认接纳业务帧
    */
    NetSenderInboundGatewayCase();

    /** 记录服务成功登记的次数
    */
    void onGatewayServiceReady();

    /** 接收入站端点就绪通知，本用例从实际业务帧观察其后续状态
    @param [in] channel 就绪的逻辑通道号
    @param [in] role 通过管理链路声明的来源角色
    @param [in] origin 本次回调借用的端点来源
    */
    void onGatewayClientReady(uint64_t channel, uint32_t role, const NetInterfaceOrigin& origin);

    /** 记录每次投递尝试，接纳时核对事件编号、正文和交付次序
    @param [in] channel 投递该帧的逻辑通道号
    @param [in] role 来源角色
    @param [in] frame 回调期间借用的业务帧
    @param [in] origin 本次回调借用的端点来源
    @return 本轮拒收时为 false，接纳并记录该帧时为 true
    */
    bool onGatewayClientFrame(uint64_t channel, uint32_t role, const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin);

    /** 记录入站端点的关闭次数及原因
    @param [in] channel 已关闭的逻辑通道号
    @param [in] reason 端点终止原因
    */
    void onGatewayClientClosed(uint64_t channel, int32_t reason);

    /** 记录管理服务的关闭次数及原因
    @param [in] reason 管理服务终止原因
    */
    void onGatewayServiceClosed(int32_t reason);

    /** 分别执行登记截止和入站端点场景，断言失败时抛出测试诊断
    @param [in] identity 用于建立测试 TLS 连接的节点身份
    */
    static void run(NetInterfaceLinkTestIdentity& identity);

private:
    /** 条件不满足时抛出本项断言的诊断
    @param [in] condition 本项预期是否成立
    @param [in] message 失败诊断文本，须为有效的以空字符结尾的字符串
    */
    static void check(bool condition, const char* message);

    /** 投递登记回复，核对截止优先级以及唯一的就绪或关闭通知
    @param [in] result 指定回复码，NI_PROTOCOL_ERROR 专门产生空正文以测试格式错误
    @param [in] expired true 在登记期限到达后交付，false 在期限内交付
    @param [in] delayDecode 在 Windows Debug 的首次解析分配中跨过绝对期限
    @param [in] omitCode true 时只提供业务字段，检查登记应答必须显式含状态码
    */
    static void checkRegistration(int32_t result, bool expired, bool omitCode = false, bool delayDecode = false);

    /** 转交当前可读的一段 TLS 密文，按接纳长度消费发送端输出
    @param [in,out] from 密文发送连接
    @param [in,out] to 密文接收连接
    */
    static void move(NetInterfaceConnection& from, NetInterfaceConnection& to);

    /** 使用一对 HELLO 和 HELLO_REPLY 完成应用握手，保存端点的协商状态
    @param [in,out] client 已完成 TLS 握手的入站端点
    @param [in] now 握手使用的单调时刻，单位为毫秒
    @param [in] timeoutMs 应用握手原始总期限，单位毫秒
    */
    static void negotiate(NetSenderServiceGatewayClient& client, uint64_t now, uint32_t timeoutMs = 5000);

    /** 在同一轮内先运行已就绪端点的业务回调，再推进另一端点的握手
    @param [in] identity 本机测试身份
    @param [in,out] state 包含首个已协商端点的服务网关
    @param [in] first 首个端点的通道号
    @param [in,out] caller 首个端点的实际 TLS 对端
    @param [in] test 及时应答、应用握手超时或 TLS 握手超时
    */
    void crossClientDeadline(NetInterfaceLinkTestIdentity& identity, NetSenderServiceGatewayState& state,
        uint64_t first, NetInterfaceConnection& caller, SenderInboundScenario test);

    /** 创建独立的入站网关并核对此场景的交付与关闭结果
    @param [in] identity 建立两端 TLS 连接的测试身份
    @param [in] test 本次运行的场景
    */
    void exercise(NetInterfaceLinkTestIdentity& identity, SenderInboundScenario test);

    /** 在被测操作已经进入后等到本测试设置的单调时刻
    */
    void waitForDeadline();

private:
    // 业务监听器已接纳的帧数
    unsigned m_frames;
    // 收到的入站端点关闭回调次数
    unsigned m_closed;
    // 最近一次入站端点关闭回调的原因，初始 NI_OK
    int32_t m_reason;
    // 业务帧回调总次数，含背压重试
    unsigned m_tries;
    // 收到的管理服务关闭回调次数
    unsigned m_serviceClosed;
    // 收到的管理服务登记成功回调次数
    unsigned m_serviceReady;
    // 最近一次管理服务关闭回调的原因，初始 NI_OK
    int32_t m_serviceReason;
    // 为 true 时保留当前帧，等待后续投递
    bool m_refuse;
    // 仅计时用例借用输出，用于记录监听器实际返回首次拒收的时刻
    uint64_t* m_refusalTime;
    // 已接纳的帧中是否出现过内容错误、顺序错误或关闭后的交付
    bool m_bad;
    // 当前延迟注入等待的单调时刻，单位毫秒，0 表示不延迟
    uint64_t m_holdUntil;
    // 进入延迟注入回调时的单调时刻，单位毫秒，初值 0
    uint64_t m_entered;
    // 最近一次就绪回调的通道号，0 表示尚未发布就绪
    uint64_t m_readyChannel;
    // 当前时钟边界场景的断言是否通过，初值 true
    bool m_clockPassed;
    // true 在真实控制池增长回调中延迟，false 在业务帧回调中延迟
    bool m_delayGrowth;
};