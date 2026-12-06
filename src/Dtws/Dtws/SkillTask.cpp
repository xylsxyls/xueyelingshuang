#include "SkillTask.h"
#include "ScreenScript/ScreenScriptAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CKeyboard/CKeyboardAPI.h"
#include "CMouse/CMouseAPI.h"

void SkillTask::doTask()
{
    if (m_exit.load()) { return; }
	int32_t x = 817;
	xyls::Point lastPos;
	std::string currentExePath = CSystem::GetCurrentExePath();
	int32_t index = -1;
	while (!m_exit)
	{
		xyls::Point currentPos = CMouse::GetCurrentPos();
		if (lastPos.x() == currentPos.x() && lastPos.y() == currentPos.y())
		{
			CKeyboard::InputString("\t");
			if (!waitWhileRunning(200)) { return; }
		}
		if (ScreenScript::FindClick(currentExePath + "res\\shoufu.png", true, false, xyls::Rect(xyls::Point(904, 557), 96, 80)))
		{
			if (!waitWhileRunning(15000)) { return; }
			x -= 100;
		}
		if (!waitWhileRunning(1000)) { return; }
		if (++index % 5 == 0)
		{
			if (lastPos.x() == currentPos.x() && lastPos.y() == currentPos.y())
			{
				CMouse::MoveAbsolute(xyls::Point(x, 13), 0);
				CMouse::LeftClick(0);
				CKeyboard::InputString("`", 0);
			}
			lastPos = currentPos;
		}
	}
}