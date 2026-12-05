#pragma once
#include "../../NetGatewayTest/NetGatewayTest/NetServiceTestAccess.h"
#include "NetSenderInboundGatewayCase.h"
#include "../../NetGatewayTest/NetGatewayTest/NetInterfaceLinkAuditTest.h"
#include "../../NetGatewayTest/NetGatewayTest/NetGatewayReceiveTest.h"
#include "../../NetGatewayTest/NetGatewayTest/NetInterfaceTlsTestCases.h"
#include "ProtoMessageManager/ProtoMessageManagerAPI.h"
#include "NetSenderManagedAccountCase.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

// 测试通过此标签访问管理运输所持链路状态
struct SenderWireLinkState
{
    typedef NetSenderLinkState* NetSenderLink::*Type;

};

// 测试通过此标签访问入站网关处理管理帧的回调
struct SenderWireGatewayControl
{
    typedef bool (NetSenderServiceGateway::*Type)(uint64_t peer, const NetInterfaceFrame& frame);

};

// 测试通过此标签访问用于生成 close_notify 的业务服务端 TLS 对象
struct SenderOutgoingServerTls
{
    typedef NetInterfaceTls NetInterfaceConnection::*Type;

};

// 读取受管服务的实际网关及 Account 通道，用于制造可恢复的单槽背压。
typedef NetSenderAccountTestField<NetSenderServiceGateway NetSenderServiceManaged::*, 14> SenderManagedGateway;
typedef NetSenderAccountTestField<std::unique_ptr<NetGatewayClientChannel> NetSenderServiceManaged::*, 15> SenderManagedDependency;

// 核对本代保存的首个服务终止原因。
typedef NetSenderAccountTestField<int32_t NetSenderServiceManaged::*, 16> SenderManagedReason;
// 供本翻译单元观察依赖连接并设置受管端点。
typedef NetSenderAccountTestField<NetGatewayClientChannelState* NetGatewayClientChannel::*, 17> SenderManagedChannelState;
typedef NetSenderAccountTestField<uint64_t NetSenderServiceManaged::*, 18> SenderManagedEndpoint;
// 设置用例中的已登记服务代次。
typedef NetSenderAccountTestField<uint64_t NetSenderServiceManaged::*, 19> SenderManagedGeneration;

// 记录业务监听器实际尝试的次数，测试在两次轮询之间恢复接纳。
class SenderQueueRefusalListener : public NetSenderRegistrationObserver
{
public:
    /** 清零尝试次数与正文标记，默认拒收业务帧
    */
    SenderQueueRefusalListener();

    /** 记录调用并按可控开关决定是否接纳。
    @param [in] frame 已由路由验证的请求
    @param [in] origin 本次请求的来源
    @return 当前是否接纳请求
    */
    bool onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin);

public:
    // 业务帧回调的实际尝试次数，初值 0
    unsigned m_attempts;
    // 当前回调是否接纳请求，初值 false
    bool m_accept;
    // 成功接纳的 RPC 正文首字节，用于辨别超期请求和未拒收的后续请求。
    uint8_t m_marker;
};

// 一次认证链路接收测试的输入组合
enum SenderLinkInputScenario
{
    // 先拒绝控制帧，恢复时又首次拒绝业务记录
    SenderLinkTwoRefusals,
    // 管理帧首次被拒后，等到原背压截止才恢复接纳
    SenderLinkControlExpired,
    // 业务记录首次被拒后，等到原背压截止才恢复接纳
    SenderLinkRecordExpired,
    // 一条 TLS 密文中先有心跳、再有业务管理帧，后续 NTW3 记录最后到达
    SenderLinkHeartbeatControl,
    // 心跳之后直接到达业务记录，无后继管理帧
    SenderLinkHeartbeatOnly,
    // 一个 TLS 控制帧由业务记录前后的两段密文拼成
    SenderLinkSplitControl,
    // 同批业务管理帧后的匹配 PONG 在原应答期限内处理
    SenderLinkTimelyPong,
    // 前一业务回调耗尽应答期限，后续匹配 PONG 不能挽回超时
    SenderLinkLatePong
};

// 核对同一代次内的管理和业务输入，可指定让两种回调各拒收一次。
class SenderLinkInputProbe : public NetSenderLinkAuditListener
{
public:
    /** 从尚未交付的管理帧和记录开始计数
    @param [in] rejectFirst 是否各拒收一次
    */
    explicit SenderLinkInputProbe(bool rejectFirst);

    /** 接纳前核对管理帧，并记录它与业务记录的相对位置
    @param [in] peer 管理通道号
    @param [in] frame 真实 TLS 解出的管理帧
    @return 首次按配置拒收时为 false，其余情况返回基础监听器的接纳结果
    */
    virtual bool onLinkControl(uint64_t peer, const NetInterfaceFrame& frame);

    /** 接纳前核对业务密文记录，并记录它与管理帧的相对位置
    @param [in] peer 管理通道号
    @param [in] record 真实 NTW3 记录
    @return 首次按配置拒收时为 false，其余情况返回基础监听器的接纳结果
    */
    virtual bool onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

public:
    // 含拒收的管理回调次数
    unsigned m_controlAttempts;
    // 含拒收的业务回调次数
    unsigned m_recordAttempts;
    // 每次成功消费追加一位，1 为业务记录，2 为管理帧
    unsigned m_order;
    // 管理帧回调占用的毫秒数；零表示立即接纳。
    uint32_t m_controlDelayMs;

private:
    // 每种回调首次是否要求保留原输入
    bool m_rejectFirst;
};

// 使用静态网关测试宿主检查管理记录顺序、窗口线格式、池回收及业务关闭语义
class NetSenderServiceWhiteBoxCases
{
public:
    /** 检查一次公开代理接纳后，宿主是否应立即再次推进
    @param [in,out] proxy 当前代理
    @param [in] frame 待接纳的应答或取消
    @param [in] origin 原始请求来源
    @param [in] immediate 为 true 表示应创建待发工作
    @return 接纳结果及执行者等待提示均符合预期时为 true
    */
    static bool acceptProxyFrame(NetSenderServiceProxy& proxy, const NetInterfaceFrame& frame,
        const NetInterfaceOrigin& origin, bool immediate);

    /** 取得当前测试拥有的管理链路状态
    @param [in,out] link 使用期间持续存活的管理运输
    @return 与该实例对应的状态
    */
    static NetSenderLinkState& linkState(NetSenderLink& link);

    /** 对默认管理连接池构造注入真实分配失败，启动须返回原错误且可重新配置恢复
    @param [in] options 本次隔离测试生成的有效节点身份，借用到本次检查结束
    @return 已验证原始运输未启动且修复池后可启动时 true；非 Windows Debug 明确记未执行
    */
    static bool defaultLinkPoolFailure(const NetInterfaceLinkOptions& options);

    /** 使透明运输建成后的协议初始化失败，检查公开 connect 的输出及后续通知
    @param [in] pid 正在监听的测试子进程号
    @param [in] options 有效客户端身份，回调上下文仅借用至本次停止
    @return 同步拒绝且回收后没有本代就绪或关闭通知时为 true
    */
    static bool rejectedLinkStart(int32_t pid, NetInterfaceLinkOptions options);

    /** 按客户端 connect 的顺序，先为已确定的通道号登记出站代次，再推进透明运输就绪。
    @param [in,out] state 已通过客户端身份配置的管理链路状态
    @param [in] id 本测试已分配的非零通道号
    @return 新建的出站代次就绪为真
    */
    static bool outboundReady(NetSenderLinkState& state, uint64_t id);

    /** 打开真实文件流并检查有限队列内的撤销与重试。
    @return 文件表、已有排队项与整批通知一致时为真
    */
    static bool scopeRevocation();

    /** 通过双端管理 TLS 生成输入，检查预算、背压和分段期间的交付顺序
    @param [in,out] identity 用于真实管理 TLS 握手的隔离身份
    @param [in] scenario 输入顺序、控制步数和拒收条件
    @return 两类输入的交付身份、次序、次数和对应期限均符合预期时为真
    */
    static bool linkInput(NetInterfaceLinkTestIdentity& identity, SenderLinkInputScenario scenario);

    /** 以固定小端字段提交信用，再经真实管理 TLS 传出关闭通知，逐字节核对通道号及原因
    @param [in,out] identity 本次测试签发的管理节点身份
    @return 信用回升且对端解出的两个 Variant 字节串都相符
    */
    static bool managementWire(NetInterfaceLinkTestIdentity& identity);

    /** 在真实路由或单槽 TLS 输出上先拒绝一项，再恢复其目标。
    @param [in] lane 0 为服务监听器、1 为客户端、2 为 Account 依赖
    @param [in] expired 是否在背压期限之后恢复
    @param [in] direct 客户端队列选择显式物理通道，监听器队列选择无需 BUSY 应答的事件
    @return 对应 BUSY、关闭原因或期限内交付均已核对时为真
    */
    static bool queueRefusal(unsigned lane, bool expired, bool direct);

    /** 模拟 connect 成功登记、原始运输尚未 ready 的时刻，检查首次关闭原因和实际槽归还
    @param [in] options 已验证的管理客户端身份配置
    @return 代次回收完成且归还前后均无重复通知时返回 true
    */
    static bool linkClosedBeforeReady(const NetInterfaceLinkOptions& options);

    /** 单轮预算 1 时，来源 41 背压，来源 42 在第二轮交付；解除背压后来源 41 保持 FIFO
    @param [in,out] listener 观察两个端点的真实监听器
    @param [in,out] allowFirst 控制对端点 41 的接纳
    @param [in] healthy 监听器对端点 42 的实际交付计数
    @param [in] seen 监听器对端点 41 的实际交付记录
    @return 全部通过时返回 true
    */
    static bool queueBudget(NetSenderServiceQueueTest& listener, bool& allowFirst, const uint32_t& healthy,
        const std::vector<uint8_t>& seen);

    /** 将出站运输的真实关闭通知交给已认证的网关通道，检查最终用户看到的完整帧和唯一终态
    @param [in] wire 线上四字节大端关闭原因
    @param [in] authenticatedClose 服务端是否在流末尾附上 TLS close_notify
    @param [in] expected 网关用户回调应收到的最终原因
    @return 前缀顺序、交付次数和原因全部符合预期时返回 true
    */
    static bool outgoingTlsClose(const uint8_t (&wire)[4], bool authenticatedClose, int32_t expected);
};