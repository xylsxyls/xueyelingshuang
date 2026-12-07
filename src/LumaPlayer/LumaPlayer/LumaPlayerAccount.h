#pragma once
#include "NetSender/NetSenderAPI.h"
#define ACCOUNT_USE_C
#include "Account/AccountAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>
#include <chrono>
#include <deque>
#include <memory>
#include "LockFreeHashMap/LockFreeHashMapAPI.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include <string>
#include <vector>

struct LumaPlayerAccountState
{
public:
    // 网络是否就绪，不代表身份通过
    bool m_connected;
    // 认证连接代次，禁止旧窗口命令在重连后重放
    uint64_t m_generation;
    // 当前正在建立或自动恢复业务服务连接
    bool m_connecting;
    // 网络任务已结束，本次会话不能再次连接
    bool m_stopped;
    // 最近一次业务连接的传输原因和底层诊断，不含账户凭据
    int32_t m_networkResult;
    // 底层诊断码，与networkResult共同解释连接失败
    int32_t m_networkDetail;
    // 是否有排队或在途账号操作
    bool m_busy;
    // 0非法、1普通、2有效VIP；以Account已认证状态为准
    uint32_t m_category;
    // 当前产品有效VIP等级，过期或非法为0
    uint32_t m_level;
    // 最近Account操作结果
    int32_t m_result;
    // 显示快照修订号
    uint64_t m_revision;
    // 服务端是否开放数学题演示
    bool m_mathEnabled;
    // 当前题目订单状态，未创建为ACCOUNT_ORDER_CANCELLED
    int32_t m_orderState;
    // 由服务端提供的当前产品VIP到期UTC秒数
    uint64_t m_vipUntil;
    // 该订单已履约到期UTC秒数，重复答题不得增加
    uint64_t m_fulfilledUntil;
    // 已验证的账号显示名
    std::string m_login;
    // 服务端题目原文，不包含答案
    std::string m_question;

public:
    /** 初始化无认证身份；显式清零兼容VS2013聚合初始化限制
    */
    LumaPlayerAccountState();
};

struct LumaPlayerAccountCommand
{
    // 接纳用户操作时所见的连接代次
    uint64_t m_generation;
    // 公开Account操作码及用户输入，不跨DLL传递。
    uint32_t m_operation;
    // 账户登录名，命令副本只存活到处理完成
    std::string m_login;
    // 密码副本，处理完成或取消后主动擦除
    std::string m_password;
    // 演示题目答案文本，长度受提交上限约束
    std::string m_answer;
    // 用户提交时刻；内部操作由执行者补齐。
    std::chrono::steady_clock::time_point m_started;
};

/** 不含账号、密码或令牌的单次请求诊断。 */
struct LumaPlayerAccountSample
{
    // 原请求号
    uint64_t m_id;
    // 原连接代次
    uint64_t m_generation;
    // 公开Account操作码
    uint32_t m_operation;
    // RPC终态或负的本地提交错误
    int32_t m_transport;
    // Account业务结果
    int32_t m_result;
    // 从业务发起至实际结算的微秒数
    int64_t m_microseconds;
    // 诊断环形槽的写入序号
    uint64_t m_sequence;
};

/** 网络Task独占的有界通知；正文仅在所属执行者中复制和擦除
*/
struct LumaPlayerAccountNotification
{
    // 0就绪、1结果、2事件、3断开
    uint32_t m_kind;
    // 原网络代次
    uint64_t m_generation;
    // 原请求号，非结果为零
    uint64_t m_id;
    // 原消息类型
    uint32_t m_operation;
    // 传输状态
    int32_t m_status;
    // 脱敏底层诊断
    int32_t m_detail;
    // 最多8192字节的借用正文副本
    std::vector<uint8_t> m_bytes;
};

/** Qt外层拥有的网络执行者；NetSender公开C++门面负责网络，Account C接口负责账户业务
*/
class LumaPlayerAccountTask : public CTask, private NetSessionListener
{
public:
    /** 建立空连接与有界业务状态，实际网络初始化由DoTask执行
    */
    LumaPlayerAccountTask();

    /** 独占网络及账户句柄，推进连接、请求、通知和有序关闭
    */
    virtual void doTask();

    /** 只发布停止意图并唤醒，回调上下文保持至DoTask结束
    */
    virtual void stopTask();

    /** 复制同一时刻的完整显示状态，不等同于新的认证证据
    @return 锁保护下的独立状态副本
    */
    LumaPlayerAccountState snapshot();

    /** 无锁观察快照版本，值变化时再调用snapshot取得完整一致状态
    @return 最近发布版本；不作为账号权限依据
    */
    uint64_t revision() const;
    /** 提交一个有界账户命令，不在GUI执行网络业务
    @param [in] command 复制的操作及参数，不自动重放失败写入
    @return 是否被本地队列接纳，不表示业务成功
    */
    bool submit(const LumaPlayerAccountCommand& command);

    /** 仅离线终态允许重新连接；只投递意图，由原网络任务执行
    @return 已接纳重试为true，正在连接、已连接或停止中为false
    */
    bool retryConnection();
    /** 取走最近至多256条脱敏请求诊断，不改变账户状态
    @return 按结算顺序排列的独立副本
    */
    std::vector<LumaPlayerAccountSample> takeRequestSamples();
private:
    friend class LumaPlayerAccountSession;
    /** 握手完成时只复制通知，poll返回后再处理账号状态
    @param [in] generation 连接代次
    @param [in] maxRequests 协商请求数
    @param [in] maxChunk 协商块大小
    */
    virtual void onSessionReady(uint64_t generation, uint32_t maxRequests, uint32_t maxChunk);

    /** 复制请求结果，正文借用仅在回调期间有效
    @param [in] generation 原连接代次
    @param [in] id 原请求号
    @param [in] product 产品号
    @param [in] operation 操作码
    @param [in] status RPC状态
    @param [in] bytes 正文
    @param [in] size 正文字节数
    */
    virtual void onSessionResult(uint64_t generation, uint64_t id, uint32_t product, uint32_t operation,
        uint32_t status, const uint8_t* bytes, uint32_t size);

    /** 接纳本产品的会话失效通知
    @param [in] generation 原连接代次
    @param [in] frame 仅回调期间借用的帧
    @return true表示已处理或明确忽略
    */
    virtual bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame);

    /** 复制断线终态，不在回调中关闭或重连
    @param [in] generation 原连接代次
    @param [in] reason 传输错误
    @param [in] detail 底层诊断
    */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);

    /** 在网络回调中有界复制，业务处理留到poll返回后
    @param [in] kind 通知种类，定义见LumaPlayerAccountNotification
    @param [in] generation 原网络连接代次
    @param [in] id 原请求号，非请求结果为零
    @param [in] operation 原消息类型，非消息通知为零
    @param [in] status 传输结果或断开原因
    @param [in] detail 脱敏底层诊断码
    @param [in] bytes 仅调用期间有效的正文，可在size为零时为空
    @param [in] size 正文字节数，超过8192触发本代关闭
    */
    void receive(uint32_t kind, uint64_t generation, uint64_t id, uint32_t operation,
        int32_t status, int32_t detail, const uint8_t* bytes, uint32_t size);

    /** 按原顺序结算已复制通知，禁止重入Account提交
    */
    void drainNotifications();

    /** 结算一次诊断，不保存敏感正文
    @param [in] transport RPC终态或本地提交错误
    @param [in] result Account业务结果
    */
    void measure(int32_t transport, int32_t result);

    /** 应用新连接通知，恢复当前身份查询而非重放旧业务
    @param [in] generation 新连接代次
    */
    void ready(uint64_t generation);

    /** 结算匹配请求并更新Account证据，忽略迟到或重复结果
    @param [in] generation 原连接代次
    @param [in] id 原请求号
    @param [in] operation 账户操作码
    @param [in] status RPC终态
    @param [in] bytes 借用正文，size为零可空
    @param [in] size 正文字节数
    */
    void result(uint64_t generation, uint64_t id, uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size);

    /** 撤销连接与显示权益，擦除未执行命令中的敏感数据
    @param [in] reason 传输失败原因或正常关闭
    @param [in] detail 脱敏底层诊断
    */
    void closed(int32_t reason = NI_OK, int32_t detail = 0);

    /** 按Account的权威快照及单调计时更新身份和本产品权益
    */
    void updateIdentity();

    /** 根据最近服务器校时和单调时钟估算当前UTC，不使用本机墙钟
    @return 当前UTC秒数；溢出时按已到期处理
    */
    uint64_t currentServerUtc() const;

    /** 由账户执行者构造请求参数并调用Account现有发送入口
    @param [in] command 本轮操作，借用至返回
    */
    void begin(const LumaPlayerAccountCommand& command);

    /** 发布操作结果与显示版本
    @param [in] result Account业务结果
    */
    void publish(int32_t result);

    /** 清除在途请求身份，不销毁网络或账户句柄
    */
    void wipePending();

private:
    // 发布当前执行者状态并通知界面
    void publishSnapshot();

    // 网络任务发布的完整状态，每次读取均取得独立副本
    LockFreeHashMap<int, std::shared_ptr<const LumaPlayerAccountState>> m_display;
    // 状态发布失败时禁用旧授权
    std::atomic<bool> m_displayValid;
    // 每次最多接纳一条用户命令，后台自动命令由网络任务独占
    std::atomic<bool> m_userPending;
    LockFreeQueue<std::shared_ptr<LumaPlayerAccountCommand>> m_incoming;
    // 只用于GUI减少重复快照复制，账号状态仍通过snapshot整体验证
    std::atomic<uint64_t> m_publishedRevision;
    // 网络任务私有状态
    LumaPlayerAccountState m_state;
    // 网络任务独占的后续命令
    std::deque<LumaPlayerAccountCommand> m_commands;
    // 停止意图，所有执行路径均可读取
    std::atomic<bool> m_stop;
    // 用户重试标志，消费后只重建连接，不重放旧业务请求
    std::atomic<bool> m_retryRequested;
    // 短周期轮询的有计数唤醒，不拥有业务数据
    Semaphore m_wake;
    // 网络执行者独占的实际NetSender对象，停止后销毁
    NetSenderClient* m_network;
    // 网络执行者独占的Account C句柄
    AccountClientHandle m_account;
    // 当前账户请求号，仅网络执行者访问
    uint64_t m_request;
    // 在途请求的原操作码
    uint32_t m_operation;
    // 同一Account生命周期内不重复使用网络连接代次。
    uint64_t m_generation;
    // 在途请求绑定的连接代次
    uint64_t m_requestGeneration;
    // 当前操作的发起时刻及最近有界诊断。
    std::chrono::steady_clock::time_point m_requestStarted;
    // 环形保存最近256个独立诊断样本
    LockFreeHashMap<unsigned, LumaPlayerAccountSample> m_samples;
    // 单调样本序号及诊断消费者游标
    std::atomic<uint64_t> m_sampleEnd;
    std::atomic<uint64_t> m_sampleRead;
    // 最多32条，poll返回后由同一网络Task消费
    std::deque<LumaPlayerAccountNotification> m_notifications;
    // 超预算时关闭本代，不扩大缓存
    bool m_notificationOverflow;
    // 初始化时复制的诊断网关PID，不在运行中切换
    int32_t m_gatewayPid;
    // Account最近是否给出有效身份，用于刷新排期
    bool m_hadIdentity;
    // 当前演示订单编号，仅网络执行者访问
    std::string m_order;
    // 当前演示题目编号，仅网络执行者访问
    std::string m_questionId;
    // 最近服务器可信校时，UTC秒
    uint64_t m_serverUtc;
    // 会话截止时间，UTC秒
    uint64_t m_sessionUntil;
    // 本产品权益截止时间，UTC秒
    uint64_t m_vipUntil;
    // 最近可信校时对应的单调时间锚点
    std::chrono::steady_clock::time_point m_proofAt;
    // 下一次身份自动刷新截止时间
    std::chrono::steady_clock::time_point m_refreshAt;
};

/** main中先于播放器构造、晚于播放器析构；统一停止并等待网络任务。 */
class LumaPlayerAccountSession
{
public:
    /** 创建并提交本实例网络任务，失败时发布离线状态
    */
    LumaPlayerAccountSession();

    /** 请求停止并在事件循环退出后的收尾阶段回收线程
    */
    ~LumaPlayerAccountSession();

    /** 取得本实例网络任务的强引用
    @return 可提交或读取状态的任务，调用方不自行运行或销毁其网络句柄
    */
    std::shared_ptr<LumaPlayerAccountTask> task() const;

private:
    // 本会话拥有的任务线程ID，外部停止后回收
    uint32_t m_thread;
    // 借用网络对象的任务，回收线程后才释放
    std::shared_ptr<LumaPlayerAccountTask> m_task;
};
