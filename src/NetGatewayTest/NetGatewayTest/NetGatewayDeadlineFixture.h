#pragma once
#include "NetGatewayTestPlatform.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "../../NetInterface/NetInterface/src/NetInterface.h"
#include "../../NetInterface/NetInterface/src/NetInterfaceConnection.h"
// 真实 TLS 返回 READY 前模拟末步计算耗时，协议状态由真实实现产生。
class NetGatewayDeadlineConnection : public NetInterfaceConnection
{
public:
    /** TLS 参数原样转交，不替换加解密或验签
    @param [in] options TLS 配置；身份等借用数据遵循正式连接的寿命约定
    */
    explicit NetGatewayDeadlineConnection(const NetInterfaceTlsOptions& options);

    /** 推进真实 TLS，目标实例就绪时推进外层测试时钟
    @param [in] now 本次推进的单调毫秒
    @return 正式 TLS 推进结果，不改写结果码
    */
    int32_t progress(uint64_t now);
public:
    // 本场景指定的连接；空表示不注入。
    static NetGatewayDeadlineConnection* m_target;
    // 完成真实握手后的时刻。
    static uint64_t m_afterReady;
};
#define NetInterfaceConnection NetGatewayDeadlineConnection
#define NetGatewayClientChannelState NetGatewayDeadlineState
#include "../../NetInterface/NetInterface/src/NetGatewayClientChannelState.h"
#undef NetGatewayClientChannelState
#undef NetInterfaceConnection

// 只用于本测试TU的单调时钟。
class NetGatewayDeadlineClock : public NetInterface
{
public:
    /** 返回受控时间
    @return 当前单调毫秒
    */
    static uint64_t monotonicMilliseconds();
public:
    // 由场景和宿主回调推进。
    static uint64_t m_now;
};

// 只观察实际解密帧；不创建或伪造TLS成功状态。
class NetGatewayDeadlineEvents : public NetTransportListener
{
public:
    /** 初始化观察计数及回调推进时间
    */
    NetGatewayDeadlineEvents();

    /** 记录真实TLS就绪；可在此回调中跨越固定排空期限
    @param [in] peer 当前通道代次
    */
    virtual void onReady(uint64_t peer);

    /** 记录按序收到的真实帧，首次帧回调可推进到边界
    @param [in] peer 当前代次
    @param [in] frame 解密后帧，借用至返回
    @return true接纳
    */
    virtual bool onFrame(uint64_t peer, const NetInterfaceFrame& frame);

    /** 本状态级测试不由外层通道交付终态
    @param [in] peer,reason,detail 回调诊断
    */
    virtual void onClosed(uint64_t peer, int32_t reason, int32_t detail);
public:
    // 实际收到的就绪回调次数。
    uint32_t m_ready;
    // 实际收到的逐帧回调次数。
    uint32_t m_frames;
    // 非法代次、帧顺序或意外关闭的粘性失败。
    bool m_bad;
    // true在onReady推进，否则在第一帧接纳时推进。
    bool m_atReady;
    // 回调返回后的受控时间。
    uint64_t m_after;
    // 非零时拒收此请求号，用于验证首次拒收起点
    uint64_t m_refuseFrame;
    // 后续重试是否允许消费原先拒收的帧
    bool m_acceptRefused;
};
#endif