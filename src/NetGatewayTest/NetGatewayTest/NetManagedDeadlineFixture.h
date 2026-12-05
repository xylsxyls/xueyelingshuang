#pragma once
#include "NetGatewayTestPlatform.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "../../NetSender/NetSender/src/NetSenderService.h"
#include "../../NetSender/NetSender/src/NetSenderServiceGateway.h"
#include "../../NetSender/NetSender/src/NetSenderServiceOutgoingTransport.h"
#include "../../NetSender/NetSender/src/NetSenderServiceQueue.h"
#include "CSystem/CSystemAPI.h"
#include <stdexcept>

// 仅本测试TU读取的单执行者时钟，生产SDK及其他测试不受影响。
class NetManagedDeadlineClock : public NetInterface
{
public:
    /** 返回采样时刻后按需推进
    @return 当前单调毫秒
    */
    static uint64_t monotonicMilliseconds();
public:
    // 当前采样时刻和下一次采样返回后推进的时刻，后者零表示不推进。
    static uint64_t m_now;
    // 下一次采样返回后推进的时刻，零表示不推进。
    static uint64_t m_afterSample;
};

// 只在当前测试TU包装真实随机源，成功返回前计入准备耗时。
class NetManagedDeadlineSystem : public CSystem
{
public:
    /** 调用真实系统随机源；本次成功后按场景推进同域时钟
    @param [out] output 本次真实随机数据
    @param [in] size 字节数
    @return 随机源是否成功
    */
    static bool secureRandomBytes(uint8_t* output, uint32_t size);
public:
    // 下一次真实随机成功返回前推进的毫秒，零表示无额外耗时。
    static uint64_t m_entropyAdvance;
};

// 仅在业务父编号改写完成时推进测试时钟，编码仍由正式实现完成。
class NetManagedBudgetRpc : public NetInterfaceRpc
{
public:
    /** 调用正式 RPC 编码，父编号恢复后按场景计入准备耗时
    @param [in] kind,value,parent 正式编码器接收的帧种类、数值及父请求号
    @param [in] data,size 借用至返回的正文及字节数；空指针限制沿用正式编码器
    @param [out] output 接收编码结果的缓冲区，容量不足时不产生完整结果
    @param [in] capacity 输出容量，单位字节
    @param [out] required 正式编码器报告的所需字节数
    @return 正式编码器结果，失败不推进测试时钟
    */
    static int32_t encode(uint16_t kind, uint32_t value, uint64_t parent, const uint8_t* data, uint32_t size,
        uint8_t* output, uint32_t capacity, uint32_t& required);
public:
    // 非零值为恢复外部父编号后的测试时钟增量。
    static uint32_t m_restoreMs;
};

// 只观察生产组合到下一层的交付；编解码仍调用正式协议实现，不声称执行网络TLS。
class NetManagedBudgetDelivery
{
public:
    /** 核对真实交付的完整正文和来源封装
    @param [in] frame 仅借用至返回的真实交付帧
    @param [in] wrapped 是否预期包含 NOI2 来源封装
    @return 内容和元信息匹配为 NI_OK，否则记录粘性失败并返回 NI_PROTOCOL_ERROR
    */
    static int32_t accept(const NetInterfaceFrame& frame, bool wrapped);
public:
    // 当前独立场景实际交付次数及末次剩余毫秒。
    static uint32_t m_count;
    // 最后交付请求携带的剩余毫秒。
    static uint32_t m_remaining;
    // 未匹配的正文、来源或信封被记录为失败。
    static bool m_bad;
    // 准备超时测试中实际 HELLO 输出次数、关闭次数及原因。
    static uint32_t m_hellos;
    // 内部通道实际收到的终态次数。
    static uint32_t m_closes;
    // 内部通道最近一次关闭原因。
    static int32_t m_reason;
};

// 正式NOI2编码完成后推进测试时钟，模拟实际分配及复制耗时。
class NetManagedBudgetEnvelope : public NetInterfaceService
{
public:
    /** 调用正式 NOI2 编码，成功后推进测试时钟
    @param [in] origin 仅借用至返回的真实来源
    @param [in] data,size 借用至返回的正文及字节数
    @param [out] output 接收编码结果的缓冲区
    @param [in] capacity 输出容量，单位字节
    @param [out] required 正式编码器报告的所需字节数
    @return 正式 wrap 结果，不改写结果码
    */
    static int32_t wrap(const NetInterfaceOrigin& origin, const uint8_t* data, uint32_t size,
        uint8_t* output, uint32_t capacity, uint32_t& required);
public:
    // 非零表示完成NOI2封装后推进到的单调时刻。
    static uint64_t m_afterWrap;
};

#define NetSenderServiceManaged NetBudgetManaged
#define NetSenderServiceManagedPeer NetBudgetManagedPeer
#define NetSenderServiceManagedSink NetBudgetManagedSink
#include "../../NetSender/NetSender/src/NetSenderServiceManaged.h"
#undef NetSenderServiceManagedSink
#undef NetSenderServiceManagedPeer
#undef NetSenderServiceManaged

// 精确类型的白盒成员标签，只访问本测试翻译单元的改名实例。
struct NetManagedBudgetRouter
{
    // 正式路由状态；与应用入站回调共用同一实例。
    typedef NetEndpointRouter NetBudgetManaged::*Type;
};
struct NetManagedBudgetHandler
{
    // 本测试在正式路由登记的处理端点号。
    typedef uint64_t NetBudgetManaged::*Type;
};
struct NetManagedBudgetPeer
{
    // 登记真实逻辑来源并将其映射到本轮指定的业务通道。
    typedef int32_t (NetBudgetManaged::*Type)(uint64_t, uint32_t, const NetInterfaceOrigin&, const uint32_t*, uint64_t&);
};
struct NetManagedBudgetInbound
{
    // 与业务网关实际使用的入站监听器签名相同。
    typedef bool (NetBudgetManaged::*Type)(uint64_t, uint32_t, const NetInterfaceFrame&, const NetInterfaceOrigin&);
};
struct NetManagedBudgetQueue
{
public:
    // 对应真实组合成员的精确指针类型。
    typedef NetSenderServiceQueue NetBudgetManaged::*Type;
};
struct NetManagedBudgetListener
{
public:
    // 对应真实组合成员的精确指针类型。
    typedef NetSenderServiceListener* NetBudgetManaged::*Type;
};
struct NetManagedBudgetProduct
{
public:
    // 对应真实组合成员的精确指针类型。
    typedef uint32_t NetBudgetManaged::*Type;
};
struct NetManagedBudgetEndpoint
{
public:
    // 对应真实组合成员的精确指针类型。
    typedef uint64_t NetBudgetManaged::*Type;
};
struct NetManagedBudgetChannel
{
public:
    // 对应真实组合成员的精确指针类型。
    typedef std::unique_ptr<NetGatewayClientChannel> NetBudgetManaged::*Type;
};
struct NetManagedBudgetPump
{
public:
    // 对应真实组合成员的精确指针类型。
    typedef void (NetBudgetManaged::*Type)(uint32_t);
};

struct NetManagedBudgetFrame
{
    // 当前实例真实应用握手入站回调。
    typedef bool (NetBudgetManaged::*Type)(uint64_t, const NetInterfaceFrame&);
};
struct NetManagedBudgetReady
{
    // 当前测试实例的精确成员类型。
    typedef void (NetBudgetManaged::*Type)(uint64_t);
};
struct NetManagedBudgetInternalPump
{
    // 当前测试实例的精确成员类型。
    typedef void (NetBudgetManaged::*Type)();
};
struct NetManagedBudgetGeneration
{
    // 当前测试实例的精确成员类型。
    typedef uint64_t NetBudgetManaged::*Type;
};
struct NetManagedBudgetLimit
{
    // 当前测试实例的精确成员类型。
    typedef uint32_t NetBudgetManaged::*Type;
};
struct NetManagedBudgetHandshake
{
    // 当前测试实例的精确成员类型。
    typedef std::unique_ptr<NetInterfaceHandshake> NetBudgetManaged::*Type;
};
struct NetManagedBudgetClosing
{
    // 当前测试实例的精确成员类型。
    typedef bool NetBudgetManaged::*Type;
};

// 测试成员地址的独立登记，不改变生产声明或友元。
template<class Tag> struct NetManagedBudgetRegistry
{
public:
    /** 返回固定成员地址槽
    @return 当前标签的地址槽
    */
    static typename Tag::Type& member();
};
template<class Tag, typename Tag::Type Member> struct NetManagedBudgetMember
{
public:
    // 显式实例化时登记的成员原始地址。
    static const typename Tag::Type m_member;
};
/** 返回已登记的精确成员地址，未登记按测试失败处理
@param [in] tag 成员标签
@return 成员指针
*/
template<class Tag> typename Tag::Type netManagedBudgetMember(Tag tag);

// 业务回调边界的观察者，生命周期覆盖真实组合实例。
class NetManagedBudgetListenerProbe : public NetSenderServiceListener
{
public:
    /** 意外就绪按错误记录
    @param [in] endpoint 未使用
    */
    virtual void onServiceReady(uint64_t endpoint);

    /** 观察未封装的请求
    @param [in] frame,origin 真实交付数据
    @return true消费
    */
    virtual bool onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin);

    /** 意外关闭按错误记录
    @param [in] reason 未使用
    */
    virtual void onServiceClosed(int32_t reason);
};

// 内部通道输出的观察者，借用由真实组合拥有的对象覆盖。
class NetManagedBudgetChannelProbe : public NetGatewayClientChannel
{
public:
    /** 创建不连接的真实业务通道基类
    */
    NetManagedBudgetChannelProbe();

    /** 拒绝本测试不需要的网络连接
    @param [in] address,port,options,listener 运输接口原参数，本夹具不使用也不保存
    @param [out] peer 固定清零
    @return NI_NOT_SUPPORTED
    */
    virtual int32_t connect(const char* address, uint32_t port, const NetInterfaceTlsOptions& options,
        NetTransportListener* listener, uint64_t& peer);

    /** 本测试无异步推进
    @return true
    */
    virtual bool poll();

    /** 接纳 HELLO，或核对携带 NOI2 的真实请求
    @param [in] peer 预期为 1 的内部通道号
    @param [in] frame 仅借用至返回的真实输出帧
    @return NI_OK、NI_INVALID_STATE 或 NI_PROTOCOL_ERROR
    */
    virtual int32_t send(uint64_t peer, const NetInterfaceFrame& frame);

    /** 记录内部通道关闭次数及原因，不发出关闭回调
    @param [in] peer 预期为 1 的内部通道号
    @param [in] reason 记录的实际关闭原因
    */
    virtual void close(uint64_t peer, int32_t reason);

    /** 在协商配置边界推进受控时钟
    @param [in] peer 唯一连接号 1
    @param [in] types,count 借用的压缩类型与数量，本夹具不保存
    @param [in] negotiated 是否启用协商压缩
    @return NI_OK；只计入设置耗时，不模拟压缩算法
    */
    virtual int32_t configureCompression(uint64_t peer, const uint32_t* types, uint32_t count, bool negotiated);

    /** 在紧凑格式配置边界推进受控时钟
    @param [in] peer 唯一连接号 1
    @param [in] enabled 是否启用紧凑格式
    @return NI_OK
    */
    virtual int32_t configureCompact(uint64_t peer, bool enabled);

    /** 结束无异步资源的运输
    */
    virtual void shutdown();
public:
    // 推进阶段：0不推进，1压缩配置，2紧凑格式配置
    uint32_t m_delayStage;
    // 指定阶段推进的单调毫秒数
    uint32_t m_delayMs;
};
#include "NetManagedDeadlineFixture.inl"
#endif