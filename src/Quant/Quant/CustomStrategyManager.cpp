#include "CustomStrategyManager.h"
#include "Cini/CiniAPI.h"
#include "Config.h"
#include "CStringManager/CStringManagerAPI.h"
#include "RedisManager.h"
#include <algorithm>
#include <cstdlib>
#include <set>

CustomStrategyManager::CustomStrategyManager()
{

}

CustomStrategyManager& CustomStrategyManager::instance()
{
	static CustomStrategyManager s_customStrategyManager;
	return s_customStrategyManager;
}

std::vector<std::string> CustomStrategyManager::getStrategyStocks(const std::string& strategyName)
{
	return getStrategyStocks(strategyName, 0, 99999999);
}

std::vector<std::string> CustomStrategyManager::getStrategyStocks(const std::string& strategyName, int32_t beginDate,
	int32_t endDate)
{
	StrategyStockMap strategyStockMap = getStrategyStockMap(strategyName, beginDate, endDate);
	std::set<std::string> stockSet;
	for (auto itDate = strategyStockMap.begin(); itDate != strategyStockMap.end(); ++itDate)
	{
		const std::vector<std::string>& vecStock = itDate->second;
		for (uint32_t stockIndex = 0; stockIndex < vecStock.size(); ++stockIndex)
		{
			if (!vecStock[stockIndex].empty())
			{
				stockSet.insert(vecStock[stockIndex]);
			}
		}
	}
	return std::vector<std::string>(stockSet.begin(), stockSet.end());
}

CustomStrategyManager::StrategyStockMap CustomStrategyManager::getStrategyStockMap(const std::string& strategyName,
	int32_t beginDate, int32_t endDate)
{
	StrategyStockMap strategyStockMap;
	if (strategyName.empty())
	{
		return strategyStockMap;
	}

	std::string beginDateString = std::to_string(beginDate);
	std::string endDateString = std::to_string(endDate);
    RedisManager redis;
    // Read the membership and the date keys in one Redis operation.
    const char* script =
        "local out={} "
        "for _,k in ipairs(redis.call('KEYS',ARGV[1])) do "
        "local d=string.sub(k,string.len(ARGV[2])+1) "
        "if string.match(d,'^%d+$') and tonumber(d)>=tonumber(ARGV[3]) and tonumber(d)<=tonumber(ARGV[4]) then "
        "for _,stock in ipairs(redis.call('SMEMBERS',k)) do "
        "out[#out+1]=d out[#out+1]=stock end end end return out";
    const auto rows = redis.strings({"EVAL", script, "0", strategyDateKeyPattern(strategyName),
        strategyName + "_", beginDateString, endDateString});
    for (size_t i = 0; i + 1 < rows.size(); i += 2)
    {
        strategyStockMap[std::atoi(rows[i].c_str())].push_back(rows[i + 1]);
    }
    for (auto& date : strategyStockMap)
    {
        std::sort(date.second.begin(), date.second.end());
    }
	return strategyStockMap;
}

bool CustomStrategyManager::saveStrategyStocksToRedis(const std::string& strategyName)
{
	if (strategyName.empty())
	{
		return false;
	}
	return saveStrategyStocksToRedis(strategyName, readStrategyStockFile(strategyName));
}

CustomStrategyManager::StrategyStockMap CustomStrategyManager::readStrategyStockFile(const std::string& strategyName)
{
	StrategyStockMap strategyStockMap;
	Cini ini(strategyConfigPath(strategyName), true);
	std::vector<std::string> vecSection = ini.getAllSection();
	for (uint32_t sectionIndex = 0; sectionIndex < vecSection.size(); ++sectionIndex)
	{
		const std::string& section = vecSection[sectionIndex];
		if (section.size() <= 4 || section.substr(0, 4) != "date")
		{
			continue;
		}
		int32_t date = std::atoi(section.substr(4).c_str());
		std::vector<std::string> vecStock = CStringManager::split(ini.readIni("stock", section), ",");
		for (uint32_t stockIndex = 0; stockIndex < vecStock.size(); ++stockIndex)
		{
			if (!vecStock[stockIndex].empty())
			{
				strategyStockMap[date].push_back(vecStock[stockIndex]);
			}
		}
	}
	return strategyStockMap;
}

bool CustomStrategyManager::saveStrategyStocksToRedis(const std::string& strategyName, const StrategyStockMap& strategyStockMap)
{
    // Redis serializes this replacement with readers and other publishers.
    const char* script =
        "local prefix=ARGV[2] "
        "for _,k in ipairs(redis.call('KEYS',ARGV[1])) do "
        "if string.match(string.sub(k,string.len(prefix)+1),'^%d+$') then "
        "redis.call('DEL',k) end end "
        "for i=3,#ARGV,2 do redis.call('SADD',prefix..ARGV[i],ARGV[i+1]) end return 1";
    std::vector<std::string> args = {"EVAL", script, "0", strategyDateKeyPattern(strategyName), strategyName + "_"};
    for (const auto& date : strategyStockMap)
    {
        for (const auto& stock : date.second)
        {
            if (!stock.empty())
            {
                args.push_back(std::to_string(date.first));
                args.push_back(stock);
            }
        }
    }
    RedisManager redis;
    if (!redis.execute(args))
    {
        RCSend("Failed to save strategy stocks: %s", strategyName.c_str());
        return false;
    }
    return true;
}

std::string CustomStrategyManager::strategyConfigPath(const std::string& strategyName) const
{
	return g_config.m_currentExePath + strategyName + ".ini";
}

std::string CustomStrategyManager::strategyDateKeyPattern(const std::string& strategyName) const
{
    std::string pattern;
    for (char c : strategyName)
    {
        if (c == '*' || c == '?' || c == '[' || c == ']' || c == '\\')
        {
            pattern.push_back('\\');
        }
        pattern.push_back(c);
    }
    return pattern + "_*";
}
