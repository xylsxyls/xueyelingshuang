#pragma once
#include "NetInterfaceClientTypes.h"

// 进程级外部客户端网关控制；不改变单个客户端会话的连接、关闭及销毁规则
enum NetSenderGatewayControl : int32_t
{
    // 注册本业务并常驻启动；已有网关复用
    NET_SENDER_GATEWAY_START = 0,
    // 注册本业务并等待覆盖启动完成
    NET_SENDER_GATEWAY_REPLACE = 1,
    // 解除本业务绑定；本次有效解除后无其他业务才优雅停止
    NET_SENDER_GATEWAY_STOP = 2,
    // 仅解除本业务绑定，不决定网关是否停止
    NET_SENDER_GATEWAY_DETACH = 3,
    // 忽略业务数量，要求客户端网关体系优雅停止
    NET_SENDER_GATEWAY_DESTROY = 4
};

// 两个客户端提供方共用的固定v1配置；不拥有指针指向的宿主上下文
struct NetSenderGatewayOptions
{
    // 数值入口/平台/能力/稳定device/强随机期限；选择进程内不改变实际平台
    NetWorkClientOptions m_network;
    // v1布局保留项，所有提供方均必须为0；真实PID选择属于桌面后端
    int32_t m_localGatewayPid;
};