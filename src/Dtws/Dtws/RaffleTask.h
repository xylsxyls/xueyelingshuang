#pragma once
#include "AssignTask.h"

class RaffleTask : public AssignTask
{
public:
	void doTask() override;

	AssignTask* copy();
};