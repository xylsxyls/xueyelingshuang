#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <vector>

class AssignThreadTask : public CTask
{
public:
	AssignThreadTask();

	~AssignThreadTask();

public:
	void doTask() override;

	void stopTask() override;

	void setParam(const std::vector<std::shared_ptr<CTask>>& vecSpDoTask);

private:
	std::vector<uint32_t> m_vecThreadId;
	std::vector<std::shared_ptr<CTask>> m_vecSpDoTask;
	std::atomic<bool> m_exit;
};