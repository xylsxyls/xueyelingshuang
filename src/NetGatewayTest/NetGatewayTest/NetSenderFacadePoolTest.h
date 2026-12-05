#pragma once
#include "NetPeer/NetPeerEndpointRouter.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <atomic>
#include <vector>

// 瞬时用例 264/265：真实 TLS 后两实例提交容量分别 2/3，越界预留必须清零并返回 LIMIT。
// 请求池以实际增长回调和五条完整 RPC 交付证明各自配置生效；第一实例失败配置后继续使用旧池。
// 非法 structSize=0 在运输创建、拨号、强随机及执行循环之前拒绝。
// 非法 maxRequests=0 不发布连接、代次或终态且不创建运输或拨号；允许准备随机数和执行者，更正同一对象后必须成功。
// 负对照：在隔离候选中丢弃 configure 参数、共享两实例池、先拨号后校验，分别应命中容量/计数断言。
// C ABI 契约用例保持独立；当前实测配置和结果统一记录在 NetGatewayTest.h。

// 在 runner 首次登记宿主时包装真实系统入口；进程期计数不借用用例栈
class NetSenderFacadePoolHost
{
public:
    /** 记录外部运输创建后原样转发真实 Libuv 宿主
    @param [in] providerContext 原提供方上下文
    @param [in] observerContext 连接回调借用上下文
    @param [in] connected 连接回调
    @param [in] data 字节回调
    @param [in] writable 可写回调
    @param [in] closed 关闭回调
    @param [out] instance 真实宿主实例
    @return 原宿主结果
    */
    static int32_t create(void* providerContext, void* observerContext, NetHostConnected connected,
        NetHostData data, NetHostWritable writable, NetHostClosed closed, void** instance);

    /** 记录拨号并原样转发
    @param [in] instance 真实宿主实例
    @param [in] address 数值地址
    @param [in] port 端口
    @param [out] peer 真实连接号
    @return 原宿主结果
    */
    static int32_t connect(void* instance, const char* address, uint32_t port, uint64_t* peer);

    /** 记录随机请求，仍由系统强随机源生成
    @param [in] context 原随机上下文
    @param [out] bytes 随机输出
    @param [in] size 输出字节数
    @return 原系统随机结果
    */
    static int32_t entropy(void* context, uint8_t* bytes, uint32_t size);

    /** 记录真实执行循环创建
    @param [out] instance 真实执行循环
    @return 原宿主结果
    */
    static int32_t createLoop(void** instance);

public:
    // 累计外部运输创建数，测试只取差值
    static std::atomic<uint64_t> m_creates;
    // 累计实际拨号数
    static std::atomic<uint64_t> m_connects;
    // 累计宿主强随机请求数
    static std::atomic<uint64_t> m_entropy;
    // 累计外部循环创建数
    static std::atomic<uint64_t> m_loops;
};

// 只保存真实路由交付，回包前保留全部请求以占住客户端等待应答池
struct NetSenderFacadePoolMessage
{
    // 接收服务的真实端点
    uint64_t m_endpoint;
    // 原始业务字段；正文指针只在使用前重新绑定
    NetInterfaceFrame m_frame;
    // 回调内复制的完整正文
    std::vector<uint8_t> m_bytes;
};

// 真实 TLS 服务的业务处理边界，不模拟连接、会话或 ready
class NetSenderFacadePoolSink : public NetEndpointServiceSink
{
public:
    /** 复制真实业务请求
    @param [in] endpoint 服务端点
    @param [in] frame 本次回调借用帧
    @param [in] origin 已认证来源
    @return NI_OK 已接纳
    */
    virtual int32_t send(uint64_t endpoint, const NetInterfaceFrame& frame, const NetEndpointOrigin& origin);

    /** 本夹具无外部业务进程
    @param [in] endpoint 已关闭端点
    */
    virtual void close(uint64_t endpoint);

    /** 核对两实例的正文后通过真实路由回显
    @param [in,out] router 所属真实路由
    */
    void respond(NetPeerEndpointRouter& router);

public:
    // owner 独占的实际交付序列
    std::vector<NetSenderFacadePoolMessage> m_messages;
};

// 回调由所属执行者写入，测试 owner 只经原子结果观察
class NetSenderFacadePoolListener : public NetSessionListener
{
public:
    /** 初始化计数，正文身份在连接前赋值
    */
    NetSenderFacadePoolListener();

    /** 核对真实协商，不根据 connect 返回值伪造 ready
    @param [in] generation 真实代次
    @param [in] requests 协商请求数
    @param [in] chunk 协商正文块大小
    */
    virtual void onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk);

    /** 按原请求号检查唯一成功回包及完整正文
    @param [in] generation 真实代次
    @param [in] request 原业务请求号
    @param [in] product 产品号
    @param [in] type 消息类型
    @param [in] status RPC 结果
    @param [in] bytes 仅本次回调借用的正文
    @param [in] size 正文长度
    */
    virtual void onSessionResult(uint64_t generation, uint64_t request, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* bytes, uint32_t size);

    /** 不接受本场景外的流帧
    @param [in] generation 真实代次
    @param [in] frame 借用帧
    @return true 消费后记录失败，避免重复重投
    */
    virtual bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame);

    /** 核对唯一关闭
    @param [in] generation 真实代次
    @param [in] reason 关闭原因
    @param [in] detail 底层详情
    */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);

public:
    // 连接前固定的独立正文身份 1 或 2
    uint8_t m_identity;
    // 提交前写完的预期请求号，回调只读
    uint64_t m_ids[3];
    // 协议执行者独占的重复回调位图
    uint32_t m_seen;
    // 已通过真实握手的次数
    std::atomic<uint32_t> m_ready;
    // 已核对的唯一结果数
    std::atomic<uint32_t> m_results;
    // 关闭回调数
    std::atomic<uint32_t> m_closed;
    // 首错只置位，不被后续成功覆盖
    std::atomic<bool> m_bad;
};

// 两个提供方分别在独立翻译单元实例化，绝不混入同名 NetSender 门面
template<class Sender, class Client>
class NetSenderFacadePoolTest
{
public:
    /** 验证两实例容量 2/3、失败配置回滚、非法参数更正及真实 RPC
    */
    static void run();
};

// 公开测试入口；由主 runner 登记为单独的瞬时用例
class NetSenderFacadeNetPeerPoolTest
{
public:
    /** NetPeer 公共门面的两实例真实池验证
    */
    static void run();
};

// 独立 NetWork 门面入口，复用相同业务预期
class NetSenderFacadeNetWorkPoolTest
{
public:
    /** NetWork 公共门面的两实例真实池验证
    */
    static void run();
};

#include "NetSenderFacadePoolTest.inl"