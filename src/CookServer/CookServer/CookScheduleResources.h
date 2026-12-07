#pragma once
#include "CookModels.h"
#include <map>

/** 每个实际灶台的当前持有者与最后一个明确释放点 */
struct CookStoveReservation
{
    /** 初始化为空闲灶台 */
    CookStoveReservation();
    std::string m_owner;
    std::string m_releaseTaskId;
    int32_t m_availableSeconds;
};

/** 有界的单厨师、多灶台阶段调度，不访问数据库或网络 */
class CookScheduleResources
{
public:
    /** 计算阶段时间及灶台转交依赖，保留每道菜的前后链
    @param [in] tasks 已展开且身份唯一的阶段
    @param [in] stoveCount 实际灶台总数
    @param [out] timeline 完整结果，失败时清空
    @param [out] message 不可调度或数据无效说明
    @return 完整排程成功
    */
    static bool run(const std::vector<CookTask>& tasks, int32_t stoveCount,
        std::vector<ScheduledTask>& timeline, std::string& message);
private:
    /** 试取得及释放灶台后检查所有菜最终可完成，拒绝交叉持有造成的死锁
    @param [in] task 候选阶段
    @param [in] stoves 调度至今的灶台所有者
    @param [in] needs 各菜未调度阶段对灶台的使用计数
    @return 存在安全的完成次序
    */
    static bool safeAfter(const CookTask& task, const std::vector<CookStoveReservation>& stoves,
        const std::map<std::string, std::vector<int32_t>>& needs);
};