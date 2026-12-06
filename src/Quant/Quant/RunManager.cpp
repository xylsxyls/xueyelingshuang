#include "RunManager.h"
#include "RunTask.h"

RunManager::RunManager() :
m_threadId(0)
{

}

RunManager::~RunManager()
{
	uninit();
}

RunManager& RunManager::instance()
{
	static RunManager s_runManager;
	return s_runManager;
}

void RunManager::init()
{
	m_threadId = CTaskThreadManager::instance().init();
}

void RunManager::uninit()
{
	if (m_threadId != 0)
	{
		CTaskThreadManager::instance().uninit(m_threadId);
		m_threadId = 0;
	}
}

void RunManager::simulateRun(uint32_t beginTime, uint32_t endTime, const std::vector<std::string>& stocks,
	int32_t initialFund)
{
	std::shared_ptr<RunTask> spRunTask(new RunTask);
	spRunTask->setParam(beginTime, endTime, stocks, initialFund);
	auto worker = CTaskThreadManager::instance().getThreadInterface(m_threadId);
	if (!worker || !worker->postTask(spRunTask)) RCSend("Run task rejected");
}