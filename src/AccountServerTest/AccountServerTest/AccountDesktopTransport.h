#pragma once
#include "AccountNetworkTransport.h"
#include <NetSender/NetSenderAPI.h>

// 仅测试驱动拥有桌面连接；Account库借用发送回调，不负责创建或启动网关。
struct NetSenderClientOpaque : public NetSessionListener
{
    NetSenderClient* m_client;
    NetInterfaceClientCallbacks m_callbacks;

    /** 保存回调；创建后的静止对象由测试入口准备和连接
    @param [in] callbacks 完整回调表，上下文存活至释放
    */
    explicit NetSenderClientOpaque(const NetInterfaceClientCallbacks& callbacks);
    /** 仅在已停止或初始化失败后释放客户端 */
    virtual ~NetSenderClientOpaque();
    /** 交付连接就绪；参数为真实代次及协商上限 */
    virtual void onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk);
    /** 交付唯一请求终态；正文仅在回调期间借用 */
    virtual void onSessionResult(uint64_t generation, uint64_t request, uint32_t product,
        uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size);
    /** 转交事件并保留拒收语义；frame在回调期间有效 */
    virtual bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame);
    /** 转交关闭终态；不在回调内销毁连接 */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);
};