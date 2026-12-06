#pragma once
#include "AccountMacro.h"
#include "AccountTypes.h"

class AccountClientState;

// 原生账号公开入口；直接拥有账号状态核心，不拥有线程或Qt对象。
// 同一对象由一个业务owner顺序调用。其他线程的网络回调须复制数据交回owner。
// 所有回调返回前禁止uninit、销毁或重新初始化本对象；不同Account实例可并行使用。
class AccountAPI Account
{
  public:
    /** 创建未初始化对象
    */
    Account();

    /** 兜底释放秘密和等待
    */
    ~Account();

    /** 初始化一个独立产品客户端
    @param [in] product 1至INT32_MAX；与宿主的网关服务路由一致
    @return AccountResult
    */
    int32_t init(uint32_t product);

    /** 停止使用并释放，可重复调用
    */
    void uninit();

    /** 设置实际网关连接代次，0断开，非零递增
    @param [in] generation 接收源生命周期
    @return AccountResult
    */
    int32_t setConnection(uint64_t generation);

    /** 绑定调用者选择的统一NetSender；不接管网络生命期
    @param [in] callbacks 借用函数/context，无等待时允许null解除
    @return NetInterfaceResult
    */
    int32_t bindSender(const AccountSenderCallbacks* callbacks);

    /** 通过已绑定NetSender预留、组包及post账号请求
    @param [in] operation 账号命令
    @param [in] parameters protobuf业务参数
    @param [in] size 最多8192字节，0可空
    @param [in] timeoutMs 原请求总期限
    @param [out] requestId 原号，须等待实际响应，不代表业务完成
    @return NetInterfaceResult
    */
    int32_t request(uint32_t operation, const uint8_t* parameters, uint32_t size, uint32_t timeoutMs, uint64_t* requestId);

    /** 构造账号protobuf请求，成功才登记等待
    @param [in] operation 账号命令
    @param [in] requestId 本连接唯一编号
    @param [in] parameters 原protobuf参数
    @param [in] size 长度
    @param [out] output 宿主缓冲
    @param [in] capacity 容量
    @param [out] required 不可空
    @return NetInterfaceResult
    */
    int32_t buildRequest(uint32_t operation, uint64_t requestId, const uint8_t* parameters, uint32_t size, uint8_t* output,
                         uint32_t capacity, uint32_t* required);

    /** 接纳唯一当前响应
    @param [in] generation 回调所属代次
    @param [in] requestId 请求号
    @param [in] operation 命令
    @param [in] transportOk 网关传输成功
    @param [in] response protobuf
    @param [in] size 长度
    @return AccountResult
    */
    int32_t applyResponse(uint64_t generation, uint64_t requestId, uint32_t operation, bool transportOk, const uint8_t* response,
                          uint32_t size);

    /** 结算取消或超时
    @param [in] requestId 请求号
    @return AccountResult
    */
    int32_t cancel(uint64_t requestId);

    /** 拷贝显示状态，不作为离线VIP凭据
    @param [out] output protobuf缓冲
    @param [in] capacity 容量
    @param [out] required 不可空
    @return NetInterfaceResult
    */
    int32_t copyState(uint8_t* output, uint32_t capacity, uint32_t* required);

    /** 导出已去除令牌的订单/渠道响应
    @param [out] output 同源protobuf，可空探测
    @param [in] capacity 容量
    @param [out] required 长度
    @return NetInterfaceResult
    */
    int32_t copyResponse(uint8_t* output, uint32_t capacity, uint32_t* required);

    /** 生成含秘密的业务授权参数，服务端须实时验证，发送后宿主擦除
    @param [in] parameters 业务protobuf，可空
    @param [in] size 最大8192
    @param [out] output 缓冲，可空探测
    @param [in] capacity 容量
    @param [out] required 长度
    @return NetInterfaceResult
    */
    int32_t buildAuthorization(const uint8_t* parameters, uint32_t size, uint8_t* output, uint32_t capacity, uint32_t* required);

    /** 当前网关收到会话替换EVENT后调用
    @param [in] generation 连接代次
    @param [in] bytes 事件业务体
    @param [in] size 最大8192
    @return AccountResult
    */
    int32_t applyEvent(uint64_t generation, const uint8_t* bytes, uint32_t size);

  private:
    /** 禁止复制独占客户端
    @param [in] other 原对象
    */
    Account(const Account& other);

    /** 禁止赋值
    @param [in] other 原对象
    @return 不可调用
    */
    Account& operator=(const Account& other);

  private:
    // 独占内部实现，C包装只借助公开Account方法访问。
    AccountClientState* m_state;
};