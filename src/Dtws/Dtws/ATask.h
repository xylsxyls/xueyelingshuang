#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"

class ATask : public CTask
{
public:
	void doTask() override;
};