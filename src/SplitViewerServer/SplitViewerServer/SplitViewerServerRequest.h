#pragma once
#include "NetSender/NetSenderAPI.h"
#include <atomic>
#include <vector>

/** 单帧调度结果；业务线程不持有或调用网络对象。 */
enum SplitViewerServerRequestResult
{
    // 尚未执行，不能当作已完成。
    SPLITVIEWER_SERVER_PENDING,
    // 已验证，可交网络执行者的公共代理继续异步转发。
    SPLITVIEWER_SERVER_FORWARD,
    // 非本服务支持的请求，交网络执行者异步失败响应。
    SPLITVIEWER_SERVER_REJECT,
    // 不支持的非请求或已经取消，仅消费。
    SPLITVIEWER_SERVER_IGNORE
};

/** 拥有借用帧的副本，完成以release/acquire原子标志发布。 */
struct SplitViewerServerRequest
{
    /** 复制原始帧，不解析或执行账户业务。
    @param [in] frame 回调期间借用的原始帧
    @param [in] origin 已认证根来源
    @param [in] generation 所属服务代次
    @param [in] worker 所属业务线程索引
    */
    SplitViewerServerRequest(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin,
        uint64_t generation, size_t worker);
    /** 擦除本实例持有的敏感副本。 */
    ~SplitViewerServerRequest();
    // 除payload指针外完整的原始路由字段；指针始终重绑定到m_payload。
    NetInterfaceFrame m_frame;
    // 认证框架提供的可信来源，禁止客户端正文伪造。
    NetInterfaceOrigin m_origin;
    // 本帧独立持有的字节，发布完成前只有业务执行者可修改。
    std::vector<uint8_t> m_payload;
    // 接纳时服务代次，重连后丢弃。
    uint64_t m_generation;
    // 接纳时单调毫秒数，用于扣除队列时间。
    uint64_t m_receivedMs;
    // 请求固定截止；由业务线程解析后填写。
    uint64_t m_deadlineMs;
    // 业务线程索引，网络执行者据此释放预算。
    size_t m_worker;
    // 有限处理后的分类，由m_done发布。
    SplitViewerServerRequestResult m_result;
    // 已超产品正文预算，仅持有路由元数据，业务Task异步拒绝而不关整服务
    bool m_rejectOnly;
    // 只在网络执行者消费，用于先到取消。
    bool m_drop;
    // 真正处理完成，写前全部字段已经发布。
    std::atomic<bool> m_done;
};