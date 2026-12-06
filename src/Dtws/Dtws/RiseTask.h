#pragma once
#include "AssignTask.h"

class RiseTask : public AssignTask
{
public:
	void doTask() override;

	AssignTask* copy();
};