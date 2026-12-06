#include "RiseTask.h"
#include "CKeyboard/CKeyboardAPI.h"
#include "Point/PointAPI.h"
#include "CMouse/CMouseAPI.h"
#include "Config.h"
#include "RiseAtomicTask.h"

void RiseTask::doTask()
{
    if (m_exit) { return; }
	std::shared_ptr<RiseAtomicTask> spTask(new RiseAtomicTask);
	spTask->setAccountIndex(m_accountIndex);
	if (!postChild(spTask)) { return; }
}

AssignTask* RiseTask::copy()
{
	return new RiseTask;
}