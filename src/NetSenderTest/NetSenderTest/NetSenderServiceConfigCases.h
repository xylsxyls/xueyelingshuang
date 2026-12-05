#pragma once
#include "NetSenderTestMembers.h"
#include "NetSender/NetSenderAPI.h"
#include "CSystem/CSystemAPI.h"

// 用例独占的服务端控制目录，只替换路径，复用正式租约和共享原子实现。
class SenderLeaseTestSystem : public CSystem
{
public:
    /** 返回本轮已排他创建的目录；没有用例作用域时拒绝访问生产存储
    @return 本轮绝对目录，未设置时为空
    */
    static std::string sharedApplicationDataDirectory();

public:
    // 仅串行测试线程设置，结束用例时清空；不从环境变量回退。
    static std::string m_directory;
};

// 用例 14 访问真实网关登记期限所用的成员指针，仅在测试翻译单元实例化。
struct SenderGatewayStateMember
{
    // 只借用与本网关对象对应的状态成员。
    typedef NetSenderServiceGatewayState* NetSenderServiceGateway::* Pointer;
};

// 注入成员访问函数，生产代码保持原先的封装。
template <SenderGatewayStateMember::Pointer Member> struct SenderGatewayStateAccess
{
    // 显式实例化登记的成员地址
    static const SenderGatewayStateMember::Pointer m_member;
};

/** 取得此测试已登记的真实状态成员
@param [in] tag 无状态定位标签，不保存引用
@return 真实成员指针；缺失登记抛出可报告的测试异常
*/
SenderGatewayStateMember::Pointer SenderTestState(SenderGatewayStateMember tag);

// 两种服务启动路径共用的监听器，配置被拒绝时不得收到生命周期回调。
class SenderConfigProbe : public NetSenderServiceListener, public NetSenderServiceGatewayListener
{
public:
    /** 初始化回调计数和默认的测试返回值
    */
    SenderConfigProbe();

    /** 记录 endpoint 就绪
    @param [in] endpoint 已就绪的非零端点代次
    */
    virtual void onServiceReady(uint64_t endpoint);

    /** 记录来自 origin 的业务帧并接纳本次交付
    @param [in] frame 完整业务帧，仅借用至回调返回
    @param [in] origin 已经认证的来源，仅借用至回调返回
    @return true 表示消费输入；检查失败另存观察状态
    */
    virtual bool onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin);

    /** 记录服务收到 reason 的关闭通知
    @param [in] reason 当前连接关闭原因
    */
    virtual void onServiceClosed(int32_t reason);

    /** 记录管理网关的服务登记完成
    */
    virtual void onGatewayServiceReady();

    /** 记录指定通道、角色和来源的客户端就绪通知
    @param [in] channel 当前网关逻辑通道号
    @param [in] role 已经认证的对端角色
    @param [in] origin 已经认证的来源，仅借用至回调返回
    */
    virtual void onGatewayClientReady(uint64_t channel, uint32_t role, const NetInterfaceOrigin& origin);

    /** 接纳本次网关客户端帧并记录通知
    @param [in] channel 当前网关逻辑通道号
    @param [in] role 已经认证的对端角色
    @param [in] frame 完整业务帧，仅借用至回调返回
    @param [in] origin 已经认证的来源，仅借用至回调返回
    @return true 表示消费输入；检查失败另存观察状态
    */
    virtual bool onGatewayClientFrame(uint64_t channel, uint32_t role, const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin);

    /** 记录指定客户端通道关闭
    @param [in] channel 当前网关逻辑通道号
    @param [in] reason 当前连接关闭原因
    */
    virtual void onGatewayClientClosed(uint64_t channel, int32_t reason);

    /** 记录管理连接自身的关闭
    @param [in] reason 当前连接关闭原因
    */
    virtual void onGatewayServiceClosed(int32_t reason);

    // 配置真实组件的回调次数
    int32_t m_calls;
    // 业务或网关监听器的通知次数
    int32_t m_events;
    // 用例要求向上层传播的返回码
    int32_t m_result;
};

/** 在配置阶段就中止的路径上标记意外的证明请求。
@param [in] context 调用方上下文
@param [in] input,inputSize 待证明的输入及长度
@param [out] output,outputSize 预留的证明存储及容量，本测试不写入
@return NI_PROTOCOL_ERROR
*/
int32_t SenderUnusedProof(void* context, const uint8_t* input, uint32_t inputSize,
    uint8_t* output, uint32_t outputSize);

/** 检查服务配置、实际依赖回调和代理的对象池容量。
@return 全部检查通过为 0
*/
int SenderServiceConfiguration();

/** 检查服务网关的策略、存储设置和异步启动前的错误传播。
@return 全部检查通过为 0
*/
int SenderGatewayConfiguration();
#include "NetSenderServiceConfigCases.inl"