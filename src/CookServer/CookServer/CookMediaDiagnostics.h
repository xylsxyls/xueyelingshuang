#pragma once
#include <atomic>
#include <stdint.h>
#include <string>

/** HTTP进程的有界流量计数；不探测公网容量，不统计网关或其他进程流量 */
class CookMediaDiagnostics
{
public:
    /** 显式运行阶段取得本进程计数器
    @return 保持到宿主退出的实例
    */
    static CookMediaDiagnostics& instance();

    /** HTTP网络执行者每轮推进一秒采样
    @param [in] now 单调毫秒
    */
    void sample(uint64_t now);

    /** 独立控制Task读取原子快照，不等待HTTP或语音工作
    @return 不含用户资料、能力地址或文件路径的JSON
    */
    std::string snapshot();

    // 仅底层写成功完成后累计，包含HTTP头；不代表公网物理链路字节
    std::atomic<uint64_t> m_bytes;
    // 一秒窗口的平均发送速率，单位Kbps
    std::atomic<uint64_t> m_kbps;
    // 当前已接纳连接
    std::atomic<uint32_t> m_connections;
    // 无进展主动断开的累计次数
    std::atomic<uint64_t> m_idleCloses;
    // 写入失败累计次数
    std::atomic<uint64_t> m_writeFailures;

private:
    /** 原子归零，采样基线由唯一HTTP执行者建立 */
    CookMediaDiagnostics();
    // 只由HTTP网络执行者访问
    uint64_t m_lastSample;
    uint64_t m_lastBytes;
};