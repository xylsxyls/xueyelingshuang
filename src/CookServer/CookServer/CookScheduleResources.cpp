#include "CookScheduleResources.h"
#include <algorithm>
#include <limits.h>
#include <set>

CookStoveReservation::CookStoveReservation() : m_availableSeconds(0)
{
}

bool CookScheduleResources::safeAfter(const CookTask& task, const std::vector<CookStoveReservation>& stoves,
    const std::map<std::string, std::vector<int32_t>>& needs)
{
    bool newHolding = false;
    for (size_t use = 0; use < task.m_stoveStarts.size(); ++use)
    {
        const int32_t stove = task.m_stoveStarts[use];
        if (stoves[stove].m_owner.empty() && std::find(task.m_stoveEnds.begin(), task.m_stoveEnds.end(), stove) == task.m_stoveEnds.end())
        { newHolding = true; break; }
    }
    if (!newHolding) return true;
    std::vector<std::string> owners(stoves.size());
    std::vector<int32_t> consumed(stoves.size(), 0);
    for (size_t index = 1; index < stoves.size(); ++index) owners[index] = stoves[index].m_owner;
    for (size_t index = 0; index < task.m_stoveStarts.size(); ++index)
    {
        const int32_t stove = task.m_stoveStarts[index];
        owners[stove] = task.m_recipeId;
        ++consumed[stove];
    }
    for (size_t index = 0; index < task.m_stoveEnds.size(); ++index) owners[task.m_stoveEnds[index]].clear();
    std::set<std::string> finished;
    bool advanced = true;
    while (advanced)
    {
        advanced = false;
        for (auto recipe = needs.begin(); recipe != needs.end(); ++recipe)
        {
            if (finished.count(recipe->first) != 0) continue;
            bool possible = true;
            for (size_t stove = 1; stove < owners.size(); ++stove)
            {
                const int32_t wanted = recipe->second[stove] - (recipe->first == task.m_recipeId ? consumed[stove] : 0);
                if (wanted > 0 && !owners[stove].empty() && owners[stove] != recipe->first) { possible = false; break; }
            }
            if (!possible) continue;
            finished.insert(recipe->first);
            for (size_t stove = 1; stove < owners.size(); ++stove) if (owners[stove] == recipe->first) owners[stove].clear();
            advanced = true;
        }
    }
    return finished.size() == needs.size();
}

bool CookScheduleResources::run(const std::vector<CookTask>& tasks, int32_t stoveCount,
    std::vector<ScheduledTask>& timeline, std::string& message)
{
    timeline.clear();
    if (stoveCount < 1 || stoveCount > 8 || tasks.size() > 8192) { message = "Invalid cooking resource bounds"; return false; }
    std::vector<CookStoveReservation> stoves(static_cast<size_t>(stoveCount) + 1);
    std::map<std::string, std::vector<int32_t>> needs;
    std::set<std::string> allIds;
    std::vector<int32_t> waiting(tasks.size(), 0), critical(tasks.size(), 0);
    std::map<std::string, int32_t> remainingWait, remainingTotal;
    for (size_t reverse = tasks.size(); reverse > 0; --reverse)
    {
        const CookTask& task = tasks[reverse - 1];
        if (task.m_id.empty() || task.m_recipeId.empty() || !allIds.insert(task.m_id).second ||
            task.m_durationSeconds < 0 || task.m_durationSeconds > 86400)
        { message = "Invalid cooking stage"; return false; }
        remainingTotal[task.m_recipeId] += task.m_durationSeconds;
        if (!task.m_active) remainingWait[task.m_recipeId] += task.m_durationSeconds;
        waiting[reverse - 1] = remainingWait[task.m_recipeId];
        critical[reverse - 1] = remainingTotal[task.m_recipeId];
        auto inserted = needs.insert(std::make_pair(task.m_recipeId, std::vector<int32_t>(stoves.size(), 0)));
        for (size_t use = 0; use < task.m_stoveStarts.size(); ++use)
        {
            const int32_t stove = task.m_stoveStarts[use];
            if (stove < 1 || stove > stoveCount) { message = "Stage uses an unavailable stove"; return false; }
            ++inserted.first->second[stove];
        }
        for (size_t use = 0; use < task.m_stoveEnds.size(); ++use)
            if (task.m_stoveEnds[use] < 1 || task.m_stoveEnds[use] > stoveCount) { message = "Stage releases an unavailable stove"; return false; }
    }
    std::map<std::string, ScheduledTask> done;
    std::map<std::string, int32_t> resources;
    int32_t userAvailable = 0;
    while (timeline.size() < tasks.size())
    {
        size_t best = tasks.size();
        int32_t bestStart = 0;
        for (size_t index = 0; index < tasks.size(); ++index)
        {
            const CookTask& task = tasks[index];
            if (done.count(task.m_id) != 0) continue;
            bool eligible = true;
            int32_t start = task.m_active ? userAvailable : 0;
            for (size_t parent = 0; parent < task.m_dependencies.size(); ++parent)
            {
                const auto dependency = done.find(task.m_dependencies[parent]);
                if (dependency == done.end()) { eligible = false; break; }
                start = (std::max)(start, dependency->second.m_endSeconds);
            }
            if (!eligible) continue;
            if (!task.m_resource.empty()) start = (std::max)(start, resources[task.m_resource]);
            for (size_t use = 0; use < task.m_stoveStarts.size(); ++use)
            {
                const CookStoveReservation& stove = stoves[task.m_stoveStarts[use]];
                if (!stove.m_owner.empty() && stove.m_owner != task.m_recipeId) { eligible = false; break; }
                start = (std::max)(start, stove.m_availableSeconds);
            }
            if (!eligible || !safeAfter(task, stoves, needs)) continue;
            bool choose = best == tasks.size() || start < bestStart;
            if (!choose && start == bestStart)
            {
                const CookTask& previous = tasks[best];
                choose = (!task.m_active && previous.m_active) || (task.m_active == previous.m_active &&
                    (waiting[index] > waiting[best] || (waiting[index] == waiting[best] && critical[index] > critical[best])));
            }
            if (choose) { best = index; bestStart = start; }
        }
        if (best == tasks.size() || bestStart > INT_MAX - tasks[best].m_durationSeconds)
        { message = "步骤依赖或灶台交叉占用无法完成，请检查使用和结束使用设置"; timeline.clear(); return false; }
        ScheduledTask scheduled;
        static_cast<CookTask&>(scheduled) = tasks[best];
        scheduled.m_startSeconds = bestStart;
        scheduled.m_endSeconds = bestStart + scheduled.m_durationSeconds;
        for (size_t use = 0; use < scheduled.m_stoveStarts.size(); ++use)
        {
            CookStoveReservation& stove = stoves[scheduled.m_stoveStarts[use]];
            if (!stove.m_releaseTaskId.empty() && std::find(scheduled.m_dependencies.begin(), scheduled.m_dependencies.end(), stove.m_releaseTaskId) == scheduled.m_dependencies.end())
                scheduled.m_dependencies.push_back(stove.m_releaseTaskId);
            stove.m_owner = scheduled.m_recipeId;
            --needs[scheduled.m_recipeId][scheduled.m_stoveStarts[use]];
        }
        for (size_t use = 0; use < scheduled.m_stoveEnds.size(); ++use)
        {
            CookStoveReservation& stove = stoves[scheduled.m_stoveEnds[use]];
            if (stove.m_owner != scheduled.m_recipeId)
            { message = "步骤结束了其他菜正在使用的灶台"; timeline.clear(); return false; }
            stove.m_owner.clear();
            stove.m_availableSeconds = scheduled.m_endSeconds;
            stove.m_releaseTaskId = scheduled.m_id;
        }
        if (scheduled.m_active) userAvailable = scheduled.m_endSeconds;
        if (!scheduled.m_resource.empty()) resources[scheduled.m_resource] = scheduled.m_endSeconds;
        done[scheduled.m_id] = scheduled;
        timeline.push_back(scheduled);
    }
    std::stable_sort(timeline.begin(), timeline.end(), [](const ScheduledTask& left, const ScheduledTask& right) {
        if (left.m_startSeconds != right.m_startSeconds) return left.m_startSeconds < right.m_startSeconds;
        return left.m_active < right.m_active;
    });
    return true;
}