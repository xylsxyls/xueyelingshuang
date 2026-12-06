#pragma once
#include "AccountTypes.h"
#include "AccountWire.h"
#include <map>

// 每条等待绑定会话修订号，登录之后旧查询不能覆盖新身份。
struct AccountClientPending
{
    uint32_t m_operation;
    uint64_t m_revision;

  public:
    /** 固定当前命令及会话代次
    @param [in] operation 账号命令
    @param [in] revision 客户端会话修订号
    */
    AccountClientPending(uint32_t operation, uint64_t revision);
};

// 不拥有网络；由NetSender实际连接回调推进，原生/Wasm共用。
class AccountClientState
{
  public:
    /** 复制发送能力；调用者保持对象存活，等待期间禁止更换
    @param [in] callbacks 完整v1或null解除
    @return NetInterfaceResult
    */
    int32_t bindSender(const AccountSenderCallbacks* callbacks);

    /** 同一业务owner通过统一NetSender发送；prepared先于任何post回调
    @param [in] operation 账号命令
    @param [in] parameters protobuf参数
    @param [in] size 长度
    @param [in] timeoutMs 原请求期限
    @param [out] requestId 预留号
    @return post接纳或明确失败，不重放
    */
    int32_t request(uint32_t operation, const uint8_t* parameters, uint32_t size, uint32_t timeoutMs, uint64_t* requestId);
    /** 初始化为未连接、未登录
    @param [in] product 已校验产品
    */
    explicit AccountClientState(uint32_t product);

    /** 擦除令牌
    */
    ~AccountClientState();

    /** 更新连接代次，重复通知幂等
    @param [in] generation 0断开，其他宿主唯一值
    @return AccountResult
    */
    int32_t setConnection(uint64_t generation);

    /** 同源构造参数及限额等待
    @param [in] operation 命令
    @param [in] requestId 唯一递增请求号
    @param [in] parameters protobuf
    @param [in] size 输入长度
    @param [out] output 缓冲
    @param [in] capacity 缓冲容量
    @param [out] required 输出长度
    @return NetInterfaceResult
    */
    int32_t build(uint32_t operation, uint64_t requestId, const uint8_t* parameters, uint32_t size, uint8_t* output, uint32_t capacity,
                  uint32_t* required);

    /** 消费唯一当前响应，拒绝旧连接及旧会话查询
    @param [in] generation 接收源代次
    @param [in] requestId 等待号
    @param [in] operation 命令
    @param [in] transportOk 是否收到有效业务响应
    @param [in] data protobuf
    @param [in] size 长度
    @return AccountResult
    */
    int32_t apply(uint64_t generation, uint64_t requestId, uint32_t operation, bool transportOk, const uint8_t* data, uint32_t size);

    /** 取消等待
    @param [in] requestId 请求号
    @return AccountResult
    */
    int32_t cancel(uint64_t requestId);

    /** 导出无秘密的显示用状态
    @param [out] output 同源protobuf
    @param [in] capacity 容量
    @param [out] required 长度
    @return NetInterfaceResult
    */
    int32_t copyState(uint8_t* output, uint32_t capacity, uint32_t* required);

    /** 最近有效账号业务响应，已经去除令牌及改密凭据，供订单/渠道展示
    @param [out] output protobuf缓冲
    @param [in] capacity 容量
    @param [out] required 长度
    @return NetInterfaceResult，无响应NOT_FOUND
    */
    int32_t copyResponse(uint8_t* output, uint32_t capacity, uint32_t* required) const;

    /** 在线校验成功后构造业务授权参数，覆盖调用者伪造令牌/产品
    @param [in] parameters 业务protobuf参数
    @param [in] size 最大8192
    @param [out] output 含秘密的输出，发送后宿主擦除
    @param [in] capacity 容量
    @param [out] required 长度
    @return NetInterfaceResult
    */
    int32_t authorization(const uint8_t* parameters, uint32_t size, uint8_t* output, uint32_t capacity, uint32_t* required);

    /** 接纳服务端同代次旧会话替换通知，迟到旧通知不影响新登录
    @param [in] generation 连接代次
    @param [in] bytes 服务端protobuf通知
    @param [in] size 最大8192
    @return AccountResult，NOT_FOUND不是当前会话
    */
    int32_t event(uint64_t generation, const uint8_t* bytes, uint32_t size);

  private:
    /** 从完整成功身份读取临时字段，验证通过后一次更新
    @param [in,out] message 响应
    @param [in] newToken 是否必须返回新令牌
    @return 是否有效
    */
    bool updateIdentity(AccountWire& message, bool newToken);

    /** 使在线权益立即失效，可保留令牌用于重连验证
    @param [in] clearToken 是否同时清除身份和秘密
    */
    void invalidate(bool clearToken);

    /** 结果不明时撤回在线证明并隔离旧查询，保留凭据供之后重新核验
    */
    void invalidateProof();

    /** 擦除一次性改密凭据；断线、换账号和结束改密后调用
    */
    void clearVerification();

  private:
    // 借用的统一NetSender能力；不会创建或静态合入另一个网络实现。
    AccountSenderCallbacks m_sender;
    // 禁止提交期间更换发送器或递归提交；实际结果仍可按同一owner回报。
    bool m_submitting;
    uint32_t m_product;
    uint64_t m_generation;
    uint64_t m_highestGeneration;
    uint64_t m_lastId;
    uint64_t m_revision;
    bool m_identityValid;
    bool m_passwordChangeRequired;
    std::string m_passwordVerification;
    int64_t m_verificationExpires;
    std::vector<uint8_t> m_response;
    std::map<uint64_t, AccountClientPending> m_pending;
    std::string m_token;
    std::string m_user;
    std::string m_login;
    std::string m_phone;
    std::string m_sessionGeneration;
    int64_t m_serverUtc;
    int64_t m_sessionExpires;
    int64_t m_vipUntil;
    int32_t m_vipLevel;
};