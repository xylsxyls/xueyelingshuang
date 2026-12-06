#pragma once
#include "AccountNetworkTransport.h"
#include "Account/AccountAPI.h"
// 本测试同时覆盖C和C++消费者；生产调用者按API头的ACCOUNT_USE_C选择其一。
#include "Account/AccountC.h"
#include <atomic>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

// 回调只复制借用数据，Account及结果账目仍归唯一测试执行者
struct AccountNetworkEvent
{
    /** 邮箱出队后擦除包含令牌的原始借用副本
    */
    ~AccountNetworkEvent();
    // Callback event kind.
    uint32_t m_kind;
    // Full connection generation.
    uint64_t m_generation;
    // Original local request id.
    uint64_t m_request;
    // Fixed public product id.
    uint32_t m_product;
    // Original account operation.
    uint32_t m_operation;
    // Transport status.
    uint32_t m_status;
    // Connection close reason.
    int32_t m_reason;
    // Owned encoded request or callback bytes.
    std::vector<uint8_t> m_body;
};

// 每个请求在提交前创建，调用者可持有至读取终态，不保存跨模块对象
struct AccountNetworkRequest
{
    /** 给请求明确的未完成初值
    */
    AccountNetworkRequest();

    /** 擦除本请求暂存的原始账号响应
    */
    ~AccountNetworkRequest();

    // Original full-width request id.
    uint64_t m_id;
    // Full connection generation.
    uint64_t m_generation;
    // Original monotonic request start.
    uint64_t m_started;
    // Observed unique terminal time.
    uint64_t m_finished;
    // Original account operation.
    uint32_t m_operation;
    // Actual RPC transport status.
    uint32_t m_transport;
    // Result returned by Account.
    int32_t m_result;
    // Direct submission status, separate from business result.
    int32_t m_submission;
    // Account accepted the original id.
    bool m_prepared;
    // Exactly one terminal has been observed.
    bool m_done;
    // Owned original response, wiped on release.
    std::vector<uint8_t> m_response;
    // Owned encoded request or callback bytes.
    std::vector<uint8_t> m_body;
};

// 回调目标与Account对象分离；销毁失败时安全保留邮箱，不能使晚到回调访问已析构客户端
struct AccountNetworkMailbox
{
    /** 初始化空邮箱和正常标志
    */
    AccountNetworkMailbox();

    // Protects only the callback mailbox.
    std::mutex m_mutex;
    // Bounded callback event queue.
    std::deque<AccountNetworkEvent> m_events;
    // Callback failure is retained until scenario failure.
    std::atomic<bool> m_overflow;
};

// 真实Account客户端；所有公开方法由场景owner串行调用，网络回调仅投有界邮箱
class AccountNetworkClient
{
public:
    /** 创建静止客户端
    @param [in] functions 已选择的正式提供方，借用至析构
    @param [in] pureC 是否通过Account纯C公开接口调用同核心
    */
    AccountNetworkClient(const AccountNetworkFunctions& functions, bool pureC = false);

    /** 正常关闭兜底，不允许在网络回调中销毁
    */
    ~AccountNetworkClient();

    /** 配置并连接明确的测试网关/产品，等待由pump推进
    @param [in] product 公共产品100至103
    @param [in] port 本轮实际就绪端口
    @param [in] desktopPid 隔离客户端网关PID，直连时0
    @param [in] device 非零设备字节，用于独立安装或受控换机
    @param [in] platform 设备类别1至3；Windows模拟类别不等于目标实机
    @return 接纳成功，真实就绪由ready查询
    */
    bool connect(uint32_t product, uint32_t port, uint32_t desktopPid, uint8_t device, uint32_t platform = 1);

    /** 推进/观察网络并在业务owner应用复制事件
    @return 无协议/设施错误且本对象仍可观察
    */
    bool pump();

    /** 构造并提交真实账号请求，成功入队不代表业务成功
    @param [in] operation 公开账号命令
    @param [in] parameters 同源ProtoMessage字节
    @param [in] timeoutMs 原请求总期限
    @param [in] synchronous 是否要求下一责任层交付
    @return 请求记录，拒绝/失败同样有明确终态
    */
    std::shared_ptr<AccountNetworkRequest> request(uint32_t operation, const std::vector<uint8_t>& parameters,
        uint32_t timeoutMs, bool synchronous = false);

    /** 预留原请求号和总期限并组包，不取得发送顺序
    @param [in] operation 公开账号命令
    @param [in] parameters 同源编码参数
    @param [in] timeoutMs 原总期限
    @return 提交前已登记的请求
    */
    std::shared_ptr<AccountNetworkRequest> prepare(uint32_t operation, const std::vector<uint8_t>& parameters, uint32_t timeoutMs);

    /** 提交已预留正文；每个请求只能调用一次，失败不重放
    @param [in,out] request 本实例已预留请求
    @param [in] synchronous 是否要求下一责任层接纳
    @return 直接NI提交结果
    */
    int32_t submit(const std::shared_ptr<AccountNetworkRequest>& request, bool synchronous = false);

    /** 正常有界关闭并释放本实例，不停止其他对象
    @return 停止及销毁成功
    */
    bool close();

    /** 对真实待请求提出取消
    @param [in] request 本实例原号
    @return 直接NI结果
    */
    int32_t cancel(uint64_t request);

    /** 复制公开脱敏状态，不当作在线授权
    @return 同源ProtoMessage状态
    */
    std::vector<uint8_t> state();

    /** 查询本次连接实际ready状态
    @return 真实ready且未收到关闭
    */
    bool ready() const;

    /** 当前尚未终态的请求数
    @return owner持有的有界等待数量
    */
    size_t pending() const;

    /** 取得首个可观察错误，后续成功不覆盖
    @return 空串表示当前无错误
    */
    const std::string& error() const;

    /** 读取单调时间
    @return 毫秒
    */
    static uint64_t now();

private:
    /** 将选定C提供方的同一实例借给Account，不转移对象或句柄所有权 */
    static int32_t senderBegin(void* context, uint32_t product, uint32_t operation, uint32_t timeout, uint64_t* id);
    static int32_t senderPost(void* context, uint64_t id, const uint8_t* bytes, uint32_t size);
    static int32_t senderCancel(void* context, uint64_t id);
    static int32_t senderPrepared(void* context, uint64_t id, uint32_t operation);

    /** 网络就绪只复制事件
    @param [in] context 借用客户端
    @param [in] generation 连接代次
    @param [in] requests 请求预算
    @param [in] chunk 数据预算
    */
    static void onReady(void* context, uint64_t generation, uint32_t requests, uint32_t chunk);

    /** 网络唯一结果只复制事件
    @param [in] context 借用客户端
    @param [in] generation 代次
    @param [in] request 原请求号
    @param [in] product 原产品
    @param [in] operation 原操作
    @param [in] status RPC状态
    @param [in] bytes 回调内借用正文
    @param [in] size 正文字节
    */
    static void onResult(void* context, uint64_t generation, uint64_t request, uint32_t product,
        uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size);

    /** 有界复制事件帧
    @param [in] context 借用客户端
    @param [in] generation 代次
    @param [in] frame 借用帧
    @return 1已接纳，0完全未接纳
    */
    static int32_t onFrame(void* context, uint64_t generation, const NetInterfaceFrame* frame);

    /** 关闭通知不析构对象
    @param [in] context 借用客户端
    @param [in] generation 原代次
    @param [in] reason 关闭原因
    @param [in] detail 诊断
    */
    static void onClosed(void* context, uint64_t generation, int32_t reason, int32_t detail);

    /** 在回调边界有界复制，异常转为可观察设施故障
    @param [in] kind 就绪1、结果2、事件3、关闭4
    @param [in] generation 代次
    @param [in] request 原号
    @param [in] product 产品
    @param [in] operation 命令
    @param [in] status RPC结果或关闭原因
    @param [in] bytes 借用正文
    @param [in] size 字节数
    @return 完整接纳
    */
    static bool capture(AccountNetworkMailbox* mailbox, uint32_t kind, uint64_t generation, uint64_t request, uint32_t product,
        uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size);

    /** 设置首个owner错误
    @param [in] message 无秘密诊断
    */
    void fail(const char* message);

private:
    // Borrowed provider table with static lifetime.
    const AccountNetworkFunctions* m_functions;
    // Opaque provider-owned network handle.
    AccountNetworkHandle m_network;
    // This instance owns the C++ Account client.
    Account m_cpp;
    // Optional pure-C Account client.
    AccountClientHandle m_c;
    // Selects the public Account API family.
    bool m_pureC;
    // 保留同一Account对象跨真实网络重建，凭据仍只由Account持有。
    bool m_initialized;
    // Fixed public product id.
    uint32_t m_product;
    // Full connection generation.
    uint64_t m_generation;
    // 新建网络句柄的代次基数，保证同一Account看到的代次递增。
    uint64_t m_generationBase;
    // Actual ready event observed.
    bool m_ready;
    // Provider reports all I/O stopped.
    bool m_stopped;
    // Separate callback target retained until I/O stops.
    std::unique_ptr<AccountNetworkMailbox> m_mailbox;
    // Owner-only bounded original-request ledger.
    std::map<uint64_t, std::shared_ptr<AccountNetworkRequest>> m_pending;
    // 当前同步提交的调用上下文，在Account进入post之前完成原号登记。
    std::shared_ptr<AccountNetworkRequest> m_starting;
    // First observable failure.
    std::string m_error;
};