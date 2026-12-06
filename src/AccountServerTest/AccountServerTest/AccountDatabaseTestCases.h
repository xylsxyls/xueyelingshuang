#pragma once
#include "AccountServerTest.h"
#include "Account/AccountAPI.h"
#include "../../AccountServer/AccountServer/AccountServiceAPI.h"
#include "../../AccountServer/AccountServer/AccountDatabase.h"
#include "../../AccountServer/AccountServer/AccountCrypto.h"
#include <string>

class AccountDatabaseTestCases
{
public:
    /** 五次错误的独立预算边界，第四次不能提前耗尽
    @param [in] path 本例随机MySQL配置
    */
    static void answerBudget(const std::string& path);

    /** 重复查询的真实SQL成本及跨账号参数隔离
    @param [in] path 本例随机MySQL配置
    */
    static void sqlCost(const std::string& path);

    /** 用独立写连接验证状态快照看不到未提交撤权，提交后按持久时间和授权判定
    @param [in] path 本例独占的数据库配置
    */
    static void committedState(const std::string& path);

    /** 刷新故障回滚及预热语句的断连重建
    @param [in] path 本例随机MySQL配置
    */
    static void refreshFailure(const std::string& path);

    /** 不同产品使用独立设备与令牌，换机、刷新和退出只影响本产品
    @param [in] path 本例独占MySQL配置
    */
    static void productSessions(const std::string& path);

    /** 真实schema5与DDL中断布局升级，保留原产品令牌、密码、VIP和已履约订单
    @param [in] path 本例独占MySQL配置
    */
    static void productSchemaUpgrade(const std::string& path);

    /** 短信改密独立验证、一次性凭据、用途/设备/产品/期限及旧会话撤销
    @param [in] path 本例独立MySQL配置
    */
    static void passwordRecovery(const std::string& path);

    /** schema4保留账号/密码/会话升级schema5，并验证中断恢复和重复启动
    @param [in] path 本例独立MySQL配置
    */
    static void schemaUpgrade(const std::string& path);

    /** 核对注册、自动开户及改密均保存10万轮校验值，正确密码成功且错误密码拒绝
    @param [in] path 本例独立MySQL配置
    */
    static void passwordPolicy(const std::string& path);

    /** 固定已知密码学向量及基本SQL生命周期
    @param [in] path 本例新库绝对路径
    */
    static void cryptoAndSchema(const std::string& path);

    /** 注册、密码错误、产品隔离和持久恢复
    @param [in] path 新库路径
    */
    static void registration(const std::string& path);

    /** 两类名额、App/Wx替换、token旋转和旧退出不误撤新会话
    @param [in] path 新库路径
    */
    static void sessions(const std::string& path);

    /** 提供商可信身份、小程序/App Union共号、手机号绑定及自动注册基本验证
    @param [in] path 新库路径
    */
    static void providers(const std::string& path);

    /** 正误答案、幂等180秒、续期、跨产品、换题与期限
    @param [in] path 新库路径
    */
    static void orders(const std::string& path);

    /** 真实MySQL触发故障，在权益写入后中断订单写入，整个事务必须回滚
    @param [in] path 新库路径
    */
    static void transactionRollback(const std::string& path);

    /** 两个CTask/MySQL连接同时履约，同单仍只增加180秒
    @param [in] path 新库路径
    */
    static void concurrentFulfillment(const std::string& path);

    /** 实际等待180秒并使用真实服务器UTC检查到期，随后新订单恢复VIP
    @param [in] path 新库路径
    */
    static void realExpiry(const std::string& path);

    /** 独立解析题目用于测试，绝不读数据库答案或调用产品出题内部实现
    @param [in] text 题目
    @return 四则表达式答案
    */
    static int32_t solve(const std::string& text);

    /** 固定公开测试来源
    @param [in] platform 1/2/3
    @param [in] device 设备字节
    @return 非零网关代次与设备
    */
    static NetInterfaceOrigin origin(uint32_t platform, uint8_t device);
};