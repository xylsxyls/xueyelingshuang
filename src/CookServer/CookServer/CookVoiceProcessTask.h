#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <atomic>
#include <memory>
#include <string>

/** 有限语音控制Task；0解析回调副本、1执行业务、2发送元数据 */
class CookVoiceProcessTask : public CTask
{
public:
    /** 保存必要参数；构造时不合成、不解析、不发送
    @param [in] operation 本地Task类型0至2
    @param [in] body 独占正文
    @param [in] id 工作请求号，其他类型可空
    @param [in] uri 工作路由，其他类型可空
    @param [in] cancelled 工作请求取消，其他类型可空
    */
    CookVoiceProcessTask(int32_t operation, const std::string& body, const std::string& id = "",
        const std::string& uri = "", const std::shared_ptr<std::atomic<bool>>& cancelled = std::shared_ptr<std::atomic<bool>>(), const std::string& grant = "");

    /** 归还队列预算，不释放业务资源或等待 */
    virtual ~CookVoiceProcessTask();

    /** 按本Task类型执行一次并返回 */
    virtual void doTask();

    /** 只置取消，不做清理 */
    virtual void stopTask();

private:
    // 本地类型，不作为网络协议发送
    int32_t m_operation;
    // 只拥有元数据，禁止音频内容
    std::string m_body;
    std::string m_id;
    std::string m_uri;
    std::string m_grant;
    // 本Task的协作停止
    std::atomic<bool> m_exit;
    // 可与本次直接TTS共享；不用于共享的预生成任务
    std::shared_ptr<std::atomic<bool>> m_cancelled;
};