#pragma once
#include "CookModels.h"

/** 按菜谱可见顺序展开前台准备和后台等待，不让旧DAG分支提前执行 */
class CookScheduleSteps
{
public:
    /** 生成有限的阶段序列
    @param [in] original 按菜谱各自顺序排列的原始步骤
    @param [in] stoveCount 用户实际灶台数量，1至8
    @param [out] expanded 阶段步骤；sourceTaskId保持原步骤身份
    @param [out] message 不合法时长、灶台或身份说明
    @return 所有步骤可安全展开
    */
    static bool expand(const std::vector<CookTask>& original, int32_t stoveCount,
        std::vector<CookTask>& expanded, std::string& message);
};