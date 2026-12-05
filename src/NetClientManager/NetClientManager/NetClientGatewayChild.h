#pragma once
#include "NetSender/NetSenderAPI.h"
#include <atomic>
#include <stdint.h>
#include <string>
#include <vector>

// Manager主线程持有的Guard启动许可；不竞争单实例、不启动Guard、不拥有其他进程
class NetClientGatewayChild
{
public:
    /** 初始化未授权状态，不打开协调文件 */
    NetClientGatewayChild();

    /** 从内部参数中取出三项完整身份，其余配置保留原顺序
    @param [in] input 原始UTF8参数
    @param [out] guardPid,guardBirth,launch 成功返回非零完整身份；失败保持
    @param [out] arguments 成功返回其余配置参数；失败保持
    @return 身份全部合法、无重复且未溢出时true
    */
    static bool parse(const std::vector<std::string>& input, uint32_t& guardPid,
        uint64_t& guardBirth, uint64_t& launch, std::vector<std::string>& arguments);

    /** 等待同一Guard对子代的许可；本方法期间不得初始化网络和IPC
    @param [in] guardPid,guardBirth,launch 启动命令捕获的固定身份
    @param [in] waitMs 单次总等待预算，0只检查一次，不用于退出或覆盖排队
    @param [in] stop 生命周期停止位，借用至返回
    @param [in] signal 可空的信号停止位，非空时借用至返回
    @return NI_OK已获许可，NI_CANCELLED已撤销，其他负值为查询失败或等待超时
    */
    int32_t authorize(uint32_t guardPid, uint64_t guardBirth, uint64_t launch,
        uint32_t waitMs, const std::atomic<bool>& stop, const std::atomic<bool>* signal = nullptr);

    /** 检查本代许可及Guard存活；仅生命周期主线程调用
    @return 0可继续，1已撤销或Guard确认退出，负值为未知/读取错误
    */
    int32_t stopping();

    /** 发布本代实际初始化和协议就绪状态；不得把业务TLS就绪提前
    @param [in] started 本机初始化确已完成
    @param [in] ready 任务报告的当前协议就绪，仅在started后有效
    @return NI_OK、NI_CANCELLED或存储错误
    */
    int32_t publish(bool started, bool ready);

    /** 收尾前撤销本代ready；已被关闭事务撤销时视为完成
    @return NI_OK或存储错误，不等待其他进程
    */
    int32_t revoke();

private:
    /** 禁止复制许可拥有者
    @param [in] other 原对象
    */
    NetClientGatewayChild(const NetClientGatewayChild& other);

    /** 禁止赋值许可拥有者
    @param [in] other 原对象
    @return 不提供实现
    */
    NetClientGatewayChild& operator=(const NetClientGatewayChild& other);

private:
    // 本代唯一主线程使用的跨进程协调对象
    NetSenderGatewaySupervisor m_supervisor;
    // 固定Guard PID
    uint32_t m_guardPid;
    // 固定Guard完整出生身份
    uint64_t m_guardBirth;
    // 当前Manager PID
    uint32_t m_pid;
    // 当前Manager完整出生身份
    uint64_t m_birth;
    // 固定子代号，恢复必须重新授权
    uint64_t m_launch;
    // 已获得与本进程完整身份匹配的许可
    bool m_authorized;
    // 本代本地初始化完成已成功发布
    bool m_started;
    // 本代最近成功发布的协议就绪位
    bool m_ready;
};