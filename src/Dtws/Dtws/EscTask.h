#pragma once
#include "AssignTask.h"

class EscTask : public AssignTask
{
public:
	void doTask() override;

	AssignTask* copy();
};