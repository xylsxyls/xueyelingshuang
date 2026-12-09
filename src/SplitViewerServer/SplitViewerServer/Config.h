#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

struct ProcessWorkConfig;
struct NetBufferPoolConfig;
struct LockFreeHashMapPoolConfig;
struct NetSenderLocalInboxPools;

/** SplitViewer服务的容量、调度及启动参数；运行状态不放入配置。 */
class Config
{
public:
    /** 取得进程内配置，不在构造中创建线程或连接。 */
    static Config& instance();
    /** 解析服务命令行，非法参数不启动服务。
    @param [in] arguments 不含可执行文件的UTF8参数
    @return 是否全部合法
    */
    bool load(const std::vector<std::string>& arguments);
    /** 根据物理总内存选择容量；查询失败时传0，命令行可显式启用。
    @param [in] physicalBytes 操作系统可见的物理总字节数
    @param [in] forceLowMemory 是否指定了 --low-memory
    */
    void selectMemoryProfile(uint64_t physicalBytes, bool forceLowMemory);
    /** 设置小内存模式下的收发队列、批次缓存与系统可用内存保护。
    @param [in,out] ipc 本服务独占的进程间通信配置
    @return 各队列及映射参数是否有效
    */
    bool setIpcBudgets(ProcessWorkConfig& ipc) const;
    /** 设置托管转发队列及账号代理使用的记录池和正文池。
    @param [out] bodies 分级正文池
    @param [out] records 调用记录池
    */
    void setGatewayBudgets(NetBufferPoolConfig& bodies, LockFreeHashMapPoolConfig& records) const;
    /** 设置独立的 IPC 数据、控制及握手池和接收路由池。
    @param [in,out] inbox 注册前的收件箱配置
    */
    void setInboxBudgets(NetSenderLocalInboxPools& inbox) const;
    // 小内存模式仅在启动时选择。
    bool m_lowMemory;
    // IPC 启动时预备的共享接收块数。
    int32_t m_initialBlocks;
    // 每次扩容的共享块数。
    int32_t m_growthBlocks;
    // 扩容块空闲多久后可回收，单位秒。
    int32_t m_idleSeconds;
    // 同时保留的扩容批次上限，-1 表示沿用常规模式的按需增长。
    int32_t m_maxGrowthBatches;
    // 0自动发现；正PID只用于固定网关诊断。
    int32_t m_gatewayPid;
    // 0持续运行，否则到期正常停止，单位毫秒。
    uint32_t m_runForMs;
    // 存在此文件时正常停止，UTF8路径；空表示禁用。
    std::string m_stopFile;
    // 固定业务执行线程数，不为每个请求创建线程。
    uint32_t m_workerCount;
    // 包含执行中及完成未消费项的总接纳上限。
    uint32_t m_maxPending;
    // 包括RPC信封的单帧上限。
    uint32_t m_maxPayload;
    // 普通接纳总字节预算，包含执行中及完成未消费项
    size_t m_maxPendingBytes;
    // 响应/取消独立保留的项数，普通请求不能使用
    uint32_t m_controlReserve;
    // 网络空闲推进间隔，毫秒。
    uint32_t m_pollMs;
    // 主线程停止信号及停止文件检查间隔，避免网络轮询频率驱动磁盘查询
    uint32_t m_stopPollMs;
    // 退出阶段线程登记未回收时的重试间隔
    uint32_t m_retireRetryMs;
    // 服务重新发现的退避间隔，毫秒。
    uint32_t m_retryMs;
    // 网关登记的同时在线通道预算。
    uint32_t m_channels;
    // 只输出用法，不初始化通信。
    bool m_help;
private:
    /** 初始化服务默认值。 */
    Config();
};

#define g_config Config::instance()
