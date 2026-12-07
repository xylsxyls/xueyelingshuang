#include "CookSchedule.h"
#include "CookScheduleSteps.h"
#include "CookScheduleResources.h"
#include "CookCatalog.h"
#include "Config.h"
#include "LogManager/LogManagerAPI.h"
#include <algorithm>
#include <functional>
#include <map>
#include <set>

bool CookSchedule::dependenciesDone(const CookTask& task, const std::map<std::string, ScheduledTask>& done)
{
	for (size_t i = 0; i < task.m_dependencies.size(); ++i)
	{
		if (done.find(task.m_dependencies[i]) == done.end())
		{
			return false;
		}
	}
	return true;
}

int32_t CookSchedule::dependenciesEnd(const CookTask& task, const std::map<std::string, ScheduledTask>& done)
{
	int32_t result = 0;
	for (size_t i = 0; i < task.m_dependencies.size(); ++i)
	{
		std::map<std::string, ScheduledTask>::const_iterator it = done.find(task.m_dependencies[i]);
		if (it != done.end())
		{
			result = std::max(result, it->second.m_endSeconds);
		}
	}
	return result;
}

bool CookSchedule::isFreeBackgroundWait(const CookTask& task)
{
	if (task.m_active)
	{
		return false;
	}
	if (task.m_backgroundWaitMode == "free" &&
	    task.m_safetyLevel != "attention" && task.m_safetyLevel != "danger")
	{
		return true;
	}
	if (task.m_backgroundWaitMode == "watch")
	{
		return false;
	}
	return task.m_canLeaveKitchen && task.m_safetyLevel != "attention" && task.m_safetyLevel != "danger";
}

bool CookSchedule::gapCanBeFree(const std::vector<ScheduledTask>& timeline, int32_t gapStart, int32_t gapEnd)
{
	bool hasLeaveWindow = false;
	bool hasAttentionWait = false;
	for (size_t i = 0; i < timeline.size(); ++i)
	{
		const ScheduledTask& task = timeline[i];
		if (task.m_active)
		{
			continue;
		}
		if (task.m_startSeconds < gapEnd && task.m_endSeconds > gapStart)
		{
			if (CookSchedule::isFreeBackgroundWait(task))
			{
				hasLeaveWindow = true;
			}
			else
			{
				hasAttentionWait = true;
			}
		}
	}
	return gapEnd - gapStart >= g_config.m_freeBlockMinimumSeconds && hasLeaveWindow && !hasAttentionWait;
}

void CookSchedule::addGapSegment(PlanResult& plan,
                                 const std::vector<ScheduledTask>& timeline,
                                 int32_t gapStart,
                                 int32_t gapEnd)
{
	if (gapEnd <= gapStart)
	{
		return;
	}
	if (CookSchedule::gapCanBeFree(timeline, gapStart, gapEnd))
	{
		FreeBlock block;
		block.m_startSeconds = gapStart;
		block.m_endSeconds = gapEnd;
		plan.m_freeBlocks.push_back(block);
		plan.m_freeSeconds += gapEnd - gapStart;
	}
	else
	{
		plan.m_edgeSeconds += gapEnd - gapStart;
	}
}

void CookSchedule::addGapToPlan(PlanResult& plan,
                                const std::vector<ScheduledTask>& timeline,
                                int32_t gapStart,
                                int32_t gapEnd)
{
	if (gapEnd <= gapStart)
	{
		return;
	}

	std::vector<std::pair<int32_t, int32_t>> blockers;
	for (size_t i = 0; i < timeline.size(); ++i)
	{
		const ScheduledTask& task = timeline[i];
		if (task.m_active || CookSchedule::isFreeBackgroundWait(task))
		{
			continue;
		}
		if (task.m_startSeconds < gapEnd && task.m_endSeconds > gapStart)
		{
			blockers.push_back(std::make_pair(std::max(task.m_startSeconds, gapStart), std::min(task.m_endSeconds, gapEnd)));
		}
	}
	std::sort(blockers.begin(), blockers.end());

	int32_t cursor = gapStart;
	for (size_t i = 0; i < blockers.size(); ++i)
	{
		int32_t blockStart = blockers[i].first;
		int32_t blockEnd = blockers[i].second;
		if (blockEnd <= cursor)
		{
			continue;
		}
		CookSchedule::addGapSegment(plan, timeline, cursor, blockStart);
		plan.m_edgeSeconds += blockEnd - std::max(cursor, blockStart);
		cursor = blockEnd;
	}
	CookSchedule::addGapSegment(plan, timeline, cursor, gapEnd);
}

void CookSchedule::schedulePreparedPlan(PlanResult& plan, const std::vector<CookTask>& tasks)
{
    std::vector<CookTask> expanded;
    if (!CookScheduleSteps::expand(tasks, plan.m_stoveCount, expanded, plan.m_errorMessage) ||
        !CookScheduleResources::run(expanded, plan.m_stoveCount, plan.m_timeline, plan.m_errorMessage))
    {
        plan.m_timeline.clear();
        plan.m_totalSeconds = plan.m_activeSeconds = plan.m_freeSeconds = plan.m_edgeSeconds = 0;
        return;
    }
    for (size_t index = 0; index < plan.m_timeline.size(); ++index)
    {
        const ScheduledTask& task = plan.m_timeline[index];
        plan.m_totalSeconds = (std::max)(plan.m_totalSeconds, task.m_endSeconds);
        if (task.m_active) plan.m_activeSeconds += task.m_durationSeconds;
    }

	std::vector<std::pair<int32_t, int32_t>> activeIntervals;
	for (size_t i = 0; i < plan.m_timeline.size(); ++i)
	{
		if (plan.m_timeline[i].m_active)
		{
			activeIntervals.push_back(std::make_pair(plan.m_timeline[i].m_startSeconds, plan.m_timeline[i].m_endSeconds));
		}
	}
	std::sort(activeIntervals.begin(), activeIntervals.end());

	int32_t cursor = 0;
	for (size_t i = 0; i < activeIntervals.size(); ++i)
	{
		int32_t gapStart = cursor;
		int32_t gapEnd = activeIntervals[i].first;
		if (gapEnd > gapStart)
		{
			CookSchedule::addGapToPlan(plan, plan.m_timeline, gapStart, gapEnd);
		}
		cursor = std::max(cursor, activeIntervals[i].second);
	}

	if (plan.m_totalSeconds > cursor)
	{
		CookSchedule::addGapToPlan(plan, plan.m_timeline, cursor, plan.m_totalSeconds);
	}

	LOGDEBUG("CookSchedule buildPlan finish selectedRecipes=%d timelineCount=%d totalSeconds=%d activeSeconds=%d freeSeconds=%d edgeSeconds=%d",
	         static_cast<int32_t>(plan.m_recipes.size()),
	         static_cast<int32_t>(plan.m_timeline.size()),
	         plan.m_totalSeconds,
	         plan.m_activeSeconds,
	         plan.m_freeSeconds,
	         plan.m_edgeSeconds);
}

PlanResult CookSchedule::buildPlan(const std::vector<std::string>& recipeIds, int32_t stoveCount)
{
	LOGDEBUG("CookSchedule buildPlan begin recipeCount=%d", static_cast<int32_t>(recipeIds.size()));
	PlanResult plan;
    plan.m_stoveCount = stoveCount;
	std::vector<CookTask> tasks;
	std::set<std::string> selected;

	for (size_t i = 0; i < recipeIds.size(); ++i)
	{
		if (selected.find(recipeIds[i]) != selected.end())
		{
			LOGDEBUG("CookSchedule skip duplicated recipeId=%s", recipeIds[i].c_str());
			continue;
		}
		selected.insert(recipeIds[i]);
		const Recipe* recipe = CookCatalog::findRecipe(recipeIds[i]);
		if (recipe == nullptr)
		{
			LOGWARNING("CookSchedule skip unknown recipeId=%s", recipeIds[i].c_str());
			continue;
		}
		LOGDEBUG("CookSchedule select recipeId=%s title=%s taskCount=%d",
		         recipe->m_id.c_str(),
		         recipe->m_title.c_str(),
		         static_cast<int32_t>(recipe->m_tasks.size()));
		plan.m_recipes.push_back(recipe);
		for (size_t j = 0; j < recipe->m_tasks.size(); ++j)
		{
			tasks.push_back(recipe->m_tasks[j]);
		}
	}

	CookSchedule::schedulePreparedPlan(plan, tasks);
	return plan;
}

PlanResult CookSchedule::buildPlanFromRecipes(const std::vector<Recipe>& recipes, int32_t stoveCount)
{
	LOGDEBUG("CookSchedule buildPlanFromRecipes begin recipeCount=%d", static_cast<int32_t>(recipes.size()));
	PlanResult plan;
    plan.m_stoveCount = stoveCount;
	std::vector<CookTask> tasks;
	std::set<std::string> selected;

	for (size_t i = 0; i < recipes.size(); ++i)
	{
		if (recipes[i].m_id.empty() || selected.find(recipes[i].m_id) != selected.end())
		{
			continue;
		}
		selected.insert(recipes[i].m_id);
		plan.m_recipeCopies.push_back(recipes[i]);
	}
	plan.m_recipes.reserve(plan.m_recipeCopies.size());
	for (size_t i = 0; i < plan.m_recipeCopies.size(); ++i)
	{
		const Recipe& recipe = plan.m_recipeCopies[i];
		plan.m_recipes.push_back(&plan.m_recipeCopies[i]);
		for (size_t j = 0; j < recipe.m_tasks.size(); ++j)
		{
			tasks.push_back(recipe.m_tasks[j]);
		}
		if (recipe.m_personalizationApplied && !recipe.m_personalizationSummary.empty())
		{
			plan.m_warnings.push_back(recipe.m_personalizationSummary);
		}
	}

	CookSchedule::schedulePreparedPlan(plan, tasks);
	return plan;
}