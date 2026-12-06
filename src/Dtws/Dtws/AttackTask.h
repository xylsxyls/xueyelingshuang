#pragma once
#include "CommonTask/CommonTaskAPI.h"

class AttackTask : public SleepBaseTask
{
public:
    void doTask() override;
};