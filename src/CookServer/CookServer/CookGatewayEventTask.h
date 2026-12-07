#pragma once
#include "CookGatewayModels.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
class CookGatewayNetwork;

/** 回调参数的有限Task，借用帧在构造时复制；只在网络执行者处理协议状态 */
class CookGatewayEventTask : public CTask, public std::enable_shared_from_this<CookGatewayEventTask>
{
public:
    /** 创建帧事件并复制借用正文
    @param [in] owner 网络所有者，保持到本事件完成
    @param [in] frame 借用到回调返回的帧
    @param [in] origin 可信来源
    */
    CookGatewayEventTask(const std::shared_ptr<CookGatewayNetwork>& owner,
        const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin, uint64_t connection);

    /** 创建连接状态事件
    @param [in] owner 网络所有者
    @param [in] endpoint 非零为就绪，0为关闭
    */
    CookGatewayEventTask(const std::shared_ptr<CookGatewayNetwork>& owner, uint64_t endpoint, uint64_t connection);

    /** 清除复制的认证正文 */
    virtual ~CookGatewayEventTask();

    /** 在回调外处理协议；背压时保留唯一事件稍后重投 */
    virtual void doTask();

    /** 只通知协作取消 */
    virtual void stopTask();

private:
    // 网络和事件由宿主协议收敛后统一回收
    std::shared_ptr<CookGatewayNetwork> m_owner;
    // 帧字段及来源是本事件独占副本
    NetInterfaceFrame m_frame;
    NetInterfaceOrigin m_origin;
    std::vector<uint8_t> m_payload;
    // 状态事件和帧事件的区别
    bool m_isFrame;
    // ready端点；0表示closed
    uint64_t m_endpoint;
    // 接收时刻，异步派发不能延长原请求期限
    uint64_t m_receivedAt;
    // 物理连接代次；旧连接的排队帧不能进入新服务
    uint64_t m_connection;
    // Task停止后不复用
    std::atomic<bool> m_exit;
};