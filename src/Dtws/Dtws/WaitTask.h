#pragma once
#include "CommonTask/CommonTaskAPI.h"
#include "Point/PointAPI.h"

class WaitTask : public SleepBaseTask
{
public:
	void doTask() override;

	void setParam(const xyls::Point& click);

private:
	xyls::Point m_click;
};