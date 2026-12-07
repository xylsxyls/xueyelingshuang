#pragma once
#include "SplitViewerServerRequest.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <atomic>
#include <memory>

/** 仅测试工具使用的内部0字节回显任务；不实现账号、令牌、题目或VIP规则
*/
class SplitViewerServerTestEchoTask : public CTask
{
public:
    /** 借用拥有帧副本的测试请求
    @param [in] request 本模块持有的可信路由及字节
    */
    explicit SplitViewerServerTestEchoTask(const std::shared_ptr<SplitViewerServerRequest>& request);

    /** 校验真实RPC并生成回显响应，网络回调不执行此逻辑
    */
    void doTask() override;

    /** 只置停止标志
    */
    void stopTask() override;

    // 帧及发布终态，由网络owner在done之后读取
    std::shared_ptr<SplitViewerServerRequest> m_request;
    // 编码后的响应归本模块
    std::vector<uint8_t> m_response;
    // 有界延后发出时刻，不阻塞业务执行者
    uint64_t m_readyAt;

private:
    // 协作停止标志
    std::atomic<bool> m_exit;
};