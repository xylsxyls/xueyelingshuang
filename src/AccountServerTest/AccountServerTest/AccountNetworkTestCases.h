#pragma once
#include "AccountNetworkFixture.h"
#include "AccountTestMessage.h"
#include <string>

// 从真实Account公开接口验证独立服务；不调用accountServiceExecute代替网络
class AccountNetworkTestCases
{
public:
    /** 验证NetWork并行send分派和Account串行状态回调
    @param [in] path 隔离INI
    @param [out] error 诊断
    @return 完整账号功能通过
    */
    static bool parallel(const std::string& path, std::string& error);

    /** 126：真实单客户端登录、状态与刷新分项耗时，不降低认证成本
    @param [in] path 随机隔离库INI
    @param [out] error 失败原因
    @return 每次真实请求成功且身份保持一致，保存分项耗时
    */
    static bool latency(const std::string& path, std::string& error);

    /** 101：NetWork和Account C++完整功能收发及独立落库检查
    @param [in] path 随机隔离库INI
    @param [out] error 失败原因
    @return 实际链路全部后置条件成立
    */
    static bool native(const std::string& path, std::string& error);

    /** 102：纯C Account与真实桌面IPC
    @param [in] path 隔离INI
    @param [out] error 失败原因
    @return 真实功能及独立关闭正确
    */
    static bool desktop(const std::string& path, std::string& error);

    /** 103：四真实产品共用UID及会话隔离
    @param [in] path 隔离INI
    @param [out] error 失败原因
    @return 四业务存在真实重叠且无串扰
    */
    static bool products(const std::string& path, std::string& error);

    /** 104：非法输入、错误密码、取消及在线身份边界
    @param [in] path 隔离INI
    @param [out] error 失败原因
    @return 拒绝和唯一终态正确
    */
    static bool negative(const std::string& path, std::string& error);

    /** 105：真实账号串行post及反向预留/提交顺序
    @param [in] path 隔离INI
    @param [out] error 失败原因
    @return 真实响应按原号结算且无重放
    */
    static bool delivery(const std::string& path, std::string& error);

    /** 112：账号独立进程重启与合法凭据重新核验
    @param [in] path 隔离INI
    @param [out] error 失败原因
    @return 持久身份保持且错误不冒充成功
    */
    static bool recovery(const std::string& path, std::string& error);

    /** 113：子进程捕获、资源采样和失败账目设施自查
    @param [in] path 本例输出基准
    @param [out] error 失败原因
    @return 正反预期和失败处理均有效
    */
    static bool facilities(const std::string& path, std::string& error);

    /** 114：单执行者原生Peer调用同一Account核心
    @param [in] path 隔离INI
    @param [out] error 失败原因
    @return 单执行者真实功能正确
    */
    static bool peer(const std::string& path, std::string& error);

    /** 编码测试密码输入，凭据不写日志
    @param [in] login 随机测试账号名
    @param [in] password 本例密码
    @return 正式NI编码字节
    */
    static std::vector<uint8_t> credentials(const std::string& login, const std::string& password = "fixture-password-2026");

    /** 等待真实响应并核对传输、SDK及正文结果
    @param [in,out] fixture 本例真实环境
    @param [in,out] client 本例Account客户端
    @param [in] operation 命令
    @param [in] parameters 正式参数
    @param [in] expected 精确AccountResult
    @param [out] response 可空，本次原始响应的调用者副本
    @param [out] error 诊断
    @param [in] synchronous 是否验证同步交付
    @return 实际终态与独立预期一致
    */
    static bool exchange(AccountNetworkFixture& fixture, AccountNetworkClient& client, uint32_t operation,
        const std::vector<uint8_t>& parameters, int32_t expected, std::vector<uint8_t>* response,
        std::string& error, bool synchronous = false);

    /** 从公开脱敏状态读取UID并核对在线身份
    @param [in,out] client 本实例
    @param [out] uid 在线UID
    @return 当前认证且字段类型正确
    */
    static bool identity(AccountNetworkClient& client, std::string& uid);

    /** 独立计算公开数学题，不调用服务端答案函数
    @param [in] question 用户可见题目
    @param [out] answer 有界答案
    @return 支持且完整解析
    */
    static bool solve(const std::string& question, int32_t& answer);

    /** 对隔离库执行固定只读计数，独立核对写入副作用
    @param [in] path 隔离INI
    @param [in] sql 固定只读SELECT
    @param [in] expected 场景独立预期
    @return 实际单行计数一致
    */
    static bool scalar(const std::string& path, const char* sql, int64_t expected);

private:
    /** 三种提供方复用同一套业务断言
    @param [in] path 隔离INI
    @param [in] functions 正式门面表
    @param [in] pureC 是否纯C Account
    @param [out] error 诊断
    @return 所有功能及落库正确
    */
    static bool functional(const std::string& path, const AccountNetworkFunctions& functions, bool pureC, std::string& error);
};