#pragma once
#include "Account/AccountAPI.h"
#include "../../AccountServer/AccountServer/AccountServiceAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <string>

// 通过公共C/C++接口验证客户端和服务核心，不读取数据库实现。
class AccountApiTestCases
{
public:
    /** 其他产品的撤权通知不得清除本产品身份或取消在途请求
    @param [in] path 隔离新库
    */
    static void eventProduct(const std::string& path);

    /** 其他产品的拒绝回包不得冒充本产品撤权
    @param [in] path 隔离新库
    */
    static void responseProduct(const std::string& path);

    /** 旧会话撤权通知不得吞掉已提交的新登录，迟到旧响应不恢复旧身份
    @param [in] path 隔离新库
    */
    static void lateLoginEvent(const std::string& path);

    /** 动态ProtoMessage往返及字段约定
    @param [in] path 隔离新数据库配置
    */
    static void dynamicMessage(const std::string& path);

    /** 客户端SDK、公开服务ABI和真实MySQL的独立短信验证/改密完整流程
    @param [in] path 本例独立MySQL配置
    */
    static void passwordRecovery(const std::string& path);

    /** 微信/QQ/手机渠道适配与统一提示状态；不联系真实提供商
    @param [in] path 本例独立MySQL配置
    */
    static void loginChannels(const std::string& path);

    /** 注册、在线状态、基本答题、连接代次及旧响应
    @param [in] path 隔离新数据库
    */
    static void publicApi(const std::string& path);

    /** 注册提交前取消不创建账号，回调不会泄漏到下一操作
    @param [in] path 独立新库
    */
    static void cancellation(const std::string& path);

    /** 真实C编译单元调用相同公共接口
    @param [in] path 本例不使用数据库路径
    */
    static void pureC(const std::string& path);
};

// 用例局部资源，异常/失败均回收，不跨模块释放。
class AccountApiTestResources
{
public:
    /** 初始化空资源
    */
    AccountApiTestResources();

    /** 释放所属模块资源
    */
    ~AccountApiTestResources();

public:
    AccountServiceHandle m_service;
    Account m_client;
};

// 只检查SDK提交边界；实际网络另由测试工程的真实客户端用例覆盖。
struct AccountSenderProbe
{
    Account* m_account;
    uint64_t m_next;
    uint64_t m_prepared;
    uint32_t m_posts;
    uint32_t m_cancels;
    int32_t m_beginResult;
    int32_t m_postResult;
    int32_t m_preparedResult;
    // 当前探针严格检查的命令。
    uint32_t m_operation;
    // 模拟提交回调抛出，无法确认是否已被网络接纳。
    bool m_postThrows;
    bool m_early;
    // 模拟准备回调使连接换代，禁止旧预留继续提交。
    bool m_switchConnection;

  public:
    /** 初始化高位编号及明确计数
    @param [in] account 覆盖测试生命周期的账号对象
    */
    explicit AccountSenderProbe(Account& account);
    /** 检查实际client及预留参数，确认禁止递归提交
    @param [in] client 必须是当前探针
    @param [in] product 产品102
    @param [in] operation 必须与m_operation相同
    @param [in] timeout 1234毫秒
    @param [out] id 完整64位测试编号
    @return 本例配置的接纳结果
    */
    int32_t beginRequest(AccountSenderProbe* client, uint32_t product, uint32_t operation, uint32_t timeout, uint64_t& id);
    /** 检查准备登记先于提交，允许早到结果
    @param [in] client 必须是当前探针
    @param [in] id 预留号
    @param [in] bytes 借用的账号正文
    @param [in] size 正文长度
    @return 本例配置的提交结果
    */
    int32_t postRequest(AccountSenderProbe* client, uint64_t id, const uint8_t* bytes, uint32_t size);
    /** 检查只取消指定client的原号
    @param [in] client 必须是当前探针
    @param [in] id 最近预留号
    @return NI_OK
    */
    int32_t cancelRequest(AccountSenderProbe* client, uint64_t id);
    /** 在提交之前保存待请求关联
    @param [in] context 当前探针
    @param [in] id 原号
    @param [in] operation 必须与m_operation相同
    @return 本例配置的准备结果
    */
    static int32_t prepared(void* context, uint64_t id, uint32_t operation);
};