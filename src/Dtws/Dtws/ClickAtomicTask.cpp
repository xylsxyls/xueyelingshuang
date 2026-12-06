#include "ClickAtomicTask.h"
#include "Config.h"
#include "CMouse/CMouseAPI.h"
#include "ScreenScript/ScreenScriptAPI.h"
#include "CSystem/CSystemAPI.h"
#include "DtwsParam.h"

ClickAtomicTask::ClickAtomicTask():
m_isStartWithFindPic(false),
m_isEndWithFindPic(false),
m_isReDo(false),
m_accountIndex(0)
{

}

void ClickAtomicTask::doTask()
try
{
    if (m_exit) { return; }
	if (CSystem::getComputerName() != FIRST_COMPUTER)
	{
		CMouse::MoveAbsolute(g_screen.m_clickTop[m_accountIndex], 0);
		CMouse::MiddleClick();
		Sleep(50);
	}
	
	std::vector<std::pair<std::string, xyls::Rect>> vecPic;
	vecPic = findPic(m_isStartWithFindPic ? m_vecStartFindPic : m_vecStartNotFindPic);
    if (m_exit.load()) { return; }
	m_isReDo = DoFun(vecPic);
	if (m_isReDo)
	{
		m_end.signal();
		return;
	}
	vecPic = findPic(m_isEndWithFindPic ? m_vecEndFindPic : m_vecEndNotFindPic);
    if (m_exit.load()) { return; }
	m_isReDo = CheckFun(vecPic);

	m_end.signal();
}

catch (...)
{
    stopTask();
    throw;
}

void ClickAtomicTask::startWithFindPic(
	const std::vector<std::pair<std::string, std::pair<xyls::Rect, double>>>& vecStartFindPic)
{
	m_vecStartFindPic.insert(m_vecStartFindPic.end(), vecStartFindPic.begin(), vecStartFindPic.end());
	m_isStartWithFindPic = true;
}

void ClickAtomicTask::startWithNotFindPic(
	const std::vector<std::pair<std::string, std::pair<xyls::Rect, double>>>& vecStartNotFindPic)
{
	m_vecStartNotFindPic.insert(m_vecStartNotFindPic.end(), vecStartNotFindPic.begin(), vecStartNotFindPic.end());
	m_isStartWithFindPic = false;
}

bool ClickAtomicTask::DoFun(const std::vector<std::pair<std::string, xyls::Rect>>& vecPic)
{
	return false;
}

bool ClickAtomicTask::CheckFun(const std::vector<std::pair<std::string, xyls::Rect>>& vecPic)
{
	return false;
}

void ClickAtomicTask::endWithFindPic(
	const std::vector<std::pair<std::string, std::pair<xyls::Rect, double>>>& vecEndFindPic)
{
	m_vecEndFindPic = vecEndFindPic;
	m_isEndWithFindPic = true;
}

void ClickAtomicTask::endWithNotFindPic(
	const std::vector<std::pair<std::string, std::pair<xyls::Rect, double>>>& vecEndNotFindPic)
{
	m_vecEndNotFindPic = vecEndNotFindPic;
	m_isEndWithFindPic = false;
}

bool ClickAtomicTask::isReDo()
{
	return m_isReDo.load() && !m_exit.load();
}

void ClickAtomicTask::setAccountIndex(int32_t accountIndex)
{
	m_accountIndex = accountIndex;
}

bool ClickAtomicTask::waitForEnd(const std::atomic<bool>& parentStopped)
{
    while (!parentStopped.load() && !m_exit.load())
    {
        if (m_end.wait(25))
        {
            return !parentStopped.load() && !m_exit.load();
        }
    }
    stopTask();
    return false;
}

std::vector<std::pair<std::string, xyls::Rect>> ClickAtomicTask::findPic(
	const std::vector<std::pair<std::string, std::pair<xyls::Rect, double>>>& vecPic)
{
	std::vector<std::pair<std::string, xyls::Rect>> result;
	int32_t index = -1;
	while (!m_exit.load() && index++ != vecPic.size() - 1)
	{
		xyls::Rect picRect = ScreenScript::FindPic(vecPic[index].first,
			vecPic[index].second.first, vecPic[index].second.second);
		if (!picRect.empty())
		{
			result.push_back({ vecPic[index].first, picRect });
			continue;
		}
		Sleep(g_config.m_secondFindTime);
		picRect = ScreenScript::FindPic(vecPic[index].first,
			vecPic[index].second.first, vecPic[index].second.second);
		if (!picRect.empty())
		{
			result.push_back({ vecPic[index].first, picRect });
			continue;
		}
	}
	return result;
}