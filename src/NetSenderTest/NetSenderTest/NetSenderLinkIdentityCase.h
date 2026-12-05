#pragma once
#include "NetSenderLinkOrderCase.h"

// 在已认证的双进程用例中观察配置副本和真实关闭回调，不输出任何密钥字节。
class NetSenderLinkIdentityCase : public NetSenderLinkOrderCase
{
public:
    /** 初始不拦截关闭回调
    */
    NetSenderLinkIdentityCase();

    /** 先确认正在监听的宿主凭据已复制，再核对复用收件箱导致的启动失败
    @param [in,out] link,inbox 正在监听的链路及其收件箱
    @param [in,out] identity 隔离测试节点身份
    @param [in] parent 仍持有接收器的父进程 PID
    */
    void verifyStarts(NetSenderLink& link, NetSenderLocalInbox& inbox, NetInterfaceLinkTestIdentity& identity, int32_t parent);

    /** 在真实关闭回调内再次停止并抛出异常，观察外层停止收敛
    */
    void verifyStop();

    /** 记录回调内外两阶段停止
    @param [in] peer 当前运输连接代次
    @param [in] reason 当前连接关闭原因
    */
    virtual void onLinkClosed(uint64_t peer, int32_t reason);
private:
    // 关闭回调期间借用的实际监听链路
    NetSenderLink* m_live;
    // 已观察的关闭回调次数
    unsigned m_closeCalls;
    // 是否观察到回调退出后才清理私钥
    bool m_deferred;
    // 启动失败后的身份清理结果
    bool m_startClean;
};