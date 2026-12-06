#pragma once
#include "CommonTask/CommonTaskAPI.h"

class AccountTask : public SleepBaseTask
{
public:
	void doTask() override;

	void setParam(const std::vector<std::pair<std::string, std::string>>& vecAccount);

private:
	std::vector<std::pair<std::string, std::string>> m_vecAccount;
};