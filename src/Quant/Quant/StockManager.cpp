#include "StockManager.h"
#include "Cini/CiniAPI.h"
#include "Config.h"
#include "Util.h"
#include <memory>

StockManager::StockManager() : m_tradingDays(nullptr)
{

}

StockManager& StockManager::instance()
{
	static StockManager s_stockManager;
	return s_stockManager;
}

StockManager::~StockManager()
{
    delete m_tradingDays.load();
}

void StockManager::init()
{
    getAllTradingDays();
}

std::vector<int32_t> StockManager::getAllTradingDays()
{
    auto days = m_tradingDays.load();
    if (days) return *days;
    Cini ini(g_config.m_currentExePath + g_config.m_stock + ".ini", true);
    auto loaded = Util::groupToInt(ini.getAllSection(), 4);
    if (loaded.empty()) return loaded;

    // Publish the first nonempty calendar. It stays valid until all Quant workers exit.
    std::unique_ptr<std::vector<int32_t>> candidate(new std::vector<int32_t>(std::move(loaded)));
    if (m_tradingDays.compare_exchange_strong(days, candidate.get()))
    {
        days = candidate.release();
    }
    return *days;
}
