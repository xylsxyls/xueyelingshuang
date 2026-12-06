#pragma once
#include "CommonTask/CommonTaskAPI.h"

class HealTask : public SleepBaseTask
{
public:
    void doTask() override;
};