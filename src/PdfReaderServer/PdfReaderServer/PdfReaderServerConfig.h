#pragma once
#include <stdint.h>
#include <string>

struct ProcessWorkConfig;
class NetEndpointRouter;
class NetSenderServiceGateway;

/** 服务宿主启动配置，构造仅初始化值，不创建线程/网关/信号处理器
*/
struct PdfReaderServerConfig
{
    /** 设置有限容量和时序默认值，不在构造时创建线程
    */
    PdfReaderServerConfig();
    /** 设置本服务接收、Post和发送映射的预算，在登记ProcessWork回调前调用。 */
    bool configureIpc(ProcessWorkConfig& ipc) const;
    /** 登记服务前调整入站连接实际池的预热量，context借用本代服务配置。 */
    static int32_t configureGateway(void* context, NetEndpointRouter& router, NetSenderServiceGateway& gateway);
    // 本机IPC初始块数，也作为一次扩容的块数；块大小由NetSender协议决定。
    int32_t m_ipcBlocks;
    // 按整机内存选择共享内存队列、在途任务数和每通道 RPC 的限额。
    bool m_lowMemory;
    // 最多同时保留的扩容批数，达到上限后使用传输层背压。
    int32_t m_ipcGrowthRounds;
    // 扩容块连续空闲多少秒后可回收。
    int32_t m_ipcIdleSeconds;
    // 本地收发队列和接收批次池分别可使用的 MiB 数。
    uint32_t m_ipcQueueMiB;
    // 创建接收区和主动映射前为整机保留的最低可用 MiB 数，与 SDK 比例保护取较大者。
    uint32_t m_systemReserveMiB;
    // 空闲入站服务预热的客户端槽数，繁忙时仍可增长到m_channels。
    uint32_t m_warmClients;
    // 有限业务worker数量，1..16；一个慢Task不占住其他worker
    uint32_t m_workerCount;
    // 所有排队、执行、结果及发送背压合计的任务上限，1..4096
    uint32_t m_maxPending;
    // 在途正文总字节上限，不含有界元信息，默认512 KiB
    uint32_t m_maxPendingBytes;
    // 单帧可复制正文上限，默认8192字节Account正文加16字节RPC头
    uint32_t m_maxFrameBytes;
    // 网络执行者空闲等待毫秒数，1..100，等待不在串行回调内发生
    uint32_t m_pollMs;
    // 本机服务网关未就绪时重新发现的间隔，1..60000毫秒
    uint32_t m_gatewayRetryMs;
    // 每服务通道的并发RPC接纳上限，1..128
    uint32_t m_requestLimit;
    // 服务公布的最大在线通道数，1..512，与并发RPC限制分开
    uint32_t m_channels;
    // 取消墓碑预算，1..4096且不小于maxPending；仅保存尚有根请求预算的取消
    uint32_t m_maxCancelled;
    // 取消墓碑保留毫秒数，至少覆盖协议60秒最大请求期限
    uint32_t m_cancelRetentionMs;
    // 0发现本机就绪网关，正数只连接指定的诊断或隔离网关PID
    int32_t m_gatewayPid;
    // 0持续运行；正数在经过相应单调毫秒后请求有序停止
    uint32_t m_runForMs;
    // 可选UTF8停止标记路径，仅外层main轮询，不进入网络回调
    std::string m_stopFile;
};