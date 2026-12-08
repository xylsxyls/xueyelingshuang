#pragma once
#include "BatchPrinterCoreAccountTypes.h"
#include "BatchPrinterNetworkProvider.h"
#include "BatchPrinterAccountWire.h"
#include "BatchPrinterAccountCommand.h"
#include "BatchPrinterAccountEvent.h"
#include "BatchPrinterAccountEventQueue.h"
#include <memory>
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>
#include <chrono>


/** 独占Account/NetSender句柄；所有实例的主动操作归共享网络执行者，网络回调只投递副本
*/
class BatchPrinterAccountTask : private NetSessionListener
{
public:
    /** 复制配置，不创建窗口或线程
    @param [in] config 启动前已校验的配置，构造期间复制为本任务快照
    @param [in] wake 全部会话共用的执行者唤醒信号，存活至会话回收
    */
    explicit BatchPrinterAccountTask(const BatchPrinterCoreAccountConfig& config, Semaphore& wake);
    /** 回收停止后仍未处理的提交副本。 */
    ~BatchPrinterAccountTask();
    /** 共享执行者推进一轮；准备退避及关闭期间继续服务其他账号
    */
    void advance();
    /** 幂等停止接纳并唤醒，不做业务清理
    */
    void stopTask();
    /** 判断本任务的网络、账号及诊断回调是否均已收敛
    @return 最终清理结束后为true，不代替管理器移除线程登记
    */
    bool done() const;

    /** 等待本实例最后一次回调和资源回收。 */
    void waitForClose();
    /** 返回本实例允许的最长网络轮询间隔。 */
    uint32_t pollMs() const;
    /** 仅共享执行者读取，判断本会话是否尝试通过默认入口登记进程。 */
    bool usedAutomaticGateway() const;
    /** GUI有界提交，返回AccountResult；不等待执行
    @param [in] action BatchPrinterAccountAction中的操作
    @param [in] login 登录或注册使用的UTF8账号，其他操作可空
    @param [in] password 登录或注册使用的密码，只在有界命令中临时保存
    @param [in] answer 答题使用的十进制文本，其他操作可空
    @return AccountResult，成功只表示接纳，业务结果读取快照
    */
    int32_t submit(uint32_t action, const char* login, const char* password, const char* answer);
    /** 复制完整展示版本并以单调时间更新展示期限
    @param [out] snapshot 完整展示快照，不含密码或会话token
    */
    void snapshot(BatchPrinterCoreAccountSnapshot& snapshot);

private:
    /** 只复制就绪通知，账号操作留给本任务消费邮箱
    @param [in] generation 网络代次
    @param [in] maxRequests 协商请求数
    @param [in] maxChunk 协商块大小
    */
    void onSessionReady(uint64_t generation, uint32_t maxRequests, uint32_t maxChunk) override;
    /** 只交接请求终态副本，不在串行协议回调中处理账号业务
    @param [in] generation 网络代次
    @param [in] requestId 原请求编号
    @param [in] product 产品编号
    @param [in] type Account操作号
    @param [in] status 传输终态
    @param [in] data 借用正文
    @param [in] size 正文长度
    */
    void onSessionResult(uint64_t generation, uint64_t requestId, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* data, uint32_t size) override;
    /** 只复制本产品的撤权事件，其他业务帧忽略
    @param [in] generation 网络代次
    @param [in] frame 借用消息
    @return 已处理或已记录邮箱故障返回true
    */
    bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame) override;
    /** 只记录关闭代次和原因，由邮箱消费者撤销本代身份
    @param [in] generation 已关闭代次
    @param [in] reason 关闭原因
    @param [in] detail TLS诊断码
    */
    void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail) override;
    /** 准备账号句柄及传输，按单调时钟退避，不阻塞共享线程。 */
    void pollSession();
    /** 关闭传输并推进异步回收，最后解除回调借用。 */
    void pollClose();
    /** 回调只复制借用数据，失败在poll之外收敛连接
    @param [in] kind 就绪、结果、断线或会话事件标记
    @param [in] generation 产生事件的连接代次
    @param [in] request 业务请求号，无请求的事件填0
    @param [in] operation Account操作号或会话事件号
    @param [in] status RPC终态，非结果事件填0
    @param [in] bytes 仅本次回调有效的正文，空正文可空
    @param [in] size 正文长度，不得超过Account协议上限
    */
    void enqueue(uint32_t kind, uint64_t generation, uint64_t request, uint32_t operation, uint32_t status,
                 const uint8_t* bytes, uint32_t size);
    /** poll之外消费回调副本并核对连接代次
    */
    void consumeEvents();
    /** 处理真实业务响应，Account负责凭据及结果验证
    @param [in] event 从有界邮箱取得的拥有型结果副本
    */
    void result(const BatchPrinterAccountEvent& event);
    /** 清在线证明及未完成状态，不自动重放用户副作用
    */
    void disconnected();
    /** 从Account复制显示身份；不以网络连接替代AUTHENTICATED
    @param [in] freshProof 是否使用本次成功身份响应更新服务端时钟证明
    */
    void updateIdentity(bool freshProof);
    /** 复制Account已过滤的订单/渠道响应供界面展示
    @param [in] operation 本次完成的Account操作号
    */
    void updateResponse(uint32_t operation);
    /** 仅构造业务参数，由Account request预留、组包及post一次，参数用完擦除
    @param [in] command 已从GUI单槽取走或由执行者产生的命令副本
    */
    void begin(const BatchPrinterAccountCommand& command);
    /** 把Account绑定到本任务的实际C++网络客户端，prepared先于任何post登记原号
    @return NetInterfaceResult，不建立额外连接
    */
    int32_t bindSender();
    /** 只为当前原号生成一次诊断终态并清除，回调只接收本次诊断副本
    @param [in] transportStatus RPC终态，本地提交失败也明确区分
    @param [in] result Account业务结果
    */
    void finishRequest(uint32_t transportStatus, int32_t result);
    /** 更新最近结果与忙碌标志
    @param [in] result 最新AccountResult，不能用传输接纳代替业务成功
    @param [in] operation 对应操作号，无操作的连接状态填0
    */
    void publish(int32_t result, uint32_t operation);
    /** 清除本地原号，不重复取消Account已结算的等待或重放请求
    */
    void clearPending();
    /** 从最近发布的一致版本计算展示期限；不能代替服务端授权
    @param [out] snapshot 根据当前单调时刻计算的展示副本
    */
    void copyDisplayState(BatchPrinterCoreAccountSnapshot& snapshot) const;
    // 初始化时复制的启动参数，任务运行中不读取GUI可变配置
    BatchPrinterCoreAccountConfig m_config;
    friend class BatchPrinterAccountRuntime;
    // 执行者独占会话链，外部线程仅通过登记队列移交引用。
    std::shared_ptr<BatchPrinterAccountTask> m_next;
    // 只有账号执行者修改展示状态；读者从已发布的原子字块复制。
    BatchPrinterCoreAccountSnapshot m_state;
    enum { SnapshotWords = (sizeof(BatchPrinterCoreAccountSnapshot) + 3) / 4 };
    std::atomic<uint32_t> m_display[2][SnapshotWords];
    std::atomic<int64_t> m_displayProofMs[2];
    std::atomic<uint64_t> m_displayVersion;
    /** 在非活动缓冲写完整快照，最后切换发布版本。 */
    void publishDisplay();
    // 非空指针拥有接纳的命令；只有执行者或静止后的析构负责释放。
    std::atomic<BatchPrinterAccountCommand*> m_pending;
    // 从提交者预留直到执行者发布处理后的快照，其他生产者不得重复占槽。
    std::atomic<bool> m_admitted;
    bool m_consumedCommand;
    // 跨线程停止标志；设置后停止接纳并协作退出，不强杀线程
    std::atomic<bool> m_exit;
    // 网络/Account回调停止且句柄已释放后置位，防止回收异常时提前释放外部observer上下文。
    std::atomic<bool> m_done;
    // 停止或GUI新命令唤醒网络任务的信号量
    Semaphore& m_wake;
    // 外部门面等待本实例退出，共享执行者不等待其他账号。
    Semaphore m_closed;
    // 准备、连接、排空与重试均由同一执行者推进。
    bool m_automaticGateway;
    // 同一轮重连只记录变化的连接错误，避免网关缺失期间按退避周期重复写日志。
    int32_t m_lastConnectResult;
    bool m_prepared;
    bool m_running;
    bool m_draining;
    bool m_closing;
    bool m_warned;
    std::chrono::steady_clock::time_point m_retryAt;
    std::chrono::steady_clock::time_point m_warningAt;
    // 账号门面或库句柄；所有权及访问线程以本类职责说明为准
    AccountClientHandle m_account;
    // 当前编译提供方分配的句柄，Close/Poll/Destroy收敛后才释放回调目标
    NetSenderClient* m_network;
    // NetWork回调可能在另一CTask，事件通过同步有界队列交唯一账号执行者
    BatchPrinterAccountEventQueue m_events;
    // 回调副本分配或容量失败标志，poll之外关闭本轮连接
    std::atomic<bool> m_callbackFailed;
    // SDK仍保留UID的会话复核提示，和当前认证分开；恢复必须再次在线查询
    bool m_hadIdentity;
    // 本连接是否取得权威渠道快照；失败按只读刷新周期重查，不重放写操作。
    bool m_channelsKnown;
    // 当前NetSender连接代次，用于过滤迟到回调
    uint64_t m_networkGeneration;
    // 单调递增的Account连接代次，不复用重建网关句柄的原始计数
    uint64_t m_accountGeneration;
    // 本轮唯一请求编号，0表示没有在途请求
    uint64_t m_request;
    // Account既有命令编号，0表示当前没有待执行命令
    uint32_t m_operation;
    // 下一次自动执行的Account查询或刷新命令，0表示没有后续
    uint32_t m_followup;
    // Account request调用前的单调起点，prepared登记原号后归该请求独占
    std::chrono::steady_clock::time_point m_requestStartedAt;
    // Account返回的当前订单号，不在客户端生成履约状态
    std::string m_order;
    // Account返回的题目身份，答题时与订单一起发送
    std::string m_questionId;
    // 未知结果期间保留的建单幂等键，避免重试建立重复订单
    std::string m_createKey;
    // 最近服务端时钟证明对应的本机单调时刻，仅执行者访问
    std::chrono::steady_clock::time_point m_proofAt;
    // 下次身份查询的单调时刻，仅账号执行者访问
    std::chrono::steady_clock::time_point m_refreshAt;
};