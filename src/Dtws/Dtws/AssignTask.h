#pragma once
#include "CommonTask/CommonTaskAPI.h"

class AssignTask : public SleepBaseTask
{
public:
	AssignTask();

public:
	virtual AssignTask* copy();

public:
	void setAccountIndex(int32_t accountIndex);

protected:
    bool postChild(const std::shared_ptr<CTask>& task);
	int32_t m_accountIndex;
};