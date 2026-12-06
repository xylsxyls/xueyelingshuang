#pragma once
#include "CommonTask/CommonTaskAPI.h"

class CloseBeginTask : public SleepBaseTask
{
public:
	void doTask() override;
};