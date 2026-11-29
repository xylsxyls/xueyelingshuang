#pragma once
#include "NetInterface/NetInterfaceAPI.h"
#include "NetWorkWorkerConfig.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <vector>

struct NetWorkClientOpaque;

// 预先分配注销记录。任务停止后，登记表错误不能丢失线程号或使正常关闭无限重试。
struct NetWorkThreadRegistration
{
public:
    // 管理器分配的不复用编号，0 表示无需注销。
    uint32_t m_id;
    // 独立持有实际执行线程，排空时不再占用登记表的查询保护记录。
    std::shared_ptr<CTaskThread> m_executor;
    // 仅在原所有者交还本记录后，用于连接待重试的注销请求。
    NetWorkThreadRegistration* m_next;

private:
    // 多个后端可同时归还注销记录，每条记录仅由取走其批次的执行者处理。
    static std::atomic<NetWorkThreadRegistration*> s_pending;

public:
    /** 创建空登记，启动线程后由登记记录持有管理器分配的编号
    */
    NetWorkThreadRegistration();

    /** 登记专用线程并保留其执行接口
    @param [in] config 显式线程配置，空时使用当前管理器默认值
    @return NI_OK 或启动失败码，部分登记由 finish 回收
    */
    int32_t start(const std::shared_ptr<const CTaskThreadConfig>& config);

    /** 在任务已获停止通知后排空线程并注销登记
    @return NI_OK 表示已注销，失败保留进度供持有者重试
    */
    int32_t finish();

    /** 将仍有编号的记录转入待注销链，供下次启动或静止配置重试
    @param [in,out] registration 原持有者的记录，转移成功后置空
    */
    static void defer(std::unique_ptr<NetWorkThreadRegistration>& registration);

    /** 尝试回收当前批次失去外部句柄的登记，仍失败的留给下次调用
    */
    static void collect();
};

/** 生命周期命令，调用者保留到工作线程发布完成；业务发送不创建此对象
*/
struct NetWorkWorkerCall
{
public:
    // 仅调用者构造、工作线程执行的操作，借用至完成
    const std::function<int32_t()>* m_action;
    // 工作线程在最后一次访问时发布完成，调用者随后才能释放
    std::atomic<bool> m_done;
    // 在m_done发布前写入的操作结果
    int32_t m_result;

public:
    /** 初始化一次生命周期交接
    @param [in] action 在调用结束前有效的操作
    */
    explicit NetWorkWorkerCall(const std::function<int32_t()>& action);
};

/** 一个CTask执行多个会话和它们的网络循环；同一会话不跨执行者并发
*/
class NetWorkWorker : public CTask
{
public:
    /** 创建静止工作者，start后移交执行循环
    @param [in] config 本工作者复制的调度、线程和命令池参数
    */
    explicit NetWorkWorker(const NetWorkWorkerConfig& config);

    /** 所有客户端已退出后停止并回收线程
    */
    ~NetWorkWorker();

    /** 启动前设置并行send的线程数，串行post独占另外一条执行者
    @param [in] count 并行执行者槽位数，范围 1 至 UINT32_MAX-1；线程按需创建
    @return NI_OK或参数、资源、生命周期错误
    */
    static int32_t configure(uint32_t count);

    /** 在全部旧执行者退出后同时替换两类工作者的参数。
    @param [in] count 并行执行者槽位数，范围 1 至 UINT32_MAX-1
    @param [in] parallel 并行 send 工作者的配置
    @param [in] serial 独立串行 post 工作者的配置
    @return NI_OK 或参数、生命周期、资源错误
    */
    static int32_t configure(uint32_t count, const NetWorkWorkerConfig& parallel, const NetWorkWorkerConfig& serial);

    /** 生命周期owner为新会话选择执行者；禁止与其他创建/销毁并发
    @param [in] parallel true轮转选择send执行者，false共用post执行者
    @param [out] status 创建结果，失败保留实际错误
    @return 已启动工作者，失败为空
    */
    static std::shared_ptr<NetWorkWorker> acquire(bool parallel, int32_t& status);

    /** 唯一生命周期owner启动CTask
    @param [in] task 当前工作者的强引用，成功投递后由任务持有到执行结束
    @return 初始化或投递结果
    */
    int32_t start(const std::shared_ptr<NetWorkWorker>& task);

    /** 归还一个客户端的工作者租约，最后一个持有者排空并注销线程
    @param [in,out] worker 成功或原本为空时置空，失败时保留以便重试
    @return NI_OK 或底层注销错误
    */
    static int32_t release(std::shared_ptr<NetWorkWorker>& worker);

    /** 在执行者中运行生命周期操作，外部调用等待完成，禁止从业务回调调用
    @param [in] action 只在本执行者调用的操作
    @return 操作结果或队列/资源错误
    */
    int32_t invoke(const std::function<int32_t()>& action);

    /** owner在连接启动前准备一个会话登记位置，避免连接已启动才分配失败
    @return NI_OK或资源错误
    */
    int32_t prepareClient();

    /** owner登记已由 prepareClient 预留位置的连接，继续协议或停止后的清理
    @param [in] client 借用到其m_running最后置false
    @param [in] cleanupOnly true 表示仅收敛失败连接，禁止转交业务回调
    */
    void add(NetWorkClientOpaque* client, bool cleanupOnly);

    /** 从任意提交线程唤醒，必须在销毁前收敛这些调用
    */
    void wake();

    /** 生命周期线程判断是否正在本执行者重入
    @return 当前线程是否本执行者
    */
    bool onOwner() const;

    /** 在一个共享loop中轮流推进会话，空闲阻塞等待真实事件
    */
    virtual void doTask();

    /** 请求合作停止，不访问owner独占的会话容器
    */
    virtual void stopTask();

private:
    /** 在协议线程记下第一个等待错误，并给所属活动会话发出一次关闭请求
    @param [in] error 负数 NI 错误码
    */
    void failWait(int32_t error);

private:
    // 当前工作者独立持有的参数快照
    NetWorkWorkerConfig m_config;
    // 两种执行者的启动快照，空时使用默认配置
    static std::unique_ptr<NetWorkWorkerConfig[]> s_configs;
    // 协议线程发布自身栈上的事件循环，跨线程仅借用它唤醒当前工作者
    std::atomic<NetExecution*> m_execution;
    // 可能正在借用执行循环的跨线程 wake 数；owner 撤销发布并等其归零后才析构宿主
    std::atomic<uint32_t> m_waking;
    // 本地许可允许先通知再等待；无事件宿主和宿主故障采用同一路径
    Semaphore m_fallbackSignal;
    // 合并未消费的本地提示，工作线程重新检查所有业务谓词前清除
    std::atomic<bool> m_fallbackNotified;
    // 唯一工作线程记录首次等待故障，拒绝在已失效的循环上启动新连接
    int32_t m_waitError;
    // 多个生命周期调用者向唯一owner交接命令，业务消息使用各自submission
    LockFreeQueue<NetWorkWorkerCall*> m_commands;
    // 唯一owner使用的无序活动会话；移除以末尾补位，不影响单会话发送顺序
    std::vector<NetWorkClientOpaque*> m_clients;
    // 实际任务线程登记，析构时注销
    std::unique_ptr<NetWorkThreadRegistration> m_thread;
    // 线程身份只用于拒绝回调重入
    std::atomic<uintptr_t> m_owner;
    // 生命周期交接中的调用数，停止后收敛已接纳命令再退出
    std::atomic<uint32_t> m_invoking;
    // 合作停止标志，stopTask仅写此项并唤醒
    std::atomic<bool> m_stopping;
    // 生命周期线程仅登记实际创建的执行者，最后一个客户端释放时移除对应项
    static std::map<uint32_t, std::weak_ptr<NetWorkWorker>> s_workers;
    // 已发布的登记编号，UINT32_MAX 表示尚未登记；串行执行者使用 s_count
    uint32_t m_slot;
    // 并行线程配置，不包含串行post执行者
    static uint32_t s_count;
    // 下一次并行分配的位置，按连接分配而非按消息迁移
    static uint32_t s_next;
};

/** 将任务线程的接纳或启动结果映射为网络接口状态，保留容量、平台及参数错误。
@param [in] status 任务管理器的原始状态
@return 相应 NI 状态
*/
int32_t NetWorkTaskStatus(CTaskThreadStatus status);

/** 将本地唤醒后端状态映射为网络接口状态
@param [in] status 信号量返回的初始化或等待状态
@return 相应 NI 状态
*/
int32_t NetWorkWakeStatus(SemaphoreStatus status);