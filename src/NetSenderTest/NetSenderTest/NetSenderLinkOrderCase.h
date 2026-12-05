#pragma once
#include "../../NetGatewayTest/NetGatewayTest/NetTestProcess.h"
#include "CSystem/CSystemAPI.h"
#include "NetSender/NetSenderAPI.h"
#include "../../NetGatewayTest/NetGatewayTest/NetInterfaceLinkAuditTest.h"
#include "ProtoMessageManager/ProtoMessageManagerAPI.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <stdexcept>

class NetSenderServiceGatewayTest;

// 观察透明通道的一次回显，在指定关闭回调中可以关闭另一个通道
class SenderSubmissionProbe : public NetSenderLocalRawListener
{
public:
    /** 清零本次运输的计数并解除所有借用
    */
    SenderSubmissionProbe();

    /** 计数透明通道的就绪通知
    @param [in] peer 本地通道号
    @param [in] pid 对端进程号
    */
    virtual void onRawLocalReady(uint64_t peer, int32_t pid);

    /** 在借用期内核对记录，并在服务端通过同一通道回显
    @param [in] peer 接收通道
    @param [in] record 仅在本次回调有效的输入记录
    @return true 表示已消费，正文或回显错误记入本例结果
    */
    virtual bool onRawLocalRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 记录终态，并按场景让第二个通道的终态触发第一个通道的关闭
    @param [in] peer 已关闭的本地通道号
    @param [in] reason 运输报告的关闭原因
    */
    virtual void onRawLocalClosed(uint64_t peer, int32_t reason);

public:
    // 关闭场景期间借用的运输，空表示只计数
    NetSenderLocal* m_closeEarlier;
    // 服务端回调期间借用的回显运输，客户端保持空
    NetSenderLocal* m_echo;
    // 已收到的就绪通知数
    unsigned m_ready;
    // 已消费的透明记录数
    unsigned m_received;
    // 已收到的终态通知数
    unsigned m_closed;
    // 收到的记录与提交的回显是否符合约定
    bool m_valid;
};

// 接收线程将消息交给真实收件箱，并记录协调命令和 NTW3 记录抵达的先后次序
class SenderOrderInbox : public NetSenderLocalInbox
{
public:
    /** 从空命令、未开始捕获的状态建立本进程收件箱
    */
    SenderOrderInbox();

    /** 转交入站消息，并在当前捕获窗口内记录完整的 NTW3 记录类型
    @param [in] pid 发送进程号
    @param [in] bytes ProcessWork 在回调期间借出的消息，长度为零时可为空
    @param [in] size 消息长度，单位为字节
    @param [in] type 区分阶段协调消息与本地运输数据
    */
    void receive(int32_t pid, const char* bytes, int32_t size, MessageType type);

public:
    // 最近收到的 NSO 协调命令字符，0 表示尚未收到
    std::atomic<int> m_command;
    // 父进程观察本阶段两条线上记录时开启
    std::atomic<bool> m_capture;
    // 以十进制逐位记录线上次序，1 表示 BYTES，2 表示 CONTROL，9 表示意外类型
    std::atomic<int> m_wire;
};

// 负责启动和停止当前测试进程的 ProcessWork 接收器，借用收件箱至停止完成
struct SenderOrderReceiver
{
public:
    /** 将收件箱注册到桌面接收器并启动接收；失败时抛出测试诊断
    @param [in,out] inbox 已创建的测试收件箱，其生命周期须覆盖本对象
    */
    explicit SenderOrderReceiver(SenderOrderInbox& inbox);

    /** 停止本进程的接收器并结束对收件箱的借用
    */
    ~SenderOrderReceiver();
};

// 直连服务测试发起停止的位置或同步失败场景。
enum SenderDirectStopAt
{
    // 业务帧已交付，外层 poll 返回后由宿主停止。
    SenderStopOutside,
    // 在服务取得已登记端点的回调中停止。
    SenderStopReady,
    // 在服务收到业务帧的回调中停止。
    SenderStopFrame,
    // 用无效目标 PID 启动，随后停止未接纳的服务。
    SenderStopRejected,
    // 网关接纳 HELLO 后保持沉默，以服务登记期限推进超时。
    SenderRegistrationTimeout
};

// 父进程在三个不同位置停止直连服务，子进程通过真实 IPC/TLS 交换登记与业务帧。
class SenderDirectStopProbe : public NetSenderServiceListener, public NetSenderLocalListener
{
public:
    /** 清零本代回调计数，默认由宿主停止且不借用运输或服务
    */
    SenderDirectStopProbe();

    /** 与指定 PID 的测试网关完成一代连接和停止，核对终态及重复操作
    @param [in,out] inbox 父进程已登记的收件箱
    @param [in] pid 子进程 PID
    @param [in] at 在哪个位置发起关闭，或令连接同步失败
    @return 服务端点、发送状态和回调的次数与顺序均符合预期时为 true
    */
    bool run(NetSenderLocalInbox& inbox, int32_t pid, SenderDirectStopAt at);

    /** 子进程应答 TLS 服务登记并发送一个带来源的业务事件
    @param [in] peer 本轮连接号
    @param [in] frame 收到的登记或业务帧
    @return 接纳并提交所需应答时为 true
    */
    bool onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame);

    /** 等待首个服务登记帧
    @param [in] peer 本轮连接号
    @param [in] pid 对端测试进程
    */
    void onLocalReady(uint64_t peer, int32_t pid);

    /** 服务侧终态由父进程计数
    @param [in] peer 已结束的连接号
    @param [in] reason 本机运输关闭原因
    */
    void onLocalClosed(uint64_t peer, int32_t reason);

    /** 检查就绪及发送状态，并按测试模式发起关闭
    @param [in] endpoint 服务端分配的端点号
    */
    void onServiceReady(uint64_t endpoint);

    /** 检查登记后的业务事件，并按测试模式发起关闭
    @param [in] frame 业务事件
    @param [in] origin 测试网关封装的来源
    @return true 表示消费该帧
    */
    bool onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin);

    /** 保存实际关闭次数与原因，再次停止并模拟监听器异常
    @param [in] reason 运输报告的实际关闭原因
    */
    void onServiceClosed(int32_t reason);

public:
    // 子进程借用的监听运输。
    NetSenderLocal* m_server;

private:
    // 父进程本轮创建的服务。
    NetSenderService* m_service;
    // 决定哪个回调会发起关闭。
    SenderDirectStopAt m_at;
    // 本代被通知就绪的次数。
    unsigned m_ready;
    // 本代收到的业务帧数。
    unsigned m_frames;
    // 本代收到的关闭终态次数。
    unsigned m_closed;
    // 回调中的所有端点、帧和状态断言是否通过。
    bool m_valid;
};

// 父子进程建立经过管理 TLS 认证的 IPC 链路，比较线上记录次序与公开回调的次序
class NetSenderLinkOrderCase : public NetLinkTransportListener
{
public:
    /** 从尚未就绪的管理连接和空的回调记录开始
    */
    NetSenderLinkOrderCase();

    /** 保存当前已认证的管理连接号
    @param [in] peer 本代管理连接号
    @param [in] identity 回调期间可读的对端身份
    */
    void onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity);

    /** 关闭时清除本场景保存的连接号
    @param [in] peer 已关闭的管理连接号
    @param [in] reason 运输报告的关闭原因
    */
    void onLinkClosed(uint64_t peer, int32_t reason);

    /** 核对 CREDIT 或 CHANNEL_CLOSE 的通道及参数，记录管理回调次序
    @param [in] peer 交付回调的管理连接号
    @param [in] frame 本次回调借用的管理帧
    @return 始终为 true，校验差异保存在场景结果中
    */
    bool onLinkControl(uint64_t peer, const NetInterfaceFrame& frame);

    /** 核对业务 ClientHello 记录，统计所有尝试并记录成功接纳的次序
    @param [in] peer 交付回调的管理连接号
    @param [in] record 本次回调借用的隧道记录
    @return 背压期间为 false，否则为 true
    */
    bool onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 在子进程监听管理链路并按阶段命令发送两条记录
    @param [in] parent 父进程的正 PID，用于发送协调消息
    @param [in] path 子进程可读的测试身份文件路径
    @return 完成五个阶段并收到退出命令时返回 0，失败时抛出诊断
    */
    static int child(int32_t parent, const std::string& path);

    /** 启动并回收子进程，逐阶段比较发送、线上接收与公开回调的顺序
    @param [in] identity 父进程连接子进程使用的测试身份
    @param [in] path 供子进程加载对应身份的文件路径
    */
    static void run(NetInterfaceLinkTestIdentity& identity, const std::string& path);

private:
    /** 检查用例预期，失败时抛出包含诊断文本的异常
    @param [in] condition 待核对的条件
    @param [in] message 失败诊断文本，须为有效的以空字符结尾的字符串
    */
    static void check(bool condition, const char* message);

    /** 重复调用谓词并让出执行时间，默认最多等待 8 秒
    @param [in] ready 无参谓词，返回 true 表示本阶段已完成
    @param [in] message 超时时使用的诊断文本
    @param [in] timeoutMs 完成本阶段的总等待时限，单位毫秒
    */
    template<class Wait> static void until(Wait ready, const char* message, uint32_t timeoutMs = 8000);

    /** 通过已启动的 ProcessWork 接收器通知另一进程推进阶段
    @param [in] pid 有效的对端进程号
    @param [in] command 通知监听、就绪、阶段编号或退出的单字节字符
    */
    static void signal(int32_t pid, char command);

    /** 在已绑定的宿主执行器上验证公开连接、提交和显式关闭的续轮提示。
    @param [in,out] inbox 本进程已发布的收件箱
    @param [in] pid 子进程真实接收器号
    @return 等待提示、提交结果、回显与关闭次数均符合预期时为 true
    */
    static bool submitAfterPoll(SenderOrderInbox& inbox, int32_t pid);

    /** 在真实管理端暂停读取时验证出站与入站关闭通知的等待上界及终态
    @param [in,out] gateway 拥有当前已认证管理连接的服务网关
    @param [in,out] listener 统计关闭通知，存活到网关完成收尾
    @param [in] peer 已认证连接号
    @param [in] identity 建立入站客户端资源的测试身份
    */
    static void closeWait(NetSenderServiceGateway& gateway, NetSenderServiceGatewayTest& listener,
        uint64_t peer, NetInterfaceLinkTestIdentity& identity);

    /** 推进链路直到指定连接的输出全部交给下层
    @param [in,out] link 当前测试管理链路
    @param [in] peer 正在观察的管理连接号
    */
    static void flush(NetSenderLink& link, uint64_t peer);

    /** 将测试 TLS 生成的首段 ClientHello 作为业务记录提交，遇背压则推进重试
    @param [in,out] link 当前发送链路
    @param [in] peer 目标管理连接号
    @param [in] stage 1 至 5 的阶段号，也作为业务逻辑通道号
    @param [in] identity 初始化业务 TLS 配置的测试身份
    */
    static void sendBytes(NetSenderLink& link, uint64_t peer, unsigned stage, NetInterfaceLinkTestIdentity& identity);

    /** 阶段 2、5 提交 CREDIT，其余阶段提交 CHANNEL_CLOSE，遇背压则推进重试
    @param [in,out] link 当前发送链路
    @param [in] peer 目标管理连接号
    @param [in] stage 1 至 5 的阶段号，也作为管理消息声明的逻辑通道号
    */
    static void sendControl(NetSenderLink& link, uint64_t peer, unsigned stage);

private:
    // 当前已认证的管理连接号，初始和关闭后为 0
    uint64_t m_peer;
    // 父进程正在校验的阶段号，运行前为 0
    unsigned m_stage;
    // 按接纳顺序追加十进制位，业务回调为 1，管理回调为 2
    int m_seen;
    // 本阶段业务记录的投递次数，包含拒收后的重试
    int m_attempts;
    // 为 true 时业务回调持续拒收并保留记录
    bool m_block;
    // 表示曾发现管理连接号、管理字段或业务记录内容不符合预期
    bool m_bad;
};

#include "NetSenderLinkOrderCase.inl"