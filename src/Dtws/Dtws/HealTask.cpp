#include "HealTask.h"
#include "CKeyboard/CKeyboardAPI.h"
#include "CMouse/CMouseAPI.h"
#include "Config.h"

void HealTask::doTask()
{
    if (m_exit.load()) { return; }
	if (g_config.m_accountCount == 1)
	{
		if (g_config.m_muqing)
		{
			CKeyboard::KeyPress(CKeyboard::Right, 20);
			if (!waitWhileRunning(300)) { return; }
			while (!m_exit)
			{
				//补充
				//CKeyboard::KeyPress(CKeyboard::F1);
				//Sleep(20);
				//CKeyboard::InputString("6");
				//Sleep(800);
				CKeyboard::KeyPress(CKeyboard::F2);
				if (!waitWhileRunning(150)) { return; }
				CKeyboard::InputString("6");
				if (!waitWhileRunning(2300)) { return; }
				CKeyboard::InputString("8");
				if (!waitWhileRunning(4500)) { return; }
				CKeyboard::InputString("5");
				if (!waitWhileRunning(6500)) { return; }
			}
		}
		else
		{
			CKeyboard::KeyPress(CKeyboard::Right, 20);
			if (!waitWhileRunning(300)) { return; }
			CKeyboard::KeyDown('8');
			Sleep(800);
			CKeyboard::KeyUp('8');
			if (!waitWhileRunning(3500)) { return; }
			while (!m_exit)
			{
				CKeyboard::KeyPress(CKeyboard::F2);
				if (!waitWhileRunning(50)) { return; }
				CKeyboard::InputString("5");
				if (!waitWhileRunning(1600)) { return; }
			}
		}
		return;
	}

	//点击任务栏
	//CMouse::MoveAbsolute(xyls::Point(463, 1061), 0);
	//CMouse::LeftClick(0);
	//Sleep(100);
	
	int32_t accountIndex = -1;
	while (accountIndex++ != g_config.m_accountCount - 1)
	{
		//点击任务栏
		CMouse::MoveAbsolute(g_screen.m_clickTop[accountIndex], 0);
		CMouse::MiddleClick();
		if (!waitWhileRunning(100)) { return; }
		CKeyboard::KeyPress(CKeyboard::Right, 20);
	}

	if (!waitWhileRunning(300)) { return; }

	while (!m_exit)
	{
		//补充
		int32_t accountIndex = -1;
		while (accountIndex++ != g_config.m_accountCount - 1)
		{
			//点击任务栏
			CMouse::MoveAbsolute(g_screen.m_clickTop[accountIndex], 0);
			CMouse::MiddleClick();
			if (!waitWhileRunning(20)) { return; }
			CKeyboard::InputString("5");
			if (!waitWhileRunning(600)) { return; }
			CKeyboard::KeyPress(CKeyboard::F2, 0);
			if (!waitWhileRunning(1200)) { return; }
		}
		if (!waitWhileRunning(1200)) { return; }
		if (m_exit)
		{
			return;
		}

		accountIndex = -1;
		while (accountIndex++ != g_config.m_accountCount - 1)
		{
			//点击任务栏
			CMouse::MoveAbsolute(g_screen.m_clickTop[accountIndex], 0);
			CMouse::MiddleClick();
			if (!waitWhileRunning(50)) { return; }
			CKeyboard::InputString("6", 0);
			if (!waitWhileRunning(1600)) { return; }
			CKeyboard::InputString("8", 0);
			if (!waitWhileRunning(300)) { return; }
		}
	}
}