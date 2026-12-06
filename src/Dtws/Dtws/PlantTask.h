#pragma once
#include "AssignTask.h"

class PlantTask : public AssignTask
{
public:
	void doTask() override;

	AssignTask* copy();
};