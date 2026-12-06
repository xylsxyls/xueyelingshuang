#include "GoFindClickTask.h"
#include "CSystem/CSystemAPI.h"
#include "GoTask.h"
#include "FindTask.h"
#include "AcceptTask.h"
#include "Rect/RectAPI.h"
#include "Config.h"

GoFindClickTask::GoFindClickTask():
m_preSleepTime(0),
m_clientIndex(0),
m_clickIndex(0),
m_exit(false)
{

}

void GoFindClickTask::doTask()
{
	if (m_preSleepTime != 0)
	{
		Sleep(m_preSleepTime);
	}

	std::string currentExePath = CSystem::GetCurrentExePath();

	std::shared_ptr<GoTask> spGoTask(new GoTask);
	spGoTask->setParam(g_config.m_accountCount == 1 ? xyls::Point(149, 9) : g_screen.m_clickTop[m_clientIndex],
		g_config.m_accountCount == 1 ? xyls::Rect(1318, 191, 1920, 249) : g_screen.m_rightTopRect[m_clientIndex],
		m_placeName,
		m_clickIndex);
	auto worker = CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId);
    if (m_exit.load() || !worker || !worker->postTask(spGoTask)) { return; }
    if (m_exit.load()) { spGoTask->stopTask(); return; }

	bool isFindYizhan = false;
	bool isFind = false;
	while (!m_exit)
	{

		std::shared_ptr<FindTask> spFindTask(new FindTask);
		spFindTask->setParam(g_screen.m_clickTop[m_clientIndex],
			g_config.m_accountCount == 1 ? xyls::Rect(439, 77, 1336, 552) : g_screen.m_talkWindowHeadRect[m_clientIndex],
			currentExePath + "res\\talkhead.png");
		if (m_exit.load() || !worker->postTask(spFindTask)) { return; }
		isFind = spFindTask->waitForResult(m_exit);
		if (isFind)
		{

			std::shared_ptr<FindTask> spFindYizhanTask(new FindTask);
			spFindYizhanTask->setParam(g_screen.m_clickTop[m_clientIndex],
				g_config.m_accountCount == 1 ? xyls::Rect(439, 77, 1336, 552) : g_screen.m_talkWindowHeadRect[m_clientIndex],
				currentExePath + "res\\yizhan.png");
			if (m_exit.load() || !worker->postTask(spFindYizhanTask)) { return; }
			isFindYizhan = spFindYizhanTask->waitForResult(m_exit);
			if (!isFindYizhan)
			{

				std::shared_ptr<FindTask> spFindTask(new FindTask);
				spFindTask->setParam(g_screen.m_clickTop[m_clientIndex],
					g_config.m_accountCount == 1 ? xyls::Rect(439, 77, 1336, 552) : g_screen.m_talkWindowHeadRect[m_clientIndex],
					currentExePath + "res\\talkhead.png");
				if (m_exit.load() || !worker->postTask(spFindTask)) { return; }
				isFind = spFindTask->waitForResult(m_exit);
				if (isFind)
				{
					break;
				}
			}
		}
		Sleep(1000);
	}
	if (m_exit)
	{
		return;
	}
	if (isFind)
	{
		std::shared_ptr<AcceptTask> spAcceptTask(new AcceptTask);
		spAcceptTask->setParam(g_config.m_accountCount == 1 ? xyls::Point(149, 9) : g_screen.m_clickTop[m_clientIndex],
			g_config.m_accountCount == 1 ? xyls::Rect(439, 77, 1336, 552) : g_screen.m_talkWindowHeadRect[m_clientIndex],
			m_acceptPoint);
		if (worker->postTask(spAcceptTask, 2) && m_exit.load()) { spAcceptTask->stopTask(); }
	}
}

void GoFindClickTask::stopTask()
{
	m_exit = true;
	m_sleep.signal();
}

void GoFindClickTask::setParam(int32_t preSleepTime,
	int32_t clientIndex,
	const std::string& placeName,
	int32_t clickIndex,
	const std::vector<xyls::Point>& acceptPoint)
{
	m_preSleepTime = preSleepTime;
	m_clientIndex = clientIndex;
	m_placeName = placeName;
	m_clickIndex = clickIndex;
	m_acceptPoint = acceptPoint;
}

void GoFindClickTask::Sleep(int32_t time)
{
	if (m_exit)
	{
		return;
	}
	m_sleep.wait(time);
}