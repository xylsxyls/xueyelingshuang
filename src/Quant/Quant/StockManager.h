#pragma once
#include <atomic>
#include <cstdint>
#include <vector>

class StockManager
{
private:
	StockManager();
	~StockManager();

public:
	static StockManager& instance();

public:
	/** 初始化
	*/
	void init();

	/** 获取交易日列表
	@return 返回交易日列表
	*/
	std::vector<int32_t> getAllTradingDays();

private:
	// 交易日列表
	std::atomic<std::vector<int32_t>*> m_tradingDays;
};