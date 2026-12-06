#include "FindTask.h"
#include "ScreenScript/ScreenScriptAPI.h"
#include "CMouse/CMouseAPI.h"
#include "Config.h"

FindTask::FindTask():
m_found(false),
m_exit(false)
{

}

bool FindTask::waitForResult(const std::atomic<bool>& parentStopped)
{
    while (!parentStopped.load() && !m_exit.load())
    {
        if (m_done.wait(25)) { return m_found.load(); }
    }
    stopTask();
    return false;
}

void FindTask::doTask()
try
{
	if (m_exit)
	{
		return;
	}

	if (g_config.m_accountCount != 1)
	{
		CMouse::MoveAbsolute(m_click, 0);
		CMouse::MiddleClick();
		Sleep(200);
	}
	if (m_exit)
	{
		return;
	}
	int32_t count = 3;
	while (count-- != 0)
	{
		if (m_exit)
		{
			return;
		}
		if (!ScreenScript::FindPic(m_findPic, m_findPicRect).empty())
		{
			m_found.store(true);
			break;
		}
	}
    m_done.signal();
}

catch (...)
{
    stopTask();
    throw;
}

void FindTask::stopTask()
{
	m_exit = true;
	m_sleep.signal();
    m_done.signal();
}

void FindTask::setParam(const xyls::Point& click, const xyls::Rect& findPicRect, const std::string& findPic)
{
	m_click = click;
	m_findPicRect = findPicRect;
	m_findPic = findPic;
}

void FindTask::Sleep(int32_t time)
{
	if (m_exit)
	{
		return;
	}
	m_sleep.wait(time);
}