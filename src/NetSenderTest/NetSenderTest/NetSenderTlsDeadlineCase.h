#pragma once
#include "NetSender/NetSenderLocalState.h"
#include "../../NetGatewayTest/NetGatewayTest/NetInterfaceTlsTestCases.h"
#include "CSystem/CSystemAPI.h"
#include <cstdio>
#include <cstring>

class ProcessWorkReceiveQueue;

// 控制帧池耗尽后由夹具施加的操作
enum SenderCapacityEnd
{
    // 释放一个控制槽后再次推进
    SenderCapacityRecover,
    // 保持池满直至控制帧截止
    SenderCapacityTimeout,
    // 在等待重试期间停止运输
    SenderCapacityStop,
    // 注入永久发送错误
    SenderCapacityError
};

// 回调耗时与本轮已到达的帧之间的四种时序
enum SenderCallbackDeadline
{
    // 前一帧回调跨过待确认 PING 的截止
    SenderLatePong,
    // 前一帧回调跨过空闲截止
    SenderLateEvent,
    // 就绪回调跨过空闲截止
    SenderAfterReady,
    // 回调结束时运输正在交付已接纳的前缀
    SenderDrainingPrefix
};

// 透明运输的单轮步数和字节预算场景
enum SenderRawBudgetCase
{
    // 两条完整记录超过一轮交付预算
    SenderBudgetInput,
    // 完整记录后紧随有序结束
    SenderBudgetEnded,
    // 仅有片段且暂无后续输入
    SenderBudgetPartial,
    // 上层暂时拒绝第一条记录
    SenderBudgetRefused,
    // 步数预算不足以发布全部输出
    SenderBudgetOutputSteps,
    // 单轮字节预算小于完整记录
    SenderBudgetOutputBytes,
    // 最后一个可用包号已耗尽
    SenderBudgetNumberExhausted,
    // 输出等待唯一 IPC 槽归还
    SenderBudgetOutputBlocked,
    // 完整记录后追加NTW3头的前23字节，随后有序END。
    SenderBudgetHeaderTail = 8,
    // 完整记录后追加合法NTW3头和三字节正文的前两字节，随后有序END。
    SenderBudgetBodyTail = 9
};

// 在不可枚举的序号边界上准备真实发送窗口，只供静态白盒测试使用
struct SenderWindowSentNumber
{
public:
    typedef uint64_t NetSenderLocalWindow::*Type;

};

// 在公开运输上安排白盒窗口边界，运输继续拥有其状态。
struct SenderAckTransportState
{
    typedef NetSenderLocalState* NetSenderLocal::*Type;
};

// 在独立 TLS 连接上观察本地通道回调，用固定的协议时刻核对 PONG 与空闲期限
class NetSenderTlsDeadlineCase : public NetSenderLocalListener
{
public:
    /** 从空的回调计数和有效的初始校验状态开始
    */
    NetSenderTlsDeadlineCase();

    /** 记录 TLS 就绪通知，核对夹具所建的通道号
    @param [in] peer 本地通道号，本场景期望为 1
    @param [in] pid 运输回报的对端进程号
    */
    virtual void onLocalReady(uint64_t peer, int32_t pid);

    /** 检查收到的 EVENT 的身份、载荷和关闭次序，累计实际投递次数
    @param [in] peer 产生回调的本地通道号
    @param [in] frame 回调期间借用的应用帧
    @return 始终返回 true，校验差异记入本例结果
    */
    virtual bool onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame);

    /** 记录本地 TLS 通道的终止次数及最近一次原因
    @param [in] peer 已关闭的本地通道号
    @param [in] reason 本次关闭原因
    */
    virtual void onLocalClosed(uint64_t peer, int32_t reason);

    /** 比较期限前一毫秒、到期和超期一毫秒的交付结果，并检查两种排空状态
    @return 所有 PONG、EVENT 及排空场景均符合预期时为 true
    */
    static bool run();

    /** 转交一段可用密文，按接收端实际接纳量消费源输出
    @param [in,out] from 密文发送连接
    @param [in,out] to 密文接收连接
    @return 当前无输出或本轮转交成功时为 true，出现连接错误时为 false
    */
    static bool moveCiphertext(NetInterfaceConnection& from, NetInterfaceConnection& to);

private:
    /** 在指定连接阶段和时刻处理对端已送达的完整帧，核对交付与关闭
    @param [in] pong true 处理与在途 PING 匹配的 PONG，false 处理业务 EVENT
    @param [in] elapsed 自 PING 发出或最后一次活动起的毫秒数，测试使用 9、10、11
    @param [in] phase 处理前的连接状态，为活动、反向运输已失效或已接收有序 END
    @return 握手成功且帧、心跳状态及终态均符合本场景预期时为 true
    */
    bool scenario(bool pong, uint32_t elapsed, NetSenderLocalPhase phase);

    /** 用真实的控制帧池检查本机心跳的重试与截止
    @param [in] reply true 为回复对端 PING，false 为本端定时 PING
    @param [in] end 在本场景中执行的终止或恢复操作
    @return 协议输出、编号及终态符合预期时为 true
    */
    bool capacity(bool reply, SenderCapacityEnd end);

    /** 先推进两个真实 TLS 对端，再通过 poll 派发已经解密的帧。
    @param [in] mode 要跨过的心跳或空闲截止，以及发生耗时的回调
    @return 已接纳的前缀、回调次数及关闭原因均符合预期时为 true
    */
    bool callbackDeadline(SenderCallbackDeadline mode);

private:
    // 第一个 EVENT 回调的延迟毫秒数
    uint32_t m_frameDelay;
    // 首次就绪回调的延迟毫秒数
    uint32_t m_readyDelay;
    // 收到的本地 TLS 就绪回调次数
    unsigned m_ready;
    // 投递给业务监听器的帧数，PONG 由运输内部处理
    unsigned m_frames;
    // 收到的本地通道关闭回调次数
    unsigned m_closed;
    // 最近一次关闭回调的原因，初始 NI_OK
    int32_t m_reason;
    // 至今收到的通道号、事件内容与回调顺序是否全部匹配
    bool m_valid;
};

/** 用本进程的 ProcessWork 发送区发布两包，控制协议时钟来观察累计确认和有序排空
追加HeaderTail/BodyTail，保留原预算和ACK用例；经真实NTW3编码及NIP2 DATA/END入口，
在首次pump之前排入一条完整记录和一条缺头末字节或缺正文末字节的记录，再结束输入。
预期：完整前缀先交付且只交付一次，尾部不交付；唯一关闭原因严格为NI_TRUNCATED，
重复收集和END不重发终态，通道对象与五级正文池occupied均回到0。
每场景新建运输和本进程IPC接收区；一轮一步，最多八轮，超出即失败而非加等待。
*/
class NetSenderAckDeadlineCase : public NetSenderLocalRawListener
{
public:
    /** 在真实 IPC 发送区中检查三种 ACK 到达时刻及三种排空顺序
    @return 接收器启动成功且各项窗口和交付断言全部通过时为 true
    */
    static bool run();

    /** 在已就绪的真实透明运输上验证末号之后不占池、不接纳记录。
    @param [in,out] transport 唯一执行者持有，返回前恢复原包号
    @param [in] id 当前代次连接号
    @param [in] record 合法的借用记录
    @return 拒绝原因正确且输出队列未增长
    */
    static bool rejectsExhaustedRecord(NetSenderLocal& transport, uint64_t id, const NetInterfaceTunnelRecord& record);

private:
    /** 将运输状态绑定到本例的收件箱，并清零观测计数
    */
    NetSenderAckDeadlineCase();

    /** 限制每轮步数或输出字节，检查缓冲续轮、交付顺序与等待。
    @param [in] scenario 要构造的输入或输出状态
    @return 所有轮次的交付结果和执行器等待提示符合预期时为 true
    */
    bool rawBudget(SenderRawBudgetCase scenario);

    /** 占用实际的唯一 IPC 槽，观察待发信封的重试时间及恢复后的唯一发布。
    @param [in] tls true 使用 TLS 运输，false 使用透明运输
    @param [in] kind 观察 OPEN、DATA 或累计 ACK
    @param [in,out] observer TLS 回调监听器，其生命周期覆盖本测试运输状态
    @return 等待上界、发布编号及保留内容均正确时为 true
    */
    bool ipcRetry(bool tls, uint32_t kind, NetSenderLocalListener& observer);

    /** 在本进程已发布的单槽接收器上检查 END 背压与 OPEN 关闭竞争
    @param [in] mode 0 恢复并在回调中强停，1 截止，2 强停，3 首个 ACK，4 首个 DATA，5 OPEN 无应答，6 尚未发布，7 已知接收器停止，8 双方关闭，9 OPEN 之后接收器停止
    @return 实际顺序、回收时刻和本地关闭回调均符合预期时为 true
    */
    bool closeEnd(unsigned mode);

    /** 在耗时回调中首次关闭后归还真实 IPC 槽
    @return END 在本次关闭的新期限内正确发布时为 true
    */
    bool callbackClose();

    /** 通过耗时回调检查先前在途包与新发布包各自的确认截止
    @param [in] published 是否在回调前已经发布首包
    @return ACK 归属的发送窗口及最终关闭原因正确时为 true
    */
    bool callbackAck(bool published);

    /** 让透明监听器先拒收一条记录，再于期限前或期限后解除背压。
    @param [in] expired 恢复时是否已经到期
    @return 回调次数、交付内容及关闭原因符合预期时为真
    */
    bool rawRefusal(bool expired);

    /** 创建有独立发送器的本地通道并排入测试记录，由调用方推进协议
    @param [in] count 待发的完整记录数量
    @return 创建成功时为 true
    */
    bool prepare(unsigned count);

    /** 从真实 ProcessWork 队列取一份 NIP2 信封，按本端绑定交给 accept
    @param [in,out] queue 已由接收端 pump 发布本地批次的队列
    @param [in] kind 期望收到的唯一信封类型
    @return 信封类型和 PID 均匹配且已交给协议入口时为 true
    */
    bool takePacket(ProcessWorkReceiveQueue& queue, uint32_t kind);

    /** 记录透明通道就绪次数并核对所属进程
    @param [in] id 本地通道号，期望为 1
    @param [in] pid 实际发送区所属进程号
    */
    virtual void onRawLocalReady(uint64_t id, int32_t pid);

    /** 核对透明记录的通道、产品和载荷，记录交付次数及关闭顺序
    @param [in] id 本地通道号
    @param [in] record 回调期间借用的 NTW3 记录
    @return 本次接纳记录为 true，要求保留本条为 false
    */
    virtual bool onRawLocalRecord(uint64_t id, const NetInterfaceTunnelRecord& record);

    /** 记录透明通道关闭次数和原因
    @param [in] id 被关闭的本地通道号
    @param [in] reason 本次终止原因
    */
    virtual void onRawLocalClosed(uint64_t id, int32_t reason);

    /** 编码测试记录并在协议时刻 1000 毫秒发布两包，建好等待确认的窗口
    @return 已收到就绪且恰有两个包待确认时为 true，准备失败为 false
    */
    bool start();

    /** 编码带正确收发代次的 NIP2 包，交给本地运输的接收入口
    @param [in] kind DATA、ACK 或 END
    @param [in] number DATA 的包号、ACK 的累计确认号或 END 的零值
    @param [in] wrongPid true 时使用非本端绑定的另一个 PID
    @param [in] target 本地目标代次的首字节，其余字节为零
    @return 成功构造并交给接收入口时为 true
    */
    bool receive(uint32_t kind, uint64_t number, bool wrongPid = false, uint8_t target = 13);

    /** 在活动连接上核对部分及完整累计确认的窗口、重复确认与关闭结果
    @param [in] elapsed 从两包发布时起经过的毫秒数，取 9、10 或 11
    @param [in] ack 累计确认包号，1 只确认首包，2 同时确认两包
    @return 确认窗口及后续超时状态符合该时刻预期时为 true
    */
    bool active(uint32_t elapsed, uint64_t ack);

    /** 核对迟到 ACK 与有序 END 或反向运输失效交错时的前缀交付
    @param [in] mode 0 为先 ACK 后 END，1 为先 END 后 ACK，2 为反向运输失效后收到 ACK
    @return 窗口变动、完整记录交付及唯一关闭原因均符合预期时为 true
    */
    bool drain(unsigned mode);

    /** 连续两次收集结束的通道并核对资源回收及回调次数
    @param [in] reason 唯一关闭回调应收到的终止原因
    @param [in] records 关闭前应交付的业务记录数
    @return 就绪和关闭各一次、已交付指定记录且通道已回收时为 true
    */
    bool finalized(int32_t reason, unsigned records);

private:
    // 本场景持有的收件箱，生命周期覆盖下列运输状态
    NetSenderLocalInbox m_inbox;
    // 借用本场景收件箱的真实运输状态，其协议时钟由场景推进
    NetSenderLocalState m_state;
    // 存放 start 编码的 NTW3 BYTES 记录，作为两包出站载荷及入站校验数据
    uint8_t m_record[64];
    // start 成功编码后的记录长度，单位为字节
    uint32_t m_recordSize;
    // 收到的透明通道就绪回调次数
    unsigned m_ready;
    // 成功交给监听器的透明记录数
    unsigned m_records;
    // 收到的透明通道关闭回调次数
    unsigned m_closed;
    // 最近一次透明通道关闭的原因，初始 NI_OK
    int32_t m_reason;
    // 已观察的通道、PID、记录载荷和关闭顺序是否全部匹配
    bool m_valid;
    // 仅在 END 发布后用终态回调重入 shutdown
    bool m_stopOnClose;
    // 下一次拒收记录；计数包含首次拒收与所有重试。
    bool m_refuse;
    // 监听器收到的投递尝试数，含拒收重试
    unsigned m_attempts;
    // 第一条记录回调中的阻塞毫秒数
    uint32_t m_recordDelay;
    // 记录回调结束延迟后的单调毫秒时刻
    uint64_t m_afterDelay;
    // 首个记录回调是否主动请求关闭
    bool m_closeInRecord;
};