#pragma once
#include <stdint.h>
#include <string>
struct NetBufferPoolConfig;

/** 服务宿主启动配置，构造仅初始化值，不创建线程/网关/信号处理器
*/
struct BatchPrinterServerConfig
{
    /** 设置有限容量和时序默认值，不在构造时创建线程
    */
    BatchPrinterServerConfig();
    /** 配置本服务的正文池。常规帧按槽数限流，大帧仅保留少量按需分配的位置。 */
    static void limitBodyPools(NetBufferPoolConfig& pools, uint32_t slots);
    // 任务按请求数限流，执行者索引只需少量桶。
    static const uint32_t taskBuckets = 64;
    static const int32_t initialIpcBlocks = 16;
    static const int32_t growIpcBlocks = 16;
    static const int32_t maxIpcGrowths = 3;
    // 有限业务worker数量，1..16；一个慢Task不占住其他worker
    uint32_t m_workerCount;
    // 所有排队、执行、结果及发送背压合计的任务上限，1..4096
    uint32_t m_maxPending;
    // 在途正文总字节上限，不含有界元信息，默认256 KiB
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
