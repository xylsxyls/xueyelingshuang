#include "AssignThreadManager.h"

AssignThreadManager::AssignThreadManager():
m_threadId(0)
{

}

AssignThreadManager& AssignThreadManager::instance()
{
	static AssignThreadManager s_assignThreadManager;
	return s_assignThreadManager;
}

bool AssignThreadManager::init(int32_t assignCount)
{
    if (assignCount < 1 || m_threadId) { return false; }
    m_vecAssignThreadId.reserve(assignCount);
    auto& manager = CTaskThreadManager::instance();
    m_threadId = manager.init();
    if (!m_threadId) { return false; }
    for (int32_t i = 0; i < assignCount; ++i)
    {
        const uint32_t id = manager.init();
        if (!id)
        {
            uninit();
            return false;
        }
        m_vecAssignThreadId.push_back(id);
    }
    return true;
}

void AssignThreadManager::postAssignTask(const std::vector<std::shared_ptr<CTask>>& vecAssignTask)
{
	int32_t index = -1;
	while (index++ != vecAssignTask.size() - 1)
	{
		if (index == m_vecAssignThreadId.size())
		{
			break;
		}
		CTaskThreadManager::instance().getThreadInterface(m_vecAssignThreadId[index])->postTask(vecAssignTask[index]);
	}
}

bool AssignThreadManager::postTask(const std::shared_ptr<CTask>& spTask, int32_t taskLevel)
{
	auto worker = CTaskThreadManager::instance().getThreadInterface(m_threadId);
    return worker && worker->postTask(spTask, taskLevel);
}

void AssignThreadManager::stopAllTask()
{
	if (!m_threadId) { return; }
	int32_t index = -1;
	while (index++ != m_vecAssignThreadId.size() - 1)
	{
		CTaskThreadManager::instance().getThreadInterface(m_vecAssignThreadId[index])->stopAllTask();
	}
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->stopAllTask();
}

void AssignThreadManager::uninit()
{
	if (!m_threadId) { return; }
	int32_t index = -1;
	while (index++ != m_vecAssignThreadId.size() - 1)
	{
		CTaskThreadManager::instance().uninit(m_vecAssignThreadId[index]);
	}
	m_vecAssignThreadId.clear();
	CTaskThreadManager::instance().uninit(m_threadId);
	m_threadId = 0;
}