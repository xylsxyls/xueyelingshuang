#pragma once
#include <stdint.h>
#include <string>

/** 真实分派与Account隔离联调，用独立预期检查结果
*/
class BatchPrinterServerTests
{
public:
    /** 执行指定稳定ID，失败交统一报告，不把未运行项记为通过
    */
    static void run(uint32_t id, int32_t gatewayPid, const std::string& login, const std::string& password,
                    bool registerOnly);

private:
    /** 验证两千次根/取消预算复用，取消包释放不误删仍排队的同号根请求
    */
    static void cancelBudget();

    /** 协调方在指定标记后停止账号/产品服务，再分阶段恢复，检查渠道与身份无需重登录恢复
    @param [in] gatewayPid 独占客户端网关PID
    @param [in] login 已创建的隔离账号
    @param [in] password 本批随机密码
    */
    static void channelRecovery(int32_t gatewayPid, const std::string& login, const std::string& password);

    /** 真实账号错误答题终态或120轮只读/刷新负载；仅console负责人同步等结果
    @param [in] id 20为次数耗尽，21为有界持续负载
    @param [in] gatewayPid 独占网关PID
    @param [in] login 本批独立普通账号
    @param [in] password 隔离凭据
    */
    static void accountBoundary(uint32_t id, int32_t gatewayPid, const std::string& login, const std::string& password);

    /** 独立预期不成立时抛出错误交统一报告
    */
    static void require(bool value, const char* message);
    /** 检查命令行边界和默认产品，不创建正式服务
    */
    static void parameters();
    /** 用受控屏障检查副本、预算、并行worker及旧代丢弃
    */
    static void dispatch();
    /** 核对完整公开账号命令范围、坏信封和拒绝路径原期限
    */
    static void serviceBoundary();
    /** 通过真实新账户执行各已实现网络操作并检查逐接口延迟账目
    @param [in] gatewayPid 本批独占客户端网关PID
    @param [in] login 本批尚未注册的唯一账号名
    @param [in] password 私有文件读取的随机测试密码
    */
    static void latency(int32_t gatewayPid, const std::string& login, const std::string& password);
    /** 检查真实密码拒绝及两个独立客户端的会话替换、重新登录和停止回收
    @param [in] gatewayPid 本批独占客户端网关PID
    @param [in] login 本批已经注册的账号
    @param [in] password 私有文件读取的测试密码
    */
    static void sessionBoundary(int32_t gatewayPid, const std::string& login, const std::string& password);
    /** 经监督进程重启产品服务，验证旧证明撤销、在线复核恢复及原订单可查询
    @param [in] gatewayPid 本批独占客户端网关PID
    @param [in] login 本批已经注册的账号
    @param [in] password 私有文件读取的测试密码
    */
    static void recovery(int32_t gatewayPid, const std::string& login, const std::string& password);
    /** 经隔离网关和既有AccountServer检查项目账号与答题履约
    */
    static void integration(int32_t gatewayPid, const std::string& login, const std::string& password,
                            bool registerOnly);
    /** 登录后等待监督进程停止自有网关，验证撤销在线身份
    */
    static void disconnect(int32_t gatewayPid, const std::string& login, const std::string& password);
    /** 通过真实Core验证高等级保级、渠道关闭或临近到期状态，fixture由隔离宿主准备
    @param [in] id 6保级、7关闭渠道、8自然到期

    */
    static void vipBoundary(uint32_t id, int32_t gatewayPid, const std::string& login, const std::string& password);
};