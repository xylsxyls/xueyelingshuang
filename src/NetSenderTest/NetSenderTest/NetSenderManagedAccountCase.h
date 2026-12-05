#pragma once
#include "../../NetGatewayTest/NetGatewayTest/NetServiceTestAccess.h"
#include "../../NetGatewayTest/NetGatewayTest/NetGatewayReceiveTest.h"
#include <cstdio>
#include <stdexcept>

// 为成员指针提供按类型及编号区分的标签，具体成员由静态测试翻译单元选择
template<class Member, unsigned int Id> struct NetSenderAccountTestField
{
    typedef Member Type;

};

// 供测试设置受管服务本代的非零就绪编号
typedef NetSenderAccountTestField<uint64_t NetSenderServiceManaged::*, 1> NetSenderAccountGeneration;
// 观察或准备 Account 依赖的路由端点号
typedef NetSenderAccountTestField<uint64_t NetSenderServiceManaged::*, 2> NetSenderAccountEndpoint;
// 调整最近一次心跳的单调时刻以覆盖等待窗口
typedef NetSenderAccountTestField<uint64_t NetSenderServiceManaged::*, 3> NetSenderAccountPingTime;
// 观察最近一次发出的 PING 编号
typedef NetSenderAccountTestField<uint64_t NetSenderServiceManaged::*, 4> NetSenderAccountPingId;
// 指定握手使用的兼容请求提示
typedef NetSenderAccountTestField<uint32_t NetSenderServiceManaged::*, 5> NetSenderAccountLimit;
// 观察匹配 PONG 到达前的等待标记
typedef NetSenderAccountTestField<bool NetSenderServiceManaged::*, 6> NetSenderAccountWaiting;
// 推进一次依赖通道的连接、握手和心跳
typedef NetSenderAccountTestField<void (NetSenderServiceManaged::*)(), 7> NetSenderAccountPump;
// 选取依赖客户端通道持有的真实状态
typedef NetSenderAccountTestField<NetGatewayClientChannelState* NetGatewayClientChannel::*, 8> NetSenderAccountChannel;
// 核对 TLS 业务连接的紧凑帧协商状态
typedef NetSenderAccountTestField<bool NetInterfaceConnection::*, 9> NetSenderAccountCompact;
// 核对 TLS 业务连接保存的压缩类型白名单
typedef NetSenderAccountTestField<std::vector<uint32_t> NetInterfaceConnection::*, 10> NetSenderAccountCompression;
// 设置最后一次接纳输入的时刻以检查空闲截止
typedef NetSenderAccountTestField<uint64_t NetSenderServiceManaged::*, 11> NetSenderAccountReceivedAt;
// 取得注册测试使用的本机运输状态
typedef NetSenderAccountTestField<NetSenderLocalState* NetSenderLocal::*, 12> NetSenderRegistrationLocal;
// 选取服务接收直连登记应答的帧回调
typedef NetSenderAccountTestField<bool (NetSenderService::*)(uint64_t peer, const NetInterfaceFrame& frame), 13> NetSenderRegistrationFrame;

// 观察直连注册应答公布的端点号，并在测试运输销毁前保持两个监听接口有效
class NetSenderRegistrationObserver : public NetSenderServiceListener, public NetSenderLocalListener
{
public:
    /** 从尚未收到服务登记成功通知的状态建立观察者
    */
    NetSenderRegistrationObserver();

    /** 接收本地运输的就绪通知，登记断言读取服务端点号
    @param [in] peer 本地通道号
    @param [in] pid 对端进程号
    */
    void onLocalReady(uint64_t peer, int32_t pid);

    /** 保持观察者的本地运输接口有效；登记应答由服务自己的回调处理
    @param [in] peer 交付该帧的本地通道号
    @param [in] frame 回调期间借用的帧
    @return 固定返回 false，观察者不接纳运输帧
    */
    bool onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame);

    /** 接收运输清理时的终态通知
    @param [in] peer 被清理的本地通道号
    @param [in] reason 运输终止原因
    */
    void onLocalClosed(uint64_t peer, int32_t reason);

    /** 保存本次登记成功后服务公布的端点号
    @param [in] endpoint 服务回报的本代端点号
    */
    void onServiceReady(uint64_t endpoint);

    /** 拒收登记用例以外的业务帧
    @param [in] frame 回调期间借用的业务帧
    @param [in] origin 本次回调借用的根端点来源
    @return 固定返回 false
    */
    bool onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin);

    /** 接收服务关闭通知，本场景从运输状态核对终态原因
    @param [in] reason 服务回报的终止原因
    */
    void onServiceClosed(int32_t reason);

public:
    // 最近一次 onServiceReady 公布的端点号，初值 0 表示尚未就绪
    uint64_t m_endpoint;
};

// 在受管服务创建 Account 依赖通道时绑定测试运输，由持有的服务端执行真实 TLS
struct NetSenderAccountTestTransport
{
public:
    // 产品 0 的测试运输，拥有该依赖的 TLS 服务端
    NetGatewayReceiveTest account;
    // 配置回调取得的通道状态，初值为空，借用到对应客户端通道释放
    NetGatewayClientChannelState* client;

public:
    /** 为产品 0 创建测试对端，等待客户端配置回调绑定运输
    */
    NetSenderAccountTestTransport();

    /** 将当前客户端通道绑定到本夹具的测试对端，并保存对通道状态的借用
    @param [in,out] context 指向当前夹具的非空指针，夹具需覆盖通道的使用期
    @param [in,out] channel 服务创建的本代依赖通道
    @return 完成绑定后返回 NI_OK
    */
    static int32_t configure(void* context, NetGatewayClientChannel& channel);
};

// 独立建立直连登记与 Account 依赖场景，验证握手、事件转发和保活截止
class NetSenderManagedAccountCase
{
public:
    /** 通过本测试工程已登记的成员访问实际本机运输
    @param [in,out] local 当前测试持有的运输实例
    @return 该实例的状态，借用期不超过运输生命周期
    */
    static NetSenderLocalState& localState(NetSenderLocal& local);

private:
    /** 条件不成立时抛出包含失败诊断的测试异常
    @param [in] condition 本项断言结果
    @param [in] message 失败诊断文本，须为有效的以空字符结尾的字符串
    */
    static void check(bool condition, const char* message);

    /** 将合法、到期和格式错误的登记回复送到真实服务回调，核对端点号与终态
    */
    static void registration();

    /** 使用独立的 TLS 依赖通道核对协商结果、业务路由和空闲截止
    @param [in] expiredEvent true 检查到期事件被拒，false 检查迟到的匹配 PONG 和后续 PING 超时
    */
    static void exercise(bool expiredEvent);

public:
    /** 依次执行直连登记和两条独立的 Account 依赖场景，断言失败时抛出诊断
    */
    static void run();
};