#pragma once
#include "AccountServiceAPI.h"
#include "NetSender/NetSenderAPI.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>
#include <deque>
#include <map>
#include <set>

// 启动时一次校验复制，秘密不放入命令行或日志。
struct AccountServerConfiguration
{
    std::string m_databasePath;
    std::string m_authority;
    std::string m_hostname;
    std::string m_gatewayProcess;
    uint32_t m_gatewayPid;
    uint32_t m_runForMs;
    uint32_t m_protocol;
    bool m_mathEnabled;
    // 固定执行者数量，1至8；默认4，所有队列仍有总预算
    uint32_t m_workers;
    // 最多64个关闭演示渠道的产品
    std::vector<uint32_t> m_mathDisabledProducts;
    // 服务端组合根注入真实渠道；回调在数据库工作线程调用，上下文覆盖服务生命周期。
    AccountProviderOptions m_providers;
    uint8_t m_secret[32];

  public:
    /** 设置确定默认值，不获取运行资源
    */
    AccountServerConfiguration();

    /** 擦除配置秘密
    */
    ~AccountServerConfiguration();
};

// 请求拥有全部借用字节，取消/截止由数据库提交前短回调再次检查。
struct AccountServerRequest
{
    NetInterfaceFrame m_frame;
    AccountOrigin m_origin;
    uint64_t m_deadline;
    uint64_t m_serviceEpoch;
    // 发布给独占worker之前写入，完成后由网络owner核对。
    uint32_t m_workerIndex;
    AccountServiceEffect m_effect;
    bool m_effectDone;
    // 单产品旧代次的文件撤销只单独排队一次，观察者通知允许有界分批
    bool m_effectRevokeQueued;
    // 有限入口任务的协议验证结果
    int32_t m_validation;
    std::atomic<bool> m_cancelled;
    const std::atomic<bool>* m_stop;
    std::vector<uint8_t> m_input;
    std::vector<uint8_t> m_response;

  public:
    /** 初始化无借用指针、无来源及空状态
    */
    AccountServerRequest();

    /** 擦除包含密码/令牌的内部缓冲
    */
    ~AccountServerRequest();

    /** C ABI短取消回调；非零阻止尚未提交的事务
    @param [in] context 当前请求，借用至execute返回
    @return 是否取消、服务停止或截止已到
    */
    static int32_t cancelled(void* context);
};

// 每个邮箱仅有一个数据库消费者；网络owner投递，每项对应一个计数许可。
struct AccountWorkerMailbox
{
    LockFreeQueue<std::shared_ptr<AccountServerRequest>> m_requests;
    // 只供本worker消费的根发布通知，不与工作许可混用。
    Semaphore m_started;
    // 每个已发布工作对应一个许可。
    Semaphore m_ready;

  public:
    /** 延迟创建节点池，启动线程前统一配置
    */
    AccountWorkerMailbox();
};

// 网络owner独占调度表；跨线程只传递拥有正文的请求，启动状态用原子计数和独立计数通知发布。
struct AccountServerState
{
    std::atomic<bool> m_stop;
    std::atomic<bool> m_databaseReady;
    std::atomic<bool> m_databaseDone;
    std::atomic<bool> m_networkDone;
    std::atomic<int32_t> m_error;
    std::atomic<uint64_t> m_endpoint;
    // 启动前创建、全部任务及IPC回调退出后释放；跨线程只调用wake。
    std::unique_ptr<NetExecution> m_execution;
    // 网络生产者停止后才回收此有限任务执行者
    uint32_t m_ingressThread;
    // 启动前固定的工作执行者总数
    uint32_t m_workers;
    // 已打开独立数据库连接的数量，最后一个worker发布ready。
    std::atomic<uint32_t> m_workersReady;
    // 已释放执行资源的数量，最后一个worker发布done。
    std::atomic<uint32_t> m_workersDone;
    // worker0写入后逐一发布m_started；其余worker取得许可后只读，宿主join全部线程后释放
    std::shared_ptr<AccountServiceOpaque> m_serviceRoot;
    // 只允许同一根来源的一项请求执行
    std::set<uint64_t> m_activeEndpoints;
    // 入口任务到唯一网络执行者的有界邮箱
    LockFreeQueue<std::shared_ptr<AccountServerRequest>> m_frames;
    // 多个worker生产，唯一网络owner消费；不能让多个worker从同一MPSC队列取任务。
    LockFreeQueue<std::shared_ptr<AccountServerRequest>> m_results;
    std::unique_ptr<AccountWorkerMailbox> m_mailboxes[8];
    // 以下调度容器只由网络owner访问；包括旧网络代次仍在执行的工作。
    std::shared_ptr<AccountServerRequest> m_running[8];
    std::deque<std::shared_ptr<AccountServerRequest>> m_requests;
    std::deque<std::shared_ptr<AccountServerRequest>> m_completed;

  public:
    /** 初始化全部原子字段
    */
    AccountServerState();

    /** 线程启动前配置全部有界邮箱，失败不启动生产者
    @param [in] workers 1至8
    @return 是否全部初始化成功；失败后由静止对象析构回收
    */
    bool initialize(uint32_t workers);

    /** 网络owner收取完成并分派空闲worker，同根FIFO，最后一个保留给短查询 */
    void dispatch();

    /** 网络owner计算总占用，取消在途仍占位直至worker交回
    @return 排队、执行、完成但未交付之和
    */
    size_t pendingCount() const;

    /** 顺序故障保存首个结果，并通知所有执行者停止
    @param [in] phase 失败操作的静态名称，可空
    @param [in] detail 底层操作状态，无则为零
    @param [in] nativeError 底层报告的系统错误码，无则为零
    @param [in] result 非零错误
    */
    void fail(int32_t result, const char* phase = nullptr, int32_t detail = 0, int32_t nativeError = 0);

    /** 主线程或管理器只置停止并唤醒，不跨线程销毁网络对象
    */
    void stop();

    /** 工作或停止状态发布后唤醒网络owner，不改变队列所有权
    */
    void wakeNetwork();
};