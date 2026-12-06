#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <atomic>
#include <string>

class AnalyzeCustomStrategyTask : public CTask
{
public:
	AnalyzeCustomStrategyTask();

public:
	void doTask() override;

	bool saved() const { return m_saved; }

	void stopTask() override;

	void setParam(const std::string& strategyName);

private:
	std::atomic<bool> m_exit;
	bool m_saved;
	std::string m_strategyName;
};
