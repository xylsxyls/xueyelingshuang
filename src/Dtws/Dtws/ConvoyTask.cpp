#include "ConvoyTask.h"
#include "GoTask.h"
#include "FindTask.h"
#include "AcceptTask.h"
#include "WaitTask.h"
#include "CSystem/CSystemAPI.h"
#include "Config.h"

ConvoyTask::ConvoyTask():
m_preSleepTime(0),
m_clientIndex(0),
m_clickIndex(0),
m_exit(false)
{

}

void ConvoyTask::doTask()
{
	if (m_preSleepTime != 0)
	{
		Sleep(m_preSleepTime);
	}

	std::string currentExePath = CSystem::GetCurrentExePath();

	std::shared_ptr<GoTask> spGoTask(new GoTask);
	spGoTask->setParam(g_screen.m_clickTop[m_clientIndex],
		g_screen.m_rightTopRect[m_clientIndex],
		m_placeName,
		m_clickIndex);
	auto worker = CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId);
    if (m_exit.load() || !worker || !worker->postTask(spGoTask)) { return; }
    if (m_exit.load()) { spGoTask->stopTask(); return; }

	bool isFind = false;
	bool isFindError = false;
	while (!m_exit)
	{

		std::shared_ptr<FindTask> spFindTask(new FindTask);
		spFindTask->setParam(g_screen.m_clickTop[m_clientIndex],
			g_screen.m_talkWindowHeadRect[m_clientIndex],
			currentExePath + "res\\talkhead.png");
		if (m_exit.load() || !worker->postTask(spFindTask)) { return; }
		isFind = spFindTask->waitForResult(m_exit);
		if (isFind)
		{
			break;
		}

		std::shared_ptr<FindTask> spFindErrorTask(new FindTask);
		spFindErrorTask->setParam(g_screen.m_clickTop[m_clientIndex],
			g_screen.m_chatRect[m_clientIndex],
			currentExePath + "res\\jiaohumaer.png");
		if (m_exit.load() || !worker->postTask(spFindErrorTask)) { return; }
		isFindError = spFindErrorTask->waitForResult(m_exit);
		if (isFindError)
		{
			std::shared_ptr<WaitTask> spWaitTask(new WaitTask);
			spWaitTask->setParam(g_screen.m_clickTop[m_clientIndex]);
			if (m_exit.load() || !worker->postTask(spWaitTask, 2)) { return; }
            if (m_exit.load()) { spWaitTask->stopTask(); return; }
			Sleep(15000);
			std::shared_ptr<GoTask> spGoTask(new GoTask);
			spGoTask->setParam(g_screen.m_clickTop[m_clientIndex],
				g_screen.m_rightTopRect[m_clientIndex],
				m_placeName,
				m_clickIndex);
			if (m_exit.load() || !worker->postTask(spGoTask, 2)) { return; }
            if (m_exit.load()) { spGoTask->stopTask(); return; }
			continue;
		}
		Sleep(500);
	}
	if (isFind)
	{
		std::shared_ptr<AcceptTask> spAcceptTask(new AcceptTask);
		spAcceptTask->setParam(g_screen.m_clickTop[m_clientIndex],
			g_screen.m_talkWindowHeadRect[m_clientIndex],
			m_acceptPoint);
		if (m_exit.load() || !worker->postTask(spAcceptTask, 2)) { return; }
            if (m_exit.load()) { spAcceptTask->stopTask(); return; }
	}
}

void ConvoyTask::stopTask()
{
	m_exit = true;
	m_sleep.signal();
}

void ConvoyTask::setParam(int32_t preSleepTime,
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

void ConvoyTask::Sleep(int32_t time)
{
	if (m_exit)
	{
		return;
	}
	m_sleep.wait(time);
}