#include "CookScheduleSteps.h"
#include "CookStepSettingsCodec.h"
#include "CookServerHelper.h"
#include <algorithm>
#include <map>
#include <set>

bool CookScheduleSteps::expand(const std::vector<CookTask>& original, int32_t stoveCount,
    std::vector<CookTask>& expanded, std::string& message)
{
    expanded.clear();
    if (stoveCount < 1 || stoveCount > 8 || original.size() > 4096)
    { message = "灶台数量须为1至8，排程最多4096个步骤"; return false; }
    std::vector<CookTask> tasks = original;
    std::map<std::string, std::set<int32_t>> held;
    std::map<std::string, size_t> last;
    std::set<std::string> ids;
    for (size_t index = 0; index < tasks.size(); ++index)
    {
        CookTask& task = tasks[index];
        if (task.m_id.empty() || task.m_recipeId.empty() || !ids.insert(task.m_id).second ||
            task.m_durationSeconds < 0 || task.m_durationSeconds > 86400 || !CookStepSettingsCodec::normalize(task, message))
        { if (message.empty()) message = "步骤身份或时长无效"; return false; }
        static_cast<CookStepSettings&>(task) = CookStepSettingsCodec::effective(task);
        task.m_stovesExplicit = true;
        if (task.m_resource == "stove") task.m_resource.clear();
        std::set<int32_t>& occupied = held[task.m_recipeId];
        for (size_t stove = 0; stove < task.m_stoveStarts.size(); ++stove)
        {
            const int32_t number = task.m_stoveStarts[stove];
            if (number < 1 || number > stoveCount)
            { message = CookServerHelper::joinJsonUtf8Text(task.m_title, "需要使用灶台") + std::to_string(number) + CookServerHelper::textToJsonUtf8("，请调整灶台数量或步骤设置"); return false; }
            occupied.insert(number);
        }
        for (size_t stove = 0; stove < task.m_stoveEnds.size(); ++stove)
        {
            if (occupied.erase(task.m_stoveEnds[stove]) == 0)
            { message = CookServerHelper::joinJsonUtf8Text(task.m_title, "结束了尚未使用的灶台"); return false; }
        }
        last[task.m_recipeId] = index;
    }
    // A completed dish cannot leave a physical burner permanently reserved.
    // Explicit earlier releases still determine the precise reusable interval.
    for (auto recipe = held.begin(); recipe != held.end(); ++recipe)
    {
        CookTask& finish = tasks[last[recipe->first]];
        finish.m_stoveEnds.insert(finish.m_stoveEnds.end(), recipe->second.begin(), recipe->second.end());
        std::sort(finish.m_stoveEnds.begin(), finish.m_stoveEnds.end());
        finish.m_stoveEnds.erase(std::unique(finish.m_stoveEnds.begin(), finish.m_stoveEnds.end()), finish.m_stoveEnds.end());
    }
    std::map<std::string, std::string> previous;
    for (size_t index = 0; index < tasks.size(); ++index)
    {
        CookTask task = tasks[index];
        task.m_sourceTaskId = task.m_id;
        // Visible per-dish order is authoritative. Earlier DAG prerequisites
        // are already implied by this chain, and independent late waits must
        // no longer jump ahead of preceding operations.
        task.m_dependencies.clear();
        if (!previous[task.m_recipeId].empty()) task.m_dependencies.push_back(previous[task.m_recipeId]);
        previous[task.m_recipeId] = task.m_id;
        if (!task.m_active)
        {
            CookTask prepare = task;
            prepare.m_id += "~prepare";
            if (!ids.insert(prepare.m_id).second) { message = "步骤准备阶段标识冲突"; expanded.clear(); return false; }
            prepare.m_phase = "prepare";
            prepare.m_durationSeconds = task.m_preparationSeconds;
            prepare.m_preparationSeconds = 0;
            prepare.m_active = true;
            prepare.m_manualSkippable = true;
            prepare.m_canPause = true;
            prepare.m_continuesDuringPause = false;
            prepare.m_canLeaveKitchen = false;
            prepare.m_stoveEnds.clear();
            expanded.push_back(prepare);
            task.m_phase = "wait";
            task.m_preparationSeconds = 0;
            task.m_stoveStarts.clear();
            task.m_voiceText.clear();
            task.m_dependencies.assign(1, prepare.m_id);
        }
        else task.m_phase = "action";
        expanded.push_back(task);
    }
    return true;
}