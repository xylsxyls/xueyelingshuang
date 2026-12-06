#pragma once
#include "AccountNetworkTestCases.h"
#include "AccountNetworkMetrics.h"

// 单客户端的有界负载状态，Account始终由场景owner调用
struct AccountLoadClient
{
    /** 初始化独立账号和空请求
    @param [in] product 公共产品号
    */
    explicit AccountLoadClient(uint32_t product);
    // 实际正式客户端
    std::unique_ptr<AccountNetworkClient> m_client;
    // 该实例固定业务
    uint32_t m_product;
    // 混合工作流步骤
    uint32_t m_step;
    // 实际订单序号
    uint64_t m_order;
    // 重复履约时必须保持的真实权益到期值
    uint64_t m_until;
    // 当前订单答案的正式编码
    std::vector<uint8_t> m_answer;
    // 最多一个混合请求，避免账户状态修改与旧查询混淆
    std::shared_ptr<AccountNetworkRequest> m_request;
};

// 负载与业务断言直接存在于AccountServerTest，不借外部压测程序
class AccountNetworkStressCases
{
public:
    /** 106：固定窗口查询阶梯
    @param [in] path 隔离INI
    @param [out] error 实际失败
    @return 正常负载账目与目标通过
    */
    static bool queries(const std::string& path, std::string& error);
    /** 107：四业务实际混合读写
    @param [in] path 隔离INI
    @param [out] error 实际失败
    @return 各产品持续进展及写入正确
    */
    static bool mixed(const std::string& path, std::string& error);
    /** 108：保留生产认证限流的并发负向负载
    @param [in] path 隔离INI
    @param [out] error 实际失败
    @return 明确有限准入、明确忙及健康查询恢复
    */
    static bool authentication(const std::string& path, std::string& error);
    /** 109：预留预算边界与取消撤压恢复
    @param [in] path 隔离INI
    @param [out] error 实际失败
    @return 拒绝和接纳账目完整
    */
    static bool overload(const std::string& path, std::string& error);
    /** 110：固定时长有效混合负载及资源曲线
    @param [in] path 隔离INI
    @param [out] error 实际失败
    @return 真实窗口及资源预算通过
    */
    static bool soak(const std::string& path, std::string& error);
    /** 111：反复连接销毁且旁路持续查询
    @param [in] path 隔离INI
    @param [out] error 实际失败
    @return 每轮真实业务、独立关闭及最终收敛
    */
    static bool lifecycle(const std::string& path, std::string& error);

    /** 117：独立客户端持续刷新及原始业务终态、尾延迟和资源
    @param [in] path 隔离INI
    @param [out] error 实际失败
    @return 全部刷新成功、完整结算且资源满足既有预算
    */
    static bool refreshes(const std::string& path, std::string& error);

private:
    /** 为一个隔离负载环境预置各自独立账号
    @param [in,out] fixture 真实进程环境
    @param [in] count 有界客户端数
    @param [in] fourProducts 是否四业务
    @param [out] clients 调用者拥有的状态
    @param [out] error 诊断
    @return 每个实例真实登录
    */
    static bool prepare(AccountNetworkFixture& fixture, uint32_t count, bool fourProducts,
        std::vector<std::unique_ptr<AccountLoadClient>>& clients, std::string& error);
    /** 单次固定负载窗口及停止发起后的完整结算
    @param [in,out] fixture 真实进程环境
    @param [in,out] clients 状态
    @param [in] count 本阶段实际客户端数
    @param [in] duration 稳定窗口毫秒
    @param [in] mixed 是否混合真实写入
    @param [in] name 独立报告名
    @param [out] error 诊断
    @param [in] command 非混合窗口的公开命令，默认查询
    @return 正确性、账目和性能目标通过
    */
    static bool window(AccountNetworkFixture& fixture, std::vector<std::unique_ptr<AccountLoadClient>>& clients,
        uint32_t count, uint32_t duration, bool mixed, const std::string& name, std::string& error,
        uint32_t command = ACCOUNT_QUERY_STATE);
};