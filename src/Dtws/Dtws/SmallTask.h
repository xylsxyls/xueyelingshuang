#pragma once
#include "CommonTask/CommonTaskAPI.h"

class SmallTask : public SleepBaseTask
{
public:
	void doTask() override;
};