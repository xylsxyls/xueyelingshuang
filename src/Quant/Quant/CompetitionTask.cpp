#include "CompetitionTask.h"
#include "QuantStrategyManager.h"
#include "StrategyTask.h"
#include <algorithm>
#include "Util.h"
#include "QuantTaskBatch.h"

CompetitionTask::CompetitionTask() :
m_isShowResult(false),
m_isShowTradeLog(false)
{

}

void CompetitionTask::doTask()
{
	CompetitionProgress progress;
	std::vector<std::shared_ptr<StrategyTask>> vecStrategyTask;

	for (auto itStrategy = m_competitionConfigMap.begin(); itStrategy != m_competitionConfigMap.end(); ++itStrategy)
	{
		StrategyMode currentStrategyMode = (StrategyMode)itStrategy->first;
		const CompetitionConfig& currentConfig = itStrategy->second;
		int32_t paramIndex = -1;
		while (paramIndex++ != currentConfig.allParam.size() - 1)
		{
			// 创建策略实例
			std::shared_ptr<Strategy> spStrategy = QuantStrategyManager::instance().createStrategy(currentStrategyMode);
			if (spStrategy == nullptr)
			{
				RCSend("Failed to create strategy for parameters");
				continue;
			}

			// 设置市场数据
			spStrategy->setMarket(currentConfig.marketData);

			// 添加股票
			for (const auto& stock : currentConfig.stocks)
			{
				spStrategy->addStock(stock);
			}

			// 设置账户
			std::shared_ptr<Fund> spFund(new Fund);
			spFund->init(currentConfig.initialFund);
			spFund->setMarket(currentConfig.marketData);

			// 设置策略参数
			spStrategy->setStrategyParam(currentConfig.allParam[paramIndex]);
			
			// 填入参数并检查是否合理
			if (!spStrategy->fillCheckParam())
			{
				continue;
			}

			// 创建任务
			std::shared_ptr<StrategyTask> spStrategyTask(new StrategyTask);
			spStrategyTask->setParam(currentConfig.beginTime, currentConfig.endTime, currentConfig.stocks,
				spStrategy, spFund, true, &progress);
			vecStrategyTask.push_back(spStrategyTask);
		}
	}
    progress.total = vecStrategyTask.size();
    if (!runQuantBatch(vecStrategyTask))
    {
        RCSend("Competition worker batch failed");
        return;
    }
    for (const auto& task : vecStrategyTask)
    {
        const auto result = task->result();
        if (result) m_resultMap[result->m_totalReturn].push_back(result);
    }
    RCSend("time = %.2fmin, complete = %u, ignored = %u",
        std::chrono::duration<double>(std::chrono::steady_clock::now() - progress.start).count() / 60.0,
        progress.completed.load(), progress.ignored.load());

	if (m_isShowTradeLog && m_resultMap.size() == 1)
	{
		std::vector<std::shared_ptr<StrategyResult>> vecStrategyResult = m_resultMap.begin()->second;
		if (vecStrategyResult.size() == 1)
		{
			std::shared_ptr<StrategyResult> spStrategyResult = vecStrategyResult[0];
			for (size_t lineIndex = 0; lineIndex < spStrategyResult->m_strategyLog.size(); ++lineIndex)
			{
				RCSend("%s", spStrategyResult->m_strategyLog[lineIndex].c_str());
			}
			for (size_t lineIndex = 0; lineIndex < spStrategyResult->m_tradeLog.size(); ++lineIndex)
			{
				RCSend("%s", spStrategyResult->m_tradeLog[lineIndex].c_str());
			}
			RCSend("tradeCount = %d,%d,%d,%d", spStrategyResult->m_tradeCount[0], spStrategyResult->m_tradeCount[1],
				spStrategyResult->m_tradeCount[2], spStrategyResult->m_tradeCount[3]);
		}
	}

	if (m_isShowResult)
	{
		printResultMap(g_config.m_showCount);
	}

}

void CompetitionTask::addParam(StrategyMode strategyMode, const CompetitionConfig& config)
{
	m_competitionConfigMap[(int32_t)strategyMode] = config;
}

const std::map<int32_t, std::vector<std::shared_ptr<StrategyResult>>>& CompetitionTask::getResultMap()
{
	return m_resultMap;
}

void CompetitionTask::printResultMap(uint32_t showCount)
{
	uint32_t rank = 0;
	for (auto it = m_resultMap.rbegin(); it != m_resultMap.rend() && (showCount == -1 ? true : (rank < showCount)); ++it)
	{
		++rank;
		for (size_t index = 0; index < it->second.size(); ++index)
		{
			const std::shared_ptr<StrategyResult>& result = it->second[index];
			std::shared_ptr<Strategy> spStrategy = QuantStrategyManager::instance().createStrategy(result->m_strategyMode);
			std::string describe = spStrategy->describeParam(result->m_params);
			std::string modeName = spStrategy->getStrategyName();
			RCSend("第%u名, %s, tProfit = %s元, trade = %s元, tAnnual = %s%%, annual = %s%%",
				rank,
				modeName.c_str(),
				(BigNumber(result->m_tReturn) / 100.0).toPrec(2).toString().c_str(),
				(BigNumber(result->m_totalReturn) / 100.0).toPrec(2).toString().c_str(),
				(result->m_annualTReturn.toPrec(16) * 100.0).toPrec(2).toString().c_str(),
				(result->m_annualReturn.toPrec(16) * 100.0).toPrec(2).toString().c_str());
			RCSend("第%u名, param = %s", rank, describe.c_str());
		}
	}
}

void CompetitionTask::setParam(bool isShowResult, bool isShowTradeLog)
{
	m_isShowResult = isShowResult;
	m_isShowTradeLog = isShowTradeLog;
}
