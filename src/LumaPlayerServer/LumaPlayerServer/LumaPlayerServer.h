#pragma once
#include "NetSender/NetSenderAPI.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <atomic>
#include <string>
#include "CorrespondParam/CorrespondParamAPI.h"

const uint32_t LUMA_PLAYER_PRODUCT = PROJECT_LUMA_PLAYER;

/** 唯一网络执行者拥有服务及代理；串行回调只校验/转发，耗时业务另投CTask
*/
class LumaPlayerServiceTask : public CTask, private NetSenderServiceListener
{
public:
    /** 记录网关选择，不执行发现或网络操作
    @param [in] gatewayPid 0自动发现，正数限定到指定PID
    @param [in] lowMemory 是否使用小内存接收配置
    */
    LumaPlayerServiceTask(int32_t gatewayPid, bool lowMemory);

    /** 注册无锁事件等待宿主，在启动服务线程前调用。
    @return NI_OK 表示成功
    */
    static int32_t configureExecution();

    /** 唯一执行者推进服务和代理；停止后清理所有借用回调
    */
    virtual void doTask();

    /** 合作停止，不在管理器回调中等待网络或释放对象
    */
    virtual void stopTask();

    /** 查询服务回调与接收生命周期是否全部收敛
    @return true表示工作完成，可以由外层注销线程
    */
    bool done() const;

    /** 查询服务任务结果
    @return NI_OK或失败码；断线重连本身不等同于任务失败
    */
    int32_t error() const;

    /** 判断客户端请求能否交给产品内的账号代理
    @param [in] operation 网关交付的操作编号
    @return true表示账号服务接受的请求类型
    */
    static bool isAccountRequest(uint32_t operation);

private:
    /** 注册完成通知，仅记录就绪诊断
    @param [in] endpoint 已认证服务端点
    */
    virtual void onServiceReady(uint64_t endpoint);

    /** 校验类型后交公共代理，不在回调中执行账号或媒体业务
    @param [in] frame 框架借用的完整请求，返回后不保留地址
    @param [in] origin 网关认证来源，不采信客户端伪造字段
    @return false表示背压未接纳，框架稍后重新交付
    */
    virtual bool onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin);

    /** 标记代次结束，poll返回后才销毁本代对象
    @param [in] reason 关闭原因
    */
    virtual void onServiceClosed(int32_t reason);

private:
    // 初始化时指定的本机网关PID，0自动发现
    int32_t m_gatewayPid;
    // 本次启动选定的进程通信内存配置
    bool m_lowMemory;
    // 外层合作停止意图
    std::atomic<bool> m_stop;
    // 收尾完成的发布标志
    std::atomic<bool> m_done;
    // 任务最终错误码
    std::atomic<int32_t> m_error;
    // 仅服务Task读写，回调只标记，poll返回后回收
    bool m_generationClosed;
    // 框架提供的有界无锁IPC收件箱，存活覆盖接收回调
    NetSenderLocalInbox m_inbox;
    // 当前代次服务连接，唯一执行者拥有
    std::unique_ptr<NetSenderService> m_service;
    // 当前代次账户请求代理，存活不超过service
    std::unique_ptr<NetSenderServiceProxy> m_proxy;
};