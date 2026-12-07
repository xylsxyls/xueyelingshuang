#pragma once
#include <QtCore/QtGlobal>
#ifdef Q_OS_WIN
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <atomic>
#include <stdint.h>

/** 独立收取Windows低级鼠标通知，避免GUI模态循环或绘制拖延钩子返回。
*/
class SplitViewerNativeHookTask : public CTask
{
public:
    /** 保存有限等待间隔，不在GUI安装原生钩子
    @param [in] pollMs 原生消息循环的最大停止观察间隔
    @param [in] steps 每轮最多消费的原生消息数
    */
    explicit SplitViewerNativeHookTask(uint32_t pollMs, uint32_t steps);
    /** 在所属执行者安装、推进并最终卸载本任务的钩子。 */
    void doTask() override;
    /** 仅标记停止，由原执行者卸载，不能跨线程销毁钩子。 */
    void stopTask() override;

private:
    // 协作停止标志
    std::atomic<bool> m_exit;
    // 空闲有限等待间隔，毫秒
    uint32_t m_pollMs;
    // 每轮消息数硬上限
    uint32_t m_steps;
};
#endif
