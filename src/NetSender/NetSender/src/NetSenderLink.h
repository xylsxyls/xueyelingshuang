#pragma once
#include "NetSenderMacro.h"
#include "NetSenderLocal.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <string>

class NetSenderLinkState;

// ProcessWork只运输NTW3。管理TLS在本适配持有，业务TLS在各逻辑端点持有。
// 宿主拥有ProcessWork收件箱的注册/启动/停止；本类不创建线程或关闭全局IPC。
// 身份及入口参数预校验失败可更正重试；进入底层运输启动后如有失败，请shutdown并为新尝试创建独立实例。
class NetSenderAPI NetSenderLink
{
public:
    /** 借用已经注册的本机收件箱
    @param [in] inbox 生命周期须覆盖本对象
    */
    explicit NetSenderLink(NetSenderLocalInbox& inbox);

    /** 同一执行者收敛所属代次，监听者仍须有效
    */
    ~NetSenderLink();

    /** 启动前配置本层实际连接记录池；底层运输的存储由其自身配置
    @param [in] config 真实槽数及增长策略；由唯一生命周期owner串行调用
    @return NI_OK或配置/内存/状态错误，失败保留旧池
    */
    int32_t configurePeerPool(const LockFreeHashMapPoolConfig& config);

    /** 启动前设置透明IPC层轮询及超时
    @param [in] policy 独立复制到本链路的透明运输
    @return NI_OK或配置、内存、状态错误
    */
    int32_t configureRawPolicy(const NetSenderLocalPolicy& policy);

    /** 启动前配置透明IPC层通道池
    @param [in] config 独立于管理链路的连接记录池
    @return NI_OK或配置、内存、状态错误
    */
    int32_t configureRawPeerPool(const LockFreeHashMapPoolConfig& config);

    /** 启动前配置透明IPC层密文记录的正文池
    @param [in] config 独立于管理协议的输出池
    @return NI_OK或配置、内存、状态错误
    */
    int32_t configureRawOutputPool(const NetBufferPoolConfig& config);

    /** 启动前配置透明IPC层各发送通道的生产者表
    @param [in] config 传给实际ProcessWork通道的配置
    @return NI_OK或配置、内存、状态错误
    */
    int32_t configureRawProducers(const LockFreeMapConfig& config);

    /** 启动前配置每代管理TLS和业务记录的池、密文限额与期限
    @param [in] pools 复制NetInterfaceLink的完整构造配置
    @return NI_OK或配置、内存、状态错误
    */
    int32_t configureLinkPools(const NetInterfaceLinkPools& pools);

    /** 启动前设置本层控制帧、记录和输出的每轮预算与连续背压期限
    @param [in] steps 每个方向每轮步数，默认64，必须为正
    @param [in] backpressureMs 背压期限毫秒，默认5000，必须为正
    @return NI_OK或配置、内存、状态错误
    */
    int32_t configurePoll(uint32_t steps, uint32_t backpressureMs);

    /** 启动前配置透明运输的IPC通知和预映射
    @param [in] options 独立的通知及预映射参数
    @return NI_OK或参数、内存、状态错误
    */
    int32_t configureRawIpcOptions(const NetSenderIpcOptions& options);

    /** 网关本机服务管理监听，服务仍需独立证明，不能仅凭PID注册
    @param [in] options NODE服务端配置及服务授权回调，复制身份材料
    @param [in] listener 借用监听者
    @param [in] maximum 非零启动预热提示，实际通道容量由底层池配置决定
    @return NI_OK或错误
    */
    int32_t listen(const NetInterfaceLinkOptions& options, NetLinkTransportListener* listener, uint32_t maximum = 32);

    /** 端点通过本机透明网关或服务注册入口建立管理TLS
    @param [in] pid 仅为本机运输地址，不作为身份授权
    @param [in] options CLIENT或SERVICE客户端配置
    @param [in] listener 借用监听者
    @param [out] peer 成功为非零代次；此时还未认证就绪
    @return NI_OK或错误
    */
    int32_t connect(int32_t pid, const NetInterfaceLinkOptions& options, NetLinkTransportListener* listener, uint64_t& peer);

    /** 校验并复制客户端配置，不打开远端IPC；成功后本对象只允许一次实际连接尝试
    @param [in] options 客户端身份与期限；必要字节由本对象持有，回调上下文仍借用
    @param [in] listener 借用至shutdown完成
    @return NI_OK已准备；状态或参数错误不创建远端peer
    */
    int32_t prepareConnect(const NetInterfaceLinkOptions& options, NetLinkTransportListener* listener);

    /** 使用已准备的配置创建唯一物理连接；资源失败后应shutdown并新建对象
    @param [in] pid 正数且不是本进程，非法PID不消费准备资格
    @param [out] peer 成功非零，失败清零
    @return NI_OK接纳；未准备、重复或已停止为NI_INVALID_STATE
    */
    int32_t connectPrepared(int32_t pid, uint64_t& peer);

    /** 驱动IPC、管理TLS、期限、心跳及有界回调，禁止重入
    @return 是否启用且未停止
    */
    bool poll();

    /** 排队管理帧。NI_LIMIT_EXCEEDED 表示本帧尚未接纳，应先 poll 再重试。
    管理 CHANNEL_CLOSE 要等待已经接纳的业务记录进入原始运输队列，等待期间本代暂缓接纳新的业务记录。
    @param [in] peer 已认证代次
    @param [in] frame 管理帧，借用至返回
    @return NI_OK或错误
    */
    int32_t sendControl(uint64_t peer, const NetInterfaceFrame& frame);

    /** 排队业务密文，调用者负责通道归属授权。前缀尚待交付时，按 NI_LIMIT_EXCEEDED 重试。
    @param [in] peer 已认证代次
    @param [in] record NTW3业务密文/关闭记录
    @return NI_OK或错误
    */
    int32_t sendRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 复制本次服务注册的公开叶证书，私钥从不由网关下发
    @param [in] peer 服务代次
    @param [out] certificate 成功为PEM，失败清空
    @return NI_READY、NI_NEED_MORE或错误
    */
    int32_t serviceGrant(uint64_t peer, std::string& certificate) const;

    /** 请求关闭，回调在poll或shutdown中唯一交付
    @param [in] peer 代次
    @param [in] reason 原因
    */
    void close(uint64_t peer, int32_t reason = 0);

    /** 停止本实例；宿主随后才可停止ProcessWork回调
    */
    void shutdown();

public:
    /** 查询本层待发数据是否全部交给下层；只由协议执行者调用
    @param [in] peer 当前连接代次
    @return OK全部交付，READY仍有本层待发数据，负数失败；不表示远端收到
    */
    int32_t outputState(uint64_t peer) const;

private:
    /** 禁止复制持有活动协议状态的对象
    @param [in] other 不可复制的实例
    */
    NetSenderLink(const NetSenderLink& other);

    /** 禁止赋值持有活动协议状态的对象
    @param [in] other 不可赋值的实例
    @return 不可调用
    */
    NetSenderLink& operator=(const NetSenderLink& other);
    // 本模块分配的独占本机管理运输状态，析构前收敛下层IPC
    NetSenderLinkState* m_state;
    // 客户端配置已准备但尚未消费唯一物理连接机会；不用于监听或Raw入口。
    bool m_prepared;
};