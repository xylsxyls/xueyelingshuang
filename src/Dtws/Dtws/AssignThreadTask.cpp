#include "AssignThreadTask.h"
#include "Config.h"

AssignThreadTask::AssignThreadTask():
m_exit(false)
{
	int32_t index = -1;
	while (index++ != g_config.m_accountCount - 1)
	{
		uint32_t threadId = CTaskThreadManager::instance().init();
		m_vecThreadId.push_back(threadId);
	}
}


AssignThreadTask::~AssignThreadTask()
{
	int32_t index = -1;
	while (index++ != g_config.m_accountCount - 1)
	{
		CTaskThreadManager::instance().uninit(m_vecThreadId[index]);
	}
	m_vecThreadId.clear();
}

void AssignThreadTask::doTask()
{
	if (m_vecSpDoTask.size() != g_config.m_accountCount)
	{
		return;
	}
	{
		if (m_exit)
		{
			return;
		}
		int32_t index = -1;
		while (index++ != g_config.m_accountCount - 1)
		{
			auto worker = CTaskThreadManager::instance().getThreadInterface(m_vecThreadId[index]);
            if (m_exit || !worker || !worker->postTask(m_vecSpDoTask[index])) { break; }
            if (m_exit) { m_vecSpDoTask[index]->stopTask(); }
		}
	}

	int32_t index = -1;
	while (index++ != g_config.m_accountCount - 1)
	{
		CTaskThreadManager::instance().waitForEnd(m_vecThreadId[index]);
	}
}

void AssignThreadTask::stopTask()
{
    m_exit.store(true);
	int32_t index = -1;
	while (index++ != g_config.m_accountCount - 1)
	{
		auto taskThread = CTaskThreadManager::instance().getThreadInterface(m_vecThreadId[index]);
		if (taskThread != nullptr)
		{
			taskThread->stopAllTask();
		}
	}
}

void AssignThreadTask::setParam(const std::vector<std::shared_ptr<CTask>>& vecSpDoTask)
{
	m_vecSpDoTask = vecSpDoTask;
}