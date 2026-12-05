#pragma once

#include "ProcessWork/ProcessWorkAPI.h"
#include "NetPeer/NetPeerAPI.h"
#include <atomic>
#include <functional>
#include <stdint.h>
#include <string>
#include <vector>

class NetGatewayNode;
class NetGatewayDirectoryStore;
struct NetInterfaceDirectoryPoint;
struct NetInterfaceFrame;
struct NetGatewayNodeService;
struct NetInterfaceTunnelRecord;

// 记录两种正式监听适配器交给节点的回调，不创建网络连接。
class NetGatewayPeerScopeObserver : public NetLinkTransportListener
{
public:
    /** 创建尚未接收通知的观察器
    */
    NetGatewayPeerScopeObserver();

    /** 检查一个原始代次的四种回调及背压结果
    @param [in] listener 公网或本机正式监听适配器
    @param [in] raw,expected 原始运输号和期望的节点号，期望零表示不应转交
    @param [in] accept 节点对合法控制帧及记录的接纳结果
    @return 转交的编号、顺序、内容及布尔返回值均符合预期
    */
    bool check(NetLinkTransportListener& listener, uint64_t raw, uint64_t expected, bool accept);

private:
    /** 记录就绪通知的编号和身份
    @param [in] peer,identity 节点编号及本次借用的身份
    */
    virtual void onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity);

    /** 记录控制帧
    @param [in] peer,frame 节点编号及本次借用的控制帧
    @return 本次预设的接纳结果
    */
    virtual bool onLinkControl(uint64_t peer, const NetInterfaceFrame& frame);

    /** 记录业务帧
    @param [in] peer,record 节点编号及本次借用的记录
    @return 本次预设的接纳结果
    */
    virtual bool onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 记录终态
    @param [in] peer,reason 节点编号及运输关闭原因
    */
    virtual void onLinkClosed(uint64_t peer, int32_t reason);

private:
    // 四类通知按到达顺序保存实际节点号。
    std::vector<uint64_t> m_deliveries;
    // 本轮的模拟业务接纳结果。
    bool m_accept;
    // 本轮已收到的顺序和内容是否全部匹配。
    bool m_valid;
};

// 跨节点 OPEN 截止前，运输队列可能出现的三种状态。
enum GatewayWireOpenState
{
    // 前一条帧仍在队首，尚未尝试 OPEN。
    BehindControl,
    // 已轮到 OPEN，但运输尚未接纳。
    BlockedOpen,
    // 下一跳已接纳 OPEN。
    SubmittedOpen
};

// 控制通知构造或入队期间的单次故障，仅在白盒翻译单元注入。
enum NetGatewayControlFault
{
    // 正常分配。
    NetGatewayControlNormal,
    // 尺寸编码器只报告无法完成，不提供具体原因。
    NetGatewaySizeFailure,
    // 为编码后的正文分配输出字符串。
    NetGatewayAllocationSerialize,
    // 向已有物理连接的控制队列追加记录。
    NetGatewayAllocationQueue
};

// 测试端只替换控制 FIFO 的运输提交结果，保留生产排队、重试和回执代码。
class NetGatewayDiscoveryProbe
{
public:
    /** 在本线程观察指定节点发给物理连接 3 的发现请求
    @param [in] node 本次测试独有的节点
    */
    explicit NetGatewayDiscoveryProbe(NetGatewayNode& node);

    /** 结束本线程的观察
    */
    ~NetGatewayDiscoveryProbe();

    /** 为受控连接记录实际提交的请求号，并提供预设运输结果
    @param [in] node,peer,frame 生产 FIFO 提交的节点、物理代次、管理帧
    @param [out] result 背压或接纳结果
    @return 接管本次提交为 true；其他节点沿用真实运输
    */
    static bool observe(NetGatewayNode& node, uint64_t peer, const NetInterfaceFrame& frame, int32_t& result);

    /** 取走当前测试线程在编码或入队位置安排的单次故障
    @param [in] fault 白盒翻译单元当前调用的位置
    @return 用例已安排该位置失败且尚未触发时为 true
    */
    static bool takeFault(NetGatewayControlFault fault);

    /** 查找本执行线程对指定节点的观察器
    @param [in] node 在调用期间借用的节点
    @return 本用例的观察器，其他节点或没有观察器时返回 nullptr
    */
    static NetGatewayDiscoveryProbe* current(const NetGatewayNode& node);

    /** 在目录解码返回处注入本机内存不足
    @param [in] node 所属节点，借用至返回
    @param [in] result 正式解码器报告的结果
    @return 注入故障时为 NI_NO_MEMORY，否则为原结果
    */
    static int32_t readResult(const NetGatewayNode& node, int32_t result);

public:
    // 为 true 时受控运输维持背压。
    bool m_blocked;
    // 为 true 时在目录解码返回处注入内存不足。
    bool m_failRead;
    // 正式目录解析成功后执行的测试时钟动作，不改写解析结果
    std::function<void()> m_afterRead;
    // 为 true 时下一次快照编码尝试报告内存不足，直至用例解除故障。
    bool m_failEncode;
    // 仅下一次匹配的标准库操作失败，触发后恢复正常。
    NetGatewayControlFault m_controlFault;
    // 最近一次观察到的物理连接关闭原因。
    int32_t m_closeReason;
    // 本观察器累计记录的快照编码尝试数，包含失败。
    uint32_t m_snapshotEncodes;
    // 断连回调遍历的路由条数，不含有序索引内部的键比较。
    uint32_t m_disconnectVisits;
    // 可空，借用至观察结束的发现端点，供用例固定监听信息。
    const NetInterfaceDirectoryPoint* m_endpoint;
    // 按发生顺序记录每次真实提交尝试的请求号。
    std::vector<uint64_t> m_attempts;
    // 设定时由本次测试的下一跳接收器逐帧判断是否接纳。
    std::function<int32_t(uint64_t, const NetInterfaceFrame&)> m_submit;

private:
    // 借用本用例的节点至观察结束。
    NetGatewayNode& m_node;
};

// 沿真实控制 FIFO 向受控运输提交。
struct NetGatewayFlushControlsAccess
{
    typedef void (NetGatewayNode::*Type)();
};

// 向实际节点输入发现回应，检查请求号关联。
struct NetGatewayReceiveControlAccess
{
    typedef bool (NetGatewayNode::*Type)(uint64_t, const NetInterfaceFrame&);
};

// 为正常网关回包指定其分派时的单调毫秒，独立覆盖期限边界。
struct NetGatewayMeshResponseAccess
{
    typedef bool (NetGatewayNode::*Type)(uint64_t peer, const NetInterfaceFrame& frame, uint64_t now);
};

// 通过真实的本机共享接收器观察排空记录，仅持有本测试自己的接收代次。
class NetGatewayWireReceiver : public ProcessReceiveCallback
{
public:
    /** 保存本次路由的目标代次及目标通道
    @param [in] node 仅观察这个网关发出的积压记录，借用至接收器停止
    @param [in] destination,channel 确认由网关转交的完整记录属于该接收端
    @param [in] now 本次接收期间节点采用的受控单调毫秒
    */
    NetGatewayWireReceiver(NetGatewayNode& node, uint64_t destination, uint64_t channel, uint64_t now);

    /** 停止本次启动的接收器，等待所有观察回调结束
    */
    ~NetGatewayWireReceiver();

    /** 启动只属于当前测试进程的共享接收端
    @return 接收线程和三个记录所需的空间已就绪时返回 true
    */
    bool start();

    /** 在本线程使用可控的运输响应，记录调度器实际提交的目标和正文
    @param [in] submit 仅在此观察器生存期内调用
    @return 成功登记本次独立观察时为 true
    */
    bool observe(const std::function<int32_t(uint64_t, const NetInterfaceTunnelRecord&)>& submit);

    /** 编码记录后向本进程实际共享通道发送
    @param [in] destination,record 选择的下一跳及借用记录
    @return NI_OK 已提交，或实际发送失败
    */
    int32_t submit(uint64_t destination, const NetInterfaceTunnelRecord& record);

    /** 获取本执行线程正在观察的节点输出
    @param [in] node 发起提交的实际节点
    @return 本次用例的受控接收器，其他任何节点及线程均为空
    */
    static NetGatewayWireReceiver* current(NetGatewayNode& node);

    /** 返回本次节点调度使用的单调毫秒
    @return 本线程已启动接收器时使用其受控时间，否则沿用宿主时钟
    */
    static uint64_t clockMs();

    /** 将本线程测试时钟推进到回执分派时刻
    @param [in] now 当前或更晚的单调毫秒
    */
    void advanceClock(uint64_t now);

    /** 查询真实生产 FIFO 向本接收端发起提交的次数
    @return 当前测试线程上的累计提交尝试数
    */
    uint32_t attempts() const;

    /** 回调在线路记录解码后核对通道、产品及依次到达的正文
    @param [in] sendPid,buffer,length,type 本机来源和只在此次回调有效的消息
    */
    virtual void receive(int32_t sendPid, const char* buffer, int32_t length, MessageType type);

    /** 等待三条预期业务记录按序到达，供调用方提交累计信用回执
    @param [in] deadline 与排队推进共享的真实单调毫秒截止，不重开等待窗口
    @return 已收到的三条记录内容及顺序符合预期时返回 true，最终交付由 finished 检查
    */
    bool received(uint64_t deadline) const;

    /** 在最后一次节点调度后，向同一 IPC 队列投递边界标记并等待其回调。
    @param [in] expected 这一代实际应交付的业务记录总数
    @return 成功提交数、按序收到的记录数均与预期相同且到达队尾时返回 true
    */
    bool finished(uint32_t expected);

private:
    // 借用当前测试独有节点至收尾，防止截获其他节点的发送。
    NetGatewayNode* m_node;
    // 目标代次及通道来自本次路由的独立测试输入。
    uint64_t m_destination;
    // 接收端的逻辑通道号。
    uint64_t m_channel;
    // 观察排空时固定的节点时间，精确到单调毫秒。
    uint64_t m_now;
    // 测试执行线程记录运输提交尝试，接收回调不访问。
    uint32_t m_attempts;
    // 测试执行线程记录已获 IPC 接纳的业务记录总数。
    uint32_t m_accepted;
    // 调度测试的同步运输，关闭观察后随对象释放。
    std::function<int32_t(uint64_t, const NetInterfaceTunnelRecord&)> m_submit;
    // 接收回调独占写入，测试执行线程读取；4 表示传输内容错误。
    std::atomic<uint32_t> m_count;
    // 接收线程处理同一发送者的队尾标记后置位，供执行线程读取。
    std::atomic<bool> m_finished;
    // 标记本次取得了进程接收器所有权。
    bool m_started;
};

// 投递真实线上格式的服务快照。
struct NetGatewayNodeOnSnapshotAccess
{
public:
    typedef bool (NetGatewayNode::*Type)(uint64_t, const NetInterfaceFrame&);
};

// 测试独立推进关闭排空，不启动网络或改变正式代码布局
struct NetGatewayNodeDrainTestAccess
{
    typedef void (NetGatewayNode::*Type)();
};

// 用已知公开端点向生产控制队列或本机缓存提交目录，无需启动 TLS。
struct NetGatewayNodeDirectoryAccess
{
    typedef int32_t (NetGatewayNode::*Type)(const NetInterfaceDirectoryPoint&, std::string&, uint64_t,
        const NetInterfaceFrame*);
};

// 在测试拥有的普通文件上启动并排空节点使用的缓存后端。
struct NetGatewayNodeCacheStoreAccess
{
    typedef NetGatewayDirectoryStore NetGatewayNode::*Type;
};

// 测量服务注册前后的单帧广告容量。
struct NetGatewayNodeRegisterAccess
{
    typedef int32_t (NetGatewayNode::*Type)(const NetInterfaceDirectoryPoint&, uint64_t,
        const NetInterfaceFrame&, const NetGatewayNodeService&);
};

// 解码检查正式生成的全服务快照。
struct NetGatewayNodeSnapshotAccess
{
    typedef int32_t (NetGatewayNode::*Type)(const NetInterfaceDirectoryPoint&, uint64_t,
        const NetGatewayNodeService*, std::string&) const;
};

// 用受控单调时间核对缓存失败后下一次提交的时间点。
struct NetGatewayNodeCacheUpdateAccess
{
    typedef void (NetGatewayNode::*Type)(uint64_t, int32_t);
};

// 独立读取实际尝试时间。
struct NetGatewayNodeCacheTimeAccess
{
    typedef uint64_t NetGatewayNode::*Type;
};

// 文件缓存实际接纳页面后才推进的成员游标。
struct NetGatewayNodeCacheCursorAccess
{
    typedef std::string NetGatewayNode::*Type;
};

// 观察曾经启动、随后本机监听停止的 poll 分支。
struct NetGatewayNodeReceivingAccess
{
    typedef bool NetGatewayNode::*Type;
};

// 在独立节点状态内核对管理线路、发现端点和超时回收
class NetGatewayNodeWireTest
{
public:
    /** 测试编译单元每核对一个主动端点或节点身份时计数
    */
    static void comparedCandidate();

    /** 测试编译单元实际遍历一条成员或退役记录时计数
    */
    static void visitedMemberRecord();

    /** 测试编译单元为到期成员查找对应候选时计数
    */
    static void lookedUpExpiredCandidate();

    /** 发现地址的线路格式。按给定字节核对成员地址及发现端点
    @return 行为符合预期时返回 true
    */
    static bool discovery();

    /** 正常关闭的线路通知。检查正常关闭携带的零原因码和关联通道
    @return 行为符合预期时返回 true
    */
    static bool normalClose();

    /** 错误关闭的线路通知。检查独立给定的非零原因码字节及其端序转换
    @return 行为符合预期时返回 true
    */
    static bool errorClose();

    /** 等待开通超时。检查超时扫描和回包分派的截止边界，以及原请求的结果和待处理索引回收
    @return 行为符合预期时返回 true
    */
    static bool pendingDeadline();

    /** 在两方向分别检查业务前缀、关闭通知及终态资源释放
    @param [in] reverse true 测试服务到请求方，false 测试请求到服务方
    @param [in] outcome 0 期限内确认，1 到期时恢复可写，2 下层错误，3 到期后收到确认
    @return 行为与本方向和终态的独立预期相符时返回 true
    */
    static bool drain(bool reverse, uint32_t outcome);

    /** 大目录单帧轮换。450 个成员下，单帧保留本机，轮换后其他成员可见
    @return 行为符合预期时返回 true
    */
    static bool directory();

    /** 服务快照容量。新增服务超出单帧容量时，保留已注册服务
    @return 行为符合预期时返回 true
    */
    static bool serviceCapacity();

    /** 调度预算与缓存重试。各调度字段按上限或期限推进，失败的缓存提交按配置重试
    @return 行为符合预期时返回 true
    */
    static bool budgets();

    /** 发现请求的回应计时。等待前置控制帧与运输背压时沿用请求号，成功提交后起算，仅在期限内处理的匹配回执可更新目录
    @return 行为符合预期时返回 true
    */
    static bool discoveryClock();

    /** 控制队首背压后恢复可写；仅在期限之前允许再提交
    @return 截止前、等于及之后的提交次数与连接关闭原因均匹配
    */
    static bool controlStall();

    /** 双向业务队首背压后恢复可写；到期必须先回收路由和持有字节
    @return 两方向各三个时间边界均满足提交与资源归还预期
    */
    static bool recordStall();

    /** 本机监听终止。已启动节点检测到监听终止后停止推进
    @return 行为符合预期时返回 true
    */
    static bool listenerStop();

    /** 成员代次与容量复用。拒绝已退出代次及旧修订，成员和候选池可复用项能接纳新记录
    @return 行为符合预期时返回 true
    */
    static bool membership();

    /** 多链路的服务预留。同一服务实例经两条链路公告时共用真实的预留额度
    @return 行为符合预期时返回 true
    */
    static bool reservations();

    /** 加权服务选择。高容量且负载相近时，按实际比例选出预期实例
    @return 行为符合预期时返回 true
    */
    static bool loadPrecision();

    /** 控制槽不足。占满唯一控制槽时可重试，之后以原请求号回复容量错误，连接和服务额度保持正常
    @return 行为符合预期时返回 true
    */
    static bool openCapacity();
};