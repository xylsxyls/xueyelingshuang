#pragma once
#include "CookVoiceService.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "CookStateOwner.h"
#include <map>

/** 预生成任务元数据由状态线程维护，合成完成后通知等待者 */
struct CookVoicePreparedJob
{
    // 本条任务及内容
    std::string m_voiceId;
    std::string m_text;
    std::string m_gender;
    std::string m_status;
    std::string m_message;
    // 排程首播优先级及接纳状态
    bool m_required;
    int32_t m_order;
    bool m_queued;
    int32_t m_priority;
    // 实际生成结果及等待通知
    CookVoiceTtsResult m_result;
    std::atomic<bool> m_terminal;
    Semaphore m_changed;

public:
    /** 初始化为未排队的pending任务 */
    CookVoicePreparedJob();
};

/** 一份排程的语音优先级分组，不持有音频正文 */
struct CookVoicePreparedPlan
{
    // 对应排程及首播/后台任务标识
    std::string m_planId;
    std::vector<std::string> m_requiredVoiceIds;
    std::vector<std::string> m_backgroundVoiceIds;
    // 首播完成后只派发一次后台组
    bool m_backgroundQueued;

public:
    /** 初始化为尚未派发后台组 */
    CookVoicePreparedPlan();
};

/** 语音服务拥有的内存状态，先收敛所有工作任务再释放 */
struct CookVoiceServiceState
{
    // 任务和排程索引仅由此执行者修改
    CookTaskOwner m_owner;
    // 本进程临时文件编号
    std::atomic<uint64_t> m_tempSerial;
    // 任务和排程索引
    std::map<std::string, std::shared_ptr<CookVoicePreparedJob>> m_jobMap;
    std::map<std::string, std::shared_ptr<CookVoicePreparedPlan>> m_planMap;
    // 服务统一创建和回收的任务执行者
    std::vector<uint32_t> m_workerThreadIds;
    size_t m_nextWorkerIndex;
    bool m_workersInitialized;

public:
    /** 初始化为空，构造阶段不创建线程 */
    CookVoiceServiceState();
};

/** 可取消及按优先级抢占的单条语音生成Task */
class CookVoiceGenerateTask : public CTask
{
public:
    /** 只保存任务标识及本次取消对象
    @param [in] voiceId 已登记的语音标识
    */
    CookVoiceGenerateTask(const std::string& voiceId);

    /** 执行本条实际语音生成 */
    virtual void doTask();

    /** 仅请求协作取消 */
    virtual void stopTask();

    /** 优先级抢占后允许重新派发
    @return 允许重新执行
    */
    virtual bool reExecute();



private:
    // 共享业务标识及本次执行状态
    std::string m_voiceId;
    std::shared_ptr<std::atomic<bool>> m_cancelToken;
    std::shared_ptr<std::atomic<bool>> m_requeueToken;
};