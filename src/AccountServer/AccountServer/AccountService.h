#pragma once
#include "AccountServiceAPI.h"
#include "ProtoMessageManager/ProtoMessageManagerAPI.h"
#include "AccountDatabase.h"
#include "LockFreeHashMap/LockFreeHashMapAPI.h"
#include <atomic>
#include <map>

// 一个不可变窗口同时表达总额度及每来源额度，条件提交不能拆成跨键事务。
struct AccountAuthenticationWindow
{
    // 有效记录数，最多60；每条记录对应一次已接纳的认证尝试。
    uint32_t m_count;
    // 与m_times同下标的可信根来源。
    uint64_t m_endpoints[60];
    // steady_clock毫秒时间，不使用客户端时间。
    uint64_t m_times[60];

  public:
    /** 构造空窗口，未用槽置零
    */
    AccountAuthenticationWindow();
};

// 同一服务池共享版本化快照；单键CAS一次提交全部认证计数，不持业务互斥锁。
struct AccountAuthenticationBudget
{
    // 固定键0保存完整窗口，有限池容纳并发候选和退役版本。
    LockFreeHashMap<uint32_t, AccountAuthenticationWindow> m_windows;
    // 只有一个许可，第三方context仍须顺序使用；忙时不等待。
    std::atomic<bool> m_providerActive;

  public:
    /** 预配置有限窗口池并发布空窗口；初始化失败抛出，由服务创建边界处理
    */
    AccountAuthenticationBudget();

    /** 所有worker合计每来源5次/分钟、全服务60次/分钟
    @param [in] endpoint 可信根来源
    @return 是否接纳；条件竞争有限重试，资源不足或未提交均拒绝且不执行认证
    */
    bool accept(uint64_t endpoint);
};

// 非阻塞借用提供商许可；即使渠道回调抛出，离开作用域也归还许可。
class AccountProviderPermit
{
  public:
    /** 尝试消费一个许可，不等其他渠道调用结束
    @param [in,out] available 共享许可，借用至本对象析构
    */
    explicit AccountProviderPermit(std::atomic<bool>& active);

    /** 仅归还本对象实际取得的许可
    */
    ~AccountProviderPermit();

    /** 是否可以调用共享提供商context
    @return 已取得独占调用许可
    */
    bool acquired() const;

  private:
    /** 禁止复制许可的归还责任
    @param [in] other 不可复制对象
    */
    AccountProviderPermit(const AccountProviderPermit& other);

    /** 禁止转移在途回调许可
    @param [in] other 不可复制对象
    @return 不可调用
    */
    AccountProviderPermit& operator=(const AccountProviderPermit& other);

  private:
    // 非空表示成功取得许可；共享预算存活至所有worker退出。
    std::atomic<bool>* m_active;
};

// 顺序数据库执行者拥有本实例，入口和输出都采用同源protobuf；无Qt/网络线程。
class AccountService
{
  public:
    /** 打开服务存储
    @param [in] path 已校验UTF8绝对路径
    @param [in] mathEnabled 示例充值开关
    @param [in] authentication worker共享预算；空则创建独立服务预算
    */
    AccountService(const std::string& path, bool mathEnabled,
        const std::shared_ptr<AccountAuthenticationBudget>& authentication = std::shared_ptr<AccountAuthenticationBudget>());

    /** 释放前擦除最后一条可能包含登录令牌的原始响应 */
    ~AccountService();

    /** 初始化结果
    @return AccountResult
    */
    int32_t status() const;

    /** 清旧响应后处理一次请求
    @param [in] operation 已登记账号命令
    @param [in] origin 可信根来源
    @param [in] data protobuf
    @param [in] size 最多8192
    @return AccountResult
    */
    int32_t execute(uint32_t operation, const AccountOrigin& origin, const uint8_t* data, uint32_t size, AccountCancellation cancellation,
                    void* context);

    /** 借用唯一最新响应
    @return 下一execute或析构前有效
    */
    const std::vector<uint8_t>& response() const;

    /** 清除上一响应，包含非法C参数或资源异常失败
    */
    void resetResponse();

    /** 丢弃失败响应和借用取消回调，但保留已提交的撤权效果
    */
    void discardResponse();

    /** 拷贝已提交效果，不含秘密
    @param [out] effect 输出
    @return ACCOUNT_OK或NOT_FOUND
    */
    int32_t copyEffect(AccountServiceEffect& effect) const;

    /** 复制已校验服务端回调配置，借用context
    @param [in] options 已校验v1选项，null关闭
    */
    void setProviders(const AccountProviderOptions* options);

    /** 初始化期间创建独立SQL连接的worker，复制冻结配置并共享认证预算
    @return 新实例，由调用方释放
    */
    AccountService* createWorker() const;

    /** 配置产品演示渠道；仅在请求开始前调用
    @param [in] product 正产品号
    @param [in] enabled 启用标志
    @return AccountResult
    */
    int32_t setMathEnabled(uint32_t product, bool enabled);

  private:
    /** 按明确命令分派，不接收客户端时间或支付确认
    @param [in] operation 命令
    @param [in] origin 根来源
    @param [in,out] request 消息读取器
    @param [in,out] output 明确字段输出
    @param [in] utc 服务端UTC
    @return AccountResult
    */
    int32_t dispatch(uint32_t operation, const NetInterfaceOrigin& origin, ProtoMessage& request, ProtoMessage& output, int64_t utc);

    /** 有界认证限流，每根5次/分钟，全局60次/分钟
    @param [in] endpoint 网关连接代次
    @return 是否接纳
    */
    bool acceptAuthentication(uint64_t endpoint);

    /** 成功身份记录服务宿主效果，失败不记录
    @param [in] identity 已提交结果
    @return 原业务结果
    */
    int32_t identityEffect(const AccountIdentity& identity);

  private:
    // 创建独立worker连接所用的冻结配置路径
    std::string m_path;
    AccountDatabase m_database;
    bool m_mathEnabled;
    std::vector<uint8_t> m_response;
    // 仅显式创建的worker共享，独立服务实例仍隔离
    std::shared_ptr<AccountAuthenticationBudget> m_authentication;
    // 初始化阶段配置，worker复制同一份产品策略
    std::map<uint32_t, bool> m_mathProducts;
    AccountServiceEffect m_effect;
    AccountProviderOptions m_providers;
};