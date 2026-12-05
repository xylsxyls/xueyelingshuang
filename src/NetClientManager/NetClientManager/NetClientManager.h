#pragma once
#include "NetClientGatewayConfiguration.h"
#include <stdint.h>
#include <string>
#include <vector>
#include <atomic>
#include <memory>
#ifndef _WIN32
#include <signal.h>
#endif

class NetClientGatewayTask;
class NetClientGatewayLifetime;
class NetClientGatewayChild;

// 本进程唯一的启动与退出协调者；主线程拥有启动许可和任务，网络状态仍归任务执行者
class NetClientManager
{
public:
    /** 取得进程单例，main中首次调用；只初始化管理状态，不启动线程或网络
    @return 与进程同寿命的管理对象，不得delete
    */
    static NetClientManager& instance();

    /** 初始化前复制各协议的独立配置，未调用时使用默认值。与生命周期调用串行
    @param [in] config 可重复配置，失败时保留此前的配置
    @return NI_OK 或状态、参数、内存错误
    */
    int32_t configure(const NetClientResourceConfig& config);

    /** 主线程校验命令并准备资源；成功后调用run，结束后调用uninit
    @param [in] arguments UTF8命令行参数，不含可执行文件名；仅在调用期间借用
    @return 0为准备完成或帮助命令成功，1为运行准备失败，2为参数错误；失败自动回收，重复init拒绝
    */
    int init(const std::vector<std::string>& arguments);

    /** 主线程驱动进程生命周期，直到任务完成或请求停止；不与init/uninit并发或重入
    @return 进程退出码；帮助命令为0，未初始化或重复run为1
    */
    int run();

    /** 任何普通线程均可重复调用，仅提交当前代停止意图；不等待、不访问任务或释放资源
    */
    void stop();

    /** 主线程幂等收尾：停止接纳、等待任务、恢复信号处理、释放本进程许可查询对象；未发布STARTED的失败可凭仍有效许可重试，已运行代次须由Guard创建新Manager进程
    @return 已完成回收；run期间调用只请求停止并返回false，其他线程不得调用
    */
    bool uninit();

private:
    /** 初始化空状态，不取得业务资源
    */
    NetClientManager();

    /** 主线程析构兜底，正常main必须已显式uninit
    */
    ~NetClientManager();

    /** 禁止复制进程资源所有权
    @param [in] other 原对象
    */
    NetClientManager(const NetClientManager& other);

    /** 禁止赋值进程资源所有权
    @param [in] other 原对象
    @return 不可调用
    */
    NetClientManager& operator=(const NetClientManager& other);

    /** 主线程准备本次命令；部分资源始终登记在本对象，异常由init统一回收
    @param [in] arguments UTF8命令行参数，不含程序名
    @return 0成功，1准备失败，2非法参数
    */
    int prepare(const std::vector<std::string>& arguments);

    /** 主线程安装停止通知，保存原处理器供uninit恢复
    @return 所需处理器均安装成功
    */
    bool installSignals();

    /** 仅主线程关闭任务接纳、通知当前任务收尾并等待执行线程；排队任务不再开始
    @return 就绪标志已撤销且任务线程已收敛时返回true。失败时保留资源供后续uninit重试。
    */
    bool stopTask();

private:
    /** 负责注册原生宿主接口表和执行循环
    @return NI_OK 或依赖错误码
    */
    static int32_t configureHost();

    /** 配置每个实际拨号宿主后建立连接
    @param [in] host,address,port 底层宿主、数值地址和目标端口
    @param [out] peer 成功返回本连接代次，失败置零
    @return NI_OK 或宿主及配置错误
    */
    static int32_t connectHost(void* host, const char* address, uint32_t port, uint64_t* peer);

private:
    // 静止期设置的独立资源配置，有效至工作线程完全停止。
    std::shared_ptr<const NetClientResourceConfig> m_resources;
    // 原子停止意图，init开始新一代时重置，其余线程只通过stop写入
    std::atomic<bool> m_stop;
    // 传输宿主表按进程登记一次，uninit只释放本代实例，不能重复注册全局宿主
    bool m_hostConfigured;
    // 本次命令已准备完成，帮助命令也属于已初始化
    bool m_initialized;
    // 主线程正在run中，拒绝同线程重入或提前销毁状态
    bool m_running;
    // 本代run已结束；必须uninit回收，已发布STARTED的许可不允许本进程再次运行
    bool m_completed;
    // 等待任务失败，不能将本代运行报告成成功
    bool m_cleanupFailed;
    // 有限运行时长，毫秒；0 表示持续运行。
    uint32_t m_runForMs;
    // 透明网关的时限从公布本机监听起算；远端会话模式从进入监督循环起算。
    bool m_timeFromReady;
    // Guard授予的本代固定许可，仅主线程使用，任务收敛后释放
    std::unique_ptr<NetClientGatewayChild> m_child;
    // 唯一任务执行线程ID，0表示没有待回收的线程
    uint32_t m_thread;
    // 本代任务强引用，线程回收完成后由主线程释放
    std::shared_ptr<NetClientGatewayTask> m_task;
    // 本代显式停止文件路径，主线程检查；不改变业务退出后常驻规则
    std::string m_stopFile;
#ifdef _WIN32
    // Windows 安装前的 SIGINT 处理器，只有对应安装位为 true 时有效。
    void (*m_previousInterrupt)(int);
    // Windows 安装前的 SIGTERM 处理器。
    void (*m_previousTerminate)(int);
#else
    // POSIX 宿主的完整动作，包含处理器调用形式、屏蔽集及重启标志。
    struct sigaction m_previousInterrupt;
    // 本代接管前 SIGTERM 的完整动作。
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
    // 主线程独占的隐藏会话窗口，在任务收敛后销毁，每代重新创建
    std::unique_ptr<NetClientGatewayLifetime> m_lifetime;
};