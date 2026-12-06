#pragma once
#include "AccountNetworkTestCases.h"

// 通过真实客户端核对禁用、跨进程提交可见性及会话竞争
class AccountNetworkSessionCases
{
public:
    /** 115：隔离库禁用后由真实账号接口拒绝，正式退出的旧凭据不复活
    @param [in] path 随机测试库INI
    @param [out] error 无秘密错误
    @return 禁用、隔离及恢复后的独立断言成立
    */
    static bool disabled(const std::string& path, std::string& error);

    /** 116：两个独立账号进程共享权威，提交后的核验及重启不恢复旧会话
    @param [in] path 同一随机测试库INI
    @param [out] error 无秘密错误
    @return 两条真实路径及跨进程后置条件成立
    */
    static bool instances(const std::string& path, std::string& error);

    /** 118：多个真实来源交错刷新、退出和换机登录，结算后状态不串扰
    @param [in] path 随机测试库INI
    @param [out] error 无秘密错误
    @return 原始响应、最终权威和对照会话均满足预期
    */
    static bool competition(const std::string& path, std::string& error);

    /** 120：本机整组节点退出后显式切换回环路径，保持合法身份且不重放注册
    @param [in] path 同一随机测试库
    @param [out] error 无秘密错误
    @return 旧组退出、新路径核验及返回实例不复活旧会话
    */
    static bool localFailover(const std::string& path, std::string& error);

private:
    /** 给真实状态核验失败增加场景位置，不改变原断言
    @param [in,out] fixture 真实环境
    @param [in,out] client 实际客户端
    @param [in] expected 精确结果
    @param [in] label 不含秘密的场景位置
    @param [out] error 诊断
    @return 原始在线核验通过
    */
    static bool state(AccountNetworkFixture& fixture, AccountNetworkClient& client, int32_t expected,
        const char* label, std::string& error);

    /** 核对真实服务端正文，不把旧SDK代次取消当作新的账号状态
    @param [in,out] fixture 对应网络环境
    @param [in] clients 本观察窗口全部owner
    @param [in] request 已提交或预留后实际提交的请求
    @param [in] expected 精确服务端结果
    @param [out] error 无秘密错误
    @return 完整提交、唯一网络终态及原始正文结果正确
    */
    static bool serverResult(AccountNetworkFixture& fixture, const std::vector<AccountNetworkClient*>& clients,
        const std::shared_ptr<AccountNetworkRequest>& request, int32_t expected, std::string& error);

    /** 仅修改当前一次性测试库的指定账号开关，不伪造服务响应或通知
    @param [in] path 非生产端口和随机测试库INI
    @param [in] uid 真实返回的账号UID
    @param [in] enabled 0禁用或1恢复
    @return 提交成功且仅影响一个账号
    */
    static bool setEnabled(const std::string& path, const std::string& uid, int32_t enabled);
};