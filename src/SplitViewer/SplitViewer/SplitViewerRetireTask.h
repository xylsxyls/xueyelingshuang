#pragma once
#include "SplitViewerTaskContext.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"

/** 只回收其他队列的协调任务，最后由main外层回收本队列
*/
class SplitViewerRetireTask : public CTask
{
public:
    /** 捕获请求的强引用，不创建线程或执行工作
    @param [in] context 关闭期仍然存活的队列上下文
    @param [in] retryMs 临时回收失败后的阻塞重试间隔，毫秒，构造时从Config复制
    */
    SplitViewerRetireTask(const std::shared_ptr<SplitViewerTaskContext>& context, uint32_t retryMs);

    /** 执行有限步骤，异常转换为可观察的失败
    */
    void doTask() override;

    /** 回收单个所属线程；仅后台任务或GUI事件循环结束后调用。
    @param [in] id 本调用方拥有的线程ID，0不操作
    @param [in] retryMs 临时失败重试间隔，必须大于0
    */
    static void retireThread(uint32_t id, uint32_t retryMs);

    /** 幂等提出协作停止，不等待或释放共享数据
    */
    void stopTask() override;

private:
    // 整个任务期间保持上下文有效
    std::shared_ptr<SplitViewerTaskContext> m_context;
    // 协调回收为不可中断的清理提交段；记录停止但仍必须完成ID回收
    std::atomic<bool> m_exit;
    // 仅后台清理使用，避免临时失败时忙循环
    uint32_t m_retryMs;
};