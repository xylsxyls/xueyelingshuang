#pragma once
#include "NetSenderTestMembers.h"
#include "NetSender/NetSenderAPI.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <atomic>
#include <string>

/** 取得被测运输的只读状态，检查实际配置所持的身份。
@param [in] local 本次监听所属运输
@return 借用至运输析构
*/
const NetSenderLocalState& SenderTestTlsState(const NetSenderLocal& local);

/** 取得单独测试用收件箱的状态，以便安排启动失败。
@param [in,out] inbox 本次失败/重试专用收件箱
@return 借用至收件箱析构
*/
NetSenderLocalInboxState& SenderTestTlsInbox(NetSenderLocalInbox& inbox);

// 两个成员分别登记，测试只借用对应实例
struct SenderTlsIdentityTag {};
template<NetSenderLocalState* NetSenderLocal::*Local, NetSenderLocalInboxState* NetSenderLocalInbox::*Inbox>
struct SenderTlsIdentityAccess
{
    // 当前测试翻译单元登记的两个定位符
    static const bool m_registered;
};

// 父进程本机 TLS 服务，负责 NIF2 握手、两次 RPC 回显、紧凑 EVENT 和流确认。
class SenderTlsServer : public NetSenderLocalListener
{
public:
    /** 初始无通道，local 在监听前由用例绑定
    */
    SenderTlsServer();

    /** 返回本机监听所需的公开测试证书、配套密钥和系统随机源
    @return 含公开测试证书、配套密钥和随机入口的服务器配置
    */
    static NetInterfaceTlsOptions options();

    /** 分别登记公开门面与复用连接的物理 peer
    @param [in] peer 当前运输连接代次
    @param [in] pid 当前连接声明的本机进程号
    */
    virtual void onLocalReady(uint64_t peer, int32_t pid);

    /** 处理握手、RPC、流数据或探测，并对正确的 peer 返回应答
    @param [in] peer 当前运输连接代次
    @param [in] frame 完整业务帧，仅借用至回调返回
    @return true 表示消费输入；检查失败另存观察状态
    */
    virtual bool onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame);

    /** 处理两实例物理池用例的真实握手及独立正文回显
    @param [in] index 两实例下标 0 或 1
    @param [in] frame 借用到回调返回的完整帧
    @return true 已消费，错误保存在 m_error
    */
    bool onPoolFrame(uint32_t index, const NetInterfaceFrame& frame);

    /** 记录门面提前断开的原因，在末代探测关闭回调中发起停止并核对身份寿命
    @param [in] peer 当前运输连接代次
    @param [in] reason 当前连接关闭原因
    */
    virtual void onLocalClosed(uint64_t peer, int32_t reason);

public:
    // 借用父进程本轮专用运输。
    NetSenderLocal* m_local;
    // 公开门面子进程的 TLS 通道。
    uint64_t m_peer;
    // 完成常规业务后，独立的桌面客户端在真实握手完成后提交并主动关闭。
    uint64_t m_submissionPeer;
    // 退出仍有两个发送票据的客户端作用域时，接收专用握手的另一条连接
    uint64_t m_cleanupPeer;
    // 两个同时存活的池配置验证客户端
    uint64_t m_poolPeers[2];
    // 每实例已核对的真实请求序列位图
    uint32_t m_poolSeen[2];
    // 已核对的握手、请求和流数据帧总数。
    unsigned m_frames;
    // 已核对编号并回应的会话连续 PING 数，初值 0
    uint64_t m_sessionPings;
    // 是否收到对服务端独立 PING 编号的唯一有效 PONG，初值 false
    bool m_sessionPong;
    // 业务交付全部完成后，重发首个已确认 PONG，以验证客户端能识别旧编号。
    bool m_staleSent;
    // 前两代交换探测消息，后两代分别在帧回调、就绪回调中停止。
    uint64_t m_probePeers[4];
    // 接收并回显的探测消息总数。
    unsigned m_probes;
    // 独立包装器收到服务端 PING 后，自动返回的 PONG 数。
    unsigned m_probePongs;
    // 本轮收到的首个协议错误。
    int32_t m_error;
};

// 记录 NetSenderClientChannel 对外报告的代次，连续连接共用一个观察者。
class SenderChannelProbe : public NetTransportListener
{
public:
    /** 尚无预期待核验的代次或回调
    */
    SenderChannelProbe();

    /** 每代只接纳一次匹配 peer 的就绪回调
    @param [in] peer 当前运输连接代次
    */
    virtual void onReady(uint64_t peer);

    /** 核对本轮代次、探测编号与回显内容
    @param [in] peer 当前运输连接代次
    @param [in] frame 完整业务帧，仅借用至回调返回
    @return true 表示消费输入；检查失败另存观察状态
    */
    virtual bool onFrame(uint64_t peer, const NetInterfaceFrame& frame);

    /** 核对回显代次正常结束、回调内停止的代次取消，各代只关闭一次
    @param [in] peer 当前运输连接代次
    @param [in] reason 当前连接关闭原因
    @param [in] detail 底层诊断码
    */
    virtual void onClosed(uint64_t peer, int32_t reason, int32_t detail);

    // 当前期望的公开代次及探测编号。
    uint64_t m_expected, m_sequence;
    // 每一代独立的通知计数；不匹配的代次会设置错误。
    unsigned m_ready, m_frames, m_closed;
    // 最后两代在指定回调内停止此前一直复用的通道。
    NetSenderClientChannel* m_stopChannel;
    // true 在帧回调停止，false 在就绪回调停止。
    bool m_stopAtFrame;
    // shutdown 调用期间不允许嵌套交付关闭回调。
    bool m_inCallback;
    // 任一回调的代次、顺序或数据错误会跨阶段保留。
    bool m_failed;
};

// 子进程公开门面回调，独立核对协商参数、RPC 内容和紧凑事件。
class SenderTlsClient : public NetSessionListener
{
public:
    /** 初始没有已就绪会话和业务交付
    */
    SenderTlsClient();

    /** 核对协商得到的会话代次、请求额度与分块大小
    @param [in] generation 当前会话代次
    @param [in] requests 协商后的请求容量
    @param [in] chunk 协商后的分块字节上限
    */
    virtual void onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk);

    /** 两次请求依次核对业务编号、状态和完整的 4096 字节正文
    @param [in] generation 当前会话代次
    @param [in] request 业务请求号
    @param [in] product 业务产品号
    @param [in] type 消息类型或业务类型
    @param [in] status RPC 终态状态
    @param [in] data 正文首地址，仅借用至本次调用返回
    @param [in] size 正文长度，单位字节
    */
    virtual void onSessionResult(uint64_t generation, uint64_t request, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* data, uint32_t size);

    /** 分别检查服务器发出的紧凑事件与流确认
    @param [in] generation 当前会话代次
    @param [in] frame 完整业务帧，仅借用至回调返回
    @return true 表示消费输入；检查失败另存观察状态
    */
    virtual bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame);

    /** 记录所有预期交付之前发生的关闭
    @param [in] generation 当前会话代次
    @param [in] reason 当前连接关闭原因
    @param [in] detail 底层诊断码
    */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);

public:
    // 稳定请求号及所属代次。
    uint64_t m_request, m_ticketRequest, m_generation;
    // 就绪、两次 RPC、紧凑事件和流确认分别计数。
    unsigned m_ready, m_results, m_events, m_dataAcks;
    // 对端确认连续匹配的三个心跳后才开放业务提交。
    bool m_idleVerified;
    // 对端重放旧 PONG 后会话实际交付的唯一终态。
    int32_t m_closeReason;
    // 收到非法内容或提前关闭时报告的具体错误。
    int32_t m_error;
};

// 就绪后主动关闭的桌面客户端，记录两个已接纳请求各自唯一的取消终态。
class SenderSubmissionCloseClient : public SenderTlsClient
{
public:
    /** 核对本代两个原始请求编号及取消结果
    @param [in] generation 当前会话代次
    @param [in] request 业务请求号
    @param [in] product 业务产品号
    @param [in] type 消息类型或业务类型
    @param [in] status RPC 终态状态
    @param [in] bytes 二进制正文，仅借用至本次调用返回
    @param [in] size 正文长度，单位字节
    */
    virtual void onSessionResult(uint64_t generation, uint64_t request, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* bytes, uint32_t size);

    /** 检查首次主动关闭的原因只交付一次
    @param [in] generation 当前会话代次
    @param [in] reason 当前连接关闭原因
    @param [in] detail 底层诊断码
    */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);
};

// 两个同时存活的桌面门面，只接受所属实例的完整成功回显
class SenderPoolClient : public SenderTlsClient
{
public:
    /** 初始化独立请求身份
    */
    SenderPoolClient();

    /** 核对实际 RPC 的身份、唯一性及正文
    @param [in] generation 真实代次
    @param [in] request 原始业务编号
    @param [in] product 产品号
    @param [in] type 业务类型
    @param [in] status RPC 结果
    @param [in] bytes 借用正文
    @param [in] size 正文长度
    */
    virtual void onSessionResult(uint64_t generation, uint64_t request, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* bytes, uint32_t size);

    /** 正常关闭只允许一次
    @param [in] generation 本代编号
    @param [in] reason 关闭原因
    @param [in] detail 底层详情
    */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);

public:
    // 连接前设为 1 或 2，标识本实例的正文
    uint8_t m_identity;
    // 正文提交前登记的全部请求号
    uint64_t m_ids[3];
    // 回调重复检查位图
    uint32_t m_seen;
    // 关闭次数
    uint32_t m_closed;
};

// 用例 7 在已接纳且尚未就绪的服务连接上主动关闭，记录唯一终态。
class SenderConfigClient : public SenderTlsClient
{
public:
    /** 校验同一代次在任何业务回调前正常关闭
    @param [in] generation 已接纳的非零代次
    @param [in] reason 主动正常关闭为 NI_OK
    @param [in] detail 正常关闭为 0
    */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);
};

// 在仓库线程管理器中等待本次子进程，协议 owner 继续在父进程主线程推进。
class SenderTlsChildTask : public CTask
{
public:
    /** 父进程可据初始状态识别尚未完成的子进程任务
    */
    SenderTlsChildTask();

    /** 依次运行门面和通道复用两个限时子进程
    */
    virtual void doTask();
public:
    // -1 未结束，其他值为进程退出码，输出文本在终态发布后读取。
    std::atomic<int> m_status;
    // 两个子进程的诊断，在任务完成后由父进程打印。
    std::string m_output;
};

/** 用例17，在父进程监听两个先后启动的独立 TLS 客户端
@return 0 表示门面交付和通道复用均核对成功
*/
int SenderTlsNegotiation();

/** 测试子进程入口，只允许连接已公布测试租约的本轮父进程
@param [in] pidText 十进制父进程号
@return 0 表示客户端观察到本次请求的结果
*/
int SenderTlsChild(const char* pidText);

/** 同一直接运输对象上建立并关闭两个 TLS 代次
@param [in] pidText 测试父进程号
@return 0 表示新代收发与旧代隔离均符合契约
*/
int SenderChannelChild(const char* pidText);
#include "NetSenderTlsCase.inl"