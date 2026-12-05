#pragma once
#include "../../NetGatewayTest/NetGatewayTest/NetTestProcess.h"
#include "NetSender/NetSenderAPI.h"
#include "CSystem/CSystemAPI.h"

// 当前进程接收器的独占测试作用域；先停止接收线程，再允许借用收件箱析构
class SenderPreparedReceiver
{
public:
    /** 注册并启动实际ProcessWork接收器
    @param [in,out] inbox 借用至本作用域析构结束
    */
    explicit SenderPreparedReceiver(NetSenderLocalInbox& inbox);

    /** 停止接收并归还本次注册
    */
    ~SenderPreparedReceiver();

private:
    /** 禁止复制接收器停止职责
    @param [in] other 不可复制的作用域
    */
    SenderPreparedReceiver(const SenderPreparedReceiver& other);

    /** 禁止赋值接收器停止职责
    @param [in] other 不可赋值的作用域
    @return 不提供实现
    */
    SenderPreparedReceiver& operator=(const SenderPreparedReceiver& other);
};

// 独立TLS回显监听者，当前用例不依赖其他TLS测试的连接顺序
class SenderPreparedLocalProbe : public NetSenderLocalListener
{
public:
    /** 初始化单连接观察
    @param [in] pid 唯一允许的对端进程
    */
    explicit SenderPreparedLocalProbe(int32_t pid);
    /** 核对非零连接号、实际对端和唯一ready
    @param [in] peer,pid 本次物理号及对端进程
    */
    void onLocalReady(uint64_t peer, int32_t pid);
    /** 核对完整嵌零正文；服务端通过实际运输回显
    @param [in] peer,frame 当前连接及借用帧
    @return true；错误写入本实例观察结果
    */
    bool onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame);
    /** 核对唯一关闭；主动侧NI_OK，收到无TLS close_notify的END一侧必须报告TLS截断
    @param [in] peer,reason 实际关闭连接及原因
    */
    void onLocalClosed(uint64_t peer, int32_t reason);

public:
    // 服务端借用回显运输；客户端为空
    NetSenderLocal* m_echo;
    // 预期实际进程及已就绪物理连接
    int32_t m_pid;
    uint64_t m_peer;
    // ready、完整帧、closed实际次数
    uint32_t m_ready, m_frames, m_closed;
    // 任何字段或次数错误
    bool m_failed;
};

/** 使用真实子进程验证Local准备的单次消费、延迟TLS副本、零池拒绝及一池握手
@return 实际双向正文、唯一关闭、进程与收件箱回收均正确时0
*/
int SenderPreparedLocal();

/** 在已启动服务端上运行当前准备API及真实TLS回显
@param [in] parent 受控父进程的实际PID
@return 全部客户端断言满足时0
*/
int SenderPreparedLocalChild(int32_t parent);