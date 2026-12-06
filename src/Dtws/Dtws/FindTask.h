#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include "Point/PointAPI.h"
#include "Rect/RectAPI.h"

class FindTask : public CTask
{
public:
	FindTask();

	bool waitForResult(const std::atomic<bool>& parentStopped);

public:
	void doTask() override;

	void stopTask() override;

	void setParam(const xyls::Point& click, const xyls::Rect& findPicRect, const std::string& findPic);

	void Sleep(int32_t time);

private:
	xyls::Point m_click;
	xyls::Rect m_findPicRect;
	std::string m_findPic;
	std::atomic<bool> m_found;
	Semaphore m_done;
	Semaphore m_sleep;
	std::atomic<bool> m_exit;
};