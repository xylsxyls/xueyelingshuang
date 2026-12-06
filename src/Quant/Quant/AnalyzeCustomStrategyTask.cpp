#include "AnalyzeCustomStrategyTask.h"
#include "CustomStrategyManager.h"

AnalyzeCustomStrategyTask::AnalyzeCustomStrategyTask():
m_exit(false), m_saved(false)
{

}

void AnalyzeCustomStrategyTask::doTask()
{
	if (m_exit || m_strategyName.empty())
	{
		return;
	}
	m_saved = CustomStrategyManager::instance().saveStrategyStocksToRedis(m_strategyName);
}

void AnalyzeCustomStrategyTask::stopTask()
{
	m_exit = true;
}

void AnalyzeCustomStrategyTask::setParam(const std::string& strategyName)
{
	m_strategyName = strategyName;
}
