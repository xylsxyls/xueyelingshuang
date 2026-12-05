#pragma once
#include "NetInterface/NetInterface.h"
#include <vector>
#include <memory>

// 隔离运输，使用真实NI握手及RPC；不作为TLS互通证据
class NetSenderDispatchTestChannel : public NetClientChannel
{
public:
    /** 创建独占服务端握手，不创建网络
    @param [in] options 合法服务端能力、nonce及期限
    */
    explicit NetSenderDispatchTestChannel(const NetInterfaceHandshakeOptions& options);

    /** 先收敛借用监听者
    */
    virtual ~NetSenderDispatchTestChannel();

    /** 接纳单次Mock连接，事件仅在poll/shutdown交付
    @param [in] address 未使用
    @param [in] port 未使用
    @param [in] options 已由共用会话验证的配置
    @param [in] listener 借用至shutdown
    @param [out] peer 成功为1，失败0
    @return OK或INVALID_STATE
    */
    virtual int32_t connect(const char* address, uint32_t port, const NetInterfaceTlsOptions& options,
        NetTransportListener* listener, uint64_t& peer);

    /** 交付原始ready和共享握手输出
    @return 是否仍有借用连接
    */
    virtual bool poll();

    /** 将握手帧交给已有服务端握手，不实现另一套协议
    @param [in] peer 当前1
    @param [in] frame 借用完整帧
    @return 共用握手接纳结果
    */
    virtual int32_t send(uint64_t peer, const NetInterfaceFrame& frame);

    /** 标记关闭，下一poll交付
    @param [in] peer 当前1
    @param [in] reason 首个NI原因
    */
    virtual void close(uint64_t peer, int32_t reason);

    /** 收敛一次终态并解除借用
    */
    virtual void shutdown();

    /** 假宿主在send返回前已复制接纳全部输出，待回调响应不属于输出后缀
    @param [in] peer 本测试固定为1
    @return OK已交付，否则INVALID_STATE
    */
    virtual int32_t outputState(uint64_t peer) const;

private:
    /** 禁止复制独占握手
    @param [in] other 原通道
    */
    NetSenderDispatchTestChannel(const NetSenderDispatchTestChannel& other);

    /** 禁止复制借用
    @param [in] other 原通道
    @return 不可调用
    */
    NetSenderDispatchTestChannel& operator=(const NetSenderDispatchTestChannel& other);

private:
public:
    // 已交付的真实NI请求号，按进入通道顺序
    std::vector<uint64_t> m_requests;
    // 已复制的请求首字节，用于验证借用期
    std::vector<uint8_t> m_bytes;
    // 回包及其独占体，仅单执行者访问
    NetInterfaceFrame m_reply;
    // 本用例拥有的独立预期正文，用于逐字节核对传输结果
    std::vector<uint8_t> m_payload;
private:
    // 既有服务端握手算法
    std::unique_ptr<NetInterfaceHandshake> m_handshake;
    // 借用的客户端帧观察者
    NetTransportListener* m_listener;
    // 原始就绪是否已交付
    bool m_announced;
    // 是否请求关闭
    bool m_closing;
    // 首个关闭原因
    int32_t m_reason;
};