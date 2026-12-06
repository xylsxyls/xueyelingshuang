#pragma once
#include "AssignTask.h"

class CompetitionTask : public AssignTask
{
public:
	void doTask() override;

	AssignTask* copy();
};