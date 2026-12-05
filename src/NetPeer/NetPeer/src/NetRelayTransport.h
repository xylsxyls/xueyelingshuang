#pragma once
#include "NetPeerMacro.h"
#include "NetRelayPoolConfig.h"
#include "NetInterface/NetInterfaceAPI.h"

class NetRelayTransportState;

// 回调在poll执行者上，通道建立回调只表示TCP连接，不表示身份已认证。
class NetPeerAPI NetRelayTransportListener
{
public:
    /** 不拥有运输层
    */
    virtual ~NetRelayTransportListener();

    /** TCP连接建立，上层必须完成NTW3协商和管理认证再开放业务路由
    @param [in] peer 当前运输层内不复用的代次
    */
    virtual void onRelayConnected(uint64_t peer) = 0;

    /** 借用完整路由记录，网关不能解密业务记录
    @param [in] peer 当前TCP代次
    @param [in] record 借用至回调结束
    @return true已接纳；false必须无副作用，暂停读并由下次poll重试
    */
    virtual bool onRelayRecord(uint64_t peer, const NetInterfaceTunnelRecord& record) = 0;

    /** 资源回收后的唯一终态
    @param [in] peer 已结束代次
    @param [in] reason 0主动或TCP关闭，负数为错误，TLS认证关闭仍由端点判断
    */
    virtual void onRelayClosed(uint64_t peer, int32_t reason) = 0;
};

// NTW3字节中继，不选择网络实现，不包含TLS密钥或压缩；管理会话与业务端点另用NetInterfaceConnection。
// 同一对象一个执行者，不建线程，不复用已启动实例；停止后重新构造。
class NetPeerAPI NetRelayTransport
{
public:
    /** 创建独占事件循环
    */
    NetRelayTransport();

    /** 使用独立的宿主池和中继池
    @param [in] host 原始字节宿主资源
    @param [in] pools 中继控制和数据资源
    */
    NetRelayTransport(const NetHostPoolConfig& host, const NetRelayPoolConfig& pools);

    /** 收敛所有回调，监听者必须仍存活
    */
    ~NetRelayTransport();

    /** 首次listen/connect前配置输出实际池；与其他调用串行
    @param [in] pools 数据、控制记录及正文配置，复制到每个新连接
    @return NI_OK或配置、内存、状态错误，失败不改变原配置
    */
    int32_t configurePools(const NetRelayPoolConfig& pools);

    /** 监听数值地址；公网监听必须显式指定0.0.0.0或::
    @param [in] address 数值IP
    @param [in] port 0用于本机测试，生产为1至65535
    @param [in] listener 借用至shutdown，不可空
    @param [in] maxPeers 非零预留提示，实际连接存储由宿主池配置控制
    @return NI_OK或底层错误
    */
    int32_t listen(const char* address, uint32_t port, NetRelayTransportListener* listener, uint32_t maxPeers = 64);

    /** 异步连接；TCP 建立期限取本实例的 m_startupMs，默认5000毫秒
    @param [in] address 数值IP，空指针在取得宿主前被拒绝，可更正后重新启动
    @param [in] port 1至65535
    @param [in] listener 借用至shutdown
    @param [out] peer 成功为本代次，否则0
    @return NI_OK或底层错误
    */
    int32_t connect(const char* address, uint32_t port, NetRelayTransportListener* listener, uint64_t& peer);

    /** 推进网络、有界队列和关闭回收，不允许重入
    @return 是否还有监听或连接
    */
    bool poll();

    /** 接纳外层头和密文副本；仅单执行者调用，不等待下层接纳
    两类各用实际记录及正文池，不另设32条或若干分片字节量门槛；共用FIFO
    成功后由poll交给宿主，outputState为OK才表示本层全部交付；不是NetSender的同步send
    @param [in] peer 已建TCP代次
    @param [in] record 一条完整记录，返回后不借用数据
    @return NI_OK接纳、NI_LIMIT_EXCEEDED未接纳可重试、其他负数错误
    */
    int32_t send(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 标记关闭一代TCP，丢弃尚未送出的记录；不自动重放
    @param [in] peer 代次
    @param [in] reason 原因
    */
    void close(uint64_t peer, int32_t reason = 0);

    /** 停止接受和发送，在回调内只请求停止，由外层poll收敛
    */
    void shutdown();

    /** 查询实际监听端口，供动态登记和隔离测试使用
    @return 未监听时0
    */
    uint32_t localPort() const;

public:
    /** 查询本层待发数据是否全部交给下层；只由协议执行者调用
    @param [in] peer 当前连接代次
    @return NI_OK 表示本层待发为空，NI_READY 表示仍有待发；底层已关闭时返回 NI_INVALID_STATE
    */
    int32_t outputState(uint64_t peer) const;

    /** 独占拨号运输停止生产后检查中继队列及实际宿主写完成状态，只在所属执行者调用
    @param [in] peer 活动的拨号代次
    @return NI_OK两层写完，NI_READY仍有待写，未登记宿主查询返回 NI_NOT_SUPPORTED，其他负数表示失效
    */
    int32_t dialOutputState(uint64_t peer) const;

    /** 限制本代后续宿主写入的绝对期限，只允许保持或缩短
    上层先停止接纳新业务；每次提交及合包回退前重验时钟，已交给宿主的字节不撤回。
    @param [in] peer 当前可写代次，须由运输执行者串行调用
    @param [in] deadline 与 NetInterface 单调时钟同基准的非零绝对毫秒，默认不设此限制
    @return NI_OK 已保存，零期限为 NI_INVALID_ARGUMENT，代次非活动为 NI_INVALID_STATE
    */
    int32_t limitOutput(uint64_t peer, uint64_t deadline);

private:
    /** 禁止复制独占运输状态
    @param [in] other 原实例
    */
    NetRelayTransport(const NetRelayTransport& other);

    /** 禁止赋值独占运输状态
    @param [in] other 原实例
    @return 不可调用
    */
    NetRelayTransport& operator=(const NetRelayTransport& other);

private:
    // 独占连接和宿主；析构前先shutdown收敛
    NetRelayTransportState* m_state;
};