#include "WaitTask.h"
#include "CMouse/CMouseAPI.h"
#include "CKeyboard/CKeyboardAPI.h"

void WaitTask::doTask()
{
    if (m_exit.load()) { return; }
	CMouse::MoveAbsolute(m_click, 0);
	CMouse::MiddleClick();
	if (!waitWhileRunning(100)) { return; }

	CKeyboard::KeyPress(CKeyboard::Right);
	CKeyboard::KeyPress(96);
	CKeyboard::KeyPress(96);
	CKeyboard::KeyPress(96);
	CKeyboard::KeyPress(96);
	CKeyboard::KeyPress(96);
	CKeyboard::KeyPress(96);
	CKeyboard::KeyPress(96);
	CKeyboard::KeyPress(96);
}

void WaitTask::setParam(const xyls::Point& click)
{
	m_click = click;
}