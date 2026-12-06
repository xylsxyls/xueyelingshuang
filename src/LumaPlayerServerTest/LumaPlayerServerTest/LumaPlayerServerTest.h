#pragma once
#include "../../LumaPlayerServer/LumaPlayerServer/LumaPlayerServer.h"
#include <map>
#include <utility>

/** 真实桌面网关RPC探针，单线程驱动并独占本测试进程的NetSender生命周期
*/
class LumaGatewayRpcProbe : private NetSessionListener
{
public:
    /** 初始化未连接的测试状态
    */
    LumaGatewayRpcProbe();

    /** 经指定客户端网关验证产品隔离、两个业务失败和一个取消，业务阶段最多等待十秒
    @param [in] gatewayPid 本批持有的NetClientManager正数PID
    @return 全部终态匹配且连接保持可用时为true
    */
    bool run(int32_t gatewayPid);

private:
    /** 记录真实就绪代次和协商结果
    @param [in] generation 本轮非零代次
    @param [in] requests 在途请求上限
    @param [in] chunk 协商块字节数
    */
    virtual void onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk);

    /** 依据预设结果核对每个请求唯一终态
    @param [in] generation 请求所属代次
    @param [in] id 原请求号
    @param [in] product 产品号，必须为101
    @param [in] type 原命令号
    @param [in] status 传输结果，失败和取消分别核对
    @param [in] data 借用回复体，本用例不读取
    @param [in] size 回复字节数，预期为零
    */
    virtual void onSessionResult(uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* data, uint32_t size);

    /** 拒绝本用例未发起的事件或文件帧
    @param [in] generation 当前连接代次
    @param [in] frame 借用帧，不保留其字节
    @return true消费，并将用例记录为失败
    */
    virtual bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame);

    /** 正常清理外的断线均记录失败
    @param [in] generation 结束的代次
    @param [in] reason 关闭原因
    @param [in] detail 诊断码
    */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);

private:
    // TLS和应用握手已就绪
    bool m_ready;
    // 出现不匹配结果或非预期断线
    bool m_failed;
    // 正在执行本测试主动清理
    bool m_stopping;
    // 当前非零连接代次
    uint64_t m_generation;
    // 已收到的唯一终态数量
    uint32_t m_results;
    // 请求号对应的命令及独立给定预期状态
    std::map<uint64_t, std::pair<uint32_t, uint32_t>> m_expected;
};
