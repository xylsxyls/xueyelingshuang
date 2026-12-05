#pragma once
#include "NetClientResourceConfig.h"
#include "NetSender/NetSenderAPI.h"
#include "NetWork/NetWorkAPI.h"
#include <map>
#include <memory>
#include <string>
#include <vector>

typedef NetGatewayAddress NetClientGatewayAddress;

class NetClientOpaqueGatewayPeer;

// NTW3业务流完全透传；另有独立CLIENT管理连接发现地址，不持有业务TLS密钥。
class NetClientOpaqueGateway : private NetSenderLocalRawListener
{
public:
    /** 创建未启用透明网关
    @param [in] config 本实例的发现、透明中继和本地 IPC 资源，构造时复制
    @param [in] common 未指定位置模板时借用的公共桥模板，须存活至网关析构；空指针沿用进程登记值
    */
    explicit NetClientOpaqueGateway(const NetClientRelayConfig& config = NetClientRelayConfig(), const NetWorkHostPools* common = nullptr);

    /** 同一执行者收敛TCP、IPC及旧ProcessWork回调
    停止暂因登记额度受阻时等待重试，确保收件箱不早于借用回调销毁；永久阻塞可延长析构。
    */
    ~NetClientOpaqueGateway();

    /** 首次启动前替换实际连接对象池
    @param [in] config 物理槽配置，失败保持原池
    @return NI_OK或状态、内存、配置错误
    */
    int32_t configurePeerPool(const LockFreeHashMapPoolConfig& config);

    /** 注册本机收件箱并配置数值入口种子，不建立假就绪业务会话
    @param [in] addresses 非空数值地址候选列表，数量由实际存储决定，端点仍用内置CA验证身份
    @param [in] cachePath 本地目录缓存路径，空字符串禁用持久化
    @return NI_OK或错误
    */
    int32_t init(const std::vector<NetClientGatewayAddress>& addresses, const std::string& cachePath = std::string());

    /** 驱动本机/远端窗口，不重放失败连接中的任何记录
    @return 是否仍启用
    */
    bool poll();

    /** 停止所有所属资源
    */
    void shutdown();

    /** 将所属端点收到的完整记录直接交给本机运输，不复制额外正文
    @param [in] local 本机连接代次
    @param [in] record 仅借用到调用返回，接纳后由运输保存
    @return 本机运输的接纳、背压或错误码
    */
    int32_t sendLocalRecord(uint64_t local, const NetInterfaceTunnelRecord& record);

    /** 查询所属端点的本机输出，沿用运输的代次检查
    @param [in] local 本机连接代次
    @return NI_OK 已交付、NI_READY 待交付或运输错误
    */
    int32_t localOutputState(uint64_t local) const;

    /** 为所属端点提交本机关闭意图，通知仍由本机运输延后交付
    @param [in] local 本机连接代次
    @param [in] reason 原运输错误
    */
    void closeLocal(uint64_t local, int32_t reason);

    /** 所属端点在远端关闭回调中报告首次终态，仅由同一执行者调用
    @param [in] local 本机代次
    @param [in] reason 原因
    */
    void remoteClosed(uint64_t local, int32_t reason);

private:
    /** 为本机新代次选择入口并创建独立TCP运输
    @param [in] peer 本机运输代次
    @param [in] pid 下层PID，仅寻址，不作为授权
    */
    virtual void onRawLocalReady(uint64_t peer, int32_t pid);

    /** 将本机完整透明记录提交给对应远端运输
    @param [in] peer 本机运输代次
    @param [in] record 回调期间借用，接纳后下层持有副本
    @return false表示远端尚未就绪或有界背压，true表示已消费或关闭该代
    */
    virtual bool onRawLocalRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 本机代次终止后等候对应TCP排空已接纳输出，回调退出后由poll回收
    @param [in] peer 本机运输代次
    @param [in] reason 下层终态原因
    */
    virtual void onRawLocalClosed(uint64_t peer, int32_t reason);

    /** 在运输推进前后结算剩余输出；到期优先于输出完成，保留首次截止并拒绝后续输入
    @param [in,out] peer 对应本机与远端的连接
    */
    void drain(NetClientOpaqueGatewayPeer& peer);

    /** 禁止复制包含活动运输与回调地址的网关
    @param [in] other 不可复制的源对象
    */
    NetClientOpaqueGateway(const NetClientOpaqueGateway& other);

    /** 禁止赋值活动网关
    @param [in] other 不可赋值的源对象
    @return 不可调用
    */
    NetClientOpaqueGateway& operator=(const NetClientOpaqueGateway& other);

private:
    // 透明连接的独立配置，每个端点只借用到各自的运输构造完成。
    NetClientRelayConfig m_config;
    // 指向拥有本实例的任务配置，空指针使用进程已登记模板。
    const NetWorkHostPools* m_commonHostPools;
    // ProcessWork回调收件箱，停止接收并收敛回调后才销毁
    NetSenderLocalInbox m_inbox;
    // 借用收件箱的本机透明记录运输，不解密业务TLS
    NetSenderLocal m_local;
    // 独占的可信入口发现与缓存管理，只由本执行者推进
    NetGatewayDiscovery m_discovery;
    // 实际连接对象池，覆盖关闭回调及远端运输析构
    std::unique_ptr<NetObjectPool<NetClientOpaqueGatewayPeer>> m_peerPool;
    // 本机代次到独占远端运输，每个业务端点独立TLS字节流
    std::map<uint64_t, NetObjectReference<NetClientOpaqueGatewayPeer>> m_peers;
    // 已登记本对象的ProcessWork回调，shutdown清理登记及随后取得的接收资源
    bool m_receiving;
    // 本机监听已成功启用，可由poll推进
    bool m_started;
    // 停止只提交一次，后续poll仅收敛目录缓存后台工作
    bool m_stopping;
};