#pragma once
#ifdef _WIN32
#include <winsock2.h>
typedef SOCKET NetClientBridgeSocket;
#else
typedef int NetClientBridgeSocket;
#endif
#include "NetSender/NetSenderAPI.h"
#include "../../NetGatewayTest/NetGatewayTest/NetTestProcess.h"
#include <memory>
#include <atomic>
#include <string>
#include <vector>

// 暂停真正的 ProcessWork 回调，给 TCP 到 IPC 方向制造可释放的接收背压。
class NetClientBridgeInbox : public NetSenderLocalInbox
{
public:
    /** 初始化为正常接收
    */
    NetClientBridgeInbox();

    /** 收件箱测试门打开后继续交付借用的原始消息
    @param [in] pid,buffer,length,type 原始 ProcessWork 回调参数
    */
    virtual void receive(int32_t pid, const char* buffer, int32_t length, MessageType type);

public:
    // 由测试执行者关闭/打开，接收线程只观察
    std::atomic<bool> m_hold;
    // 已有真实消息到达关闭的门
    std::atomic<bool> m_waiting;
    // 发布首次 ACK 后只读，测试用同一真实 IPC 代次发送多记录数据包
    std::atomic<bool> m_addressed;
    // 首次 ACK 中的本机端点代次，m_addressed 发布后只读
    uint8_t m_endpoint[16];
    // 首次 ACK 中的网关代次，m_addressed 发布后只读
    uint8_t m_gateway[16];
};

// 本进程持有真实 IPC 客户端及回环 TCP 服务端，独立测试宿主执行生产管理器并隔离租约。
class NetClientBridgeTest : public NetSenderLocalRawListener
{
public:
    /** 准备无活动资源的测试对象
    */
    NetClientBridgeTest();

    /** 释放回调、套接字和本次管理器进程
    */
    ~NetClientBridgeTest();

    /** 验证本机 IPC 结束前发布的完整字节流在 TCP EOF 前到达
    @return 成功为0
    */
    static int toTcp();

    /** 验证回环 TCP 结束前发出的记录按序先于本机关闭到达
    @return 成功为0
    */
    static int toLocal();

    /** IPC 结束前的大量短记录与反向 TCP 流交错，核对 TCP 的完整输入
    @return 成功为0
    */
    static int duplexToTcp();

    /** TCP FIN 与反向 IPC 发送交错，核对本机全部短记录及终态
    @return 成功为0
    */
    static int duplexToLocal();

    /** 用受控时钟验证等待函数拒绝截止时刻及之后完成，且到期后不再调用操作
    @return 全部边界满足预期时 0，否则 1
    */
    static int deadlineContract();

    /** 子进程忽略停止文件时，测试须失败并终止、回收该自有子进程及临时目录
    @return 退出被独立观察确认且重复清理安全时 0，否则 1
    */
    static int cleanupContract();

#ifdef _WIN32
    /** 真实 Guard 重建异常退出的协议3管理器，新连接完成收发，旧在途记录不得重放
    @return 两代实际业务、Guard恢复、全程禁止事件及自有进程清理均符合预期时0
    */
    static int guardRecovery();
#endif

    /** 回收测试自身启动且尚未释放的进程；Windows 使用启动句柄，POSIX 使用未回收直接子 PID
    @param [in,out] monitor 只允许本测试拥有的标识，回收后清零
    @return 已确认退出并释放监视资源时 true，系统错误为 false
    */
    static bool stopOwnedProcess(uint64_t& monitor);

    /** 启动测试拥有的子进程，传递独立的参数数组
    @param [in] path,arguments 可执行文件绝对路径和业务参数
    @param [out] pid,monitor 新建子进程和本次拥有的监视标识
    @return 创建成功返回 true
    */
    static bool startManager(const std::string& path, const std::vector<std::string>& arguments,
        uint32_t& pid, uint64_t& monitor);

private:
    /** Windows 子进程回收内核，失败保留唯一监视资源供重试
    @param [in,out] monitor 测试拥有的非零监视标识，只有确认退出后清零
    @param [in] wait 同步等待回调，参数为毫秒，返回 1 已退出、0 未退出、-1 失败
    @param [in] terminate 请求终止回调，返回是否已受理，不把受理当作退出
    @param [in] close 确认退出后释放监视资源并清零 monitor 的回调
    @return 已确认退出并完成释放时 true，否则 false 且保留 monitor
    */
    template<class Wait, class Terminate, class Close>
    static bool stopOwnedProcessCalls(uint64_t& monitor, Wait wait, Terminate terminate, Close close);

    /** 共享等待内核，每次操作前后均检查同一绝对期限
    @param [in] check 单轮同步操作，返回 true 表示完成
    @param [in] clock 单调毫秒来源
    @param [in] wait 两次操作之间的协作等待，不修改绝对期限
    @param [in] deadline 同一时钟基准下的绝对截止
    @param [in] message 超时异常文本，仅在调用期间借用
    */
    template<class Check, class Clock, class Wait>
    static void waitUntilClock(Check check, Clock clock, Wait wait, uint64_t deadline, const char* message);

    /** 协作驱动非阻塞操作直至达成条件或超时
    @param [in] check 单轮操作，返回 true 表示完成；仅在调用期间借用其捕获目标
    @param [in] message 超时异常的诊断文本，调用期间有效
    */
    template<class Check>
    static void waitUntil(Check check, const char* message);

    /** 向真实 IPC 运输提交一个有序数据包或结束包，重试只针对未发布的背压
    @param [in,out] channel 本次连接的 IPC 发送器
    @param [in] packet 带双方代次的包，正文借用到本次发布
    */
    static void sendPacket(NetSenderIpcChannel& channel, const NetSenderLocalPacketView& packet);

    /** 监听回环随机端口、启动隔离宿主内的生产管理器并标识透明连接
    @param [in] constrainReceiver true 限制接收槽和应用回调前的排队内存，用于制造可释放的背压
    */
    void start(bool constrainReceiver = false);

    /** 停止本次连接和管理器，核对退出码并删除独占的文件目录
    @param [in] timeoutMs 协作退出等待上限，超时后强制回收自有进程且本次清理返回失败
    @return 所有自有资源正常关闭返回 true
    */
    bool finish(uint32_t timeoutMs = 6000);

    /** 生成可逐条核验的透明记录，正文借用调用者缓冲
    @param [in] index 序号
    @param [out] payload 正文缓冲
    @param [in] compact true 使用单字节正文
    @return 透明记录视图
    */
    static NetInterfaceTunnelRecord record(uint32_t index, std::vector<uint8_t>& payload, bool compact = false);

    /** 逐字节比较回环 TCP 的输入，直到关闭或超时
    @param [in] expected 应收的完整编码序列
    */
    void receiveTcp(const std::vector<uint8_t>& expected);

    /** 观察本机端点可发送
    @param [in] peer,pid 本地代次和远端进程
    */
    virtual void onRawLocalReady(uint64_t peer, int32_t pid);

    /** 校验从 TCP 转发来的每个记录
    @param [in] peer,record 本地代次和记录
    @return true 消费该条
    */
    virtual bool onRawLocalRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 记录最后一个回调的顺序
    @param [in] peer,reason 本地代次和终态原因
    */
    virtual void onRawLocalClosed(uint64_t peer, int32_t reason);

private:
    // 本测试独占的 IPC 回调收件箱，晚于 m_local 析构
    NetClientBridgeInbox m_inbox;
    // 使用 m_inbox 的真实本机运输，测试执行者负责轮询和停止
    NetSenderLocal m_local;
    // 当前实际本机连接代次，未接纳时为 0
    uint64_t m_peer;
    // 本次拥有的管理器子进程 PID，未启动时为 0
    int32_t m_gatewayPid;
    // 全双工场景每条正文只有一个字节
    bool m_compact;
    // 已按正文与顺序核对的记录数
    uint32_t m_received;
    // 本机关闭回调次数，正常结束要求恰好一次
    uint32_t m_closed;
    // 内容、顺序或终态首次失败后永久置为 false
    bool m_valid;
#ifdef _WIN32
    // 本用例已成功调用 WSAStartup，析构时配对清理
    bool m_winsock;
#endif
    // 已登记并启动本用例的 ProcessWork 接收器
    bool m_receiving;
    // 本次测试创建的所有套接字，业务流借用其中一项
    std::vector<NetClientBridgeSocket> m_sockets;
    // 业务 TCP 流，借用 m_sockets 中的一项，不能重复关闭
    NetClientBridgeSocket m_stream;
    // 本次拥有的进程监视标识，回收后清零
    uint64_t m_monitor;
    // 本次排他创建的临时目录，保存缓存和停止标记
    std::string m_directory;
    // 从本测试控制根核验的常驻Guard身份；POSIX与bootstrap不同，未观察时0
    uint32_t m_guardPid;
    // 对应常驻Guard的完整OS创建身份，不能只按PID判断退出
    uint64_t m_guardBirth;
    // Windows拥有Guard子树；POSIX拥有bootstrap，另以完整身份与退出回执核验常驻Guard
    std::unique_ptr<NetTestProcess> m_guard;
    // 测试业务通过真实Supervisor登记、查询及结束整套自有进程
    std::unique_ptr<NetSenderGatewaySupervisor> m_control;
    // 取得隔离目录之前的测试路径，收尾恢复
    std::string m_previousRoot;
};

#include "NetClientBridgeTest.inl"