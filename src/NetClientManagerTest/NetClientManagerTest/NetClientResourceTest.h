#pragma once
#include "../../NetClientManager/NetClientManager/NetClientGateway.h"

// 协议 2 真实拨号入口和配置成员的指针类型。
typedef int32_t (NetClientGateway::*ClientDialMember)();
typedef NetWorkClientOptions NetClientGateway::*ClientOptionsMember;

// 本测试文件拥有的登记槽，在任何场景运行前由显式实例化填入。
extern ClientDialMember g_clientDial;
extern ClientOptionsMember g_clientOptions;

// 显式实例化时登记真实私有拨号成员，不改变生产访问属性。
template<ClientDialMember Member> struct ClientRegisterDial
{
    // 本实例登记的真实成员指针。
    static const ClientDialMember m_value;
};

// 显式实例化时登记真实私有选项成员，不改变生产访问属性。
template<ClientOptionsMember Member> struct ClientRegisterOptions
{
    // 本实例登记的真实成员指针。
    static const ClientOptionsMember m_value;
};

// 用双方正式握手状态机驱动的内存客户端通道。
class ClientHandshakeChannel : public NetClientChannel
{
public:
    // 真实服务端应用握手，生命周期覆盖所有模拟帧发送。
    NetInterfaceHandshake m_server;
    // 仅借用到 shutdown 的真实客户端运输监听者。
    NetTransportListener* m_listener;

public:
    /** 复制服务端握手参数，以生产单调时间开始握手
    @param [in] options 调用期间借用的服务端应用握手参数，由握手状态机复制
    */
    explicit ClientHandshakeChannel(const NetInterfaceHandshakeOptions& options);

    /** 借用监听者并返回固定连接号 1，不创建套接字
    @param [in] address 仅用于接口兼容，本替身不解析地址
    @param [in] port 仅用于接口兼容，不建立端口连接
    @param [in] tls 仅在调用期间借用的 TLS 参数，期限单位为毫秒
    @param [in] listener 借用至 shutdown 的真实运输监听者
    @param [out] peer 固定写入虚拟连接号 1
    @return NI_OK，同时输出连接号 1
    */
    virtual int32_t connect(const char* address, uint32_t port, const NetInterfaceTlsOptions& tls, NetTransportListener* listener, uint64_t& peer);

    /** 把帧交给真实服务端握手；成功接纳时返回 NI_OK，否则保留解析错误
    @param [in] peer 原连接代次，传入值不取得资源所有权
    @param [in] frame 完整借用帧，仅在本次同步调用期间有效
    @return 握手接纳时 NI_OK，否则为真实握手错误
    */
    virtual int32_t send(uint64_t peer, const NetInterfaceFrame& frame);

    /** 监听者仍被借用时返回 true，不主动回调
    @return 监听者仍被借用时 true，尚未连接或 shutdown 后 false；不主动回调
    */
    virtual bool poll();

    /** 本场景关闭只由 shutdown 完成，此入口没有副作用
    @param [in] peer 原连接代次，传入值不取得资源所有权
    @param [in] reason 本轮接收到的原关闭原因
    */
    virtual void close(uint64_t peer, int32_t reason);

    /** 解除监听者借用，不再允许本通道推进
    */
    virtual void shutdown();
};

// 保存实际会话就绪时协商出的两个数值上限。
class ClientSessionObserver : public NetSessionListener
{
public:
    // 最近一次就绪回调给出的请求能力值。
    uint32_t m_requests;
    // 最近一次就绪回调给出的文件块字节上限。
    uint32_t m_chunk;

public:
    /** 将尚未观察到的请求与块上限初始化为零
    */
    ClientSessionObserver();

    /** 保存实际请求能力值和块字节上限
    @param [in] generation 原连接代次，本观察器不保存该值
    @param [in] requests 上游已协商的非零请求能力值
    @param [in] chunk 上游已协商的文件块字节数
    */
    virtual void onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk);

    /** 本握手场景不发起 RPC，结果回调无副作用
    @param [in] generation 原连接代次，本观察器不保存该值
    @param [in] requestId 原始请求号，本结果观察器不处理请求
    @param [in] product 仅用于接口兼容，本回调不处理产品
    @param [in] type 仅用于接口兼容，本回调不处理消息类型
    @param [in] status 原业务终态，本结果观察器不处理该值
    @param [in] data 仅在回调期间借用，本结果观察器不读取正文
    @param [in] size 正文或输出的字节数
    */
    virtual void onSessionResult(uint64_t generation, uint64_t requestId, uint32_t product, uint32_t type, uint32_t status, const uint8_t* data, uint32_t size);

    /** 接纳输入帧，不保存借用数据
    @param [in] generation 原连接代次，本观察器不保存该值
    @param [in] frame 完整借用帧，仅在本次同步调用期间有效
    @return true，不保存借用帧
    */
    virtual bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame);

    /** 本场景只检查就绪上限，关闭通知无副作用
    @param [in] generation 原连接代次，本观察器不保存该值
    @param [in] reason 本轮接收到的原关闭原因
    @param [in] detail 原运输诊断，本观察器不处理该值
    */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);
};

#include "NetClientResourceTest.inl"