#pragma once
#include "NetSenderMacro.h"
#include <stdint.h>

class NetSenderLink;

// 单个服务网关的本地管理链路与入站业务通道策略。各网关独立保存配置。
struct NetSenderAPI NetSenderServiceGatewayConfig
{
    /** 使用 5 秒握手与背压期限、45 秒空闲期限和默认单轮预算
    */
    NetSenderServiceGatewayConfig();

    // 管理链路配置回调借用的上下文，至少保持到 connect 返回
    void* m_context;
    // 在管理链路连接前配置其实际 IPC 及认证组件，只用配置方法；返回 NI_OK 继续
    int32_t (*m_configureLink)(void* context, NetSenderLink& link);
    // 本机管理 TLS 握手毫秒，默认 5000
    uint32_t m_managementTlsMs;
    // 管理链路认证后等待登记成功的总毫秒数，默认 5000，必须大于零
    uint32_t m_registrationMs;
    // 每个入站端点的业务 TLS 握手毫秒，默认 5000
    uint32_t m_clientTlsMs;
    // 入站端点的应用握手期限毫秒，100 至 60000，默认 5000
    uint32_t m_handshakeMs;
    // 入站应用握手公开的能力位，默认 31，必须包含基础能力位
    uint32_t m_capabilities;
    // 入站应用握手的块大小，1024 至 65536 字节，默认 65536
    uint32_t m_chunk;
    // 一帧连续被业务拒收的最长毫秒，默认 5000
    uint32_t m_backpressureMs;
    // 待提交管理关闭通知可承受的最长背压毫秒，默认 2000
    uint32_t m_closeMs;
    // 每个客户端无输入的最长毫秒，默认 45000
    uint32_t m_idleMs;
    // 每个端点一轮最多解码的帧数，默认 576，至少 1
    uint32_t m_readFrames;
    // 每个端点一轮解码的字节预算，默认 2 MiB；允许最后一帧跨过预算
    uint32_t m_readBytes;
    // 每个端点一轮最多提交的密文记录数，默认 32，至少 1
    uint32_t m_writeRecords;
};