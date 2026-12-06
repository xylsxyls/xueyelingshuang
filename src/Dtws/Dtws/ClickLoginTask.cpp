#include "ClickLoginTask.h"
#include "Point/PointAPI.h"
#include "CMouse/CMouseAPI.h"
#include "CKeyboard/CKeyboardAPI.h"
#include "CSystem/CSystemAPI.h"
#include "DtwsParam.h"
#include "Config.h"

void ClickLoginTask::doTask()
{
    if (m_exit) { return; }
	if (g_config.m_accountCount == 3)
	{
		CMouse::MoveAbsolute(xyls::Point(463, 1061), 0);
		CMouse::LeftClick(0);
		if (!waitWhileRunning(800)) { return; }
	}

	int32_t index = -1;
	while (index++ != g_config.m_accountCount - 1)
	{
		if (g_config.m_accountCount == 3)
		{
			CMouse::MoveAbsolute(g_screen.m_accountPoint[index], 0);
			CMouse::LeftClick(0);
			if (!waitWhileRunning(500)) { return; }
		}

		xyls::Point clickPoint = CSystem::getComputerName() == SECOND_COMPUTER ? xyls::Point(808, 238) :
			xyls::Point(1085, 395);
		if (CSystem::getComputerName() == FIRST_COMPUTER && g_config.m_screenPixel == 3840 * 2160)
		{
			clickPoint = xyls::Point(2046, 934);
		}
		//点击账号登录
		CMouse::MoveAbsolute(clickPoint);
		CMouse::LeftClick(200);
		if (!waitWhileRunning(500)) { return; }
		CMouse::MoveAbsolute(clickPoint);
		CMouse::LeftClick(200);
		if (!waitWhileRunning(500)) { return; }
	}
}