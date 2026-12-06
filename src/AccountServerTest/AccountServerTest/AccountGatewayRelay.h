#pragma once
#include <NetSender/NetSenderAPI.h>
#include <string>
#include <vector>

// 仅测试子进程的通用产品转发器，不包含任何产品业务实现。
class AccountGatewayRelay : public NetSenderServiceListener
{
public:

    /** 借用当前服务，转发器与服务均由run持有到全部回调结束
    @param [in,out] service 当前服务
    */
    explicit AccountGatewayRelay(NetSenderService& service);

    /** 在监听对象及代理仍有效时结束服务；异常退出也保留顺序 */
    ~AccountGatewayRelay();

    /** 输出真实就绪身份
    @param [in] endpoint 真实服务标识
    */
    void onServiceReady(uint64_t endpoint) override;

    /** 交给正式的内部服务转发器，保留原请求、来源和取消语义
    @param [in] frame 当前帧
    @param [in] origin 可信来源
    @return 正式代理的接纳结果
    */
    bool onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin) override;

    /** 记录关闭，主循环在回调外停止
    @param [in] reason 关闭原因
    */
    void onServiceClosed(int32_t reason) override;

    /** 运行显式指定网关和产品的测试进程；不寻找或启动网关
    @param [in] arguments 所有参数均须显式提供
    @return 0有序完成，否则错误
    */
    static int run(const std::vector<std::string>& arguments);
private:
    // 借用服务，析构先关闭服务再销毁监听状态。
    NetSenderService& m_service;
    // 正式内部转发器，不实现产品业务。
    NetSenderServiceProxy m_proxy;
    // 由当前owner接收的关闭标记。
    bool m_closed;
};