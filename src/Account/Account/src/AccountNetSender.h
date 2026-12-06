#pragma once
#include "Account.h"
#include "NetInterface/NetInterfaceAPI.h"

// AccountAPI.h公开的可选接线工具；不选择网络提供方，不创建或拥有client。
// 绑定对象不得复制、移动或在有在途请求时重新赋值；必须活到解除绑定。
template<class Sender, class Client>
class AccountNetSenderAdapter
{
  public:
    /** 固定借用一个入口和一个实际连接
    @param [in] sender 上层选定的统一NetSender入口
    @param [in] client 已创建的独立client，存活至请求及回调收敛
    */
    AccountNetSenderAdapter(Sender& sender, Client* client);

    /** 借用上层已经配置的连接；只选择提交类别，不启动网关或建立连接
    @param [in] sender 上层选定的统一入口
    @param [in] client 上层拥有的连接，覆盖所有在途回调寿命
    @param [in] useSend 与分派配置一致；NetWork并行分派为true，串行post为false
    */
    AccountNetSenderAdapter(Sender& sender, Client* client, bool useSend);

    /** 将本对象作为回调上下文绑定到账号对象
    @param [in] account 已初始化的账号对象
    @param [in] prepared 预留后、提交前的登记回调，可空
    @param [in] context 登记回调借用的上下文
    @return NI_OK或绑定错误；成功不表示网络已连接
    */
    int32_t bind(Account& account, AccountRequestPrepared prepared = nullptr, void* context = nullptr);

  private:
    /** 借用绑定对象，向其client预留原号及期限
    @param [in] context 本绑定对象
    @param [in] product 目标产品
    @param [in] operation 账号命令
    @param [in] timeout 总期限毫秒
    @param [out] id 预留原号，不可空
    @return 网络预留结果
    */
    static int32_t begin(void* context, uint32_t product, uint32_t operation, uint32_t timeout, uint64_t* id);

    /** 向同一个client提交正文，不等待业务完成
    @param [in] context 本绑定对象
    @param [in] id 原号
    @param [in] bytes 借用至返回的正文
    @param [in] size 正文字节数
    @return 网络接纳结果
    */
    static int32_t post(void* context, uint64_t id, const uint8_t* bytes, uint32_t size);

    /** 向绑定的post类分派提交，调用方负责串行化Account状态
    @param [in] binding 有效借用绑定
    @param [in] id 预留原号
    @param [in] bytes 正文，仅借用至返回
    @param [in] size 字节数
    @return 接纳结果
    */
    static int32_t submitPost(AccountNetSenderAdapter& binding, uint64_t id, const uint8_t* bytes, uint32_t size);

    /** 向绑定的send类分派提交，完成回调仍须交回Account所属线程
    @param [in] binding 有效借用绑定
    @param [in] id 预留原号
    @param [in] bytes 正文，仅借用至返回
    @param [in] size 字节数
    @return 接纳结果
    */
    static int32_t submitSend(AccountNetSenderAdapter& binding, uint64_t id, const uint8_t* bytes, uint32_t size);

    /** 仅取消所属client的本次原号，不关闭其他业务
    @param [in] context 本绑定对象
    @param [in] id 原号
    @return 网络取消结果
    */
    static int32_t cancel(void* context, uint64_t id);

    /** 禁止复制被Account借用的上下文
    @param [in] other 不可复制的绑定
    */
    AccountNetSenderAdapter(const AccountNetSenderAdapter& other);

    /** 禁止替换正在借用的连接
    @param [in] other 不可复制的绑定
    @return 不可调用
    */
    AccountNetSenderAdapter& operator=(const AccountNetSenderAdapter& other);

    // 借用无状态入口；实际连接由m_client指定。
    Sender* m_sender;
    // 借用连接；必须由调用方在解除Account绑定后释放。
    Client* m_client;
    // 只选择统一入口的提交类别；Account状态及完成回调仍由同一业务owner维护。
    int32_t (*m_submit)(AccountNetSenderAdapter& binding, uint64_t id, const uint8_t* bytes, uint32_t size);
};

#include "AccountNetSender.inl"