#pragma once
#include "AccountServiceTypes.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <string>
#include <atomic>

// 非阻塞借用提供商许可；即使渠道回调抛出，离开作用域也归还许可。
class AccountProviderPermit
{
  public:
    /** 尝试消费一个许可，不等其他渠道调用结束
    @param [in,out] active 工作线程共享的渠道调用标志
    */
    explicit AccountProviderPermit(std::atomic<bool>& active);

    /** 仅归还本对象实际取得的许可
    */
    ~AccountProviderPermit();

    /** 是否可以调用共享提供商context
    @return 已取得独占调用许可
    */
    bool acquired() const;

    /** 渠道调用结束即归还许可，可重复调用
    */
    void release();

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

struct AccountIdentity
{
    int32_t m_result;
    std::string m_userId;
    std::string m_login;
    std::string m_phone;
    // 只有登录/刷新响应赋值；普通查询不返回保存的秘密。
    std::string m_token;
    std::string m_generation;
    // 仅提交成功的换设备登录带出旧名额，用于服务推送及撤销文件授权分组。
    std::string m_previousGeneration;
    int64_t m_serverUtc;
    int64_t m_sessionExpires;
    int64_t m_vipUntil;
    int32_t m_vipLevel;
    int32_t m_slot;
    // 已验证的产品，仅用于本服务身份和撤销效果
    uint32_t m_product;
    bool m_passwordChangeRequired;

  public:
    /** 初始化结果及数值字段，兼容v120对非POD值初始化的差异
    */
    AccountIdentity();
};

struct AccountMathOrder
{
    int32_t m_result;
    std::string m_orderId;
    std::string m_userId;
    std::string m_questionId;
    std::string m_question;
    uint32_t m_product;
    int32_t m_state;
    int32_t m_attemptsLeft;
    int32_t m_duration;
    int64_t m_expires;
    int64_t m_fulfilledUntil;

  public:
    /** 失败默认没有权益和可使用订单
    */
    AccountMathOrder();
};

// 将来支付适配在完成签名/商户/事件真实性校验之后构造；客户端没有这种命令。
struct AccountVerifiedConfirmation
{
    std::string m_channel;
    std::string m_confirmationId;
    std::string m_currency;
    int64_t m_amountMinor;
};

// 事务外准备的自动账号候选；不含随机初始密码明文，事务内重新核验唯一身份后才插入。
struct AccountAutomaticUser
{
    std::string m_userId;
    std::string m_login;
    std::string m_salt;
    std::string m_hash;
};