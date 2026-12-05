#pragma once
#include "NetSender/NetSenderAPI.h"
#include <stdint.h>
#include <string>
#include <vector>
#include <atomic>
#include <memory>
#ifndef _WIN32
#include <signal.h>
#endif

class NetGatewayTask;
struct NetServerResourceConfig;

// 本进程唯一的启动与退出协调者；主线程拥有租约和任务，网络状态仍归任务执行者
class NetServerManager
{
public:
    /** 取得进程单例，main中首次调用；只初始化管理状态，不启动线程或网络
    @return 与进程同寿命的管理对象，不得delete
    */
    static NetServerManager& instance();

    /** 主线程在init前或uninit后复制资源配置，后续每一代使用最近一次成功的配置
    @param [in] config 定义在NetGatewayNodeConfig.h；回调宜按值捕获。文件后端及 ProcessWork 复制的回调，其借用状态须保留到相应依赖成功重配或析构；网关回调跨代沿用
    @return NI_OK或错误；配置失败保留最近一次成功的值
    */
    int32_t configure(const NetServerResourceConfig& config);

    /** 主线程校验命令并准备资源；成功后调用run，结束后调用uninit
    @param [in] arguments UTF8命令行参数，不含可执行文件名；仅在调用期间借用
    @return 0为准备完成或帮助/复用命令成功，1为运行准备失败，2为参数错误；失败自动回收，重复init拒绝
    */
    int init(const std::vector<std::string>& arguments);

    /** 主线程驱动进程生命周期，直到任务完成或请求停止；不与init/uninit并发或重入
    @return 进程退出码；帮助/复用命令为0，未初始化或重复run为1
    */
    int run();

    /** 任何普通线程均可重复调用，仅提交当前代停止意图；不等待、不访问任务或释放资源
    */
    void stop();

    /** 主线程幂等收尾：停止接纳、等待任务、恢复信号处理、释放进程租约；之后允许再次init
    @return 已完成回收；run期间调用只请求停止并返回false，其他线程不得调用
    */
    bool uninit();

private:
    /** 初始化空状态，不取得业务资源
    */
    NetServerManager();

    /** 主线程析构兜底，正常main必须已显式uninit
    */
    ~NetServerManager();

    /** 禁止复制进程资源所有权
    @param [in] other 原对象
    */
    NetServerManager(const NetServerManager& other);

    /** 禁止赋值进程资源所有权
    @param [in] other 原对象
    @return 不可调用
    */
    NetServerManager& operator=(const NetServerManager& other);

    /** 主线程准备本次命令；部分资源始终登记在本对象，异常由init统一回收
    @param [in] arguments UTF8命令行参数，不含程序名
    @return 0成功，1准备失败，2非法参数
    */
    int prepare(const std::vector<std::string>& arguments);

    /** 主线程安装停止通知，保存原处理器供uninit恢复
    @return 所需处理器均安装成功
    */
    bool installSignals();

    /** 生命周期线程撤销就绪、通知任务停止并等待执行线程结束，可重复调用
    @return 任务线程已收敛；失败保留资源供后续uninit重试
    */
    bool stopTask();

private:
    /** 启动新建的Libuv监听宿主，按本代静止期配置设置实际存储
    @param [in] instance 新建的 Libuv 宿主，借用至本次启动返回
    @param [in] address 非空 UTF8 监听地址，仅在调用期间借用
    @param [in] port 0至65535，0由宿主分配实际端口
    @param [in] maxPeers 非零启动预热参数；实际容量上限由本代宿主池配置决定
    @return 0成功，否则失败并由宿主收尾
    */
    static int32_t listenHost(void* instance, const char* address, uint32_t port, uint32_t maxPeers);

    /** 在新的主动宿主实际连接前应用单独配置
    @param [in] instance 新建的主动 Libuv 宿主，本次调用不转移所有权
    @param [in] address 非空 UTF8 目标地址，仅在调用期间借用
    @param [in] port 1至65535的远端端口
    @param [out] peer 成功时的连接号
    @return 0成功，否则失败并由宿主收尾
    */
    static int32_t connectHost(void* instance, const char* address, uint32_t port, uint64_t* peer);

    /** 登记本进程唯一的宿主表
    @return NI_OK或宿主错误
    */
    int32_t configureHost();

private:
    // 管理器持有跨代配置；静止时由成功的 configure 替换，每代任务使用自己的副本。
    std::shared_ptr<const NetServerResourceConfig> m_resources;
    // 原子停止意图，init开始新一代时重置，其余线程只通过stop写入
    std::atomic<bool> m_stop;
    // 传输宿主表按进程登记一次，uninit只释放本代实例，不能重复注册全局宿主
    bool m_hostConfigured;
    // 本次命令已准备完成，帮助及复用命令也属于已初始化
    bool m_initialized;
    // 主线程正在run中，拒绝同线程重入或提前销毁状态
    bool m_running;
    // 本代run已结束，必须uninit后才能重新准备命令
    bool m_completed;
    // 就绪发布、停止标记查询或等待任务失败，记录本代生命周期故障
    bool m_lifecycleFailed;
    // 生命周期线程已发布本代租约的就绪位，须在回收执行线程前撤销。
    bool m_leaseReady;
    // 本进程租约，任务及回调全部收敛后才能释放
    NetSenderServerLease m_lease;
    // 本代发布就绪后的运行时长，毫秒；0 表示持续运行直到收到停止请求。
    uint32_t m_runForMs;
    // 本代监督循环检查停止请求的最大间隔，毫秒。
    uint32_t m_lifecyclePollMs;
    // 唯一任务执行线程ID，0表示没有待回收的线程
    uint32_t m_thread;
    // 本代任务强引用，线程回收完成后由主线程释放
    std::shared_ptr<NetGatewayTask> m_task;
    // 本代显式停止文件路径，主线程检查；不改变业务退出后常驻规则
    std::string m_stopFile;
#ifdef _WIN32
    // Windows 安装前的 SIGINT 处理器，只有对应安装位为 true 时有效。
    void (*m_previousInterrupt)(int);
    // Windows 安装前的 SIGTERM 处理器。
    void (*m_previousTerminate)(int);
#else
    // 接管前的 POSIX SIGINT 完整动作，供收尾时恢复处理器、屏蔽集和标志。
    struct sigaction m_previousInterrupt;
    // 接管前的 POSIX SIGTERM 完整动作，与 SIGINT 的动作分别恢复。
    struct sigaction m_previousTerminate;
#endif
    // SIGINT处理器已被本代接管，uninit时恢复
    bool m_interruptInstalled;
    // SIGTERM处理器已被本代接管，uninit时恢复
    bool m_terminateInstalled;
    // 本代已登记 Windows 控制台回调或替换 POSIX 默认的管道信号动作。
    bool m_platformSignalInstalled;
#ifndef _WIN32
    // 安装前的 SIGPIPE 完整动作；仅在本代替换了默认处理时有效。
    struct sigaction m_previousPipe;
#endif
};