#pragma once
#include "CookGatewayModels.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
class CookApiService;

/** 唯一业务调度者；短路由后投递有限Task，不执行数据库、合成或媒体I/O */
class CookGatewayDispatcher : public CTask
{
public:
    /** 工作线程由宿主创建，保持到调度和全部请求完成
    @param [in] api 共享业务入口
    @param [in] queue 有界输入和完成队列
    @param [in] business 同账户保序的业务执行者
    @param [in] voice 独立语音等待执行者
    @param [in] media 独立媒体执行者
    @param [in] plan 独立预计用时计算执行者，不等待封面解码
    */
    CookGatewayDispatcher(CookApiService& api, CookGatewayQueue& queue, const std::vector<uint32_t>& business,
        const std::vector<uint32_t>& voice, const std::vector<uint32_t>& media, const std::vector<uint32_t>& plan);

    /** 等待输入通知，调度后立即处理下一条 */
    virtual void doTask();

    /** 仅置停止并唤醒 */
    virtual void stopTask();

private:
    /** 按请求类型及账户亲和性选择执行者
    @param [in] call 已认证请求
    @return 管理器threadId，0表示无效路由
    */
    uint32_t executor(const CookGatewayCall& call);

    // 宿主保持引用至所有请求收敛
    CookApiService& m_api;
    CookGatewayQueue& m_queue;
    // 固定线程组，不按请求临时创建线程
    std::vector<uint32_t> m_business;
    std::vector<uint32_t> m_voice;
    std::vector<uint32_t> m_media;
    // 只读计算专用执行者
    std::vector<uint32_t> m_plan;
    // 仅调度者修改轮询位置
    size_t m_nextVoice;
    size_t m_nextMedia;
    size_t m_nextPlayback;
    size_t m_nextPoster;
    size_t m_nextPlan;
    // 停止后不复用
    std::atomic<bool> m_exit;
};
