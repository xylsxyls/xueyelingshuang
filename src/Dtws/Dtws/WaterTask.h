#pragma once
#include "AssignTask.h"

class WaterTask : public AssignTask
{
public:
	void doTask() override;

	AssignTask* copy();
};