#pragma once
#include "Account/AccountAPI.h"
#include "../../AccountServer/AccountServer/AccountServiceAPI.h"
#include "../../AccountServer/AccountServer/AccountSqlContext.h"
#include "../../AccountServer/AccountServer/AccountDatabaseTask.h"
#include "Semaphore/SemaphoreAPI.h"

class AccountRequestTestCases
{
  public:
    /** 有效高等级续时、幂等、跨产品隔离及历史到期等级
    @param [in] path 本例独占数据库配置
    */
    static void vipLevels(const std::string& path);

    /** 产品渠道、全局开关及worker策略复制
    @param [in] path 独占数据库配置
    */
    static void productChannels(const std::string& path);

    /** 服务池共享来源及总认证预算
    @param [in] path 独占数据库配置
    */
    static void sharedBudget(const std::string& path);

    /** 受控阻塞提供商，其他来源真实查询完成且同来源保序
    @param [in] path 独占数据库配置
    */
    static void workerIsolation(const std::string& path);

    /** 实际有限入口Task保留原期限并验证控制和非法命令
    @param [in] path 本例不使用数据库
    */
    static void frameTasks(const std::string& path);

    /** 排队中的同根写请求不能被保留查询线程越过，其他根继续查询
    @param [in] path 隔离库
    */
    static void queuedRootFifo(const std::string& path);

    /** 真正短信发送回调阻塞时，产品103状态查询仍成功
    @param [in] path 隔离库
    */
    static void smsIsolation(const std::string& path);

    /** 短信发送中取消、期限、停止、失败及预留限流，不生成可用凭据
    @param [in] path 隔离库
    */
    static void smsLifecycle(const std::string& path);

    /** 全部服务句柄的MySQL真实空闲过期后重新登录，保留已有用户和权益
    @param [in] path 隔离数据库配置
    */
    static void idleRecovery(const std::string& path);

    /** 四产品在真实数据库工作池连续查询，核对结果、保序、取消和撤压恢复
    @param [in] path 本用例隔离数据库配置
    */
    static void queryPressure(const std::string& path);

};

// 测试所有者负责释放受控阻塞并回收本例线程，不影响其他实例
class AccountPoolTestResources
{
  public:
    /** 初始化受控夹具
    @param [in] path 隔离库
    */
    explicit AccountPoolTestResources(const std::string& path);

    /** 停止生产、释放测试阻塞、回收全部所属线程
    */
    ~AccountPoolTestResources();

    /** 启动实际生产数据库Task，等待全部独立连接就绪
    */
    void start();

    /** 创建拥有正文的账号请求，产品路由覆盖正文伪造产品
    @param [in] operation 命令
    @param [in] id 本例唯一请求号
    @param [in] endpoint 根来源
    @param [in] body 同源消息
    @param [in] cancelled 是否预取消
    @param [in] product 可信帧产品号
    @return 请求对象
    */
    std::shared_ptr<AccountServerRequest> submit(uint32_t operation, uint64_t id, uint64_t endpoint,
        const std::vector<uint8_t>& body, bool cancelled = false, uint32_t product = 101);

    /** 等待指定数量的真实完成，取出后通知预算释放
    @param [in] count 所需完成数
    @return 完成列表
    */
    std::vector<std::shared_ptr<AccountServerRequest>> take(uint32_t count);

    /** 提供商夹具只在测试进程内受控等待，不生成成功外部身份
    @param [in] context 当前夹具
    @param [in] provider 提供商号
    @param [in] platform 设备类别
    @param [in] authorization 测试授权字符串
    @param [out] identity 本例不赋成功身份
    @return UNAUTHORIZED或超时UNAVAILABLE
    */
    static int32_t verifyProvider(void* context, uint32_t provider, uint32_t platform,
        const char* authorization, AccountProviderIdentity* identity);

    /** 受控的短信发送回调
    @param [in] context 测试所有者
    @param [in] phone 测试手机号
    @param [in] code 短信验证码
    @param [in] lifetime 有效秒数
    @return 发送结果
    */
    static int32_t sendSms(void* context, const char* phone, const char* code, uint32_t lifetime);

  public:
    AccountServerConfiguration m_configuration;
    AccountServerState m_state;
    Semaphore m_entered;
    Semaphore m_release;
    std::atomic<bool> m_timedOut;
    std::atomic<int32_t> m_smsResult;
    std::atomic<int32_t> m_smsCalls;
    // 仅回调写；entered闸门之后由测试线程读
    std::string m_smsCode;
    std::vector<uint32_t> m_threads;
};

// 回归独占MySQL的全局空闲设置与公开句柄；异常也恢复设置和关闭句柄。
class AccountRecoveryTestResources
{
  public:
    /** 建立本例管理连接
    @param [in] path 独占测试数据库
    */
    explicit AccountRecoveryTestResources(const std::string& path);

    /** 恢复本例设置并关闭本例句柄
    */
    ~AccountRecoveryTestResources();

    /** 仅短时改变独占实例的后续连接默认值
    @param [in] value wait_timeout秒
    */
    void timeout(int64_t value);

  public:
    AccountSqlContext m_inspect;
    std::vector<AccountServiceHandle> m_handles;
    int64_t m_originalTimeout;
};