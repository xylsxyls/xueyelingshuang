#include "SmallTask.h"
#include "CMouse/CMouseAPI.h"
#include "Config.h"

void SmallTask::doTask()
{
    if (m_exit) { return; }
	if (g_config.m_accountCount != 3)
	{
		return;
	}
	if (!waitWhileRunning(1500)) { return; }

	CMouse::MoveAbsolute(xyls::Point(402, 10), 0);
	CMouse::MiddleClick();

	int32_t count = 3;
	while (count-- != 0)
	{
		CMouse::MoveAbsolute(xyls::Point(402, 10), 0);
		CMouse::LeftDoubleClick();
		if (!waitWhileRunning(100)) { return; }
	}
	
	count = 3;
	while (count-- != 0)
	{
		CMouse::MoveAbsolute(xyls::Point(872, 32), 0);
		CMouse::LeftDown();
		CMouse::MoveAbsolute(xyls::Point(897, 557), 50);
		CMouse::LeftUp();
		if (!waitWhileRunning(100)) { return; }
	}

	CMouse::MoveAbsolute(xyls::Point(367, 1060), 0);
	CMouse::LeftClick(0);
	if (!waitWhileRunning(800)) { return; }

	int32_t index = -1;
	while (index++ != g_config.m_accountCount - 1)
	{
		CMouse::MoveAbsolute(g_screen.m_accountPoint[index], 0);
		CMouse::LeftClick(0);
		if (!waitWhileRunning(500)) { return; }

		if (index == 0)
		{
			CMouse::MoveAbsolute(xyls::Point(817, 300), 0);
			CMouse::LeftDown();
			Sleep(100);
			CMouse::MoveAbsolute(xyls::Point(817, 13), 50);
			CMouse::LeftUp();
			if (!waitWhileRunning(100)) { return; }
		}
		else if (index == 1)
		{
			CMouse::MoveAbsolute(xyls::Point(817, 296), 0);
			CMouse::LeftDown();
			Sleep(100);
			CMouse::MoveAbsolute(xyls::Point(495, 322), 50);
			CMouse::LeftUp();
			if (!waitWhileRunning(100)) { return; }
		}
		else if (index == 2)
		{
			CMouse::MoveAbsolute(xyls::Point(817, 296), 0);
			CMouse::LeftDown();
			Sleep(100);
			CMouse::MoveAbsolute(xyls::Point(1131, 322), 50);
			CMouse::LeftUp();
			if (!waitWhileRunning(100)) { return; }
		}
	}
}