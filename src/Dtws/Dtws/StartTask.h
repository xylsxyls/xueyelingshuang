#pragma once
#include "CommonTask/CommonTaskAPI.h"

class StartTask : public SleepBaseTask
{
public:
	void doTask() override;
};