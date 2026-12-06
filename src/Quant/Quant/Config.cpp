#include "Config.h"
#include "CSystem/CSystemAPI.h"

CConfig::CConfig()
{
	m_currentExePath = CSystem::GetCurrentExePath();
	m_computerName = CSystem::getComputerName();
	m_iniDbPath = m_currentExePath;
	m_dbPath = m_currentExePath;
	m_customStrategyFileName = "custom_strategy.ini";
	m_normalShares = 800;
	m_ignoreTrans = 2;
	m_stock = "300059";
	m_allStock = { "600975", "600348", "600867", "300059" };
	m_allBeginTime = 20200201;
	m_allEndTime = 30250101;
	m_initialFund = 1000000 * 100;
	m_showCount = 10;
	m_selectCount = 100000;
	m_avgCount = 10;
	m_runDayCount = 10;
}

CConfig& CConfig::instance()
{
	static CConfig s_config;
	return s_config;
}
