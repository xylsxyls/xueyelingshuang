#pragma once
#include "NetGatewayTestPlatform.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "../../NetInterface/NetInterface/src/NetSenderSubmission.h"
#include "../../NetInterface/NetInterface/src/NetSenderSubmissionState.h"
#include "../../NetInterface/NetInterface/src/NetClientSession.h"
#include "../../NetInterface/NetInterface/src/NetSessionState.h"
#include <stdexcept>

// 只向已有公开双参数结算接口提供受控时间；其他提交算法来自真实SDK。
class NetDeadlineSubmission : public NetSenderSubmission
{
public:
    /** 按真实队列算法在本场景时间结算
    @param [in] output 下游真实输出状态
    */
    void advanceSynchronous(int32_t output);
public:
    // 仅由单场景拥有的观察时刻，不影响全局SDK时钟。
    static uint64_t m_now;
};

#define NetSenderSubmission NetDeadlineSubmission
#define NetSenderDispatch NetDeadlineDispatch
#include "../../NetInterface/NetInterface/src/NetSenderDispatch.h"
#undef NetSenderDispatch
#undef NetSenderSubmission

// 异常路径也先终止真实会话，再释放测试监听者和运输。
class NetDispatchDeadlineCleanup
{
public:
    /** 借用当前分派器
    @param [in,out] dispatch 活到本守卫销毁
    */
    explicit NetDispatchDeadlineCleanup(NetDeadlineDispatch& dispatch);

    /** 在监听者仍有效时收敛当前连接
    */
    ~NetDispatchDeadlineCleanup();
private:
    /** 禁止复制清理责任
    @param [in] other 不可复制的守卫
    */
    NetDispatchDeadlineCleanup(const NetDispatchDeadlineCleanup& other) = delete;

    /** 禁止覆盖清理责任
    @param [in] other 不可赋值的守卫
    @return 本操作已禁用
    */
    NetDispatchDeadlineCleanup& operator=(const NetDispatchDeadlineCleanup& other) = delete;

private:
    // 不拥有，寿命由调用场景保证
    NetDeadlineDispatch& m_dispatch;
};

// 区分真实会话状态的白盒定位符
struct NetDispatchDeadlineSessionTag
{
    typedef NetSessionState* NetSession::*Type;
};

// 只读访问测试自有票据的原截止时间，不改变其状态。
struct NetDispatchDeadlineStateTag
{
    typedef NetSenderSubmissionState* NetSenderSubmission::*Type;
};
// 测试标签各自拥有成员定位槽，不改变生产类的可见性或布局
template<class Tag>
class NetDispatchDeadlineSlot
{
public:
    /** 获取本标签的定位槽，函数局部初始化避免跨翻译单元初始化顺序依赖
    @return 测试拥有的成员指针引用，显式登记前为空
    */
    static typename Tag::Type& value();
};

// 显式实例化只登记编译期指定的成员地址，不创建或修改生产对象
template<class Tag, typename Tag::Type Member>
class NetDispatchDeadlineBind
{
public:
    // 显式实例化时登记的成员地址，使用者仍须自行保证被测对象寿命
    static const typename Tag::Type m_member;
};

/** 返回已经登记的白盒成员定位符，未登记时抛出可报告的测试失败
@param [in] tag 区分目标成员的无状态标签
@return 成员指针，不转移被测对象或其状态的所有权
*/
template<class Tag>
typename Tag::Type netDispatchDeadlineState(Tag tag);

// 通过真实应用握手接入，业务帧接纳后先留在宿主队列，下一poll才实际排空。
class NetDispatchDeadlineWire : public NetClientChannel
{
public:
    /** 创建独立服务端握手
    @param [in] options 服务端握手参数
    */
    explicit NetDispatchDeadlineWire(const NetInterfaceHandshakeOptions& options);

    /** 建立内存测试连接并借用观察者至 shutdown
    @param [in] address,port,options 公开接口参数，本夹具不发起真实网络拨号
    @param [in] listener 非空，寿命覆盖 shutdown 的观察者
    @param [out] peer 成功置 1，失败置 0
    @return NI_OK；观察者为空或已有连接为 NI_INVALID_STATE
    */
    virtual int32_t connect(const char* address, uint32_t port, const NetInterfaceTlsOptions& options,
        NetTransportListener* listener, uint64_t& peer);

    /** 先处理关闭，再交付真实握手输出或排空业务队列
    @return 关闭或无观察者为 false，其余为 true
    */
    virtual bool poll();

    /** 交给真实握手，或将一条业务帧留在测试宿主队列
    @param [in] peer 唯一连接号 1
    @param [in] frame 借用至返回的握手、请求、数据或取消帧
    @return NI_OK 表示接纳，业务队列已占用为 NI_LIMIT_EXCEEDED，其他错误原样返回
    */
    virtual int32_t send(uint64_t peer, const NetInterfaceFrame& frame);

    /** 保存关闭请求并丢弃待发后缀
    @param [in] peer,reason 当前代次与原因
    */
    virtual void close(uint64_t peer, int32_t reason);

    /** 解除观察者借用并交付唯一终态
    */
    virtual void shutdown();

    /** 查询测试宿主队列是否排空
    @param [in] peer 唯一连接号 1
    @return 队列非空为 NI_READY，已排空为 NI_OK，连接失效为 NI_INVALID_STATE
    */
    virtual int32_t outputState(uint64_t peer) const;
public:
    // 真实服务端应用握手，不手动改成功标志。
    NetInterfaceHandshake m_handshake;
    // 借用会话运输监听者，shutdown后为空。
    NetTransportListener* m_listener;
    // 是否已报告宿主连接就绪。
    bool m_announced;
    // 是否已请求关闭，等待当前发送收束。
    bool m_closing;
    // 是否仍有待排空的业务记录。
    bool m_pending;
    // 保存首个关闭原因。
    int32_t m_reason;
    // 实际业务接纳数，独立于提交返回值。
    uint32_t m_accepted;
    // 实际业务排空数。
    uint32_t m_drained;
    // 业务接纳回调返回时的单调时间。
    uint64_t m_after;
};

// 独立观察真实会话就绪与关闭，无状态注入。
class NetDispatchDeadlineEvents : public NetSessionListener
{
public:
    /** 初始化全部计数
    */
    NetDispatchDeadlineEvents();

    /** 记录真实就绪
    @param [in] generation,requests,chunk 会话身份和能力
    */
    virtual void onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk);

    /** 接收但不计为同步交付证据的 RPC 结果
    @param [in] generation,id,product,type,status 会话代次、请求及结果元信息
    @param [in] bytes,size 仅回调期间借用的正文及长度，本观察器不保存
    */
    virtual void onSessionResult(uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* bytes, uint32_t size);

    /** 记录本场景不应收到的业务输入
    @param [in] generation 输入所属会话代次
    @param [in] frame 仅借用至返回的真实业务帧
    @return true 消费输入，同时保存失败标志
    */
    virtual bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame);

    /** 记录收敛次数
    @param [in] generation,reason,detail 会话终态
    */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);
public:
    // 实际收到的会话就绪次数。
    uint32_t m_ready;
    // 实际收到的会话关闭次数。
    uint32_t m_closed;
    // 不符合该场景身份或输入契约的粘性错误。
    bool m_bad;
};
#include "NetDispatchDeadlineFixture.inl"
#endif