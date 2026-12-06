#include "AssignTask.h"
#include "AssignThreadManager/AssignThreadManagerAPI.h"

AssignTask::AssignTask():
m_accountIndex(0)
{

}

AssignTask* AssignTask::copy()
{
	return nullptr;
}

void AssignTask::setAccountIndex(int32_t accountIndex)
{
	m_accountIndex = accountIndex;
}

bool AssignTask::postChild(const std::shared_ptr<CTask>& task)
{
    if (m_exit.load() || !AssignThreadManager::instance().postTask(task))
    {
        return false;
    }
    if (m_exit.load())
    {
        task->stopTask();
        return false;
    }
    return true;
}